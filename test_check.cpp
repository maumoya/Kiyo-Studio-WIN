/* test_check: console checks for the CHECK analyzer (check-signals.cpp) and its window capture (check-ui.cpp).
 *   test_check --math                                   rPPG and texture math on synthetic data, no models
 *   test_check <models> --png a.png [b.png ...] [--repeat N] [--pulse BPM]
 *                                                       the pictures as a 15 fps video (repeated N times), with an
 *                                                       optional skin-tone pulse added, then the signals
 *   test_check <models> --selfwin a.png [N]             shows the picture in a window of its own, reads N frames of
 *                                                       that window with the CHECK capture, then the signals
 *   test_check --windows [all]                          lists what the CHECK picker would show
 * Nothing is saved or sent. */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <wincodec.h>
#include <math.h>
#include <stdio.h>
#include <wchar.h>
#include <algorithm>
#include <string>
#include <vector>
#include "check-signals.h"
#include "check.h"
#include "ml.h"
#include "mp.h"

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

static bool load_png(const wchar_t *p, std::vector<unsigned char> &px, int &w, int &h) {
    IWICImagingFactory *f = nullptr;
    IWICBitmapDecoder *d = nullptr;
    IWICBitmapFrameDecode *fr = nullptr;
    IWICFormatConverter *cv = nullptr;
    bool ok = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
        SUCCEEDED(f->CreateDecoderFromFilename(p, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &d)) &&
        SUCCEEDED(d->GetFrame(0, &fr)) && SUCCEEDED(f->CreateFormatConverter(&cv)) &&
        SUCCEEDED(cv->Initialize(fr, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
        UINT uw = 0, uh = 0;
        cv->GetSize(&uw, &uh);
        w = (int)uw; h = (int)uh;
        px.resize((size_t)w * h * 4);
        ok = SUCCEEDED(cv->CopyPixels(nullptr, (UINT)w * 4, (UINT)px.size(), px.data()));
    }
    if (cv) cv->Release();
    if (fr) fr->Release();
    if (d) d->Release();
    if (f) f->Release();
    return ok;
}

static void print_result(const CheckResult &r) {
    wprintf(L"faces %d  faceWidth %.2f  ", r.faces, r.faceWidth);
    if (r.has_score) wprintf(L"score %.0f (REAL %.0f / 100)  verdict: %ls\n", r.score, 100 - r.score, r.verdict().c_str());
    else wprintf(L"no score yet  verdict: %ls\n", r.verdict().c_str());
    for (auto &s : r.signals)
        wprintf(L"  %-16ls %-5ls susp %.2f  w %.3f  %ls\n", s.name.c_str(), s.ready ? L"ready" : L"wait", s.suspicion, s.weight,
                s.ready ? s.detail.c_str() : L"collecting");
}

/* rPPG and texture measures on made-up data: a 72 bpm pulse in noise must come back as ~72 bpm. */
static int math_test() {
    int fails = 0;
    unsigned seed = 7;
    auto rnd = [&] { seed = seed * 1664525u + 1013904223u; return (double)(seed >> 8) / 16777216.0 - 0.5; };
    for (double bpm : {54.0, 72.0, 96.0, 132.0}) {
        std::vector<double> t;
        std::vector<CheckRGB> c;
        for (int i = 0; i < 12 * 30; i++) {   // 12 s at 30 fps
            double s = i / 30.0, p = sin(2 * 3.14159265358979 * bpm / 60 * s);
            t.push_back(s);
            CheckRGB v;
            v.x = 150 * (1 + 0.004 * p) + 0.3 * rnd();
            v.y = 110 * (1 + 0.010 * p) + 0.3 * rnd();
            v.z = 90 * (1 + 0.002 * p) + 0.3 * rnd();
            c.push_back(v);
        }
        double got = 0, snr = 0;
        bool ok = check_pulse(t, c, got, snr);
        bool pass = ok && fabs(got - bpm) <= 3;
        fails += !pass;
        wprintf(L"pulse in %5.1f bpm -> %ls %5.1f bpm, SNR %5.1f dB  %ls\n", bpm, ok ? L"out" : L"none", got, snr, pass ? L"PASS" : L"FAIL");
    }
    {   // noise only: no steady pulse
        std::vector<double> t;
        std::vector<CheckRGB> c;
        for (int i = 0; i < 12 * 30; i++) {
            t.push_back(i / 30.0);
            CheckRGB v;
            v.x = 150 + rnd(); v.y = 110 + rnd(); v.z = 90 + rnd();
            c.push_back(v);
        }
        double got = 0, snr = 0;
        bool ok = check_pulse(t, c, got, snr);
        bool pass = !ok || snr < 1.5;
        fails += !pass;
        wprintf(L"noise only        -> %ls %5.1f bpm, SNR %5.1f dB  %ls (needs SNR < 1.5)\n", ok ? L"out" : L"none", got, snr, pass ? L"PASS" : L"FAIL");
    }
    {   // texture: a flat patch has less detail than a noisy one
        int w = 64, h = 64;
        std::vector<float> flat((size_t)w * h, 0.5f), grain((size_t)w * h);
        for (auto &v : grain) v = (float)(0.5 + 0.08 * rnd());
        double nf = check_noise(flat, w, h), ng = check_noise(grain, w, h);
        double df = check_high_dct(flat, w, h), dg = check_high_dct(grain, w, h);
        bool pass = nf < ng && df <= dg;
        fails += !pass;
        wprintf(L"texture flat noise %.4f dct %.4f | grain noise %.4f dct %.4f  %ls\n", nf, df, ng, dg, pass ? L"PASS" : L"FAIL");
    }
    wprintf(L"math: %ls\n", fails ? L"FAIL" : L"all PASS");
    return fails ? 1 : 0;
}

/* The pictures as video at 15 fps; a pulse, if asked, tints the whole picture the way blood tints skin. */
static int png_test(const std::vector<std::wstring> &files, int repeat, double bpm) {
    std::vector<std::vector<unsigned char>> pics;
    int w = 0, h = 0;
    for (auto &f : files) {
        std::vector<unsigned char> px;
        int pw = 0, ph = 0;
        if (!load_png(f.c_str(), px, pw, ph)) { wprintf(L"cannot read %ls\n", f.c_str()); return 1; }
        if (!pics.empty() && (pw != w || ph != h)) { wprintf(L"%ls: all pictures must be one size\n", f.c_str()); return 1; }
        w = pw; h = ph;
        pics.push_back(std::move(px));
    }
    wprintf(L"%d picture(s) %dx%d, %d frames at 15 fps, pulse %ls\n", (int)pics.size(), w, h, (int)pics.size() * repeat,
            bpm > 0 ? (std::to_wstring((int)bpm) + L" bpm").c_str() : L"none");
    CheckAnalyzer an;
    MpFace face{};
    std::wstring why;
    std::vector<unsigned char> fr;
    unsigned seed = 11;
    double tmesh = 0, tsig = 0;
    int n = 0, seen = 0;
    LARGE_INTEGER fq, a, b, c;
    QueryPerformanceFrequency(&fq);
    for (int k = 0; k < repeat; k++)
        for (auto &p : pics) {
            double t = n / 15.0;
            fr = p;
            if (bpm > 0) {
                double s = sin(2 * 3.14159265358979 * bpm / 60 * t);
                for (size_t i = 0; i < fr.size(); i += 4) {
                    seed = seed * 1664525u + 1013904223u;
                    double d = (double)(seed >> 24) / 256.0 - 0.5;   // dither, so a small tint survives 8-bit rounding
                    double g = fr[i + 1] * (1 + 0.012 * s) + d, r = fr[i + 2] * (1 + 0.005 * s) + d, bl = fr[i] * (1 + 0.002 * s) + d;
                    fr[i] = (unsigned char)std::min(255.0, std::max(0.0, bl + 0.5));
                    fr[i + 1] = (unsigned char)std::min(255.0, std::max(0.0, g + 0.5));
                    fr[i + 2] = (unsigned char)std::min(255.0, std::max(0.0, r + 0.5));
                }
            }
            QueryPerformanceCounter(&a);
            int nf = check_face(fr.data(), w, h, &face, why);
            QueryPerformanceCounter(&b);
            if (nf < 0) { wprintf(L"%ls\n", why.c_str()); return 1; }
            seen += nf > 0;
            const CheckResult &r = an.process(fr.data(), w, h, w * 4, t, &face, nf);
            QueryPerformanceCounter(&c);
            tmesh += (double)(b.QuadPart - a.QuadPart) / fq.QuadPart;
            tsig += (double)(c.QuadPart - b.QuadPart) / fq.QuadPart;
            n++;
            if (n % 60 == 0)
                wprintf(L"t %5.1f s  face %d/%d  %ls\n", t, seen, n, r.has_score ? (L"score " + std::to_wstring((int)lround(r.score))).c_str() : L"no score yet");
        }
    wprintf(L"mesh %.1f ms/frame, signals %.1f ms/frame, face found in %d of %d frames\n", 1000 * tmesh / n, 1000 * tsig / n, seen, n);
    print_result(an.result());
    return 0;
}

/* ---------- --selfwin: a window of our own showing the picture, read back with the CHECK capture ---------- */
static std::vector<unsigned char> g_pic;
static int g_pw, g_ph;

static LRESULT CALLBACK pic_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC d = BeginPaint(h, &ps);
        RECT c;
        GetClientRect(h, &c);
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth = g_pw;
        bi.bmiHeader.biHeight = -g_ph;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        SetStretchBltMode(d, HALFTONE);
        StretchDIBits(d, 0, 0, c.right, c.bottom, 0, 0, g_pw, g_ph, g_pic.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void pump() {
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
}

static int selfwin_test(const std::wstring &file, int frames) {
    if (!load_png(file.c_str(), g_pic, g_pw, g_ph)) { wprintf(L"cannot read %ls\n", file.c_str()); return 1; }
    WNDCLASSW wc = {};
    wc.lpfnWndProc = pic_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"CheckTestPic";
    RegisterClassW(&wc);
    int cw = std::min(960, g_pw), ch = cw * g_ph / g_pw;
    RECT r = {0, 0, cw, ch};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    HWND h = CreateWindowExW(0, L"CheckTestPic", L"check test picture", WS_OVERLAPPEDWINDOW, 40, 40, r.right - r.left, r.bottom - r.top,
                             nullptr, nullptr, wc.hInstance, nullptr);
    ShowWindow(h, SW_SHOWNOACTIVATE);
    UpdateWindow(h);
    pump();
    CheckAnalyzer an;
    MpFace face{};
    std::wstring why;
    std::vector<unsigned char> px;
    int w = 0, hh = 0, seen = 0;
    LARGE_INTEGER fq, t0, a, b;
    QueryPerformanceFrequency(&fq);
    QueryPerformanceCounter(&t0);
    double tgrab = 0;
    for (int i = 0; i < frames; i++) {
        pump();
        QueryPerformanceCounter(&a);
        std::wstring e = check_grab_window(h, px, w, hh);
        QueryPerformanceCounter(&b);
        tgrab += (double)(b.QuadPart - a.QuadPart) / fq.QuadPart;
        if (!e.empty()) { wprintf(L"grab failed: %ls\n", e.c_str()); DestroyWindow(h); return 1; }
        if (i == 0) {
            long long sum = 0;
            for (size_t k = 0; k < px.size(); k += 4) sum += px[k + 1];
            wprintf(L"window frame %dx%d (client %dx%d), mean green %.1f\n", w, hh, cw, ch, (double)sum / (px.size() / 4));
        }
        int nf = check_face(px.data(), w, hh, &face, why);
        if (nf < 0) { wprintf(L"%ls\n", why.c_str()); DestroyWindow(h); return 1; }
        seen += nf > 0;
        double t = (double)(b.QuadPart - t0.QuadPart) / fq.QuadPart;
        an.process(px.data(), w, hh, w * 4, t, &face, nf);
        double next = (i + 1) / 15.0;
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        double left = next - (double)(now.QuadPart - t0.QuadPart) / fq.QuadPart;
        if (left > 0.002) Sleep((DWORD)(left * 1000));
    }
    wprintf(L"grab %.1f ms/frame, face found in %d of %d frames\n", 1000 * tgrab / frames, seen, frames);
    print_result(an.result());
    DestroyWindow(h);
    return 0;
}

static int windows_test(bool all) {
    std::vector<CheckWin> v;
    check_list_windows(all, v);
    wprintf(L"%d window(s)%ls\n", (int)v.size(), all ? L" (all)" : L" (call apps)");
    for (auto &x : v) wprintf(L"  %ls %ls: %ls\n", x.call ? L"[call]" : L"      ", x.app.c_str(), x.title.c_str());
    return 0;
}

int wmain(int argc, wchar_t **argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    ml_thread_init();   // MTA, as on the CHECK worker thread
    if (argc >= 2 && !wcscmp(argv[1], L"--math")) return math_test();
    if (argc >= 2 && !wcscmp(argv[1], L"--windows")) return windows_test(argc >= 3 && !wcscmp(argv[2], L"all"));
    if (argc < 4) {
        wprintf(L"usage: test_check --math | --windows [all] | <models> --png a.png... [--repeat N] [--pulse BPM] | <models> --selfwin a.png [N]\n");
        return 2;
    }
    check_set_models(argv[1]);
    if (!wcscmp(argv[2], L"--selfwin")) return selfwin_test(argv[3], argc >= 5 ? _wtoi(argv[4]) : 150);
    if (!wcscmp(argv[2], L"--png")) {
        std::vector<std::wstring> files;
        int repeat = 1;
        double bpm = 0;
        for (int i = 3; i < argc; i++) {
            if (!wcscmp(argv[i], L"--repeat") && i + 1 < argc) repeat = std::max(1, _wtoi(argv[++i]));
            else if (!wcscmp(argv[i], L"--pulse") && i + 1 < argc) bpm = _wtof(argv[++i]);
            else files.push_back(argv[i]);
        }
        if (files.empty()) return 2;
        return png_test(files, repeat, bpm);
    }
    return 2;
}
