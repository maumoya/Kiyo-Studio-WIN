/* test_mp models-dir in.png out.png: runs the face mesh, hands and person mask on one picture, prints what it
 * found and the times, and writes the picture with the mask tinted and the points drawn. Uses WIC (in-box). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincodec.h>
#include <stdio.h>
#include <vector>
#include "mp.h"
#include "ml.h"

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

static bool save_png(const wchar_t *p, const std::vector<unsigned char> &px, int w, int h) {
    IWICImagingFactory *f = nullptr;
    IWICStream *s = nullptr;
    IWICBitmapEncoder *e = nullptr;
    IWICBitmapFrameEncode *fr = nullptr;
    bool ok = false;
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
        SUCCEEDED(f->CreateStream(&s)) && SUCCEEDED(s->InitializeFromFilename(p, GENERIC_WRITE)) &&
        SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &e)) && SUCCEEDED(e->Initialize(s, WICBitmapEncoderNoCache)) &&
        SUCCEEDED(e->CreateNewFrame(&fr, nullptr)) && SUCCEEDED(fr->Initialize(nullptr)) && SUCCEEDED(fr->SetSize(w, h)) &&
        SUCCEEDED(fr->SetPixelFormat(&fmt)) &&
        SUCCEEDED(fr->WritePixels(h, (UINT)w * 4, (UINT)px.size(), (BYTE *)px.data())) && SUCCEEDED(fr->Commit()) &&
        SUCCEEDED(e->Commit()))
        ok = true;
    if (fr) fr->Release();
    if (e) e->Release();
    if (s) s->Release();
    if (f) f->Release();
    return ok;
}

static void dot(std::vector<unsigned char> &px, int w, int h, float x, float y, int r, unsigned c) {
    int cx = (int)(x * w), cy = (int)(y * h);
    for (int j = -r; j <= r; j++)
        for (int i = -r; i <= r; i++) {
            int xx = cx + i, yy = cy + j;
            if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
            unsigned char *p = &px[((size_t)yy * w + xx) * 4];
            p[0] = (unsigned char)(c & 255); p[1] = (unsigned char)((c >> 8) & 255); p[2] = (unsigned char)((c >> 16) & 255);
        }
}

int wmain(int argc, wchar_t **argv) {
    if (argc != 4) { fwprintf(stderr, L"usage: test_mp models-dir in.png out.png\n"); return 2; }
    ml_thread_init();
    int bits = mp_init(argv[1]);
    wprintf(L"loaded bits %d %s\n", bits, mp_why());
    std::vector<unsigned char> px;
    int w = 0, h = 0;
    if (!load_png(argv[2], px, w, h)) { wprintf(L"cannot read %s\n", argv[2]); return 1; }
    wprintf(L"picture %dx%d\n", w, h);
    MpFace face{};
    MpHand hands[2]{};
    static unsigned char mask[MP_MASK * MP_MASK];
    int nf = 0, nh = 0, nm = 0;
    for (int k = 0; k < 12; k++) {  // warm up, then the last pass is timed
        char only[16] = "";
        GetEnvironmentVariableA("MP_ONLY", only, sizeof only);
        if (!only[0] || only[0] == 'f') nf = mp_face(px.data(), w, h, &face);
        if (!only[0] || only[0] == 'h') nh = mp_hands(px.data(), w, h, hands, 2);
        if (!only[0] || only[0] == 'm') nm = mp_mask(px.data(), w, h, mask);
    }
    float tf, th, tm;
    mp_times(&tf, &th, &tm);
    wprintf(L"face %d (%.1f ms) hands %d (%.1f ms) mask %d (%.1f ms)\n", nf, tf, nh, th, nm, tm);
    if (nm > 0) {
        int on = 0;
        for (int i = 0; i < MP_MASK * MP_MASK; i++) on += mask[i] > 127;
        wprintf(L"mask person share %.2f\n", on / float(MP_MASK * MP_MASK));
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                unsigned char m = mask[(y * MP_MASK / h) * MP_MASK + x * MP_MASK / w];
                unsigned char *p = &px[((size_t)y * w + x) * 4];
                if (m < 128) { p[0] = (unsigned char)(p[0] / 3); p[1] = (unsigned char)(p[1] / 3); p[2] = (unsigned char)(p[2] / 3 + 60); }
            }
    }
    if (nf > 0) {
        wprintf(L"face score %.2f nose(1) %.3f,%.3f eyes(33,263) %.3f,%.3f %.3f,%.3f\n", face.score, face.p[1].x, face.p[1].y,
                face.p[33].x, face.p[33].y, face.p[263].x, face.p[263].y);
        for (int i = 0; i < 468; i++) dot(px, w, h, face.p[i].x, face.p[i].y, 1, 0x00ff00);
    }
    for (int k = 0; k < nh; k++) {
        wprintf(L"hand %d score %.2f right %.2f wrist %.3f,%.3f index tip %.3f,%.3f\n", k, hands[k].score, hands[k].right,
                hands[k].p[0].x, hands[k].p[0].y, hands[k].p[8].x, hands[k].p[8].y);
        for (int i = 0; i < 21; i++) dot(px, w, h, hands[k].p[i].x, hands[k].p[i].y, 3, 0xffcc00);
    }
    if (!save_png(argv[3], px, w, h)) { wprintf(L"cannot write %s\n", argv[3]); return 1; }
    return 0;
}
