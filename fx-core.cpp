/* fx-core.cpp: the shared pieces of the effects engine (see fx-int.h). */
#include "fx-int.h"
#include <mutex>

#pragma comment(lib, "gdiplus.lib")

static constexpr int MM = (int)MP_MASK;

P2 centroid(const std::vector<P2> &p) {
    if (p.empty()) return {};
    P2 s;
    for (auto &q : p) { s.x += q.x; s.y += q.y; }
    return {s.x / p.size(), s.y / p.size()};
}

P2 fx_point(const MpPt &p, int w, int h, const double crop[4]) {
    float xn = (float)((p.x - crop[0]) / crop[2]), yn = (float)((p.y - crop[1]) / crop[3]);
    return {xn * w, (1 - yn) * h};
}

/* The mesh points that stand in for Apple Vision's landmark regions. */
static const int EYE_R[] = {33, 7, 163, 144, 145, 153, 154, 155, 133, 173, 157, 158, 159, 160, 161, 246};
static const int EYE_L[] = {263, 249, 390, 373, 374, 380, 381, 382, 362, 398, 384, 385, 386, 387, 388, 466};
static const int BROW_R[] = {46, 53, 52, 65, 55, 70, 63, 105, 66, 107};
static const int BROW_L[] = {276, 283, 282, 295, 285, 300, 293, 334, 296, 336};
static const int LIPS_OUT[] = {61, 146, 91, 181, 84, 17, 314, 405, 321, 375, 291, 409, 270, 269, 267, 0, 37, 39, 40, 185};
static const int LIPS_IN[] = {78, 95, 88, 178, 87, 14, 317, 402, 318, 324, 308, 415, 310, 311, 312, 13, 82, 81, 80, 191};
static const int NOSE[] = {168, 6, 197, 195, 5, 4, 1, 19, 94, 2, 98, 97, 326, 327, 64, 294, 48, 278};
static const int JAW[] = {127, 234, 93, 132, 58, 172, 136, 150, 149, 176, 148, 152, 377, 400, 378, 379, 365, 397, 288, 361, 323, 454, 356};
static const int OVAL[] = {10, 338, 297, 332, 284, 251, 389, 356, 454, 323, 361, 288, 397, 365, 379, 378, 400, 377, 152, 148, 176,
                           149, 150, 136, 172, 58, 132, 93, 234, 127, 162, 21, 54, 103, 67, 109};

FxFace fx_face_from_mesh(const MpFace &m, int w, int h, const double crop[4]) {
    FxFace f;
    auto pts = [&](const int *ix, size_t n) {
        std::vector<P2> v(n);
        for (size_t i = 0; i < n; i++) v[i] = fx_point(m.p[ix[i]], w, h, crop);
        return v;
    };
#define PTS(a) pts(a, sizeof a / sizeof *a)
    /* Vision's "left" is the person's left, which is the picture's right on an unmirrored camera. */
    f.leftEye = PTS(EYE_L);
    f.rightEye = PTS(EYE_R);
    f.leftBrow = PTS(BROW_L);
    f.rightBrow = PTS(BROW_R);
    f.outerLips = PTS(LIPS_OUT);
    f.innerLips = PTS(LIPS_IN);
    f.nose = PTS(NOSE);
    f.contour = PTS(JAW);
    std::vector<P2> oval = PTS(OVAL);
#undef PTS
    f.leftPupil = centroid(f.leftEye);
    f.rightPupil = centroid(f.rightEye);
    /* Vision's box runs from the brows' top to the chin; the mesh oval reaches the hairline, so trim its top. */
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (auto &p : oval) { x0 = std::min(x0, p.x); x1 = std::max(x1, p.x); y0 = std::min(y0, p.y); y1 = std::max(y1, p.y); }
    float browTop = -1e9f;
    for (auto &p : f.leftBrow) browTop = std::max(browTop, p.y);
    for (auto &p : f.rightBrow) browTop = std::max(browTop, p.y);
    float top = std::min(y1, browTop + (y1 - y0) * 0.08f);
    f.box = {x0, y0, x1 - x0, top - y0};
    /* yaw (radians, as the Mac's Vision gives) from where the nose tip sits between the cheeks: cheeks about 7 cm
     * either side, the tip about 10 cm in front, so the tip's share r of the span is 0.5 + 0.71 tan(yaw). */
    P2 a = fx_point(m.p[234], w, h, crop), b = fx_point(m.p[454], w, h, crop), n = fx_point(m.p[1], w, h, crop);
    if (a.x > b.x) std::swap(a, b);
    float span = std::max(1.f, b.x - a.x);
    f.yaw = clampf(std::atan(((n.x - a.x) / span - 0.5f) * 1.4f), -1.5f, 1.5f);
    return f;
}

float FxMask::at(float x, float yUp) const {
    if (!m || w <= 0 || h <= 0) return 0;
    double fx = crop[0] + x / w * crop[2], fy = crop[1] + (1 - yUp / h) * crop[3];
    float u = (float)(fx * MM - 0.5), v = (float)(fy * MM - 0.5);
    int x0 = (int)std::floor(u), y0 = (int)std::floor(v);
    float ax = u - x0, ay = v - y0;
    auto g = [&](int i, int j) {
        i = std::clamp(i, 0, MM - 1); j = std::clamp(j, 0, MM - 1);
        return m[j * MM + i] / 255.f;
    };
    return lerpf(lerpf(g(x0, y0), g(x0 + 1, y0), ax), lerpf(g(x0, y0 + 1), g(x0 + 1, y0 + 1), ax), ay);
}

static void box1(std::vector<float> &a, int w, int h, int r) {
    if (r < 1) return;
    std::vector<float> t(a.size());
    for (int y = 0; y < h; y++) {
        float s = 0;
        int n = 0;
        for (int x = -r; x <= r; x++) if (x >= 0 && x < w) { s += a[y * w + x]; n++; }
        for (int x = 0; x < w; x++) {
            t[y * w + x] = s / n;
            int o = x - r, i = x + r + 1;
            if (o >= 0) { s -= a[y * w + o]; n--; }
            if (i < w) { s += a[y * w + i]; n++; }
        }
    }
    for (int x = 0; x < w; x++) {
        float s = 0;
        int n = 0;
        for (int y = -r; y <= r; y++) if (y >= 0 && y < h) { s += t[y * w + x]; n++; }
        for (int y = 0; y < h; y++) {
            a[y * w + x] = s / n;
            int o = y - r, i = y + r + 1;
            if (o >= 0) { s -= t[o * w + x]; n--; }
            if (i < h) { s += t[i * w + x]; n++; }
        }
    }
}

void FxMask::full(std::vector<unsigned char> &out, int soft) const {
    out.assign((size_t)w * h, 0);
    if (!m) return;
    /* feather in mask space (cheap), firm the edge there (as Vision's balanced mask looks), then sample bilinear */
    std::vector<float> a(MM * MM);
    for (int i = 0; i < MM * MM; i++) a[i] = m[i] / 255.f;
    int r = (int)std::lround(soft * MM * crop[2] / std::max(1, w) / 2.0);
    box1(a, MM, MM, r);
    box1(a, MM, MM, r);
    std::vector<int> q(MM * MM);
    for (int i = 0; i < MM * MM; i++) q[i] = (int)(clampf((a[i] - 0.25f) / 0.5f, 0, 1) * 255 + 0.5f);
    std::vector<int> x0s(w), x1s(w), axs(w);
    for (int x = 0; x < w; x++) {
        float u = (float)((crop[0] + (x + 0.5) / w * crop[2]) * MM - 0.5);
        int x0 = std::clamp((int)std::floor(u), 0, MM - 1);
        x0s[x] = x0; x1s[x] = std::min(x0 + 1, MM - 1);
        axs[x] = (int)(clampf(u - x0, 0, 1) * 256 + 0.5f);
    }
    fx_par(h, [&](int ya, int yb) {
        for (int y = ya; y < yb; y++) {
            float v = (float)((crop[1] + (y + 0.5) / h * crop[3]) * MM - 0.5);
            int y0 = std::clamp((int)std::floor(v), 0, MM - 1), y1 = std::min(y0 + 1, MM - 1);
            int ay = (int)(clampf(v - y0, 0, 1) * 256 + 0.5f), iy = 256 - ay;
            const int *r0 = q.data() + y0 * MM, *r1 = q.data() + y1 * MM;
            unsigned char *o = out.data() + (size_t)y * w;
            for (int x = 0; x < w; x++) {
                int ax = axs[x], ix = 256 - ax;
                int top = r0[x0s[x]] * ix + r0[x1s[x]] * ax, bot = r1[x0s[x]] * ix + r1[x1s[x]] * ax;
                o[x] = (unsigned char)((top * iy + bot * ay + 32768) >> 16);
            }
        }
    });
}

namespace {
struct FxPool {
    std::mutex use;                 /* one caller at a time */
    std::mutex m;
    std::condition_variable go, done;
    const std::function<void(int, int)> *job = nullptr;
    int n = 0, T = 1, gen = 0, left = 0, size = 1;
    FxPool() {
        unsigned hc = std::thread::hardware_concurrency();
        size = std::clamp((int)(hc ? hc / 2 : 4), 1, 8);
        for (int i = 1; i < size; i++) std::thread([this, i] { work(i); }).detach();
    }
    void work(int i) {
        int seen = 0;
        for (;;) {
            const std::function<void(int, int)> *f;
            int nn, TT;
            {
                std::unique_lock<std::mutex> l(m);
                go.wait(l, [&] { return gen != seen; });
                seen = gen; f = job; nn = n; TT = T;
            }
            if (i < TT) (*f)(nn * i / TT, nn * (i + 1) / TT);
            std::lock_guard<std::mutex> l(m);
            if (--left == 0) done.notify_one();
        }
    }
};
FxPool &fx_pool() { static FxPool *p = new FxPool(); return *p; } /* never freed: its threads live as long as the app */
}

void fx_par_run(int n, const std::function<void(int, int)> &f, int minPer) {
    FxPool &P = fx_pool();
    int T = std::min(P.size, std::max(1, n / std::max(1, minPer)));
    std::unique_lock<std::mutex> u(P.use, std::try_to_lock);
    if (T <= 1 || !u.owns_lock()) { f(0, n); return; }
    {
        std::lock_guard<std::mutex> l(P.m);
        P.job = &f; P.n = n; P.T = T; P.left = P.size - 1; P.gen++;
    }
    P.go.notify_all();
    f(0, n / T);
    std::unique_lock<std::mutex> l(P.m);
    P.done.wait(l, [&] { return P.left == 0; });
}

void fx_gdiplus_start() {
    static std::once_flag once;
    std::call_once(once, [] {
        ULONG_PTR tok = 0;
        Gdiplus::GdiplusStartupInput in;
        Gdiplus::GdiplusStartup(&tok, &in, nullptr);
    });
}

static void y_up(Gdiplus::Graphics &g, int h) {
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    g.SetInterpolationMode(Gdiplus::InterpolationModeBilinear);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
    Gdiplus::Matrix mx(1, 0, 0, -1, 0, (Gdiplus::REAL)h);
    g.SetTransform(&mx);
}

FxCanvas::FxCanvas(FxImg img) {
    fx_gdiplus_start();
    bmp = std::make_unique<Gdiplus::Bitmap>(img.w, img.h, img.w * 4, PixelFormat32bppRGB, img.px);
    g = std::make_unique<Gdiplus::Graphics>(bmp.get());
    y_up(*g, img.h);
}

FxSprite::FxSprite(int w_, int h_) : w(w_), h(h_) {
    fx_gdiplus_start();
    bmp = std::make_unique<Gdiplus::Bitmap>(w, h, PixelFormat32bppPARGB);
    Gdiplus::Graphics g(bmp.get());
    g.Clear(Gdiplus::Color(0, 0, 0, 0));
}

std::unique_ptr<Gdiplus::Graphics> FxSprite::gfx() {
    auto g = std::make_unique<Gdiplus::Graphics>(bmp.get());
    y_up(*g, h);
    return g;
}

void fx_place(Gdiplus::Graphics &g, const FxSprite &s, P2 anchor, P2 p, float width, float angle, float alpha, bool flip, float stretch) {
    if (!s.bmp || s.w <= 0 || width <= 0.5f) return;
    Gdiplus::GraphicsState st = g.Save();
    float k = width / s.w;
    g.TranslateTransform(p.x, p.y);
    g.RotateTransform(angle * 180.f / 3.14159265f);
    g.ScaleTransform(flip ? -k : k, k * stretch);
    /* the sprite is stored top down; the world is y up, so flip it back */
    g.TranslateTransform(-anchor.x * s.w, -anchor.y * s.h);
    g.TranslateTransform(0, (Gdiplus::REAL)s.h);
    g.ScaleTransform(1, -1);
    Gdiplus::ImageAttributes ia;
    if (alpha < 0.999f) {
        Gdiplus::ColorMatrix cm = {{{1, 0, 0, 0, 0}, {0, 1, 0, 0, 0}, {0, 0, 1, 0, 0}, {0, 0, 0, clampf(alpha, 0, 1), 0}, {0, 0, 0, 0, 1}}};
        ia.SetColorMatrix(&cm);
    }
    g.DrawImage(s.bmp.get(), Gdiplus::Rect(0, 0, s.w, s.h), 0, 0, s.w, s.h, Gdiplus::UnitPixel, alpha < 0.999f ? &ia : nullptr);
    g.Restore(st);
}

static void box_bgra(unsigned char *p, int w, int h, int r, std::vector<int> &tmp) {
    if (r < 1) return;
    tmp.resize((size_t)w * h * 3);
    int *T = tmp.data();
    fx_par(h, [&](int ya, int yb) {
        for (int y = ya; y < yb; y++) {
            int s[3] = {0, 0, 0}, n = 0;
            const unsigned char *row = p + (size_t)y * w * 4;
            int *t = T + (size_t)y * w * 3;
            for (int x = 0; x <= r && x < w; x++) { for (int c = 0; c < 3; c++) s[c] += row[x * 4 + c]; n++; }
            for (int x = 0; x < w; x++) {
                for (int c = 0; c < 3; c++) t[x * 3 + c] = s[c] / n;
                int o = x - r, i = x + r + 1;
                if (o >= 0) { for (int c = 0; c < 3; c++) s[c] -= row[o * 4 + c]; n--; }
                if (i < w) { for (int c = 0; c < 3; c++) s[c] += row[i * 4 + c]; n++; }
            }
        }
    });
    /* vertical: running sums for a strip of columns, walked row by row (cache friendly) */
    fx_par(w, [&](int xa, int xb) {
        int cw = (xb - xa) * 3;
        std::vector<int> s(cw, 0);
        int n = 0;
        for (int y = 0; y <= r && y < h; y++) { const int *t = T + ((size_t)y * w + xa) * 3; for (int k = 0; k < cw; k++) s[k] += t[k]; n++; }
        for (int y = 0; y < h; y++) {
            unsigned char *o = p + ((size_t)y * w + xa) * 4;
            for (int x = 0; x < xb - xa; x++)
                for (int c = 0; c < 3; c++) o[x * 4 + c] = (unsigned char)(s[x * 3 + c] / n);
            int oy = y - r, iy = y + r + 1;
            if (oy >= 0) { const int *t = T + ((size_t)oy * w + xa) * 3; for (int k = 0; k < cw; k++) s[k] -= t[k]; n--; }
            if (iy < h) { const int *t = T + ((size_t)iy * w + xa) * 3; for (int k = 0; k < cw; k++) s[k] += t[k]; n++; }
        }
    }, 64);
}

void fx_blur(unsigned char *bgra, int w, int h, float sigma) {
    /* three box passes of width sqrt(4 sigma^2 + 1) give about a Gaussian of sigma */
    int r = (int)std::lround((std::sqrt(4 * sigma * sigma + 1) - 1) / 2);
    std::vector<int> tmp;
    for (int k = 0; k < 3; k++) box_bgra(bgra, w, h, r, tmp);
}

void fx_scale(const unsigned char *src, int sw, int sh, unsigned char *dst, int dw, int dh) {
    /* bilinear in 8-bit fixed point, column tables built once */
    std::vector<int> x0s(dw), x1s(dw), axs(dw);
    for (int x = 0; x < dw; x++) {
        float u = (x + 0.5f) * sw / dw - 0.5f;
        int x0 = std::clamp((int)std::floor(u), 0, sw - 1);
        x0s[x] = x0 * 4; x1s[x] = std::min(x0 + 1, sw - 1) * 4;
        axs[x] = (int)(clampf(u - x0, 0, 1) * 256 + 0.5f);
    }
    fx_par(dh, [&](int ya, int yb) {
        for (int y = ya; y < yb; y++) {
            float v = (y + 0.5f) * sh / dh - 0.5f;
            int y0 = std::clamp((int)std::floor(v), 0, sh - 1), y1 = std::min(y0 + 1, sh - 1);
            int ay = (int)(clampf(v - y0, 0, 1) * 256 + 0.5f), iy = 256 - ay;
            const unsigned char *r0 = src + (size_t)y0 * sw * 4, *r1 = src + (size_t)y1 * sw * 4;
            unsigned char *o = dst + (size_t)y * dw * 4;
            for (int x = 0; x < dw; x++) {
                const unsigned char *a = r0 + x0s[x], *b = r0 + x1s[x], *c = r1 + x0s[x], *d = r1 + x1s[x];
                int ax = axs[x], ix = 256 - ax;
                for (int k = 0; k < 4; k++) {
                    int top = a[k] * ix + b[k] * ax, bot = c[k] * ix + d[k] * ax;
                    o[x * 4 + k] = (unsigned char)((top * iy + bot * ay + 32768) >> 16);
                }
            }
        }
    });
}
