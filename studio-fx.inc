/* Kiyo Studio for Windows: the effects engine in the app (fx.h). The state, the frame hook and the ML pass live
   here; the panels (SCREEN additions, STYLE, CHECK) are in studio-fx-ui.inc. Everything runs on this PC: frames
   are never saved or sent. */
#include "fx.h"
#include "check.h"

static FxEngine *g_fxe = nullptr;      /* made in x_start */
static std::mutex g_fxsmx;             /* guards g_fxs: the UI writes, the capture and ML threads copy */
static FxSettings g_fxs;
static bool g_fx_detect = false;       /* STYLE's Detection switch: masks, looks, gestures and analysis */
/* g_fx_on, g_fx_ml: in studio-x0.inc, which the capture hook reads first */
static std::atomic<int> g_mp_bits{-1}; /* what mp_init loaded (MP_* bits); -1 = not tried yet */
static std::wstring g_sub_style = L"MASKS";

/* The settings the engine gets: STYLE's effects only while Detection is on, as on the Mac. */
static FxSettings fxs_eff() {
    FxSettings s;
    bool det;
    {
        std::lock_guard<std::mutex> l(g_fxsmx);
        s = g_fxs;
        det = g_fx_detect;
    }
    if (!det) {
        s.skin = s.character = s.tone = s.hair = s.outfit = "none";
        s.skinView = "off";
        s.skinMetrics = s.hearts = s.thumbs = s.peace = s.rock = s.tears = s.wave = s.clap = s.confetti = false;
    }
    s.debug = false;
    return s;
}
static bool fxs_needs_ml(const FxSettings &s) { return s.needMask() || s.needFace() || s.needHands(); }
/* After any change: tells the capture and ML threads whether the engine has work. */
static void fx_refresh() {
    FxSettings s = fxs_eff();
    g_fx_ml = fxs_needs_ml(s);
    g_fx_on = g_fx_ml || s.bg != "none";
}

/* Capture thread, g_fmx held, after follow me's crop: the engine draws into the frame, so the preview and the
   virtual camera both get it. With nothing on it only runs the NUDGE shake and confetti (well under 1 ms). */
/* KIYO_PERF=1 in the environment: once every 2 s, appends the capture fps, the engine's ms a frame and the ML
   pass's ms to %TEMP%\kiyo-perf.txt (numbers only, never pictures). Off by default. */
static const bool g_perf = _wgetenv(L"KIYO_PERF") != nullptr;
static std::atomic<int> g_perf_ml_us{0};
static std::atomic<int> g_perf_masks{0}; /* KIYO_PERF: new blur masks since the last note */
static double perf_ms(LARGE_INTEGER a, LARGE_INTEGER b) {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return (double)(b.QuadPart - a.QuadPart) * 1000.0 / (double)f.QuadPart;
}
static void perf_note(double fx_ms) {
    static double sum = 0;
    static int n = 0;
    static ULONGLONG t0 = 0;
    sum += fx_ms;
    n++;
    ULONGLONG now = GetTickCount64();
    if (!t0) t0 = now;
    if (now - t0 < 2000) return;
    wchar_t *tmp = _wgetenv(L"TEMP");
    std::wstring path = std::wstring(tmp ? tmp : L".") + L"\\kiyo-perf.txt";
    FILE *fp = _wfopen(path.c_str(), L"a");
    if (fp) {
        fprintf(fp, "fps=%.1f fx_ms=%.2f ml_ms=%.1f mask_hz=%.1f rd=%.2f lk=%.2f cp=%.2f vc=%.2f fx_on=%d ml_on=%d %dx%d\n", g_fps,
                sum / n, g_perf_ml_us / 1000.0, g_perf_masks.exchange(0) * 1000.0 / (double)(now - t0), g_perf_rd / n, g_perf_lk / n, g_perf_cp / n, g_perf_vc / n,
                (int)g_fx_on, (int)g_fx_ml, g_fw, g_fh);
        fclose(fp);
    }
    sum = 0;
    n = 0;
    t0 = now;
    g_perf_rd = g_perf_lk = g_perf_cp = g_perf_vc = 0;
}
static void fx_post() {
    LARGE_INTEGER a = {}, b = {};
    if (g_perf) QueryPerformanceCounter(&a);
    if (g_fxe && g_fw > 0 && g_fh > 0 && g_frame.size() >= (size_t)g_fw * g_fh * 4) {
        FxSettings s = fxs_eff();
        fxe_render(g_fxe, g_frame.data(), g_fw, g_fh, s, g_crop);
    }
    if (g_perf) {
        QueryPerformanceCounter(&b);
        perf_note(perf_ms(a, b));
    }
    if (g_fw > 0 && g_fh > 0) check_feed(g_frame.data(), g_fw, g_fh);
}

static std::wstring fx_models_dir() {
    wchar_t b[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, b, MAX_PATH);
    std::wstring d(b, n);
    size_t s = d.find_last_of(L"\\/");
    return (s == std::wstring::npos ? std::wstring(L".") : d.substr(0, s)) + L"\\models";
}

/* ML thread: one pass of the MediaPipe models the effects need, on the downscaled full frame. */
static void fx_ml_pass(const std::vector<BYTE> &buf, int w, int h) {
    if (!g_fxe) return;
    FxSettings s = fxs_eff();
    if (!fxs_needs_ml(s)) return;
    if (g_mp_bits < 0) g_mp_bits = mp_init(fx_models_dir().c_str());
    static FxMl ml; /* big (the 256x256 mask); only this thread uses it */
    LARGE_INTEGER pa = {}, pb = {};
    QueryPerformanceCounter(&pa);
    ULONGLONG now = GetTickCount64();
    ml.at_face = ml.at_hands = ml.at_mask = 0;
    ml.nhands = 0;
    if (s.needFace() && mp_face(buf.data(), w, h, &ml.face) > 0) ml.at_face = now;
    if (s.needHands()) {
        int n = mp_hands(buf.data(), w, h, ml.hands, 2);
        if (n > 0) { ml.nhands = n; ml.at_hands = now; }
    }
    if (s.needMask() && mp_mask(buf.data(), w, h, ml.mask) > 0) { ml.at_mask = now; g_perf_masks++; }
    fxe_ml(g_fxe, s, ml);
    QueryPerformanceCounter(&pb);
    g_perf_ml_us = (int)(perf_ms(pa, pb) * 1000.0);
}

static void fxx_load();
static void fxx_save_all();
static void fx_chips(std::vector<std::pair<std::wstring, std::wstring>> &chips);
