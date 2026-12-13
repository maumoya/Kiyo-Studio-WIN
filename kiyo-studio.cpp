/*
 * Kiyo Studio for Windows: the Studio window of the Mac app, built on plain Win32 + GDI.
 * Live preview through Media Foundation; every camera change runs kiyoctl.exe (next to this
 * program), the same way the Mac app drives its own kiyoctl. No installer, no admin rights.
 * Unofficial. Not affiliated with or endorsed by Razer Inc.
 */
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <mmsystem.h>
#include <winhttp.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "vcam.h"
#include <commdlg.h>
#include "ml.h"
#include <memory>
#include <regex>
#include <utility>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mf.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "uuid.lib")

#include "version.h"
#define KIYO_WIDE2(s) L##s
#define KIYO_WIDE(s) KIYO_WIDE2(s)
#define APP_VERSION KIYO_WIDE(STUDIO_VER_STR)
#define IDR_TERMS 101
#define WM_APP_FRAME (WM_APP + 1)
#define WM_APP_LINE (WM_APP + 2)
#define WM_APP_SHOW (WM_APP + 3)
#define WM_APP_LIST (WM_APP + 4)
#define WM_APP_JOBDONE (WM_APP + 5)
#define WM_APP_PREVIEW (WM_APP + 6)
#define WM_APP_TRAY (WM_APP + 7)    /* notification-area icon clicks */
#define WM_APP_REOPEN (WM_APP + 8)  /* a second launch asks this one to show its window */
#define TIMER_DEBOUNCE 1
#define TIMER_TICK 2
#define TIMER_SHAKE 3
#define TIMER_TRAYCLICK 5 /* one tray click waits a double-click time, then opens the mini popup */
#define TIMER_MINI 6      /* the mini popup repaints its preview */
#define WM_APP_MINICLOSE (WM_APP + 10)
#define WM_APP_UNINSTALL (WM_APP + 11) /* "kiyo-studio.exe --uninstall" (Settings > Installed apps > Uninstall) */
#define WM_APP_UPDATE (WM_APP + 9)  /* wp: 1 newer release, 0 up to date, 2 failed; lp: manual check */
#define BUNDLE_VERSION L"0.5.0"    /* the release tag this build belongs to */

/* ---------- theme (Theme.swift) ---------- */
static COLORREF hex(unsigned v) { return RGB((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF); }
static const COLORREF C_CANVAS = hex(0x090B0A), C_SURFACE = hex(0x0E1210), C_RAISED = hex(0x141A16),
                      C_BORDER = hex(0x202922), C_NEON = hex(0x44D62C), C_GLOW = hex(0xA4FF94),
                      C_TEXT = hex(0xF1F7F2), C_SECOND = hex(0x8E9B91), C_DANGER = hex(0xFF4655),
                      C_GRID = hex(0x0D130F);

/* ---------- state ---------- */
struct Ctl { std::string name; long value = 0, min = 0, max = 0, def = 0; bool has_range = false, has_def = false; };
struct Cam { int index; std::wstring usb, name; };

static HWND g_wnd;
static HINSTANCE g_inst;
static double g_scale = 1.0;
static HFONT f_title, f_ui, f_uib, f_small, f_mono, f_monob, f_monos;
static std::wstring g_dir;              /* folder of this exe */
static std::wstring g_terms;            /* embedded TERMS.md */
static int g_terms_version = 1;
static bool g_terms_open = false;
static int g_terms_scroll = 0;

static std::vector<Ctl> g_ctl;          /* last kiyoctl show --json */
static std::wstring g_camname, g_usb;   /* driven camera */
static std::vector<Cam> g_cams;         /* kiyoctl list */
static std::atomic<int> g_pick{-1};                 /* -1 = kiyoctl's own pick (a Razer Kiyo, else the first) */
static bool g_show_ok = false, g_show_done = false;

static std::wstring g_msg = L"Starting\x2026";
static bool g_msg_bad = false;
static std::wstring g_tab = L"EFFECTS", g_sub_cam = L"CAMERAS", g_sub_fx = L"RAZER KIYO";
static int g_scroll = 0, g_scroll_max = 0;
static bool g_mirror = true;
static bool g_all_backups = false; /* APP > Backups: show all, not the newest 3 */
static bool g_update_daily = true;
static std::atomic<bool> g_fast{false}; /* Fast 720p instead of Best 1080p, as the Mac's quality picker */
static bool g_tray = true, g_tray_added = false, g_startup = false; /* tray icon and launch at startup (APP tab) */
static UINT g_taskbar_created = 0;
static bool g_unsaved = false;
static std::wstring g_profile = L"Default";
static std::vector<std::wstring> g_profiles;

/* pending slider writes, sent after 120 ms of quiet (the Mac's 0.12 s debounce) */
static std::vector<std::pair<std::string, long>> g_pending;

/* ---------- preview (Media Foundation) ---------- */
static std::mutex g_fmx;
static std::vector<BYTE> g_frame;       /* top-down BGRA */
static int g_fw = 0, g_fh = 0;
static double g_fps = 0;
static std::atomic<bool> g_cap_run{false}, g_frame_posted{false};
static std::thread g_cap;
static std::wstring g_cap_err;
static HWND g_mini;                     /* the tray mini popup, when open */
static bool g_tray_dbl;                 /* eat the button-up that follows a tray double-click */
static bool g_paused = false;           /* camera handed to kiyoctl (straight, autofocus) */
static std::wstring g_pause_why;

static std::wstring widen(const std::string &s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), NULL, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

static bool usb_match(const wchar_t *link, const std::wstring &usb) {
    if (usb.size() != 9) return false;
    wchar_t want[32];
    swprintf(want, 32, L"vid_%ls&pid_%ls", usb.substr(0, 4).c_str(), usb.substr(5, 4).c_str());
    std::wstring l(link), w(want);
    for (auto &c : l) c = (wchar_t)towlower(c);
    for (auto &c : w) c = (wchar_t)towlower(c);
    return l.find(w) != std::wstring::npos;
}

static void cap_post_copy();
static void fx_post();
static void vcam_feed();
static double g_perf_rd = 0, g_perf_cp = 0, g_perf_vc = 0, g_perf_lk = 0; /* KIYO_PERF: ms sums on the capture thread */
static ULONGLONG perf_now_us() { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return (ULONGLONG)(c.QuadPart * 1000000.0 / f.QuadPart); }
static bool g_yuy2 = false; /* true once capture fell back from MJPEG to YUY2 */
/* Picks the biggest YUY2 native type (up to 1080p, or 720p in Fast mode). */
static HRESULT cap_try_yuy2(IMFSourceReader *rd, bool fast) {
    DWORD best = (DWORD)-1;
    UINT64 bestpx = 0;
    IMFMediaType *t = NULL;
    for (DWORD i = 0; SUCCEEDED(rd->GetNativeMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, i, &t)); i++) {
        GUID sub = GUID_NULL;
        UINT32 w = 0, h = 0;
        t->GetGUID(MF_MT_SUBTYPE, &sub);
        MFGetAttributeSize(t, MF_MT_FRAME_SIZE, &w, &h);
        UINT64 px = (UINT64)w * h;
        if (sub == MFVideoFormat_YUY2 && w <= (fast ? 1280u : 1920u) && h <= (fast ? 720u : 1080u) && px > bestpx) { bestpx = px; best = i; }
        t->Release();
    }
    if (best == (DWORD)-1) return E_FAIL;
    HRESULT hr = rd->GetNativeMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, best, &t);
    if (FAILED(hr)) return hr;
    hr = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, t);
    t->Release();
    return hr;
}

static void capture_loop(std::wstring usb) {
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool co = SUCCEEDED(hr);
    MFStartup(MF_VERSION);
    IMFAttributes *q = NULL;
    IMFActivate **devs = NULL;
    UINT32 n = 0;
    IMFMediaSource *src = NULL;
    IMFSourceReader *rd = NULL;
    std::wstring err;
    MFCreateAttributes(&q, 1);
    q->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    if (FAILED(MFEnumDeviceSources(q, &devs, &n)) || !n) err = L"NO SIGNAL";
    int pick = -1;
    for (UINT32 i = 0; i < n && pick < 0; i++) {
        WCHAR *link = NULL, *name = NULL;
        UINT32 len = 0;
        devs[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &link, &len);
        devs[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &len);
        if (link && usb_match(link, usb)) pick = (int)i;
        if (usb.empty() && name && wcsstr(name, L"Kiyo")) pick = (int)i;
        CoTaskMemFree(link);
        CoTaskMemFree(name);
    }
    if (pick < 0 && n) pick = 0;
    if (err.empty() && FAILED(devs[pick]->ActivateObject(IID_PPV_ARGS(&src)))) err = L"CAMERA BUSY";
    if (err.empty()) {
        IMFAttributes *ra = NULL;
        MFCreateAttributes(&ra, 1);
        ra->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        if (FAILED(MFCreateSourceReaderFromMediaSource(src, ra, &rd))) err = L"CAMERA BUSY";
        ra->Release();
    }
    if (err.empty()) {
        /* biggest picture up to 1920x1080 (Fast: 1280x720) at 24 fps or more */
        DWORD best = (DWORD)-1;
        UINT64 bestpx = 0;
        IMFMediaType *t = NULL;
        for (DWORD i = 0; SUCCEEDED(rd->GetNativeMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, i, &t)); i++) {
            UINT32 w = 0, h = 0, num = 0, den = 1;
            MFGetAttributeSize(t, MF_MT_FRAME_SIZE, &w, &h);
            MFGetAttributeRatio(t, MF_MT_FRAME_RATE, &num, &den);
            UINT64 px = (UINT64)w * h;
            UINT32 mw = g_fast ? 1280 : 1920, mh = g_fast ? 720 : 1080;
            if (w <= mw && h <= mh && den && num / den >= 24 && px > bestpx) { bestpx = px; best = i; }
            t->Release();
        }
        if (best != (DWORD)-1 && SUCCEEDED(rd->GetNativeMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, best, &t))) {
            rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, t);
            t->Release();
        }
        IMFMediaType *out = NULL;
        MFCreateMediaType(&out);
        out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        HRESULT hro = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, out);
        if (FAILED(hro)) {
            /* MJPEG the decoder cannot take (a broken Kiyo firmware stream): retry on raw YUY2, as the Mac app does */
            hro = cap_try_yuy2(rd, g_fast);
            if (SUCCEEDED(hro)) hro = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, out);
            if (SUCCEEDED(hro)) g_yuy2 = true;
        }
        if (FAILED(hro)) err = L"NO RGB OUTPUT";
        out->Release();
    }
    UINT32 w = 0, h = 0;
    if (err.empty()) {
        IMFMediaType *cur = NULL;
        rd->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur);
        MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &w, &h);
        cur->Release();
    }
    {
        std::lock_guard<std::mutex> l(g_fmx);
        g_cap_err = err;
        if (!err.empty()) g_fw = g_fh = 0;
    }
    PostMessage(g_wnd, WM_APP_PREVIEW, 0, 0);
    ULONGLONG t0 = GetTickCount64();
    int frames = 0;
    bool got = false;
    while (err.empty() && g_cap_run) {
        DWORD flags = 0;
        IMFSample *s = NULL;
        ULONGLONG pt0 = perf_now_us();
        HRESULT hrs = rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, NULL, &flags, NULL, &s);
        g_perf_rd += (perf_now_us() - pt0) / 1000.0;
        if (FAILED(hrs)) {
            /* the MJPEG stream broke before any frame: switch to YUY2 once instead of giving up */
            if (!g_yuy2 && !got && SUCCEEDED(cap_try_yuy2(rd, g_fast))) {
                IMFMediaType *o2 = NULL;
                MFCreateMediaType(&o2);
                o2->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
                o2->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
                HRESULT h2 = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, o2);
                o2->Release();
                g_yuy2 = true;
                if (SUCCEEDED(h2)) {
                    IMFMediaType *cur = NULL;
                    if (SUCCEEDED(rd->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur))) { MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &w, &h); cur->Release(); }
                    continue;
                }
            }
            err = L"STREAM STOPPED";
            break;
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) { err = L"STREAM STOPPED"; break; }
        if (!s) continue;
        got = true;
        IMFMediaBuffer *b = NULL;
        if (SUCCEEDED(s->ConvertToContiguousBuffer(&b))) {
            IMF2DBuffer *b2 = NULL;
            BYTE *p = NULL;
            LONG pitch = 0;
            DWORD len = 0;
            bool locked2d = SUCCEEDED(b->QueryInterface(IID_PPV_ARGS(&b2))) && SUCCEEDED(b2->Lock2D(&p, &pitch));
            if (!locked2d && SUCCEEDED(b->Lock(&p, NULL, &len))) pitch = (LONG)w * 4;
            if (p) {
                ULONGLONG pl = perf_now_us();
                std::lock_guard<std::mutex> l(g_fmx);
                ULONGLONG pc = perf_now_us();
                g_perf_lk += (pc - pl) / 1000.0;
                g_frame.resize((size_t)w * h * 4);
                for (UINT32 y = 0; y < h; y++) memcpy(&g_frame[(size_t)y * w * 4], p + (LONG_PTR)y * pitch, (size_t)w * 4);
                g_fw = (int)w;
                g_fh = (int)h;
                cap_post_copy();
                g_perf_cp += (perf_now_us() - pc) / 1000.0;
                fx_post();
            }
            if (locked2d) b2->Unlock2D(); else if (p) b->Unlock();
            if (b2) b2->Release();
            b->Release();
        }
        s->Release();
        ULONGLONG pv = perf_now_us();
        vcam_feed();
        g_perf_vc += (perf_now_us() - pv) / 1000.0;
        frames++;
        ULONGLONG now = GetTickCount64();
        if (now - t0 >= 1000) {
            std::lock_guard<std::mutex> l(g_fmx);
            g_fps = frames * 1000.0 / (double)(now - t0);
            frames = 0;
            t0 = now;
        }
        if (!g_frame_posted.exchange(true)) PostMessage(g_wnd, WM_APP_FRAME, 0, 0);
    }
    if (err == L"STREAM STOPPED") {
        std::lock_guard<std::mutex> l(g_fmx);
        g_cap_err = err;
        PostMessage(g_wnd, WM_APP_PREVIEW, 0, 0);
    }
    if (rd) rd->Release();
    if (src) { src->Shutdown(); src->Release(); }
    for (UINT32 i = 0; i < n; i++) devs[i]->Release();
    CoTaskMemFree(devs);
    if (q) q->Release();
    MFShutdown();
    if (co) CoUninitialize();
}

/* ---------- picture effects on the preview (the Mac's SCREEN sub-tab, same formulas, plain pixel math) ---------- */
struct FxDef { const char *key; const wchar_t *label; long lo, hi, def; const wchar_t *fmt; double div; };
static const FxDef FX_DEFS[] = {
    {"exposure", L"Exposure", -100, 100, 0, L"%+.2f EV", 100},
    {"brightness", L"Brightness", -30, 30, 0, L"%+.2f", 100},
    {"contrast", L"Contrast", 60, 160, 100, L"%.2f", 100},
    {"saturation", L"Saturation", 0, 200, 100, L"%.2f", 100},
    {"vibrance", L"Vibrance", -100, 100, 0, L"%+.2f", 100},
    {"warmth", L"Warmth", -100, 100, 0, L"%+.2f", 100},
    {"tint", L"Tint", -100, 100, 0, L"%+.2f", 100},
    {"sharpen", L"Sharpen", 0, 200, 55, L"%.2f", 100},
};
enum { FX_EXP, FX_BRI, FX_CON, FX_SAT, FX_VIB, FX_WARM, FX_TINT, FX_SHARP, FX_N };
static const wchar_t *LIGHTS[] = {L"natural", L"warm", L"cool", L"noir", L"vivid", L"sunset", L"studio", L"neon"};
static const wchar_t *FRAMES[] = {L"none", L"neon", L"film", L"gold", L"polaroid", L"hearts"};
static long g_fxv[FX_N] = {0, 0, 100, 100, 0, 0, 0, 55};
static thread_local std::vector<int> g_luma; /* the preview and the virtual camera feed run fx_apply on two threads */
static ULONGLONG g_shake_until = 0; /* NUDGE: the picture shakes until this tick */
static int g_light = 0, g_overlay = 0;
static std::vector<BYTE> g_fxbuf;
static std::vector<BYTE> g_pvbuf; /* paint thread's own copy of the frame */

/* changed from the defaults (RESET PICTURE and the PICTURE chip) */
static bool fx_changed() {
    for (int i = 0; i < FX_N; i++) if (g_fxv[i] != FX_DEFS[i].def) return true;
    return false;
}
/* any pixel work to do: sharpen is on by default, as on the Mac (CISharpenLuminance 0.55) */
#include "studio-x0.inc"
#include "studio-fx.inc"
static double clamp01(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
/* src and dst are top-down BGRA; order as on the Mac: exposure, color controls, vibrance, warmth and tint, lighting */
static void fx_apply(const BYTE *src, BYTE *dst, int w, int h) {
    std::shared_ptr<const Lut> lut = std::atomic_load(&g_lut);
    double ev = pow(2.0, g_fxv[FX_EXP] / 100.0), br = g_fxv[FX_BRI] / 100.0, con = g_fxv[FX_CON] / 100.0;
    double sat = g_fxv[FX_SAT] / 100.0, vib = g_fxv[FX_VIB] / 100.0, wa = g_fxv[FX_WARM] / 100.0, ti = g_fxv[FX_TINT] / 100.0;
    double gr = 1 + 0.12 * wa, gg = 1 - 0.08 * ti, gb = 1 - 0.12 * wa;
    const wchar_t *L = LIGHTS[g_light];
    if (!wcscmp(L, L"warm")) { gr *= 1.08; gb *= 0.88; }
    if (!wcscmp(L, L"cool")) { gr *= 0.92; gb *= 1.1; }
    if (!wcscmp(L, L"noir")) { sat = 0; con *= 1.15; }
    if (!wcscmp(L, L"vivid")) { vib += 0.6; con *= 1.1; }
    bool sunset = !wcscmp(L, L"sunset"), studio = !wcscmp(L, L"studio"), neon = !wcscmp(L, L"neon");
    /* studio: a key light over the middle of the picture (the Mac centres it on the face; with no face it uses the
       centre too): radial mask r = 0.2 W, white inside r/2, black past 1.9 r; lit = +0.55 EV, gains 1.04/1/0.97, shadows lifted */
    double scx = w / 2.0, scy = h / 2.0, sr0 = 0.2 * w * 0.5, sr1 = 0.2 * w * 1.9, lit_ev = pow(2.0, 0.55);
    { double fn[4]; if (g_light == 6 && face_get(fn)) { scx = (fn[0] + fn[2] / 2) * w; scy = (fn[1] + fn[3] / 2) * h; } }
    /* per-channel tone curve: exposure, brightness, contrast (CIColorControls order), then the channel gain */
    double tone[256];
    for (int i = 0; i < 256; i++) tone[i] = clamp01(((i / 255.0) * ev + br - 0.5) * con + 0.5);
    bool color = sat != 1 || vib != 0 || sunset;
    /* rows in bands, one per core (at most 8): 1080p with the studio light and a LUT kept 30 fps only this way */
    auto band = [&](int y0, int y1) {
    for (int y = y0; y < y1; y++) {
        const BYTE *s = src + (size_t)y * w * 4;
        BYTE *d = dst + (size_t)y * w * 4;
        double fy = h > 1 ? (double)y / (h - 1) : 0;
        for (int x = 0; x < w; x++, s += 4, d += 4) {
            double b = tone[s[0]], g = tone[s[1]], r = tone[s[2]];
            if (color) {
                double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
                double k = sat;
                if (vib != 0) {
                    double mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
                    double ps = mx > 0 ? (mx - mn) / mx : 0;
                    k *= 1 + vib * (1 - ps); /* vibrance lifts dull colors more than strong ones */
                }
                r = lum + (r - lum) * k; g = lum + (g - lum) * k; b = lum + (b - lum) * k;
                if (sunset) { /* gradient bottom-left rgb(1,.6,.3) to top-right rgb(.5,.3,.8), soft light, 55% mix */
                    double t = clamp01(((double)x / (w > 1 ? w - 1 : 1) + (1 - fy)) / 2);
                    double cr = 1 - 0.5 * t, cg = 0.6 - 0.3 * t, cb = 0.3 + 0.5 * t;
                    auto soft = [](double a, double c) { return (1 - 2 * c) * a * a + 2 * c * a; };
                    r = r * 0.45 + soft(clamp01(r), cr) * 0.55;
                    g = g * 0.45 + soft(clamp01(g), cg) * 0.55;
                    b = b * 0.45 + soft(clamp01(b), cb) * 0.55;
                }
            }
            r = clamp01(r * gr); g = clamp01(g * gg); b = clamp01(b * gb);
            if (studio) {
                double dx = x - scx, dy = y - scy, dist = sqrt(dx * dx + dy * dy);
                double m = 1 - clamp01((dist - sr0) / (sr1 - sr0));
                if (m > 0) {
                    auto lit = [&](double c, double k) { double v = clamp01(c * lit_ev * k); return clamp01(v + 0.15 * (1 - v) * (1 - v) * (1 - v)); };
                    r = r * (1 - m) + lit(r, 1.04) * m;
                    g = g * (1 - m) + lit(g, 1.0) * m;
                    b = b * (1 - m) + lit(b, 0.97) * m;
                }
            }
            if (neon) { /* soft-light gradient, green on the left to magenta on the right, alpha 0.35 */
                double t = (double)x / (w > 1 ? w - 1 : 1);
                double cr = 0.27 + (0.8 - 0.27) * t, cg = 0.84 + (0.2 - 0.84) * t, cb = 0.17 + (0.9 - 0.17) * t;
                auto soft = [](double a, double c) { return (1 - 2 * c) * a * a + 2 * c * a; };
                r = r * 0.65 + soft(r, cr) * 0.35;
                g = g * 0.65 + soft(g, cg) * 0.35;
                b = b * 0.65 + soft(b, cb) * 0.35;
            }
            if (lut) lut_apply(*lut, r, g, b);
            d[0] = (BYTE)(clamp01(b) * 255 + 0.5);
            d[1] = (BYTE)(clamp01(g) * 255 + 0.5);
            d[2] = (BYTE)(clamp01(r) * 255 + 0.5);
            d[3] = 255;
        }
    }
    };
    int nt = (int)std::thread::hardware_concurrency();
    if (nt > 8) nt = 8;
    if (nt < 1 || h < 64) nt = 1;
    std::vector<std::thread> pool;
    for (int t = 1; t < nt; t++) pool.emplace_back(band, h * t / nt, h * (t + 1) / nt);
    band(0, h / nt);
    for (auto &th : pool) th.join();
    /* sharpen: luminance unsharp mask (3x3 box), so colors do not fringe */
    double amt = g_fxv[FX_SHARP] / 100.0;
    if (amt > 0 && w > 2 && h > 2) {
        g_luma.resize((size_t)w * h);
        for (size_t i = 0, n = (size_t)w * h; i < n; i++) {
            const BYTE *q = dst + i * 4;
            g_luma[i] = (q[0] * 29 + q[1] * 150 + q[2] * 77) >> 8;
        }
        int k = (int)(amt * 256);
        for (int y = 1; y < h - 1; y++) {
            const int *a = &g_luma[(size_t)(y - 1) * w], *c = a + w, *e = c + w;
            BYTE *q = dst + ((size_t)y * w + 1) * 4;
            for (int x = 1; x < w - 1; x++, q += 4) {
                int blur = (a[x - 1] + a[x] + a[x + 1] + c[x - 1] + c[x] + c[x + 1] + e[x - 1] + e[x] + e[x + 1]) / 9;
                int dlt = ((c[x] - blur) * k) >> 8;
                if (!dlt) continue;
                for (int ch = 0; ch < 3; ch++) { int v = q[ch] + dlt; q[ch] = (BYTE)(v < 0 ? 0 : v > 255 ? 255 : v); }
            }
        }
    }
}
static void preview_stop() {
    g_cap_run = false;
    if (g_cap.joinable()) g_cap.join();
    std::lock_guard<std::mutex> l(g_fmx);
    g_fw = g_fh = 0;
    g_fps = 0;
}

static void preview_start() {
    if (g_privacy) return; /* camera off: the Razer camera stays closed */
    if (g_wnd && !IsWindowVisible(g_wnd) && !(g_mini && IsWindowVisible(g_mini))) return; /* hidden to the tray: keep the camera closed */
    preview_stop();
    g_cap_run = true;
    g_cap = std::thread(capture_loop, g_usb);
}

/* ---------- kiyoctl jobs (one at a time, in order) ---------- */
struct Job { std::wstring args; bool exclusive; int tag; };
enum { TAG_NONE, TAG_SHOW, TAG_LIST, TAG_REFRESH_AFTER };
static std::mutex g_jmx;
static std::condition_variable g_jcv;
static std::deque<Job> g_jobs;
static std::atomic<int> g_busy{0};
static std::thread g_worker;
static std::atomic<bool> g_quit{false};

static void post_line(const std::string &s, bool bad) {
    auto *w = new std::wstring(widen(s));
    PostMessage(g_wnd, WM_APP_LINE, bad ? 1 : 0, (LPARAM)w);
}

/* Run kiyoctl with these arguments; returns exit code and the whole output. */
static int run_kiyoctl(const std::wstring &args, std::string &out, bool stream) {
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE r = NULL, w = NULL;
    if (!CreatePipe(&r, &w, &sa, 0)) return -1;
    SetHandleInformation(r, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = w;
    si.hStdError = w;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi = {};
    std::wstring exe = g_dir + L"\\kiyoctl.exe";
    std::wstring cl = L"\"" + exe + L"\" " + args;
    std::vector<wchar_t> buf(cl.begin(), cl.end());
    buf.push_back(0);
    BOOL ok = CreateProcessW(exe.c_str(), buf.data(), NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, g_dir.c_str(), &si, &pi);
    CloseHandle(w);
    if (!ok) { CloseHandle(r); out = "kiyoctl.exe not found next to Kiyo Studio"; return -1; }
    char chunk[512];
    DWORD got = 0;
    std::string cur;
    while (ReadFile(r, chunk, sizeof chunk, &got, NULL) && got) {
        out.append(chunk, got);
        if (stream) {
            for (DWORD i = 0; i < got; i++) {
                if (chunk[i] == '\n') { if (!cur.empty()) post_line(cur, false); cur.clear(); }
                else if (chunk[i] != '\r') cur += chunk[i];
            }
        }
    }
    if (stream && !cur.empty()) post_line(cur, false);
    CloseHandle(r);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)code;
}

static void worker_loop() {
    for (;;) {
        Job j;
        {
            std::unique_lock<std::mutex> l(g_jmx);
            g_jcv.wait(l, [] { return g_quit || !g_jobs.empty(); });
            if (g_quit) return;
            j = g_jobs.front();
            g_jobs.pop_front();
        }
        std::wstring args = j.args;
        int pick = g_pick;
        if (pick >= 0 && j.tag != TAG_LIST) args = L"-d " + std::to_wstring(pick) + L" " + args;
        std::string out;
        int code = run_kiyoctl(args, out, j.exclusive);
        if (j.tag == TAG_SHOW) PostMessage(g_wnd, WM_APP_SHOW, (WPARAM)code, (LPARAM)new std::string(out));
        else if (j.tag == TAG_LIST) PostMessage(g_wnd, WM_APP_LIST, (WPARAM)code, (LPARAM)new std::string(out));
        else {
            if (!j.exclusive) {
                std::string last = out;
                while (!last.empty() && (last.back() == '\n' || last.back() == '\r')) last.pop_back();
                size_t nl = last.rfind('\n');
                if (nl != std::string::npos) last = last.substr(nl + 1);
                if (!last.empty() || code) post_line(last.empty() ? "kiyoctl exit " + std::to_string(code) : last, code != 0);
            }
            PostMessage(g_wnd, WM_APP_JOBDONE, (WPARAM)code, (LPARAM)(j.exclusive ? 1 : 0) | (j.tag == TAG_REFRESH_AFTER ? 2 : 0));
        }
        g_busy--;
    }
}

static void enqueue(const std::wstring &args, int tag = TAG_NONE, bool exclusive = false) {
    std::lock_guard<std::mutex> l(g_jmx);
    g_jobs.push_back({args, exclusive, tag});
    g_busy++;
    g_jcv.notify_one();
}

static void set_msg(const std::wstring &m, bool bad = false) { g_msg = m; g_msg_bad = bad; InvalidateRect(g_wnd, NULL, FALSE); }

/* Hand the camera to kiyoctl: Windows lets only one app read the picture at a time. */
static void exclusive_job(const std::wstring &args, const std::wstring &why) {
    if (g_paused) { set_msg(L"Busy: " + g_pause_why, true); return; }
    g_paused = true;
    g_pause_why = why;
    preview_stop();
    set_msg(L"kiyoctl " + args + L"\x2026");
    enqueue(args, TAG_REFRESH_AFTER, true);
}

static void refresh() { enqueue(L"list", TAG_LIST); enqueue(L"show --json", TAG_SHOW); }

/* ---------- tiny JSON reader for `kiyoctl show --json` ---------- */
static void skip_ws(const char *&p) { while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++; }
static std::string jstr(const char *&p) {
    std::string s;
    if (*p != '"') return s;
    p++;
    while (*p && *p != '"') { if (*p == '\\' && p[1]) p++; s += *p++; }
    if (*p == '"') p++;
    return s;
}
static bool parse_show(const std::string &js, std::vector<Ctl> &list, std::string &cam, std::string &vid, std::string &pid) {
    const char *p = js.c_str();
    skip_ws(p);
    if (*p != '{') return false;
    p++;
    while (*p) {
        skip_ws(p);
        if (*p == '}') return true;
        if (*p == ',') { p++; continue; }
        std::string k = jstr(p);
        skip_ws(p);
        if (*p != ':') return false;
        p++;
        skip_ws(p);
        if (k == "controls" && *p == '{') {
            p++;
            for (;;) {
                skip_ws(p);
                if (*p == ',') { p++; continue; }
                if (*p == '}') { p++; break; }
                Ctl c;
                c.name = jstr(p);
                skip_ws(p);
                if (*p != ':') return false;
                p++;
                skip_ws(p);
                if (*p != '{') return false;
                p++;
                for (;;) {
                    skip_ws(p);
                    if (*p == ',') { p++; continue; }
                    if (*p == '}') { p++; break; }
                    std::string f = jstr(p);
                    skip_ws(p);
                    if (*p != ':') return false;
                    p++;
                    char *e;
                    long v = strtol(p, &e, 10);
                    if (e == p) return false;
                    p = e;
                    if (f == "value") c.value = v;
                    else if (f == "min") { c.min = v; c.has_range = true; }
                    else if (f == "max") c.max = v;
                    else if (f == "default") { c.def = v; c.has_def = true; }
                }
                list.push_back(c);
            }
        } else if (*p == '"') {
            std::string v = jstr(p);
            if (k == "camera") cam = v; else if (k == "vid") vid = v; else if (k == "pid") pid = v;
        } else {
            while (*p && *p != ',' && *p != '}') p++;
        }
    }
    return false;
}

static Ctl *ctl(const char *name) {
    for (auto &c : g_ctl) if (c.name == name) return &c;
    return NULL;
}

/* ---------- profiles (kiyoctl save/load files) ---------- */
static std::wstring profile_dir() {
    wchar_t *home = _wgetenv(L"USERPROFILE");
    return home ? std::wstring(home) : g_dir;
}
static std::wstring profile_file(const std::wstring &name) {
    if (name == L"Default") return profile_dir() + L"\\.kiyoctl";
    return profile_dir() + L"\\.kiyoctl-" + name;
}
static void scan_profiles() {
    g_profiles.assign(1, L"Default");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((profile_dir() + L"\\.kiyoctl-*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) g_profiles.push_back(fd.cFileName + 9); } while (FindNextFileW(h, &fd));
    FindClose(h);
}
static std::wstring quoted(const std::wstring &s) { return L"\"" + s + L"\""; }
static std::wstring backup_dir() {
    std::wstring d = profile_dir() + L"\\.kiyo-backups";
    CreateDirectoryW(d.c_str(), NULL);
    return d;
}
struct Backup { std::wstring file, profile; FILETIME when; };
static std::vector<Backup> backup_list() {
    std::vector<Backup> v;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((backup_dir() + L"\\*.kiyoctl").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return v;
    do {
        std::wstring n = fd.cFileName;
        if (n.size() > 24) v.push_back({n, n.substr(0, n.size() - 24), fd.ftLastWriteTime}); /* <name>-YYYYMMDD-HHMMSS.kiyoctl */
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(v.begin(), v.end(), [](const Backup &a, const Backup &b) { return CompareFileTime(&a.when, &b.when) > 0; });
    return v;
}
static void backup_profile(const std::wstring &name) {
    std::wstring src = profile_file(name);
    if (GetFileAttributesW(src.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stamp[32];
    swprintf(stamp, 32, L"-%04u%02u%02u-%02u%02u%02u.kiyoctl", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    CopyFileW(src.c_str(), (backup_dir() + L"\\" + name + stamp).c_str(), FALSE);
    auto all = backup_list();
    for (size_t i = 20; i < all.size(); i++) DeleteFileW((backup_dir() + L"\\" + all[i].file).c_str());
}

/* ---------- settings in %USERPROFILE%\\.kiyo-studio (a small text file; no registry keys) ---------- */
/* ---------- the opt-in virtual camera: feed it this preview (with effects, not mirrored) ---------- */
/* kiyo-vcam.dll (installed by the owner with install-vcam.ps1) creates the shared memory when an app opens the
   "Kiyo Studio" camera. The capture thread opens it, and only while an app is taking frames writes 1280x720 BGRA. */
static HANDLE g_vc_map;
static KiyoVcamHdr *g_vc_hdr;
static ULONGLONG g_vc_try;
static std::atomic<bool> g_vc_watching{false};
static void vcam_feed() {
    ULONGLONG now = GetTickCount64();
    if (!g_vc_hdr) {
        if (now - g_vc_try < 1000) return;
        g_vc_try = now;
        g_vc_map = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, L"Global\\" KIYO_VCAM_MAP);
        if (!g_vc_map) g_vc_map = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, L"Local\\" KIYO_VCAM_MAP);
        if (!g_vc_map) return;
        g_vc_hdr = (KiyoVcamHdr *)MapViewOfFile(g_vc_map, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, KIYO_VCAM_BYTES);
        if (!g_vc_hdr) { CloseHandle(g_vc_map); g_vc_map = NULL; return; }
    }
    bool watching = now - g_vc_hdr->reader < KIYO_VCAM_IDLE_MS;
    g_vc_watching = watching;
    if (!watching) return;
    if (g_privacy) { /* camera off: apps get the CAMERA OFF card, never the camera */
        const std::vector<BYTE> &card = privacy_card();
        KiyoVcamHdr *ph = g_vc_hdr;
        InterlockedIncrement(&ph->seq);
        ph->magic = KIYO_VCAM_MAGIC;
        ph->w = KIYO_VCAM_W;
        ph->h = KIYO_VCAM_H;
        memcpy((BYTE *)ph + sizeof(KiyoVcamHdr), card.data(), card.size());
        ph->tick = GetTickCount64();
        InterlockedIncrement(&ph->seq);
        return;
    }
    static thread_local std::vector<BYTE> in, out;
    const int W = KIYO_VCAM_W, H = KIYO_VCAM_H;
    in.resize((size_t)W * H * 4);
    {
        std::lock_guard<std::mutex> l(g_fmx);
        int w = g_fw, h = g_fh;
        if (w <= 0 || h <= 0 || g_frame.size() < (size_t)w * h * 4) return;
        /* centre-crop to 16:9, then nearest scale to 1280x720 */
        int cw = w, ch = h, x0 = 0, y0 = 0;
        if ((long long)w * 9 > (long long)h * 16) { cw = h * 16 / 9; x0 = (w - cw) / 2; }
        else { ch = w * 9 / 16; y0 = (h - ch) / 2; }
        for (int y = 0; y < H; y++) {
            const BYTE *s = &g_frame[((size_t)(y0 + y * ch / H) * w + x0) * 4];
            UINT32 *d = (UINT32 *)&in[(size_t)y * W * 4];
            for (int x = 0; x < W; x++) d[x] = ((const UINT32 *)s)[x * cw / W];
        }
    }
    const BYTE *px = in.data();
    if (fx_active()) {
        out.resize(in.size());
        fx_apply(in.data(), out.data(), W, H);
        px = out.data();
    }
    KiyoVcamHdr *h = g_vc_hdr;
    InterlockedIncrement(&h->seq); /* odd: writing */
    h->magic = KIYO_VCAM_MAGIC;
    h->w = W;
    h->h = H;
    memcpy((BYTE *)h + sizeof(KiyoVcamHdr), px, (size_t)W * H * 4);
    h->tick = GetTickCount64();
    InterlockedIncrement(&h->seq); /* even: done */
}

/* installed = the COM class is in HKLM; supported = Windows has MFCreateVirtualCamera (Windows 11, build 22000+) */
static bool vcam_installed() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"Software\\Classes\\CLSID\\" KIYO_VCAM_CLSID_STR L"\\InprocServer32", 0, KEY_READ | KEY_WOW64_64KEY, &k)) return false;
    RegCloseKey(k);
    return true;
}
static bool vcam_supported() {
    HMODULE m = LoadLibraryExW(L"mfsensorgroup.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    bool ok = m && GetProcAddress(m, "MFCreateVirtualCamera");
    if (m) FreeLibrary(m);
    return ok;
}
static std::wstring exe_dir() {
    wchar_t p[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, p, MAX_PATH);
    std::wstring s(p, n);
    size_t i = s.find_last_of(L'\\');
    return i == std::wstring::npos ? L"." : s.substr(0, i);
}
/* INSTALL / UNINSTALL: the owner's own click, then Windows' own UAC prompt; nothing elevates silently */
static void vcam_admin(bool install) {
    std::wstring dir = exe_dir(), script = dir + (install ? L"\\install-vcam.ps1" : L"\\uninstall-vcam.ps1");
    if (GetFileAttributesW(script.c_str()) == INVALID_FILE_ATTRIBUTES || (install && GetFileAttributesW((dir + L"\\kiyo-vcam.dll").c_str()) == INVALID_FILE_ATTRIBUTES)) {
        set_msg(L"install-vcam.ps1, uninstall-vcam.ps1 and kiyo-vcam.dll must sit next to kiyo-studio.exe (they are in the release zip).", true);
        return;
    }
    const wchar_t *ask = install
        ? L"Install the Kiyo Studio virtual camera?\n\n"
          L"Windows asks for an administrator next. It copies kiyo-vcam.dll to Program Files\\Kiyo Studio, registers one COM class "
          L"(HKLM\\Software\\Classes\\CLSID\\" KIYO_VCAM_CLSID_STR L") and adds the camera \"Kiyo Studio\" for every user.\n\n"
          L"Apps then see this preview, with its picture effects. UNINSTALL removes all of it."
        : L"Uninstall the Kiyo Studio virtual camera?\n\nWindows asks for an administrator next. It removes the camera, the COM class and the DLL.";
    if (MessageBoxW(g_wnd, ask, L"Kiyo Studio", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return;
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring ps = std::wstring(sys) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    std::wstring args = L"-NoProfile -ExecutionPolicy Bypass -File \"" + script + L"\" -Pause";
    SHELLEXECUTEINFOW se = {sizeof se};
    se.hwnd = g_wnd;
    se.lpVerb = L"runas";
    se.lpFile = ps.c_str();
    se.lpParameters = args.c_str();
    se.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&se)) set_msg(install ? L"Installing in the PowerShell window; this card updates when it is done." : L"Uninstalling in the PowerShell window\x2026");
    else set_msg(GetLastError() == ERROR_CANCELLED ? L"Cancelled: nothing changed." : L"Could not start PowerShell as administrator.", true);
}

static std::wstring settings_path() {
    wchar_t home[MAX_PATH] = L".";
    GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH);
    return std::wstring(home) + L"\\.kiyo-studio";
}
static DWORD reg_get(const wchar_t *name, DWORD def) {
    wchar_t buf[32];
    GetPrivateProfileStringW(L"studio", name, L"", buf, 32, settings_path().c_str());
    if (!buf[0]) return def;
    return (DWORD)wcstoul(buf, NULL, 10);
}
static void reg_put(const wchar_t *name, DWORD v) {
    wchar_t buf[32];
    swprintf(buf, 32, L"%lu", (unsigned long)v);
    WritePrivateProfileStringW(L"studio", name, buf, settings_path().c_str());
}
static void fx_load() {
    for (int i = 0; i < FX_N; i++) {
        std::wstring k = L"Fx" + std::wstring(FX_DEFS[i].label);
        DWORD v = reg_get(k.c_str(), (DWORD)(FX_DEFS[i].def + 1000));
        long lv = (long)v - 1000;
        g_fxv[i] = lv < FX_DEFS[i].lo ? FX_DEFS[i].lo : lv > FX_DEFS[i].hi ? FX_DEFS[i].hi : lv;
    }
    g_light = (int)(reg_get(L"FxLight", 0) % (sizeof LIGHTS / sizeof *LIGHTS));
    g_overlay = (int)(reg_get(L"FxFrame", 0) % (sizeof FRAMES / sizeof *FRAMES));
}
static void fx_save() {
    for (int i = 0; i < FX_N; i++) reg_put((L"Fx" + std::wstring(FX_DEFS[i].label)).c_str(), (DWORD)(g_fxv[i] + 1000));
    reg_put(L"FxLight", (DWORD)g_light);
    reg_put(L"FxFrame", (DWORD)g_overlay);
}


/* ---------- drawing helpers ---------- */
static int S(double v) { return (int)(v * g_scale + 0.5); }
static HFONT mkfont(int px, int weight, const wchar_t *face) {
    return CreateFontW(-S(px), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
}
static void make_fonts() {
    HFONT all[] = {f_title, f_ui, f_uib, f_small, f_mono, f_monob, f_monos};
    for (HFONT f : all) if (f) DeleteObject(f);
    f_title = mkfont(15, FW_BOLD, L"Segoe UI");
    f_ui = mkfont(12, FW_NORMAL, L"Segoe UI");
    f_uib = mkfont(12, FW_SEMIBOLD, L"Segoe UI");
    f_small = mkfont(10, FW_NORMAL, L"Segoe UI");
    f_mono = mkfont(10, FW_NORMAL, L"Consolas");
    f_monob = mkfont(10, FW_BOLD, L"Consolas");
    f_monos = mkfont(9, FW_BOLD, L"Consolas");
}
static void fill(HDC d, RECT r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    FillRect(d, &r, b);
    DeleteObject(b);
}
/* The Mac's AngularShape: top-left and bottom-right corners cut. */
static void angular(HDC d, RECT r, COLORREF bg, COLORREF line, int width = 1, int cut = 8) {
    int c = S(cut);
    POINT pt[6] = {{r.left + c, r.top}, {r.right - 1, r.top}, {r.right - 1, r.bottom - 1 - c},
                   {r.right - 1 - c, r.bottom - 1}, {r.left, r.bottom - 1}, {r.left, r.top + c}};
    HBRUSH b = bg == CLR_INVALID ? (HBRUSH)GetStockObject(NULL_BRUSH) : CreateSolidBrush(bg);
    HPEN p = CreatePen(PS_SOLID, width, line);
    HGDIOBJ ob = SelectObject(d, b), op = SelectObject(d, p);
    Polygon(d, pt, 6);
    SelectObject(d, ob);
    SelectObject(d, op);
    if (bg != CLR_INVALID) DeleteObject(b);
    DeleteObject(p);
}
static void line(HDC d, int x1, int y1, int x2, int y2, COLORREF c, int w = 1) {
    HPEN p = CreatePen(PS_SOLID, w, c);
    HGDIOBJ o = SelectObject(d, p);
    MoveToEx(d, x1, y1, NULL);
    LineTo(d, x2, y2);
    SelectObject(d, o);
    DeleteObject(p);
}
static void text(HDC d, const std::wstring &s, RECT r, HFONT f, COLORREF c, UINT fmt = DT_LEFT | DT_VCENTER | DT_SINGLELINE) {
    SelectObject(d, f);
    SetTextColor(d, c);
    SetBkMode(d, TRANSPARENT);
    DrawTextW(d, s.c_str(), (int)s.size(), &r, fmt | DT_NOPREFIX);
}
static int text_w(HDC d, const std::wstring &s, HFONT f) {
    SelectObject(d, f);
    SIZE sz;
    GetTextExtentPoint32W(d, s.c_str(), (int)s.size(), &sz);
    return sz.cx;
}
/* Height a wrapped paragraph needs at this width. */
static int text_h(HDC d, const std::wstring &s, int width, HFONT f) {
    RECT r = {0, 0, width, 0};
    SelectObject(d, f);
    DrawTextW(d, s.c_str(), (int)s.size(), &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    return r.bottom;
}

/* ---------- hit regions, rebuilt every paint ---------- */
enum Kind { H_TAB, H_SUB, H_TOGGLE, H_SLIDER, H_BUTTON, H_CAM, H_SWITCH, H_PROFILE };
struct Hit { RECT r; Kind kind; std::wstring id; std::string ctl; long lo, hi; RECT track; };
static std::vector<Hit> g_hits;
static int g_drag = -1;                 /* index in g_hits of the slider being dragged */
static std::string g_drag_ctl;
static POINT g_mouse = {-1, -1};

static bool hover(RECT r) { return PtInRect(&r, g_mouse) != 0; }

static void outline_button(HDC d, RECT r, const std::wstring &label, COLORREF c, bool enabled, const std::wstring &id) {
    COLORREF col = enabled ? c : C_BORDER;
    if (enabled && hover(r)) angular(d, r, hex(0x18251A), col, 1, 6);
    else angular(d, r, CLR_INVALID, col, 1, 6);
    text(d, label, r, f_monob, enabled ? c : C_SECOND, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (enabled) g_hits.push_back({r, H_BUTTON, id, "", 0, 0, {}});
}
static int button_w(HDC d, const std::wstring &label) { return text_w(d, label, f_monob) + S(22); }

/* ---------- layout and paint ---------- */
struct Flow { HDC d; int x, w, y, top, bottom; };
static void smart_x(Flow &f);
static void presets_x(Flow &f);
static void app_x(Flow &f);

static void section(Flow &f, const std::wstring &title, const std::wstring &trailing = L"") {
    f.y += S(10);
    RECT r = {f.x, f.y, f.x + f.w, f.y + S(18)};
    std::wstring t = title;
    for (auto &ch : t) ch = (wchar_t)towupper(ch);
    text(f.d, t, r, f_monob, C_NEON);
    if (!trailing.empty()) text(f.d, trailing, r, f_mono, C_SECOND, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    f.y += S(24);
}

static void para(Flow &f, const std::wstring &s, COLORREF c, HFONT font, int inset = 0) {
    int h = text_h(f.d, s, f.w - 2 * inset, font);
    RECT r = {f.x + inset, f.y, f.x + f.w - inset, f.y + h};
    text(f.d, s, r, font, c, DT_LEFT | DT_WORDBREAK);
    f.y += h + S(6);
}

static void toggle(Flow &f, const wchar_t *label, const char *name, long on_value, long off_value) {
    Ctl *c = ctl(name);
    RECT r = {f.x, f.y, f.x + f.w, f.y + S(26)};
    bool on = c && c->value == on_value;
    text(f.d, label, {r.left, r.top, r.right - S(60), r.bottom}, f_ui, c ? C_TEXT : C_SECOND);
    RECT sw = {r.right - S(40), r.top + S(5), r.right, r.top + S(21)};
    angular(f.d, sw, on ? hex(0x1A3A14) : C_SURFACE, on ? C_NEON : C_BORDER, 1, 4);
    int k = S(12);
    RECT knob = on ? RECT{sw.right - k - S(3), sw.top + S(2), sw.right - S(3), sw.bottom - S(2)}
                   : RECT{sw.left + S(3), sw.top + S(2), sw.left + S(3) + k, sw.bottom - S(2)};
    fill(f.d, knob, on ? C_NEON : C_SECOND);
    if (c) g_hits.push_back({r, H_TOGGLE, on ? std::to_wstring(off_value) : std::to_wstring(on_value), name, 0, 0, {}});
    f.y += S(30);
}

static void slider(Flow &f, const wchar_t *label, const char *name, const wchar_t *unit, bool locked, const wchar_t *lock_note) {
    Ctl *c = ctl(name);
    RECT r = {f.x, f.y, f.x + f.w, f.y + S(16)};
    bool live = c && c->has_range && c->max > c->min && !locked;
    text(f.d, label, r, f_ui, live ? C_TEXT : C_SECOND);
    std::wstring v = !c ? L"n/a" : locked ? lock_note : std::to_wstring(c->value) + unit;
    text(f.d, v, r, f_mono, live ? C_NEON : C_SECOND, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    f.y += S(20);
    RECT tr = {f.x + S(6), f.y + S(5), f.x + f.w - S(6), f.y + S(9)};
    fill(f.d, tr, C_SURFACE);
    if (c && c->has_range && c->max > c->min) {
        double t = (double)(c->value - c->min) / (double)(c->max - c->min);
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        int kx = tr.left + (int)((tr.right - tr.left) * t);
        RECT done = {tr.left, tr.top, kx, tr.bottom};
        fill(f.d, done, live ? C_NEON : C_BORDER);
        if (c->has_def) {
            double td = (double)(c->def - c->min) / (double)(c->max - c->min);
            int dx = tr.left + (int)((tr.right - tr.left) * td);
            line(f.d, dx, tr.top - S(3), dx, tr.bottom + S(3), C_SECOND);
        }
        RECT kn = {kx - S(6), tr.top - S(5), kx + S(6), tr.bottom + S(5)};
        HBRUSH b = CreateSolidBrush(live ? (g_drag_ctl == name ? C_GLOW : C_TEXT) : C_SECOND);
        HPEN p = CreatePen(PS_SOLID, 1, C_CANVAS);
        HGDIOBJ ob = SelectObject(f.d, b), op = SelectObject(f.d, p);
        Ellipse(f.d, kn.left, kn.top, kn.right, kn.bottom);
        SelectObject(f.d, ob);
        SelectObject(f.d, op);
        DeleteObject(b);
        DeleteObject(p);
        if (live) {
            RECT hit = {f.x, f.y - S(2), f.x + f.w, f.y + S(16)};
            g_hits.push_back({hit, H_SLIDER, L"", name, c->min, c->max, tr});
        }
    }
    f.y += S(22);
}

/* A card: draw the content once to measure, then the background, then the content again. */
template <class F> static void card(Flow &f, F body, bool active = false) {
    int pad = S(12);
    Flow in = {f.d, f.x + pad, f.w - 2 * pad, f.y + pad, f.top, f.bottom};
    int save = SaveDC(f.d);
    HRGN none = CreateRectRgn(0, 0, 0, 0);
    SelectClipRgn(f.d, none);
    size_t hits = g_hits.size();
    body(in);
    g_hits.resize(hits);
    RestoreDC(f.d, save);
    DeleteObject(none);
    int h = in.y - f.y + pad - S(6);
    RECT r = {f.x, f.y, f.x + f.w, f.y + h};
    angular(f.d, r, C_RAISED, active ? C_NEON : C_BORDER, active ? 2 : 1);
    Flow again = {f.d, f.x + pad, f.w - 2 * pad, f.y + pad, f.top, f.bottom};
    body(again);
    f.y += h + S(10);
}

static void tab_bar(HDC d, RECT r, const std::vector<std::wstring> &tabs, const std::wstring &sel, Kind kind, HFONT font) {
    fill(d, r, C_SURFACE);
    line(d, r.left, r.bottom - 1, r.right, r.bottom - 1, C_BORDER);
    int x = r.left + S(10);
    for (auto &t : tabs) {
        int w = text_w(d, t, font) + S(16);
        RECT tr = {x, r.top, x + w, r.bottom};
        bool on = t == sel;
        text(d, t, tr, font, on ? C_NEON : hover(tr) ? C_TEXT : C_SECOND, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (on) fill(d, {tr.left + S(4), r.bottom - S(3), tr.right - S(4), r.bottom - 1}, C_NEON);
        g_hits.push_back({tr, kind, t, "", 0, 0, {}});
        x += w + S(4);
    }
}


static void tab_razer(Flow &f) {
    if (g_ctl.empty()) {
        card(f, [](Flow &in) { para(in, g_show_done ? L"Plug in a Razer Kiyo to use its controls." : L"Reading the camera\x2026", C_SECOND, f_ui); });
        return;
    }
    card(f, [](Flow &in) {
        RECT r = {in.x, in.y, in.x + in.w, in.y + S(18)};
        text(in.d, L"Ring light", r, f_uib, C_TEXT);
        in.y += S(22);
        para(in, L"The ring light has no USB control: turn the DIAL on the camera's ring to set it.", C_SECOND, f_small);
    });
    std::wstring cam = g_camname.empty() ? L"Camera" : g_camname;
    section(f, cam, g_usb);
    card(f, [](Flow &in) {
        toggle(in, L"Auto focus", "auto-focus", 1, 0);
        toggle(in, L"Auto white balance", "auto-white-balance-temp", 1, 0);
        toggle(in, L"Auto exposure", "auto-exposure-mode", 8, 1);
        toggle(in, L"Backlight compensation", "backlight-compensation", 1, 0);
        int bw1 = button_w(in.d, L"LOCK EXPOSURE"), bw2 = button_w(in.d, L"LOCK WHITE BALANCE");
        bool can = !g_paused && ctl("auto-exposure-mode") && ctl("exposure-time-abs");
        bool canwb = !g_paused && ctl("auto-white-balance-temp") && ctl("white-balance-temp");
        outline_button(in.d, {in.x, in.y, in.x + bw1, in.y + S(26)}, L"LOCK EXPOSURE", C_NEON, can, L"lock:expose");
        outline_button(in.d, {in.x + bw1 + S(8), in.y, in.x + bw1 + S(8) + bw2, in.y + S(26)}, L"LOCK WHITE BALANCE", C_NEON, canwb, L"lock:wb");
        in.y += S(32);
        para(in, L"Meter once, then hold: stops the picture pumping (kiyoctl autoexpose / autowb).", C_SECOND, f_small);
    });
    card(f, [](Flow &in) {
        Ctl *ae = ctl("auto-exposure-mode"), *awb = ctl("auto-white-balance-temp"), *af = ctl("auto-focus");
        slider(in, L"Brightness", "brightness", L"", false, L"");
        slider(in, L"Contrast", "contrast", L"", false, L"");
        slider(in, L"Saturation", "saturation", L"", false, L"");
        slider(in, L"Sharpness", "sharpness", L"", false, L"");
        slider(in, L"Gain", "gain", L"", false, L"");
        slider(in, L"White balance", "white-balance-temp", L" K", awb && awb->value == 1, L"AUTO");
        slider(in, L"Exposure time", "exposure-time-abs", L"", ae && ae->value == 8, L"AUTO");
        slider(in, L"Focus", "focus-abs", L"", af && af->value == 1, L"AUTO");
        slider(in, L"Zoom", "zoom-abs", L"", false, L"");
    });
}

static void fx_slider(Flow &f, int i) {
    const FxDef &x = FX_DEFS[i];
    RECT r = {f.x, f.y, f.x + f.w, f.y + S(16)};
    text(f.d, x.label, r, f_ui, C_TEXT);
    wchar_t b[32];
    swprintf(b, 32, x.fmt, g_fxv[i] / x.div);
    text(f.d, b, r, f_mono, C_NEON, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    f.y += S(20);
    RECT tr = {f.x + S(6), f.y + S(5), f.x + f.w - S(6), f.y + S(9)};
    fill(f.d, tr, C_SURFACE);
    double t = (double)(g_fxv[i] - x.lo) / (double)(x.hi - x.lo);
    int kx = tr.left + (int)((tr.right - tr.left) * t);
    fill(f.d, {tr.left, tr.top, kx, tr.bottom}, C_NEON);
    int dx = tr.left + (int)((tr.right - tr.left) * ((double)(x.def - x.lo) / (double)(x.hi - x.lo)));
    line(f.d, dx, tr.top - S(3), dx, tr.bottom + S(3), C_SECOND);
    std::string key = std::string("fx:") + x.key;
    RECT kn = {kx - S(6), tr.top - S(5), kx + S(6), tr.bottom + S(5)};
    HBRUSH br = CreateSolidBrush(g_drag_ctl == key ? C_GLOW : C_TEXT);
    HPEN p = CreatePen(PS_SOLID, 1, C_CANVAS);
    HGDIOBJ ob = SelectObject(f.d, br), op = SelectObject(f.d, p);
    Ellipse(f.d, kn.left, kn.top, kn.right, kn.bottom);
    SelectObject(f.d, ob);
    SelectObject(f.d, op);
    DeleteObject(br);
    DeleteObject(p);
    g_hits.push_back({{f.x, f.y - S(2), f.x + f.w, f.y + S(16)}, H_SLIDER, L"", key, x.lo, x.hi, tr});
    f.y += S(22);
}
static void chip_row(Flow &f, const wchar_t *const *names, int n, int sel, const wchar_t *prefix) {
    int x = f.x;
    for (int i = 0; i < n; i++) {
        std::wstring lab = names[i];
        for (auto &c : lab) c = (wchar_t)towupper(c);
        int w = button_w(f.d, lab);
        if (x + w > f.x + f.w) { x = f.x; f.y += S(32); }
        outline_button(f.d, {x, f.y, x + w, f.y + S(26)}, lab, i == sel ? C_NEON : C_SECOND, true, prefix + std::to_wstring(i));
        x += w + S(8);
    }
    f.y += S(34);
}
static void tab_screen(Flow &f) {
    section(f, L"Picture");
    card(f, [](Flow &in) {
        for (int i = 0; i < FX_N; i++) fx_slider(in, i);
        int w = button_w(in.d, L"RESET PICTURE");
        outline_button(in.d, {in.x, in.y, in.x + w, in.y + S(26)}, L"RESET PICTURE", C_SECOND, fx_changed() || g_light || g_overlay, L"fx:reset");
        in.y += S(34);
    });
    section(f, L"Lighting");
    chip_row(f, LIGHTS, (int)(sizeof LIGHTS / sizeof *LIGHTS), g_light, L"light:");
    section(f, L"Frame");
    chip_row(f, FRAMES, (int)(sizeof FRAMES / sizeof *FRAMES), g_overlay, L"frame:");
    section(f, L"Nudge");
    card(f, [](Flow &in) {
        int w = button_w(in.d, L"NUDGE");
        outline_button(in.d, {in.x, in.y, in.x + w, in.y + S(26)}, L"NUDGE", C_NEON, true, L"nudge");
        in.y += S(34);
        para(in, L"Shakes the picture for a moment and plays the buzz on this PC. On the Mac everyone in the call sees it; "
                 L"on Windows it shakes this preview.", C_SECOND, f_small);
    });
    smart_x(f);
    para(f, L"These effects change this preview and the Kiyo Studio virtual camera (APP tab). "
            L"Apps that read the Razer Kiyo directly still get the plain picture; the hardware settings are on RAZER KIYO.", C_SECOND, f_small);
}

static void tab_presets(Flow &f) {
    if (g_ctl.empty()) {
        card(f, [](Flow &in) { para(in, L"Plug in a Razer Kiyo to use zoom and focus presets.", C_SECOND, f_ui); });
        return;
    }
    section(f, L"Zoom presets");
    {
        Ctl *z = ctl("zoom-abs");
        int x = f.x;
        const int zs[] = {100, 110, 120, 140};
        for (int v : zs) {
            wchar_t b[16];
            swprintf(b, 16, L"%.1f\x00D7", v / 100.0);
            int w = button_w(f.d, b);
            bool on = z && z->value == v;
            bool ok = z && v >= z->min && v <= z->max;
            outline_button(f.d, {x, f.y, x + w, f.y + S(26)}, b, on ? C_NEON : C_SECOND, ok, L"zoom:" + std::to_wstring(v));
            x += w + S(8);
        }
        f.y += S(34);
    }
    section(f, L"Lens");
    {
        int w1 = button_w(f.d, L"STRAIGHT LENS (197)"), w2 = button_w(f.d, L"AUTOFOCUS"), w3 = button_w(f.d, L"REFRESH");
        outline_button(f.d, {f.x, f.y, f.x + w1, f.y + S(26)}, L"STRAIGHT LENS (197)", C_NEON, !g_paused, L"straight");
        outline_button(f.d, {f.x + w1 + S(8), f.y, f.x + w1 + S(8) + w2, f.y + S(26)}, L"AUTOFOCUS", C_NEON, !g_paused, L"autofocus");
        outline_button(f.d, {f.x + w1 + w2 + S(16), f.y, f.x + w1 + w2 + S(16) + w3, f.y + S(26)}, L"REFRESH", C_SECOND, true, L"refresh");
        f.y += S(34);
        para(f, L"STRAIGHT LENS runs kiyoctl straight: kick to 232, set 197, check the 3x3 sharpness grid, retry up to 6 times. "
                L"AUTOFOCUS runs kiyoctl autofocus. Both need the picture, so the preview pauses while they run.", C_SECOND, f_small);
    }
    section(f, L"Picture presets");
    {
        int w1 = button_w(f.d, L"SCREEN"), w2 = button_w(f.d, L"CAMERA DEFAULTS");
        outline_button(f.d, {f.x, f.y, f.x + w1, f.y + S(26)}, L"SCREEN", C_NEON, true, L"preset:screen");
        outline_button(f.d, {f.x + w1 + S(8), f.y, f.x + w1 + S(8) + w2, f.y + S(26)}, L"CAMERA DEFAULTS", C_SECOND, true, L"preset:default");
        f.y += S(34);
        para(f, L"SCREEN: filming a monitor, 1.5 ms manual exposure (no glow), auto focus off; uses your saved screen focus when there is one.", C_SECOND, f_small);
    }
    section(f, L"Screen Focus Memory");
    {
        int w1 = button_w(f.d, L"SAVE SCREEN FOCUS"), w2 = button_w(f.d, L"LOAD SCREEN FOCUS");
        outline_button(f.d, {f.x, f.y, f.x + w1, f.y + S(26)}, L"SAVE SCREEN FOCUS", C_NEON, true, L"preset:screen save");
        outline_button(f.d, {f.x + w1 + S(8), f.y, f.x + w1 + S(8) + w2, f.y + S(26)}, L"LOAD SCREEN FOCUS", C_SECOND, true, L"preset:screen");
        f.y += S(34);
        para(f, L"Focus on the screen (AUTOFOCUS or by hand, auto focus off), then SAVE. LOAD brings it back in about 3 s, no new sweep.", C_SECOND, f_small);
    }
    presets_x(f);
}

static void tab_cameras(Flow &f) {
    section(f, L"Cameras", std::to_wstring(g_cams.size()) + L" found");
    if (g_cams.empty()) card(f, [](Flow &in) { para(in, L"No camera found. Plug one in.", C_SECOND, f_ui); });
    for (auto &c : g_cams) {
        bool drives = (g_pick < 0 && c.usb == g_usb) || g_pick == c.index;
        int y0 = f.y;
        card(f, [&](Flow &in) {
            RECT r = {in.x, in.y, in.x + in.w, in.y + S(18)};
            text(in.d, c.name, r, f_uib, C_TEXT);
            text(in.d, drives ? L"CONTROLS: THIS ONE" : L"CONTROL THIS ONE", r, f_monos, drives ? C_NEON : C_SECOND, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            in.y += S(20);
            RECT r2 = {in.x, in.y, in.x + in.w, in.y + S(14)};
            text(in.d, L"USB \x00B7 " + c.usb, r2, f_mono, C_SECOND);
            in.y += S(18);
            bool kiyo = c.usb.rfind(L"1532:", 0) == 0;
            para(in, kiyo ? L"Razer Kiyo: every control below works on it." : L"Any UVC camera: kiyoctl drives the controls it has.",
                 kiyo ? C_NEON : C_SECOND, f_small);
        }, drives);
        g_hits.push_back({{f.x, y0, f.x + f.w, f.y - S(10)}, H_CAM, std::to_wstring(c.index), "", 0, 0, {}});
    }
    card(f, [](Flow &in) {
        para(in, L"The preview follows the camera that the controls drive. Firmware is never flashed from this app. "
                 L"TEST scores this camera; COMPARE runs it on every camera; DEVICE shows what Windows knows.", C_SECOND, f_small);
    });
}

static void tab_capabilities(Flow &f) {
    section(f, L"Quality");
    {
        static const wchar_t *Q[] = {L"best 1080p", L"fast 720p"};
        chip_row(f, Q, 2, g_fast ? 1 : 0, L"quality:");
        para(f, L"Fast 720p sends less to the PC and keeps the frame rate up on slow USB ports; Best 1080p is the default.", C_SECOND, f_small);
    }
    section(f, L"Controls", std::to_wstring(g_ctl.size()) + L" found");
    card(f, [](Flow &in) {
        RECT h = {in.x, in.y, in.x + in.w, in.y + S(16)};
        int c1 = in.x + in.w * 50 / 100, c2 = in.x + in.w * 66 / 100, c3 = in.x + in.w * 83 / 100;
        text(in.d, L"CONTROL", h, f_monos, C_SECOND);
        text(in.d, L"VALUE", {c1, h.top, c2, h.bottom}, f_monos, C_SECOND);
        text(in.d, L"RANGE", {c2, h.top, c3, h.bottom}, f_monos, C_SECOND);
        text(in.d, L"DEFAULT", {c3, h.top, h.right, h.bottom}, f_monos, C_SECOND, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        in.y += S(20);
        for (auto &c : g_ctl) {
            RECT r = {in.x, in.y, in.x + in.w, in.y + S(16)};
            text(in.d, widen(c.name), {r.left, r.top, c1, r.bottom}, f_mono, C_TEXT);
            text(in.d, std::to_wstring(c.value), {c1, r.top, c2, r.bottom}, f_mono, C_NEON);
            text(in.d, c.has_range ? std::to_wstring(c.min) + L"\x2013" + std::to_wstring(c.max) : L"\x2014", {c2, r.top, c3, r.bottom}, f_mono, C_SECOND);
            text(in.d, c.has_def ? std::to_wstring(c.def) : L"\x2014", {c3, r.top, r.right, r.bottom}, f_mono, C_SECOND, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            in.y += S(18);
        }
        in.y += S(4);
        para(in, L"Read live with kiyoctl show --json (DirectShow camera and picture controls).", C_SECOND, f_small);
    });
}

static std::wstring g_kiyoctl_version;
/* ---------- tray icon and launch at startup (per user, no admin) ---------- */
static const wchar_t *RUN_KEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static bool startup_get() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return false;
    LONG r = RegQueryValueExW(k, L"KiyoStudio", NULL, NULL, NULL, NULL);
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}
static bool startup_set(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) != ERROR_SUCCESS) return false;
    LONG r;
    if (on) {
        wchar_t p[MAX_PATH];
        GetModuleFileNameW(NULL, p, MAX_PATH);
        std::wstring v = L"\"" + std::wstring(p) + L"\" --background";
        r = RegSetValueExW(k, L"KiyoStudio", 0, REG_SZ, (const BYTE *)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
    } else {
        r = RegDeleteValueW(k, L"KiyoStudio");
        if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS;
    }
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}
static void tray_apply(bool want) {
    NOTIFYICONDATAW n = {};
    n.cbSize = sizeof n;
    n.hWnd = g_wnd;
    n.uID = 1;
    if (want && !g_tray_added) {
        n.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        n.uCallbackMessage = WM_APP_TRAY;
        n.hIcon = (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
        wcscpy_s(n.szTip, L"Kiyo Studio");
        g_tray_added = Shell_NotifyIconW(NIM_ADD, &n) != FALSE;
    } else if (!want && g_tray_added) {
        Shell_NotifyIconW(NIM_DELETE, &n);
        g_tray_added = false;
    }
}
static void window_show() {
    ShowWindow(g_wnd, IsIconic(g_wnd) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(g_wnd);
    if (!g_terms_open && !g_paused && !g_cap_run) preview_start();
}
static void window_hide() {
    ShowWindow(g_wnd, SW_HIDE);
    preview_stop(); /* the camera light goes off while the window is hidden */
}
static void switch_row(Flow &in, const wchar_t *label, const wchar_t *sub, bool on, const wchar_t *id) {
    RECT r = {in.x, in.y, in.x + in.w, in.y + S(30)};
    text(in.d, label, {r.left, r.top, r.right - S(60), r.top + S(16)}, f_ui, C_TEXT);
    text(in.d, sub, {r.left, r.top + S(16), r.right - S(60), r.bottom}, f_small, C_SECOND);
    RECT sw = {r.right - S(44), r.top + S(5), r.right, r.top + S(25)};
    angular(in.d, sw, on ? hex(0x1A3A14) : C_SURFACE, on ? C_NEON : C_BORDER, 1, 4);
    int kx = on ? sw.right - S(18) : sw.left + S(2);
    fill(in.d, {kx, sw.top + S(3), kx + S(16), sw.bottom - S(3)}, on ? C_NEON : C_SECOND);
    g_hits.push_back({r, H_SWITCH, id, "", 0, 0, {}});
    in.y += S(38);
}

static void installed_card(Flow &f);
static int pins_row(HDC d, int x, int y, int right, bool arrange_button);
static std::vector<std::wstring> &pins();

static void tab_app(Flow &f) {
    section(f, L"Use in calls");
    card(f, [](Flow &in) {
        para(in, L"On Windows, pick the Razer Kiyo itself in Zoom, Teams or OBS: every setting made here stays in the camera. "
                 L"Or pick \"Kiyo Studio\" (the opt-in virtual camera, below) to get the effects too.", C_SECOND, f_small);
        int w = button_w(in.d, L"TEST IN BROWSER");
        outline_button(in.d, {in.x, in.y, in.x + w, in.y + S(26)}, L"TEST IN BROWSER", C_NEON, true, L"browser");
        in.y += S(34);
    });
    section(f, L"App");
    card(f, [](Flow &in) {
        switch_row(in, L"Launch at startup", L"Starts with Windows, in the background.", g_startup, L"startup");
        switch_row(in, L"Show icon in tray", g_tray ? L"Click it to open; closing the window keeps it running."
                                                    : L"Off: open Kiyo Studio from the Start menu; closing the window quits.", g_tray, L"tray");
        switch_row(in, L"Check for updates daily", L"One request a day to GitHub; nothing about you is sent.", g_update_daily, L"updatedaily");
        struct B { const wchar_t *l; COLORREF c; const wchar_t *id; };
        const B bs[] = {{L"CHECK FOR UPDATES", C_NEON, L"updates"}, {L"OPEN PROFILES", C_SECOND, L"openprofiles"},
                        {L"TERMS", C_SECOND, L"terms"}, {L"OPEN BACKUPS", C_SECOND, L"openbackups"}};
        int bx = in.x;
        for (const B &bb : bs) { /* wraps to a new row when the card is narrow */
            int bw = button_w(in.d, bb.l);
            if (bx > in.x && bx + bw > in.x + in.w) { bx = in.x; in.y += S(34); }
            outline_button(in.d, {bx, in.y, bx + bw, in.y + S(26)}, bb.l, bb.c, true, bb.id);
            bx += bw + S(8);
        }
        in.y += S(34);
        para(in, L"A newer release opens its page; nothing downloads by itself.", C_SECOND, f_small);
    });
    static ULONGLONG vc_at;
    static bool vc_inst, vc_ok;
    if (GetTickCount64() - vc_at > 2000) { vc_at = GetTickCount64(); vc_inst = vcam_installed(); vc_ok = vcam_supported(); }
    section(f, L"Virtual camera", vc_inst ? (g_vc_watching ? L"in use" : L"installed") : L"off");
    card(f, [](Flow &in) {
        if (!vc_ok && !vc_inst) { para(in, L"Needs Windows 11 (build 22000 or newer).", C_SECOND, f_small); return; }
        para(in, vc_inst ? (g_vc_watching ? L"An app is using the Kiyo Studio camera now: it gets this preview with its picture effects (not mirrored, no frames or nudge)."
                                          : L"Apps can pick \"Kiyo Studio\" as their camera. Keep this window open (or in the tray) to send the picture.")
                         : L"Off. Lets Teams, Zoom or the browser use this preview with its effects. Installing asks Windows for an administrator once.",
             C_SECOND, f_small);
        const wchar_t *l = vc_inst ? L"UNINSTALL VIRTUAL CAMERA" : L"INSTALL VIRTUAL CAMERA";
        int bw = button_w(in.d, l);
        outline_button(in.d, {in.x, in.y, in.x + bw, in.y + S(26)}, l, vc_inst ? C_SECOND : C_NEON, true, vc_inst ? L"vcam:uninstall" : L"vcam:install");
        in.y += S(34);
    });
    installed_card(f);
    app_x(f);
    auto bl = backup_list();
    section(f, L"Backups", L"last " + std::to_wstring(bl.size()));
    card(f, [&bl](Flow &in) {
        if (bl.empty()) para(in, L"Every SAVE keeps the old version here (newest 20).", C_SECOND, f_small);
        size_t shown = g_all_backups ? bl.size() : (bl.size() < 3 ? bl.size() : 3);
        for (size_t i = 0; i < shown; i++) {
            SYSTEMTIME u, t;
            FileTimeToSystemTime(&bl[i].when, &u);
            SystemTimeToTzSpecificLocalTime(NULL, &u, &t);
            wchar_t when[64];
            swprintf(when, 64, L"%04u-%02u-%02u %02u:%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
            int bw = button_w(in.d, L"RESTORE");
            RECT r = {in.x, in.y, in.x + in.w - bw - S(8), in.y + S(26)};
            text(in.d, bl[i].profile, r, f_ui, C_TEXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            text(in.d, when, r, f_mono, C_SECOND, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            outline_button(in.d, {in.x + in.w - bw, in.y, in.x + in.w, in.y + S(26)}, L"RESTORE", C_SECOND, true, L"restore:" + bl[i].file);
            in.y += S(32);
        }
        if (bl.size() > 3) {
            std::wstring lab = g_all_backups ? L"SHOW LAST 3" : L"SHOW " + std::to_wstring(bl.size() - 3) + L" OLDER";
            int bw = button_w(in.d, lab);
            outline_button(in.d, {in.x, in.y, in.x + bw, in.y + S(26)}, lab, C_SECOND, true, L"backups:more");
            in.y += S(34);
        }
    });
    section(f, L"Version");
    card(f, [](Flow &in) {
        RECT r = {in.x, in.y, in.x + in.w, in.y + S(16)};
        text(in.d, L"Kiyo Studio", r, f_ui, C_TEXT);
        text(in.d, APP_VERSION, r, f_mono, C_NEON, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        in.y += S(20);
        r = {in.x, in.y, in.x + in.w, in.y + S(16)};
        text(in.d, L"kiyoctl", r, f_ui, C_TEXT);
        text(in.d, g_kiyoctl_version.empty() ? L"n/a" : g_kiyoctl_version, r, f_mono, C_NEON, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        in.y += S(20);
        r = {in.x, in.y, in.x + in.w, in.y + S(16)};
        text(in.d, L"Terms", r, f_ui, C_TEXT);
        text(in.d, L"version " + std::to_wstring(g_terms_version) + L", accepted", r, f_mono, C_SECOND, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        in.y += S(22);
    });
}

static void draw_logo(HDC d, int cx, int cy, int r) {
    HPEN p = CreatePen(PS_SOLID, S(2), C_NEON);
    HGDIOBJ op = SelectObject(d, p), ob = SelectObject(d, GetStockObject(NULL_BRUSH));
    Ellipse(d, cx - r, cy - r, cx + r, cy + r);
    for (int i = 0; i < 6; i++) { /* aperture blades */
        double a = i * 3.14159265 / 3, b = a + 1.2;
        MoveToEx(d, cx + (int)(r * cos(a)), cy + (int)(r * sin(a)), NULL);
        LineTo(d, cx + (int)(r * 0.45 * cos(b)), cy + (int)(r * 0.45 * sin(b)));
    }
    SelectObject(d, op);
    SelectObject(d, ob);
    DeleteObject(p);
}

/* frame overlays, as on the Mac: u = min(W,H)/100 of the shown picture */
static void draw_overlay(HDC d, RECT r) {
    if (!g_overlay) return;
    int W = r.right - r.left, H = r.bottom - r.top, u = (W < H ? W : H) / 100;
    if (u < 1) u = 1;
    const wchar_t *o = FRAMES[g_overlay];
    HGDIOBJ ob = SelectObject(d, GetStockObject(NULL_BRUSH));
    if (!wcscmp(o, L"neon") || !wcscmp(o, L"gold")) {
        bool neon = !wcscmp(o, L"neon");
        int in = neon ? 3 * u : 4 * u / 2;
        for (int k = 0; k < (neon ? 3 : 1); k++) { /* a soft glow: wider, darker strokes under the line */
            COLORREF c = neon ? (k == 0 ? hex(0x1B5512) : k == 1 ? hex(0x2E9A1E) : C_NEON) : hex(0xC9A227);
            int pw = neon ? (int)(u * (3.0 - k) + 1) : 4 * u;
            HPEN p = CreatePen(PS_SOLID, pw, c);
            HGDIOBJ op = SelectObject(d, p);
            if (neon) RoundRect(d, r.left + in, r.top + in, r.right - in, r.bottom - in, 8 * u, 8 * u);
            else Rectangle(d, r.left + in, r.top + in, r.right - in, r.bottom - in);
            SelectObject(d, op);
            DeleteObject(p);
        }
        if (!neon) {
            HPEN p = CreatePen(PS_SOLID, u / 3 + 1, hex(0xF5E6A8));
            HGDIOBJ op = SelectObject(d, p);
            Rectangle(d, r.left + 52 * u / 10, r.top + 52 * u / 10, r.right - 52 * u / 10, r.bottom - 52 * u / 10);
            SelectObject(d, op);
            DeleteObject(p);
        }
    } else if (!wcscmp(o, L"polaroid")) { /* off-white border: 5u on three sides, 16u at the bottom */
        COLORREF pc = RGB(247, 245, 237);
        fill(d, {r.left, r.top, r.right, r.top + 5 * u}, pc);
        fill(d, {r.left, r.bottom - 16 * u, r.right, r.bottom}, pc);
        fill(d, {r.left, r.top, r.left + 5 * u, r.bottom}, pc);
        fill(d, {r.right - 5 * u, r.top, r.right, r.bottom}, pc);
    } else if (!wcscmp(o, L"hearts")) { /* hearts along the edges every 9u, 7u tall, colors from a fixed seed (7) */
        HFONT hf = CreateFontW(-7 * u, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI Symbol");
        HGDIOBJ of = SelectObject(d, hf);
        SetBkMode(d, TRANSPARENT);
        const COLORREF pinks[] = {RGB(255, 79, 154), RGB(255, 143, 184), RGB(232, 62, 108), RGB(255, 95, 162)};
        unsigned seed = 7;
        auto heart = [&](int cx, int cy) {
            seed = seed * 1103515245u + 12345u;
            SetTextColor(d, pinks[(seed >> 16) & 3]);
            RECT hr = {cx - 5 * u, cy - 5 * u, cx + 5 * u, cy + 5 * u};
            DrawTextW(d, L"\x2665", 1, &hr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
        };
        int e = 4 * u;
        for (int x = r.left + e; x <= r.right - e; x += 9 * u) { heart(x, r.top + e); heart(x, r.bottom - e); }
        for (int y = r.top + e + 9 * u; y <= r.bottom - e - 9 * u; y += 9 * u) { heart(r.left + e, y); heart(r.right - e, y); }
        SelectObject(d, of);
        DeleteObject(hf);
    } else if (!wcscmp(o, L"film")) {
        int bar = 9 * u;
        fill(d, {r.left, r.top, r.right, r.top + bar}, RGB(0, 0, 0));
        fill(d, {r.left, r.bottom - bar, r.right, r.bottom}, RGB(0, 0, 0));
        int hw = 3 * u, hh = bar * 4 / 10;
        for (int x = r.left + 2 * u; x + hw < r.right; x += 6 * u) {
            fill(d, {x, r.top + (bar - hh) / 2, x + hw, r.top + (bar + hh) / 2}, hex(0xE8E8E8));
            fill(d, {x, r.bottom - (bar + hh) / 2, x + hw, r.bottom - (bar - hh) / 2}, hex(0xE8E8E8));
        }
    }
    SelectObject(d, ob);
}

static void paint_preview(HDC d, RECT pr) {
    fill(d, pr, C_CANVAS);
    for (int x = pr.left; x < pr.right; x += S(28)) line(d, x, pr.top, x, pr.bottom, C_GRID);
    for (int y = pr.top; y < pr.bottom; y += S(28)) line(d, pr.left, y, pr.right, y, C_GRID);
    int pad = S(18);
    int aw = pr.right - pr.left - 2 * pad, ah = pr.bottom - pr.top - 2 * pad; /* pins and chips sit on the video now: no 84 px strip under it */
    int w = aw, h = aw * 9 / 16;
    if (h > ah) { h = ah; w = ah * 16 / 9; }
    RECT pic = {pr.left + (pr.right - pr.left - w) / 2, pr.top + pad, 0, 0};
    pic.right = pic.left + w;
    pic.bottom = pic.top + h;
    fill(d, pic, hex(0x050706));
    int fw, fh;
    double fps;
    std::wstring err;
    bool pv_draw = false;
    {
        std::lock_guard<std::mutex> l(g_fmx);
        fw = g_fw;
        fh = g_fh;
        fps = g_fps;
        err = g_cap_err;
        /* copy the frame and let go: drawing 1080p with HALFTONE under g_fmx stalled the capture thread ~27 ms a frame */
        pv_draw = fw && fh && !g_paused && g_frame.size() >= (size_t)fw * fh * 4;
        if (pv_draw) g_pvbuf.assign(g_frame.begin(), g_frame.begin() + (size_t)fw * fh * 4);
    }
    {
        if (pv_draw) {
            BITMAPINFO bi = {};
            bi.bmiHeader.biSize = sizeof bi.bmiHeader;
            bi.bmiHeader.biWidth = fw;
            bi.bmiHeader.biHeight = -fh;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            /* fit the frame inside the 16:9 box */
            int dw = w, dh = w * fh / fw;
            if (dh > h) { dh = h; dw = h * fw / fh; }
            int dx = pic.left + (w - dw) / 2, dy = pic.top + (h - dh) / 2;
            SetStretchBltMode(d, HALFTONE);
            SetBrushOrgEx(d, 0, 0, NULL);
            const BYTE *px = g_pvbuf.data();
            if (fx_active()) {
                g_fxbuf.resize(g_pvbuf.size());
                fx_apply(g_pvbuf.data(), g_fxbuf.data(), fw, fh);
                px = g_fxbuf.data();
            }
            int sx = dx, sy = dy, sw = dw, sh = dh, clip = SaveDC(d);
            ULONGLONG now = GetTickCount64();
            if (now < g_shake_until) { /* NUDGE, the Mac's formula: 6% zoom, fading wobble for 0.8 s */
                double left = (g_shake_until - now) / 1000.0, t = 0.8 - left, fade = left / 0.8, amp = dw * 0.022 * fade;
                sw = (int)(dw * 1.06); sh = (int)(dh * 1.06);
                sx = dx - (sw - dw) / 2 + (int)(amp * sin(t * 70));
                sy = dy - (sh - dh) / 2 + (int)(amp * 0.6 * sin(t * 53 + 1));
                IntersectClipRect(d, dx, dy, dx + dw, dy + dh);
            }
            if (g_mirror) StretchDIBits(d, sx + sw - 1, sy, -sw, sh, 0, 0, fw, fh, px, &bi, DIB_RGB_COLORS, SRCCOPY);
            else StretchDIBits(d, sx, sy, sw, sh, 0, 0, fw, fh, px, &bi, DIB_RGB_COLORS, SRCCOPY);
            draw_overlay(d, {dx, dy, dx + dw, dy + dh});
            RestoreDC(d, clip);
        }
    }
    angular(d, pic, CLR_INVALID, C_BORDER);
    bool live = fw && fh && !g_paused;
    /* badges sit on the video, as the Mac: red LIVE pill and camera name top-left, plates top-right,
       pins across the top, the effects that are on along the bottom edge */
    RECT hud = {pic.left + S(10), pic.top + S(10), pic.right - S(10), pic.top + S(34)};
    auto plate = [&](int x, const std::wstring &s, COLORREF tc, COLORREF bg, COLORREF bd) {
        RECT r = {x, hud.top, x + text_w(d, s, f_monob) + S(18), hud.bottom};
        angular(d, r, bg, bd, 1, 5);
        text(d, s, r, f_monob, tc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return r;
    };
    int hx = hud.left;
    if (live) hx = plate(hx, L"\x25CF LIVE", hex(0xFFFFFF), C_DANGER, C_DANGER).right + S(8);
    else {
        std::wstring st = g_paused ? L"PREVIEW PAUSED" : L"\x25CB " + (err.empty() ? std::wstring(L"STARTING") : err);
        hx = plate(hx, st, g_paused ? C_GLOW : C_DANGER, hex(0x0B0F0C), g_paused ? C_GLOW : C_DANGER).right + S(8);
    }
    std::wstring name = g_camname.empty() ? L"NO SIGNAL" : g_camname;
    for (auto &ch : name) ch = (wchar_t)towupper(ch);
    hx = plate(hx, name, C_TEXT, hex(0x0B0F0C), C_BORDER).right + S(8);
    {
        std::vector<std::pair<std::wstring, COLORREF>> right;
        wchar_t b[64];
        if (live) {
            swprintf(b, 64, L"%d\x00D7%d", fw, fh);
            right.push_back({b, C_TEXT});
            swprintf(b, 64, L"%.0f FPS", fps);
            right.push_back({b, C_TEXT});
        }
        int faces = 0;
        bool fresh = false;
        {
            std::lock_guard<std::mutex> l(g_mlmx);
            faces = g_face_count;
            fresh = GetTickCount64() - g_face_at < 1000;
        }
        if (live && (g_follow || g_light == 6)) right.push_back({std::to_wstring(fresh ? faces : 0) + (fresh && faces == 1 ? L" FACE" : L" FACES"), C_TEXT});
        if (live && g_fxe) {
            FxStatus st = fxe_status(g_fxe);
            if (!st.gesture.empty() && st.gesture != "none") {
                std::wstring g = L"GESTURE: " + widen(st.gesture);
                for (auto &ch : g) ch = (wchar_t)towupper(ch);
                right.push_back({g, C_GLOW});
            }
        }
        int rx = hud.right; /* right to left, so they read res, FPS, faces, gesture as on the Mac */
        for (auto i = right.rbegin(); i != right.rend(); ++i) {
            auto &it = *i;
            int bw = text_w(d, it.first, f_monob) + S(18);
            if (rx - bw < hx) break;
            plate(rx - bw, it.first, it.second, it.second == C_GLOW ? hex(0x14240F) : hex(0x0B0F0C), it.second == C_GLOW ? C_GLOW : C_BORDER);
            rx -= bw + S(6);
        }
    }
    if (g_paused) {
        RECT mid = {pic.left, pic.top + h / 2 - S(30), pic.right, pic.top + h / 2 + S(30)};
        text(d, g_pause_why, mid, f_uib, C_GLOW, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        RECT sub = {pic.left + S(40), mid.bottom, pic.right - S(40), mid.bottom + S(40)};
        text(d, L"Windows lets one app read the picture at a time; the preview comes back when kiyoctl is done.", sub, f_small, C_SECOND,
             DT_CENTER | DT_WORDBREAK);
    }
    /* the pin row across the top of the video (ARRANGE lives in the header now) */
    if (!pins().empty()) pins_row(d, hud.left, hud.bottom + S(8), hud.right, false);
    /* the effects that are on, as chips along the bottom edge; a click turns that one off (as the Mac's effect chips) */
    std::vector<std::pair<std::wstring, std::wstring>> chips;
    if (g_light) chips.push_back({std::wstring(L"LIGHT \x00B7 ") + LIGHTS[g_light], L"light:0"});
    if (g_overlay) chips.push_back({std::wstring(L"FRAME \x00B7 ") + FRAMES[g_overlay], L"frame:0"});
    if (fx_changed()) chips.push_back({L"PICTURE", L"fx:sliders"});
    if (std::atomic_load(&g_lut)) chips.push_back({L"LUT", L"lut:off"});
    if (g_follow) chips.push_back({L"FOLLOW ME", L"follow"});
    fx_chips(chips);
    int x = pic.left + S(10), y = pic.bottom - S(10) - S(28);
    for (auto &c : chips) {
        std::wstring s = c.first + L"  \x2715";
        for (auto &ch : s) ch = (wchar_t)towupper(ch);
        int bw = text_w(d, s, f_monob) + S(22);
        if (x + bw > pic.right - S(10)) break;
        RECT r = {x, y, x + bw, y + S(28)};
        angular(d, r, hex(0x14240F), C_GLOW, 1, 6);
        text(d, s, r, f_monob, C_GLOW, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        g_hits.push_back({r, H_BUTTON, c.second, "", 0, 0, {}});
        x += bw + S(8);
    }
}

static void paint_terms(HDC d, RECT c) {
    fill(d, c, hex(0x050605));
    int w = S(640), h = c.bottom - c.top - S(80);
    if (w > c.right - c.left - S(40)) w = c.right - c.left - S(40);
    RECT box = {(c.right - w) / 2, S(40), (c.right + w) / 2, S(40) + h};
    angular(d, box, C_SURFACE, C_NEON, 1, 12);
    RECT t = {box.left + S(24), box.top + S(18), box.right - S(24), box.top + S(44)};
    text(d, L"KIYO STUDIO \x00B7 TERMS", t, f_title, C_NEON);
    RECT body = {box.left + S(24), box.top + S(54), box.right - S(24), box.bottom - S(70)};
    int full = text_h(d, g_terms, body.right - body.left, f_ui);
    int maxs = full - (body.bottom - body.top);
    if (maxs < 0) maxs = 0;
    if (g_terms_scroll > maxs) g_terms_scroll = maxs;
    if (g_terms_scroll < 0) g_terms_scroll = 0;
    int save = SaveDC(d);
    IntersectClipRect(d, body.left, body.top, body.right, body.bottom);
    RECT tr = {body.left, body.top - g_terms_scroll, body.right, body.top - g_terms_scroll + full};
    text(d, g_terms, tr, f_ui, C_TEXT, DT_LEFT | DT_WORDBREAK);
    RestoreDC(d, save);
    int bw1 = button_w(d, L"OK, ACCEPT"), bw2 = button_w(d, L"QUIT");
    int by = box.bottom - S(48);
    outline_button(d, {box.right - S(24) - bw1, by, box.right - S(24), by + S(30)}, L"OK, ACCEPT", C_NEON, true, L"terms:ok");
    outline_button(d, {box.right - S(32) - bw1 - bw2, by, box.right - S(32) - bw1, by + S(30)}, L"QUIT", C_DANGER, true, L"terms:quit");
    text(d, L"Scroll to read. Unofficial. Not affiliated with or endorsed by Razer Inc.", {box.left + S(24), by, box.right - bw1 - bw2 - S(48), by + S(30)},
         f_small, C_SECOND);
}

#include "studio-x.inc"
#include "studio-gamer.inc"
#include "studio-fx-ui.inc"
static void button(const std::wstring &id);
static void flip_switch(const std::wstring &id);
#include "studio-pins.inc"

static void paint(HDC d, RECT c) {
    g_hits.clear();
    fill(d, c, C_CANVAS);
    if (g_terms_open) { paint_terms(d, c); return; }
    int top = S(52), foot = S(30), side = S(380);
    /* top bar */
    RECT tb = {0, 0, c.right, top};
    fill(d, tb, C_SURFACE);
    line(d, 0, top - 1, c.right, top - 1, C_BORDER);
    draw_logo(d, S(28), top / 2, S(11));
    text(d, L"KIYO STUDIO", {S(48), 0, S(200), top}, f_title, C_TEXT);
    bool cam_ok = !g_ctl.empty();
    /* the header: the Kiyo Pro camera chip, then CHECK FOR UPDATES, ARRANGE, INSTALL CAMERA, REMOVE CAMERA and UNINSTALL ALL
       (the camera buttons say CAMERA: they add or remove the virtual camera, not the app) */
    static ULONGLONG vc_at;
    static bool vc_on;
    if (!vc_at || GetTickCount64() - vc_at > 2000) { vc_at = GetTickCount64(); vc_on = vcam_installed(); }
    std::wstring pill = vc_on ? L"KIYO PRO CAMERA: ON" : L"KIYO PRO CAMERA: OFF";
    int pw = text_w(d, pill, f_monob) + S(26);
    RECT pr = {S(170), top / 2 - S(12), S(170) + pw, top / 2 + S(12)};
    angular(d, pr, vc_on ? hex(0x10220C) : hex(0x2A0E11), vc_on ? C_NEON : C_DANGER, 1, 5);
    text(d, pill, pr, f_monob, vc_on ? C_NEON : C_DANGER, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    gamer_chip(d, pr.right + S(10), top);
    {
        struct HB { const wchar_t *l, *id; COLORREF c; bool en; };
        HB hb[] = {{L"CHECK FOR UPDATES", L"updates", C_NEON, true},
                   {g_pins_arrange ? L"DONE" : L"ARRANGE", L"pins:arrange", g_pins_arrange ? C_NEON : C_SECOND, true},
                   {L"INSTALL CAMERA", L"vcam:install", C_NEON, !vc_on},
                   {L"REMOVE CAMERA", L"vcam:uninstall", C_DANGER, vc_on},
                   {L"UNINSTALL ALL", L"inst:all", C_DANGER, true}};
        const int n = 5;
        /* narrow window: drop CHECK FOR UPDATES (it stays on APP), then shorten the camera labels, so nothing covers the chips */
        int first = 0, room = c.right - S(16) - (g_gm_chip.right + S(12));
        auto row_w = [&](int from) { int w = 0; for (int i = from; i < n; i++) w += button_w(d, hb[i].l) + (i > from ? S(8) : 0); return w; };
        if (row_w(0) > room) first = 1;
        if (row_w(first) > room) { hb[2].l = L"INSTALL"; hb[3].l = L"REMOVE"; }
        int bx = c.right - S(16);
        for (int i = n - 1; i >= first; i--) {
            int bw = button_w(d, hb[i].l);
            outline_button(d, {bx - bw, top / 2 - S(14), bx, top / 2 + S(14)}, hb[i].l, hb[i].c, hb[i].en, hb[i].id);
            bx -= bw + S(8);
        }
    }
    /* preview */
    RECT pv = {0, top, c.right - side, c.bottom - foot};
    paint_preview(d, pv);
    /* sidebar */
    RECT sb = {c.right - side, top, c.right, c.bottom - foot};
    fill(d, sb, C_SURFACE);
    line(d, sb.left, sb.top, sb.left, sb.bottom, C_BORDER);
    RECT tabs = {sb.left, sb.top, sb.right, sb.top + S(38)};
    if (tab_hidden(g_tab)) g_tab = L"APP";
    tab_bar(d, tabs, tabs_shown(), g_tab, H_TAB, f_monob);
    int y = tabs.bottom;
    if (g_tab != L"APP" && g_tab != L"COACH" && g_tab != L"CHECK") {
        RECT subs = {sb.left, y, sb.right, y + S(32)};
        if (g_tab == L"CAMERA") tab_bar(d, subs, {L"CAMERAS", L"CAPABILITIES", L"TEST", L"COMPARE", L"DEVICE"}, g_sub_cam, H_SUB, f_monos);
        else if (g_tab == L"STYLE") tab_bar(d, subs, {L"MASKS", L"FRAMES", L"GESTURES", L"ANALYSIS"}, g_sub_style, H_SUB, f_monos);
        else tab_bar(d, subs, {L"RAZER KIYO", L"PRESETS", L"SCREEN"}, g_sub_fx, H_SUB, f_monos);
        y = subs.bottom;
    }
    int prof = S(86);
    RECT content = {sb.left + 1, y, sb.right, sb.bottom - prof};
    int save = SaveDC(d);
    IntersectClipRect(d, content.left, content.top, content.right, content.bottom);
    Flow f = {d, content.left + S(14), (content.right - content.left) - S(28), content.top + S(8) - g_scroll, content.top, content.bottom};
    size_t first = g_hits.size();
    if (g_tab == L"CAMERA" && g_sub_cam == L"CAMERAS") tab_cameras(f);
    else if (g_tab == L"CAMERA" && g_sub_cam == L"TEST") tab_test(f);
    else if (g_tab == L"CAMERA" && g_sub_cam == L"COMPARE") tab_compare(f);
    else if (g_tab == L"CAMERA" && g_sub_cam == L"DEVICE") tab_device(f);
    else if (g_tab == L"CAMERA") tab_capabilities(f);
    else if (g_tab == L"COACH") tab_coach(f);
    else if (g_tab == L"STYLE") tab_style(f);
    else if (g_tab == L"CHECK") tab_check(f);
    else if (g_tab == L"EFFECTS" && g_sub_fx == L"RAZER KIYO") { tab_razer(f); pro_x(f); }
    else if (g_tab == L"EFFECTS" && g_sub_fx == L"SCREEN") { tab_screen(f); fx_screen_x(f); }
    else if (g_tab == L"EFFECTS") tab_presets(f);
    else tab_app(f);
    RestoreDC(d, save);
    /* drop hits scrolled out of view */
    for (size_t i = g_hits.size(); i-- > first;) {
        RECT in;
        if (!IntersectRect(&in, &g_hits[i].r, &content)) g_hits.erase(g_hits.begin() + (long)i);
    }
    g_scroll_max = (f.y + g_scroll) - content.bottom + S(8);
    if (g_scroll_max < 0) g_scroll_max = 0;
    if (g_scroll_max > 0) { /* scroll bar */
        int ch = content.bottom - content.top, total = ch + g_scroll_max;
        int bh = ch * ch / total, by = content.top + (ch - bh) * g_scroll / g_scroll_max;
        fill(d, {content.right - S(4), by, content.right - S(1), by + bh}, C_BORDER);
    }
    /* profile bar (Mac: PROFILE menu, UNSAVED, SAVE / REVERT / RESET) */
    RECT pb = {sb.left, sb.bottom - prof, sb.right, sb.bottom};
    fill(d, pb, C_RAISED);
    line(d, pb.left, pb.top, pb.right, pb.top, C_BORDER);
    RECT row1 = {pb.left + S(14), pb.top + S(10), pb.right - S(14), pb.top + S(36)};
    text(d, L"PROFILE", row1, f_monos, C_SECOND);
    std::wstring pn = g_profile + L"  \x25BE";
    int pnw = text_w(d, pn, f_uib) + S(20);
    RECT pm = {row1.left + S(62), row1.top, row1.left + S(62) + pnw, row1.bottom};
    angular(d, pm, hover(pm) ? hex(0x18251A) : C_SURFACE, C_BORDER, 1, 5);
    text(d, pn, pm, f_uib, C_TEXT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    g_hits.push_back({pm, H_PROFILE, L"menu", "", 0, 0, {}});
    if (g_unsaved) text(d, L"UNSAVED", row1, f_monob, C_DANGER, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    int bx = pb.left + S(14), by = pb.top + S(46);
    const wchar_t *pbtn[] = {L"SAVE", L"REVERT", L"RESET"};
    for (auto b : pbtn) {
        int w = button_w(d, b);
        bool ok = cam_ok && !g_paused;
        outline_button(d, {bx, by, bx + w, by + S(28)}, b, std::wstring(b) == L"RESET" ? C_DANGER : C_NEON, ok, std::wstring(L"profile:") + b);
        bx += w + S(8);
    }
    /* footer */
    RECT ft = {0, c.bottom - foot, c.right, c.bottom};
    fill(d, ft, C_SURFACE);
    line(d, 0, ft.top, c.right, ft.top, C_BORDER);
    int disc = text_w(d, L"Unofficial. Not affiliated with or endorsed by Razer Inc.", f_small) + S(32);
    text(d, g_msg, {S(16), ft.top, c.right - disc, ft.bottom}, f_mono, g_msg_bad ? C_DANGER : C_NEON, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    text(d, L"Unofficial. Not affiliated with or endorsed by Razer Inc.", {c.right - disc, ft.top, c.right - S(16), ft.bottom}, f_small, C_SECOND,
         DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    gamer_tip(d);
}

/* ---------- actions ---------- */
static void mark_changed() { g_unsaved = true; }

static void set_control(const std::string &name, long v) {
    Ctl *c = ctl(name.c_str());
    if (!c || c->value == v) return;
    c->value = v;
    mark_changed();
    for (auto &p : g_pending) if (p.first == name) { p.second = v; SetTimer(g_wnd, TIMER_DEBOUNCE, 120, NULL); return; }
    g_pending.push_back({name, v});
    SetTimer(g_wnd, TIMER_DEBOUNCE, 120, NULL);
}

static void flush_pending() {
    for (auto &p : g_pending) enqueue(L"set " + widen(p.first) + L" " + std::to_wstring(p.second));
    g_pending.clear();
}

static void slider_at(const Hit &h, int x) {
    double t = (double)(x - h.track.left) / (double)(h.track.right - h.track.left);
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    long v = h.lo + (long)(t * (double)(h.hi - h.lo) + 0.5);
    if (fx_slider_at(h.ctl, v)) { InvalidateRect(g_wnd, NULL, FALSE); return; }
    if (h.ctl.rfind("fx:", 0) == 0) { /* a preview effect, not a camera control */
        for (int i = 0; i < FX_N; i++) if (h.ctl == std::string("fx:") + FX_DEFS[i].key) g_fxv[i] = v;
        fx_save();
        InvalidateRect(g_wnd, NULL, FALSE);
        return;
    }
    set_control(h.ctl, v);
    InvalidateRect(g_wnd, NULL, FALSE);
}

static void profile_menu() {
    scan_profiles();
    HMENU m = CreatePopupMenu();
    for (size_t i = 0; i < g_profiles.size(); i++)
        AppendMenuW(m, MF_STRING | (g_profiles[i] == g_profile ? MF_CHECKED : 0), 100 + i, g_profiles[i].c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, 99, L"New profile\x2026");
    POINT p;
    GetCursorPos(&p);
    int id = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, g_wnd, NULL);
    DestroyMenu(m);
    if (id == 99) {
        int n = 2;
        for (;; n++) {
            std::wstring name = L"Profile " + std::to_wstring(n);
            if (GetFileAttributesW(profile_file(name).c_str()) == INVALID_FILE_ATTRIBUTES) { g_profile = name; break; }
        }
        reg_put(L"Profile", 0);
        enqueue(L"save " + quoted(profile_file(g_profile)));
        g_unsaved = false;
        set_msg(L"New profile " + g_profile + L": the current settings, saved.");
    } else if (id >= 100) {
        g_profile = g_profiles[(size_t)id - 100];
        enqueue(L"load " + quoted(profile_file(g_profile)), TAG_REFRESH_AFTER);
        g_unsaved = false;
        set_msg(L"Loading profile " + g_profile + L"\x2026");
    }
    InvalidateRect(g_wnd, NULL, FALSE);
}

static void nudge() {
    static std::vector<BYTE> wav;
    if (wav.empty()) {
        const int rate = 44100, n = (int)(rate * 0.55);
        std::vector<short> pcm((size_t)n);
        double phase = 0;
        for (int i = 0; i < n; i++) {
            double t = (double)i / rate;
            int part = t < 0.22 ? 0 : 1;
            double local = part == 0 ? t : t - 0.26, base = part == 0 ? 660.0 : 880.0;
            double lf = local / 0.22 < 1 ? local / 0.22 : 1;
            double f = base * (1 - 0.35 * lf) * (1 + 0.04 * sin(2 * 3.14159265358979 * 28 * t));
            phase += 2 * 3.14159265358979 * f / rate;
            double a = local / 0.01 < 1 ? local / 0.01 : 1, z = 1 - local / (part == 0 ? 0.22 : 0.29);
            double env = local < 0 ? 0 : a * (z > 0 ? z : 0);
            double v = (sin(phase) * 0.7 + sin(phase * 2) * 0.2) * env * 0.5;
            pcm[(size_t)i] = (short)((v < -1 ? -1 : v > 1 ? 1 : v) * 32767);
        }
        auto u32 = [&](DWORD x) { for (int k = 0; k < 4; k++) wav.push_back((BYTE)(x >> (8 * k))); };
        auto u16 = [&](WORD x) { wav.push_back((BYTE)x); wav.push_back((BYTE)(x >> 8)); };
        auto tag = [&](const char *s) { wav.insert(wav.end(), s, s + 4); };
        DWORD bytes = (DWORD)(pcm.size() * 2);
        tag("RIFF"); u32(36 + bytes); tag("WAVE"); tag("fmt "); u32(16); u16(1); u16(1); u32(rate); u32(rate * 2); u16(2); u16(16);
        tag("data"); u32(bytes);
        const BYTE *pb = (const BYTE *)pcm.data();
        wav.insert(wav.end(), pb, pb + bytes);
    }
    PlaySoundW((LPCWSTR)wav.data(), NULL, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
    if (g_fxe) fxe_confetti(g_fxe); /* the engine shakes the frame itself (preview and virtual camera) and throws confetti */
    else {
        g_shake_until = GetTickCount64() + 800;
        SetTimer(g_wnd, TIMER_SHAKE, 16, NULL);
    }
}

/* updates: one request to GitHub's public releases API; nothing about the user is sent */
static int ver_cmp(const std::wstring &a, const std::wstring &b) {
    int x[3] = {}, y[3] = {};
    swscanf(a.c_str() + (a.size() && a[0] == L'v'), L"%d.%d.%d", &x[0], &x[1], &x[2]);
    swscanf(b.c_str() + (b.size() && b[0] == L'v'), L"%d.%d.%d", &y[0], &y[1], &y[2]);
    for (int i = 0; i < 3; i++) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}
static std::wstring g_latest;
static void update_check(bool manual) {
    std::thread([manual] {
        std::string body;
        HINTERNET s = WinHttpOpen(L"KiyoStudio-Windows", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, NULL, NULL, 0), c = NULL, r = NULL;
        if (s) c = WinHttpConnect(s, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
        if (c) r = WinHttpOpenRequest(c, L"GET", L"/repos/maumoya/Kiyo-Studio-WIN/releases/latest", NULL, NULL, NULL, WINHTTP_FLAG_SECURE);
        if (r && WinHttpSendRequest(r, L"Accept: application/vnd.github+json\r\n", (DWORD)-1, NULL, 0, 0, 0) && WinHttpReceiveResponse(r, NULL)) {
            DWORD n = 0;
            while (WinHttpQueryDataAvailable(r, &n) && n && body.size() < 1 << 20) {
                std::string b(n, 0);
                DWORD got = 0;
                if (!WinHttpReadData(r, &b[0], n, &got) || !got) break;
                body.append(b, 0, got);
            }
        }
        if (r) WinHttpCloseHandle(r);
        if (c) WinHttpCloseHandle(c);
        if (s) WinHttpCloseHandle(s);
        size_t k = body.find("\"tag_name\"");
        WPARAM res = 2;
        if (k != std::string::npos) {
            size_t a = body.find('"', body.find(':', k) + 1), b = a == std::string::npos ? a : body.find('"', a + 1);
            if (b != std::string::npos) {
                std::string tag = body.substr(a + 1, b - a - 1);
                g_latest.assign(tag.begin(), tag.end());
                res = ver_cmp(g_latest, BUNDLE_VERSION) > 0 ? 1 : 0;
            }
        }
        PostMessageW(g_wnd, WM_APP_UPDATE, res, manual);
    }).detach();
}

static void button(const std::wstring &id) {
    if (pins_button(id) || inst_button(id) || button_x(id) || fx_button(id)) { InvalidateRect(g_wnd, NULL, FALSE); return; }
    if (id == L"refresh") { refresh(); set_msg(L"Reading the camera\x2026"); }
    else if (id == L"fx:reset") { for (int i = 0; i < FX_N; i++) g_fxv[i] = FX_DEFS[i].def; g_light = g_overlay = 0; fx_save(); }
    else if (id == L"fx:sliders") { for (int i = 0; i < FX_N; i++) g_fxv[i] = FX_DEFS[i].def; fx_save(); }
    else if (id == L"nudge") nudge();
    else if (id.rfind(L"quality:", 0) == 0) {
        g_fast = _wtoi(id.c_str() + 8) == 1;
        reg_put(L"Quality", g_fast ? 1 : 0);
        if (g_cap_run) preview_start();
        set_msg(g_fast ? L"Quality: Fast 720p." : L"Quality: Best 1080p.");
    } else if (id == L"browser") ShellExecuteW(g_wnd, L"open", L"https://webcamtests.com/", NULL, NULL, SW_SHOWNORMAL);
    else if (id == L"vcam:install" || id == L"vcam:uninstall") vcam_admin(id == L"vcam:install");
    else if (id == L"openbackups") ShellExecuteW(g_wnd, L"open", backup_dir().c_str(), NULL, NULL, SW_SHOWNORMAL);
    else if (id == L"backups:more") g_all_backups = !g_all_backups;
    else if (id.rfind(L"restore:", 0) == 0) {
        std::wstring f = id.substr(8);
        if (f.size() > 24) {
            std::wstring name = f.substr(0, f.size() - 24);
            backup_profile(name); /* the current one is backed up first, as on the Mac */
            if (CopyFileW((backup_dir() + L"\\" + f).c_str(), profile_file(name).c_str(), FALSE)) {
                g_profile = name;
                enqueue(L"load " + quoted(profile_file(name)), TAG_REFRESH_AFTER);
                g_unsaved = false;
                set_msg(L"Restored " + name + L" from its backup and applied it.");
            } else set_msg(L"Could not restore that backup.", true);
        }
    } else if (id.rfind(L"light:", 0) == 0) { g_light = _wtoi(id.c_str() + 6); fx_save(); }
    else if (id.rfind(L"frame:", 0) == 0) { g_overlay = _wtoi(id.c_str() + 6); fx_save(); }
    else if (id == L"straight") exclusive_job(L"straight", L"STRAIGHT LENS: kiyoctl is measuring the 3x3 sharpness grid");
    else if (id == L"autofocus") exclusive_job(L"autofocus", L"AUTOFOCUS: kiyoctl is finding the sharpest focus");
    else if (id == L"lock:expose") { enqueue(L"autoexpose", TAG_REFRESH_AFTER); set_msg(L"Metering exposure once, then holding it\x2026"); }
    else if (id == L"lock:wb") { enqueue(L"autowb", TAG_REFRESH_AFTER); set_msg(L"Metering white balance once, then holding it\x2026"); }
    else if (id.rfind(L"zoom:", 0) == 0) set_control("zoom-abs", _wtol(id.c_str() + 5));
    else if (id.rfind(L"preset:", 0) == 0) { enqueue(L"preset " + id.substr(7), TAG_REFRESH_AFTER); mark_changed(); }
    else if (id == L"profile:SAVE") {
        backup_profile(g_profile);
        enqueue(L"save " + quoted(profile_file(g_profile)));
        g_unsaved = false;
    } else if (id == L"profile:REVERT") {
        enqueue(L"load " + quoted(profile_file(g_profile)), TAG_REFRESH_AFTER);
        g_unsaved = false;
    } else if (id == L"profile:RESET") {
        if (MessageBoxW(g_wnd, L"Put every control back to the camera's default, then focus 197?", L"Kiyo Studio", MB_OKCANCEL | MB_ICONQUESTION) == IDOK) {
            enqueue(L"preset default");
            enqueue(L"focus 197", TAG_REFRESH_AFTER);
            mark_changed();
        }
    } else if (id == L"updates") { update_check(true); set_msg(L"Checking GitHub for a newer release\x2026"); }
    else if (id == L"openprofiles") ShellExecuteW(g_wnd, L"open", profile_dir().c_str(), NULL, NULL, SW_SHOWNORMAL);
    else if (id == L"terms") { g_terms_open = true; g_terms_scroll = 0; }
    else if (id == L"terms:ok") {
        reg_put(L"TermsAccepted", (DWORD)g_terms_version);
        g_terms_open = false;
        if (!g_cap_run) preview_start();
    } else if (id == L"terms:quit") {
        if (reg_get(L"TermsAccepted", 0) >= (DWORD)g_terms_version) g_terms_open = false;
        else DestroyWindow(g_wnd);
    }
    InvalidateRect(g_wnd, NULL, FALSE);
}

static void flip_switch(const std::wstring &id) {
    if (switch_x(id) || fx_switch(id)) {}
    else if (id == L"mirror") { g_mirror = !g_mirror; reg_put(L"Mirror", g_mirror); }
    else if (id == L"updatedaily") {
        g_update_daily = !g_update_daily;
        reg_put(L"UpdateDaily", g_update_daily);
        if (g_update_daily) update_check(false);
    } else if (id == L"tray") {
        g_tray = !g_tray;
        reg_put(L"TrayIcon", g_tray);
        tray_apply(g_tray);
        set_msg(g_tray ? L"Tray icon on." : L"Tray icon off.");
    } else if (id == L"startup") {
        if (startup_set(!g_startup)) { g_startup = startup_get(); set_msg(g_startup ? L"Kiyo Studio starts with Windows." : L"Kiyo Studio no longer starts with Windows."); }
        else set_msg(L"Could not change the startup setting.", true);
    }
}
static void click(POINT p) {
    for (size_t i = g_hits.size(); i-- > 0;) {
        Hit &h = g_hits[i];
        if (!PtInRect(&h.r, p)) continue;
        switch (h.kind) {
        case H_TAB: g_tab = h.id; g_scroll = 0; break;
        case H_SUB: (g_tab == L"CAMERA" ? g_sub_cam : g_tab == L"STYLE" ? g_sub_style : g_sub_fx) = h.id; g_scroll = 0; break;
        case H_TOGGLE: set_control(h.ctl, _wtol(h.id.c_str())); flush_pending(); KillTimer(g_wnd, TIMER_DEBOUNCE);
            enqueue(L"show --json", TAG_SHOW); break;
        case H_SLIDER: g_drag = (int)i; g_drag_ctl = h.ctl; SetCapture(g_wnd); slider_at(h, p.x); break;
        case H_BUTTON: button(h.id); break;
        case H_CAM: {
            int idx = _wtoi(h.id.c_str());
            g_pick = idx;
            reg_put(L"Camera", (DWORD)idx);
            enqueue(L"show --json", TAG_SHOW);
            set_msg(L"Controls now drive camera " + h.id + L".");
            break;
        }
        case H_SWITCH: flip_switch(h.id); break;
        case H_PROFILE: profile_menu(); break;
        }
        InvalidateRect(g_wnd, NULL, FALSE);
        return;
    }
}

/* kiyostudio:// links, as on the Mac: open, mirror/on|off|toggle, profile/<name>, nudge, straight.
   camera/off|on|toggle (privacy). blur needs a segmentation model, which is not admitted (docs/PARITY.md). */
static void open_link(std::wstring u) {
    const std::wstring pre = L"kiyostudio://";
    if (_wcsnicmp(u.c_str(), pre.c_str(), pre.size())) return;
    u = u.substr(pre.size());
    while (!u.empty() && (u.back() == L'/' || u.back() == L'"')) u.pop_back();
    std::wstring a = u.substr(0, u.find(L'/')), b = u.find(L'/') == std::wstring::npos ? L"" : u.substr(u.find(L'/') + 1);
    for (size_t i; (i = b.find(L"%20")) != std::wstring::npos;) b.replace(i, 3, L" ");
    if (a == L"open" || a.empty()) window_show();
    else if (a == L"mirror") { g_mirror = b == L"on" ? true : b == L"off" ? false : !g_mirror; reg_put(L"Mirror", g_mirror); }
    else if (a == L"nudge") nudge();
    else if (a == L"camera") enqueue(L"privacy " + std::wstring(b == L"off" ? L"on" : b == L"on" ? L"off" : L"toggle") + L" --via link");
    else if (a == L"straight") button(L"straight");
    else if (a == L"profile" && !b.empty()) {
        if (GetFileAttributesW(profile_file(b).c_str()) == INVALID_FILE_ATTRIBUTES) { set_msg(L"No profile named " + b + L".", true); return; }
        g_profile = b;
        enqueue(L"load " + quoted(profile_file(b)), TAG_REFRESH_AFTER);
        g_unsaved = false;
        set_msg(L"Loading profile " + b + L"\x2026");
    } else set_msg(L"Kiyo Studio does not know the link kiyostudio://" + u + L".", true);
    InvalidateRect(g_wnd, NULL, FALSE);
}
/* the per-user link registration (HKCU, no admin): points kiyostudio:// at this exe */
static void link_register(const std::wstring &exe) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\kiyostudio", 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) != ERROR_SUCCESS) return;
    const wchar_t *desc = L"URL:Kiyo Studio link";
    RegSetValueExW(k, NULL, 0, REG_SZ, (const BYTE *)desc, (DWORD)((wcslen(desc) + 1) * 2));
    RegSetValueExW(k, L"URL Protocol", 0, REG_SZ, (const BYTE *)L"", 2);
    RegCloseKey(k);
    std::wstring c = L"\"" + exe + L"\" \"%1\"";
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\kiyostudio\\shell\\open\\command", 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) != ERROR_SUCCESS) return;
    RegSetValueExW(k, NULL, 0, REG_SZ, (const BYTE *)c.c_str(), (DWORD)((c.size() + 1) * 2));
    RegCloseKey(k);
}

/* Shift+right-click on the tray icon: every option (the 0.5 menu) */
static void tray_full_menu(HWND w) {
    HMENU mn = CreatePopupMenu();
    AppendMenuW(mn, MF_STRING, 1, L"Open Kiyo Studio");
    AppendMenuW(mn, MF_SEPARATOR, 0, NULL);
    AppendMenuW(mn, MF_STRING | (g_mirror ? MF_CHECKED : 0), 3, L"Mirror preview");
    AppendMenuW(mn, MF_STRING | (fx_changed() || g_light || g_overlay ? 0 : MF_GRAYED), 4, L"No effects");
    AppendMenuW(mn, MF_STRING, 6, L"Nudge");
    AppendMenuW(mn, MF_STRING | (g_privacy ? MF_CHECKED : 0), 7, L"Camera off (Ctrl+Alt+K)");
    bool cam = !g_ctl.empty() && !g_paused;
    AppendMenuW(mn, MF_STRING | (cam ? 0 : MF_GRAYED), 5, L"Straight lens (197)");
    HMENU zm = CreatePopupMenu();
    Ctl *z = ctl("zoom-abs");
    const int zs[] = {100, 110, 120, 140};
    for (int i = 0; i < 4; i++) {
        wchar_t b[16];
        swprintf(b, 16, L"%.1f\x00D7", zs[i] / 100.0);
        bool ok = z && zs[i] >= z->min && zs[i] <= z->max;
        AppendMenuW(zm, MF_STRING | (ok ? 0 : MF_GRAYED) | (z && z->value == zs[i] ? MF_CHECKED : 0), 10 + i, b);
    }
    AppendMenuW(mn, MF_POPUP | (z ? 0 : MF_GRAYED), (UINT_PTR)zm, L"Zoom");
    AppendMenuW(mn, MF_SEPARATOR, 0, NULL);
    AppendMenuW(mn, MF_STRING, 2, L"Quit");
    POINT p;
    GetCursorPos(&p);
    SetForegroundWindow(w);
    int c = TrackPopupMenu(mn, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, p.x, p.y, 0, w, NULL);
    DestroyMenu(mn);
    PostMessageW(w, WM_NULL, 0, 0);
    if (c == 1) window_show();
    else if (c == 2) DestroyWindow(w);
    else if (c == 3) { g_mirror = !g_mirror; reg_put(L"Mirror", g_mirror); }
    else if (c == 4) button(L"fx:reset");
    else if (c == 5) button(L"straight");
    else if (c == 6) nudge();
    else if (c == 7) enqueue(L"privacy toggle --via tray");
    else if (c >= 10 && c <= 13) button(L"zoom:" + std::to_wstring(zs[c - 10]));
    InvalidateRect(w, NULL, FALSE);
}

/* ---------- window ---------- */
static LRESULT CALLBACK wndproc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (g_taskbar_created && m == g_taskbar_created) { /* explorer restarted: put the icon back */
        g_tray_added = false;
        tray_apply(g_tray);
        return 0;
    }
    switch (m) {
    case WM_CREATE: g_wnd = w; return 0;
    case WM_APP_REOPEN: window_show(); return 0;
    case WM_APP_UNINSTALL: window_show(); inst_button(L"inst:all"); return 0;
    case WM_APP_TRAY:
        if (LOWORD(lp) == WM_LBUTTONUP) {
            if (g_tray_dbl) g_tray_dbl = false;
            else SetTimer(w, TIMER_TRAYCLICK, GetDoubleClickTime(), NULL);
        } else if (LOWORD(lp) == WM_LBUTTONDBLCLK) {
            KillTimer(w, TIMER_TRAYCLICK);
            g_tray_dbl = true;
            mini_close();
            window_show();
        } else if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU) {
            KillTimer(w, TIMER_TRAYCLICK);
            mini_close();
            if (GetKeyState(VK_SHIFT) < 0) tray_full_menu(w);
            else tray_fav_menu(w);
            InvalidateRect(w, NULL, FALSE);
        }
        return 0;
    case WM_CLOSE:
        if (g_tray_added) { window_hide(); return 0; } /* the tray icon reopens it */
        DestroyWindow(w);
        return 0;
    case WM_DPICHANGED: {
        g_scale = HIWORD(wp) / 96.0;
        make_fonts();
        RECT *r = (RECT *)lp;
        SetWindowPos(w, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        mm->ptMinTrackSize = {S(1000), S(660)};
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC d = BeginPaint(w, &ps);
        RECT c;
        GetClientRect(w, &c);
        HDC md = CreateCompatibleDC(d);
        HBITMAP bm = CreateCompatibleBitmap(d, c.right, c.bottom);
        HGDIOBJ ob = SelectObject(md, bm);
        paint(md, c);
        BitBlt(d, 0, 0, c.right, c.bottom, md, 0, 0, SRCCOPY);
        SelectObject(md, ob);
        DeleteObject(bm);
        DeleteDC(md);
        EndPaint(w, &ps);
        g_frame_posted = false;
        return 0;
    }
    case WM_APP_FRAME:
    case WM_APP_PREVIEW:
        InvalidateRect(w, NULL, FALSE);
        if (g_mini) InvalidateRect(g_mini, NULL, FALSE);
        return 0;
    case WM_APP_MINICLOSE: mini_close(); return 0;
    case WM_APP_LINE: {
        std::wstring *s = (std::wstring *)lp;
        set_msg(*s, wp != 0);
        delete s;
        return 0;
    }
    case WM_APP_LIST: {
        std::string *s = (std::string *)lp;
        g_cams.clear();
        const char *p = s->c_str();
        while (*p) {
            int idx;
            char usb[16], name[256] = "";
            if (sscanf(p, " %d %15s %255[^\r\n]", &idx, usb, name) >= 2) g_cams.push_back({idx, widen(usb), widen(name)});
            const char *nl = strchr(p, '\n');
            if (!nl) break;
            p = nl + 1;
        }
        delete s;
        InvalidateRect(w, NULL, FALSE);
        return 0;
    }
    case WM_APP_SHOW: {
        std::string *s = (std::string *)lp;
        std::vector<Ctl> c;
        std::string cam, vid, pid;
        g_show_done = true;
        if (wp == 0 && parse_show(*s, c, cam, vid, pid)) {
            g_ctl = c;
            std::wstring usb = widen(vid + ":" + pid);
            g_camname = widen(cam);
            if (g_camname == L"USB Video Device" && vid == "1532") g_camname = L"Razer Kiyo";
            bool moved = usb != g_usb;
            g_usb = usb;
            g_show_ok = true;
            if (g_msg == L"Starting\x2026" || g_msg == L"Reading the camera\x2026") set_msg(L"Ready: " + g_camname + L" (" + g_usb + L"), " + std::to_wstring(c.size()) + L" controls.");
            if (moved && !g_terms_open && !g_paused) preview_start();
        } else {
            g_ctl.clear();
            g_camname.clear();
            std::string e = *s;
            while (!e.empty() && (e.back() == '\n' || e.back() == '\r')) e.pop_back();
            set_msg(widen(e.empty() ? "kiyoctl show failed" : e), true);
            if (!g_terms_open && !g_paused && !g_cap_run) preview_start();
        }
        delete s;
        InvalidateRect(w, NULL, FALSE);
        return 0;
    }
    case WM_APP_JOBDONE: {
        int flags = (int)lp;
        if (flags & 1) {
            g_paused = false;
            set_msg(wp == 0 ? L"Done: " + g_msg : g_msg, wp != 0);
            preview_start();
        }
        if (flags & 2) enqueue(L"show --json", TAG_SHOW);
        InvalidateRect(w, NULL, FALSE);
        return 0;
    }
    case WM_HOTKEY:
        if (wp == 1) enqueue(L"privacy toggle --via hotkey");
        if (wp == 2) gamer_switch(L"gamer");
        return 0;
    case WM_APP_GAMER:
        gamer_ended(wp);
        return 0;
    case WM_ENDSESSION:
        if (wp) gamer_quit(); /* sign-out or shutdown: put every app back before Windows ends us */
        return 0;
    case WM_APP_X:
        x_msg(wp, lp);
        return 0;
    case WM_TIMER:
        if (wp == TIMER_X) { x_tick(); return 0; }
        if (gamer_timer(wp)) return 0;
        if (wp == TIMER_TRAYCLICK) { KillTimer(w, TIMER_TRAYCLICK); mini_open(); return 0; }
        if (wp == TIMER_DEBOUNCE) { KillTimer(w, TIMER_DEBOUNCE); flush_pending(); }
        if (wp == TIMER_SHAKE) {
            if (GetTickCount64() >= g_shake_until) KillTimer(w, TIMER_SHAKE);
            InvalidateRect(w, NULL, FALSE);
        }
        return 0;
    case WM_APP_UPDATE:
        if (wp == 1) {
            set_msg(L"Kiyo Studio " + g_latest + L" is out (you have v" BUNDLE_VERSION L"). Opening the releases page.");
            if (lp) ShellExecuteW(w, L"open", L"https://github.com/maumoya/Kiyo-Studio-WIN/releases/latest", NULL, NULL, SW_SHOWNORMAL);
            else set_msg(L"Kiyo Studio " + g_latest + L" is out (you have v" BUNDLE_VERSION L"): APP > CHECK FOR UPDATES opens it.");
        } else if (lp) set_msg(wp == 0 ? L"You have the newest release (v" BUNDLE_VERSION L")." : L"Could not reach GitHub to check for updates.", wp != 0);
        InvalidateRect(w, NULL, FALSE);
        return 0;
    case WM_COPYDATA: {
        const COPYDATASTRUCT *cd = (const COPYDATASTRUCT *)lp;
        if (cd && cd->dwData == 0x4B59 && cd->cbData >= sizeof(wchar_t))
            open_link(std::wstring((const wchar_t *)cd->lpData, cd->cbData / sizeof(wchar_t) - 1));
        return TRUE;
    }
    case WM_MOUSEMOVE: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        g_mouse = p;
        if (g_drag >= 0 && (size_t)g_drag < g_hits.size()) {
            Hit h = g_hits[(size_t)g_drag];
            slider_at(h, p.x);
            for (size_t i = 0; i < g_hits.size(); i++) if (g_hits[i].kind == H_SLIDER && g_hits[i].ctl == h.ctl) g_drag = (int)i;
        }
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, w, 0};
        TrackMouseEvent(&t);
        InvalidateRect(w, NULL, FALSE);
        return 0;
    }
    case WM_MOUSELEAVE: g_mouse = {-1, -1}; InvalidateRect(w, NULL, FALSE); return 0;
    case WM_LBUTTONDOWN: click({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}); return 0;
    case WM_RBUTTONUP: if (!g_terms_open) pin_menu_at(w, {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}); return 0;
    case WM_LBUTTONUP:
        if (g_drag >= 0) { g_drag = -1; g_drag_ctl.clear(); ReleaseCapture(); InvalidateRect(w, NULL, FALSE); }
        return 0;
    case WM_MOUSEWHEEL: {
        int dz = GET_WHEEL_DELTA_WPARAM(wp);
        if (g_terms_open) g_terms_scroll -= dz * S(40) / WHEEL_DELTA;
        else {
            g_scroll -= dz * S(40) / WHEEL_DELTA;
            if (g_scroll > g_scroll_max) g_scroll = g_scroll_max;
            if (g_scroll < 0) g_scroll = 0;
        }
        InvalidateRect(w, NULL, FALSE);
        return 0;
    }
    case WM_DESTROY:
        mini_close();
        tray_apply(false);
        g_quit = true;
        g_jcv.notify_all();
        x_quit();
        preview_stop();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

static void load_terms() {
    HRSRC r = FindResourceW(g_inst, MAKEINTRESOURCEW(IDR_TERMS), MAKEINTRESOURCEW(10) /* RT_RCDATA */);
    if (!r) { g_terms = L"TERMS.md is missing from this build."; return; }
    HGLOBAL h = LoadResource(g_inst, r);
    std::string s((const char *)LockResource(h), SizeofResource(g_inst, r));
    /* plain text: drop markdown marks */
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\r') continue;
        if ((i == 0 || s[i - 1] == '\n') && s[i] == '#') { while (i < s.size() && (s[i] == '#' || s[i] == ' ')) i++; i--; continue; }
        if (s[i] == '*' || s[i] == '`') continue;
        o += s[i];
    }
    const char *v = strstr(o.c_str(), "Terms version ");
    if (v) g_terms_version = atoi(v + 14);
    g_terms = widen(o);
    for (size_t i = 0; (i = g_terms.find(L'\n', i)) != std::wstring::npos; i += 2) g_terms.replace(i, 1, L"\r\n");
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmd, int show) {
    g_inst = inst;
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(NULL, path, MAX_PATH);
    g_dir = path;
    g_dir = g_dir.substr(0, g_dir.find_last_of(L'\\'));
    load_terms();
    if (cmd && wcsstr(cmd, L"--version")) {
        /* a windows program has no console: write the version to a file for CI and scripts */
        FILE *f = _wfopen((g_dir + L"\\kiyo-studio.version").c_str(), L"w");
        if (f) { fwprintf(f, L"%ls terms %d\n", APP_VERSION, g_terms_version); fclose(f); }
        return g_terms.find(L"Terms version") != std::wstring::npos ? 0 : 1;
    }
    /* --register: list this copy in Installed apps and Start, then exit (scripts and test.ps1; a normal start does it too) */
    if (cmd && wcsstr(cmd, L"--register")) { app_register(path); return 0; }
    bool uninstall = cmd && wcsstr(cmd, L"--uninstall");
    /* one Kiyo Studio at a time: a second launch shows the first one's window, even when its tray icon is off */
    HANDLE one = CreateMutexW(NULL, TRUE, L"Local\\KiyoStudioOneInstance");
    if (one && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND o = FindWindowW(L"KiyoStudio", NULL);
        if (o) {
            DWORD pid = 0;
            GetWindowThreadProcessId(o, &pid);
            AllowSetForegroundWindow(pid);
            const wchar_t *lk = cmd ? wcsstr(cmd, L"kiyostudio://") : NULL;
            if (uninstall) PostMessageW(o, WM_APP_UNINSTALL, 0, 0);
            else if (lk) {
                std::wstring s = lk;
                COPYDATASTRUCT cd = {0x4B59, (DWORD)((s.size() + 1) * sizeof(wchar_t)), (PVOID)s.c_str()};
                DWORD_PTR r = 0;
                SendMessageTimeoutW(o, WM_COPYDATA, 0, (LPARAM)&cd, SMTO_ABORTIFHUNG, 3000, &r);
            } else PostMessageW(o, WM_APP_REOPEN, 0, 0);
        }
        return 0;
    }
    bool background = cmd && wcsstr(cmd, L"--background");
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    g_tray = reg_get(L"TrayIcon", 1) != 0;
    g_startup = startup_get();
    g_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    g_mirror = reg_get(L"Mirror", 1) != 0;
    g_fast = reg_get(L"Quality", 0) == 1;
    g_update_daily = reg_get(L"UpdateDaily", 1) != 0;
    link_register(path);
    app_register(path);
    fx_load();
    x_load();
    DWORD cam = reg_get(L"Camera", 0xFFFFFFFF);
    g_pick = cam == 0xFFFFFFFF ? -1 : (int)cam;
    scan_profiles();

    WNDCLASSW wc = {};
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);
    wc.lpszClassName = L"KiyoStudio";
    RegisterClassW(&wc);
    HDC sd = GetDC(NULL);
    g_scale = GetDeviceCaps(sd, LOGPIXELSX) / 96.0;
    ReleaseDC(NULL, sd);
    make_fonts();
    HWND w = CreateWindowExW(0, wc.lpszClassName, L"Kiyo Studio", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, S(1320), S(820), NULL, NULL, inst, NULL);
    if (!w) return 1;
    /* the small icon (title bar, Alt+Tab) drawn from its own 16/20/24 px image, not shrunk from the big one */
    SendMessageW(w, WM_SETICON, ICON_SMALL, (LPARAM)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    UINT dpi = GetDpiForWindow(w);
    if (dpi && dpi / 96.0 != g_scale) {
        g_scale = dpi / 96.0;
        make_fonts();
        SetWindowPos(w, NULL, 0, 0, S(1320), S(820), SWP_NOMOVE | SWP_NOZORDER);
    }
    BOOL dark = TRUE; /* DWMWA_USE_IMMERSIVE_DARK_MODE = 20; set through the documented attribute when dwmapi is present */
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (dwm) {
        typedef HRESULT(WINAPI * SetAttr)(HWND, DWORD, LPCVOID, DWORD);
        SetAttr set = (SetAttr)(void *)GetProcAddress(dwm, "DwmSetWindowAttribute");
        if (set) set(w, 20, &dark, sizeof dark);
    }
    tray_apply(g_tray);
    /* --background (the startup entry): stay in the tray; with the icon off, start minimized on the taskbar */
    if (background) ShowWindow(w, g_tray_added ? SW_HIDE : SW_SHOWMINNOACTIVE);
    else ShowWindow(w, show);
    UpdateWindow(w);

    g_worker = std::thread(worker_loop);
    {
        std::string v;
        if (run_kiyoctl(L"--version", v, false) == 0) {
            while (!v.empty() && (v.back() == '\n' || v.back() == '\r')) v.pop_back();
            g_kiyoctl_version = widen(v);
        }
    }
    g_terms_open = reg_get(L"TermsAccepted", 0) < (DWORD)g_terms_version;
    refresh();
    if (g_update_daily) { /* once a day */
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        DWORD day = (DWORD)((((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime) / 864000000000ULL);
        if (reg_get(L"UpdateDay", 0) != day) { reg_put(L"UpdateDay", day); update_check(false); }
    }
    if (const wchar_t *lk = cmd ? wcsstr(cmd, L"kiyostudio://") : NULL) open_link(lk);
    if (!g_terms_open) set_msg(L"Reading the camera\x2026");
    else set_msg(L"Read and accept the terms to start.");
    x_start();
    if (uninstall) PostMessageW(w, WM_APP_UNINSTALL, 0, 0);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    g_quit = true;
    g_jcv.notify_all();
    if (g_worker.joinable()) g_worker.detach(); /* a running kiyoctl straight may take a minute; it ends on its own */
    if (dwm) FreeLibrary(dwm);
    return 0;
}
