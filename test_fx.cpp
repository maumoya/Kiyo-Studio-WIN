/* test_fx models-dir in.png out-dir: runs the face mesh, hands and person mask on one picture, then renders every
 * engine effect (backgrounds and scenes, eye contact, skins, gestures, tears, skin metrics) into out-dir as
 * fx-<name>.png and prints the ms per frame. Nothing is sent anywhere. */
#include "fx-int.h"
#include <wincodec.h>
#include <stdio.h>
#include <functional>
#include <utility>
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

static double now_ms() {
    static LARGE_INTEGER fq = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return q; }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return c.QuadPart * 1000.0 / fq.QuadPart;
}


struct Case { std::string name; std::function<void(FxSettings &)> set; const char *fire; int frames; };

int wmain(int argc, wchar_t **argv) {
    if (argc != 4) { fwprintf(stderr, L"usage: test_fx models-dir in.png out-dir\n"); return 2; }
    ml_thread_init();
    int bits = mp_init(argv[1]);
    wprintf(L"loaded bits %d %s\n", bits, mp_why());
    std::vector<unsigned char> src;
    int sw = 0, sh = 0;
    if (!load_png(argv[2], src, sw, sh)) { wprintf(L"cannot read %s\n", argv[2]); return 1; }
    int w = 1280, h = (int)std::lround(sh * 1280.0 / sw);
    std::vector<unsigned char> px((size_t)w * h * 4);
    fx_scale(src.data(), sw, sh, px.data(), w, h);
    for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;

    static FxMl ml{};
    int nf = mp_face(px.data(), w, h, &ml.face);
    int nh = mp_hands(px.data(), w, h, ml.hands, 2);
    int nm = mp_mask(px.data(), w, h, ml.mask);
    ml.nhands = nh > 0 ? nh : 0;
    wprintf(L"face %d hands %d mask %d\n", nf, nh, nm);
    if (nf <= 0 || nm <= 0) return 1;
    const double crop[4] = {0, 0, 1, 1};
    float fx = 0, fy = 0;
    for (auto &p : ml.face.p) { fx += p.x; fy += p.y; }
    fx /= 468; fy /= 468;
    /* Eye contact only moves pixels inside two small ellipses around the eyes, so its yardstick is the face, not the
     * frame: a small or smiling face can pass the effect with well under 0.05% of a 1280-wide frame changed. */
    const double eyeUnit = fx_face_from_mesh(ml.face, w, h, crop).unit();

    std::vector<Case> cases;
    auto bgCase = [&](const char *bg, const char *scene) {
        cases.push_back({std::string("bg-") + bg + (scene ? std::string("-") + scene : ""), [bg, scene](FxSettings &s) { s.bg = bg; if (scene) s.scene = scene; }, nullptr, 3});
    };
    cases.push_back({"plain", [](FxSettings &) {}, nullptr, 3});
    bgCase("blur", nullptr);
    for (const char *sc : {"studio", "grid", "sunset", "office"}) bgCase("fixed", sc);
    for (const char *sc : {"aurora", "flow", "bokeh", "pulse"}) bgCase("dynamic", sc);
    cases.push_back({"eyes", [](FxSettings &s) { s.eyes = true; s.eyeStrength = 1; }, nullptr, 3});
    for (const char *sk : {"dog", "cat", "bunny", "shades", "crown"})
        cases.push_back({std::string("skin-") + sk, [sk](FxSettings &s) { s.skin = sk; }, nullptr, 3});
    for (const char *g : {"hearts", "thumbs", "peace", "rock", "wave", "clap", "confetti"})
        cases.push_back({std::string("gesture-") + g, [](FxSettings &) {}, g, 12});
    cases.push_back({"tears", [](FxSettings &) {}, "tears", 40});
    cases.push_back({"nudge", [](FxSettings &) {}, "nudge", 8});
    cases.push_back({"skinmetrics", [](FxSettings &s) { s.skinMetrics = true; }, nullptr, 31});
    cases.push_back({"combo", [](FxSettings &s) { s.bg = "blur"; s.skin = "crown"; s.eyes = true; }, "hearts", 12});

    std::vector<unsigned char> out(px.size());
    double worst = 0;
    std::string worstName;
    int fails = 0;
    for (auto &c : cases) {
        FxEngine *e = fxe_new();
        FxSettings s;
        c.set(s);
        ml.at_face = ml.at_mask = ml.at_hands = GetTickCount64();
        fxe_ml(e, s, ml);
        if (c.fire) {
            if (std::string(c.fire) == "nudge") fxe_confetti(e);
            else fxe_fire(e, c.fire, fx + 0.12f, fy);
        }
        double sum = 0, first = 0;
        for (int k = 0; k < c.frames; k++) {
            out = px;
            double a = now_ms();
            fxe_render(e, out.data(), w, h, s, crop);
            double d = now_ms() - a;
            if (k == 0) first = d; else sum += d;
            Sleep(30);
            ml.at_face = ml.at_mask = GetTickCount64();
            fxe_ml(e, s, ml);
        }
        double avg = c.frames > 1 ? sum / (c.frames - 1) : first;
        size_t diff = 0;
        for (size_t i = 0; i < px.size(); i += 4) diff += (px[i] != out[i] || px[i + 1] != out[i + 1] || px[i + 2] != out[i + 2]);
        double pct = 100.0 * diff / ((size_t)w * h);
        FxStatus st = fxe_status(e);
        bool changed = c.name == "plain" ? pct < 0.01 : pct > 0.05;
        if (c.name == "eyes") changed = (double)diff >= 0.02 * eyeUnit * eyeUnit;  /* 2% of one eye distance squared */
        if (c.name == "skinmetrics") {
            /* LOOK AGE rides on skin metrics: a fitted read-out must give a whole number of years in 1..90. */
            size_t at = st.skin.find(L"look age ");
            int years = at == std::wstring::npos ? -1 : _wtoi(st.skin.c_str() + at + 9);
            changed = !st.skin.empty() && years >= 1 && years <= 90;
        }
        if (!changed) fails++;
        if (avg > worst) { worst = avg; worstName = c.name; }
        wprintf(L"%-22S %s first %6.2f ms avg %6.2f ms changed %5.1f%% gesture %S %s\n", c.name.c_str(), changed ? L"ok  " : L"FAIL",
                first, avg, pct, st.gesture.c_str(), st.skin.c_str());
        std::wstring path = std::wstring(argv[3]) + L"\\fx-" + std::wstring(c.name.begin(), c.name.end()) + L".png";
        if (!save_png(path.c_str(), out, w, h)) wprintf(L"cannot write %s\n", path.c_str());
    }
    wprintf(L"worst avg %.2f ms (%S), %d fail\n", worst, worstName.c_str(), fails);
    return fails ? 1 : 0;
}
