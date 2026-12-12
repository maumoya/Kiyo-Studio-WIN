/* fx-engine.cpp: Kiyo Studio's effects, ported from the Mac's Effects.swift: background blur, a picture or a scene
 * (studio, grid, sunset, office; aurora, flow, bokeh, pulse), eye contact, skins (dog, cat, bunny, shades, crown),
 * gestures and motions (hearts, thumbs, peace, rock, wave, clap, confetti) with particles, tears on a pout, a NUDGE
 * shake, and cosmetic skin metrics. Every shape is drawn here in code; the emoji come from the in-box Segoe UI Emoji
 * font. Frames stay on this PC and nothing is saved or sent.
 * Coordinates as on the Mac: picture pixels with y up (see fx-int.h). The ML thread (fxe_ml) and the capture thread
 * (fxe_render) share the engine under its lock. */
#include "fx-int.h"
#include "age.h"
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <random>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

using namespace Gdiplus;
using Microsoft::WRL::ComPtr;

namespace {

constexpr double PI = 3.14159265358979323846;
using GP = std::unique_ptr<GraphicsPath>;
using Buf = std::vector<unsigned char>;

double now_s() {
    static const auto t0 = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

inline PointF pf(double x, double y) { return PointF((REAL)x, (REAL)y); }
inline Color col(double r, double g, double b, double a = 1) { return rgba((float)r, (float)g, (float)b, (float)a); }
inline Color withAlpha(const Color &c, double a) {
    return Color((BYTE)clampf((float)a * 255.f + 0.5f, 0, 255), c.GetR(), c.GetG(), c.GetB());
}
inline P2 pt(double x, double y) { return P2{(float)x, (float)y}; }
inline double clampd(double x, double lo, double hi) { return x < lo ? lo : x > hi ? hi : x; }

// MARK: drawing helpers

/* A path written as the Mac's: move, line, cubic, quad (as a cubic), close. */
struct PB {
    GP p = std::make_unique<GraphicsPath>(FillModeWinding);
    PointF cur;
    PB &M(double x, double y) { p->StartFigure(); cur = pf(x, y); return *this; }
    PB &L(double x, double y) { PointF e = pf(x, y); p->AddLine(cur, e); cur = e; return *this; }
    PB &C(double x1, double y1, double x2, double y2, double x, double y) {
        PointF e = pf(x, y);
        p->AddBezier(cur, pf(x1, y1), pf(x2, y2), e);
        cur = e;
        return *this;
    }
    PB &Q(double cx, double cy, double x, double y) {
        PointF e = pf(x, y);
        PointF c1(cur.X + (REAL)(2.0 / 3) * ((REAL)cx - cur.X), cur.Y + (REAL)(2.0 / 3) * ((REAL)cy - cur.Y));
        PointF c2(e.X + (REAL)(2.0 / 3) * ((REAL)cx - e.X), e.Y + (REAL)(2.0 / 3) * ((REAL)cy - e.Y));
        p->AddBezier(cur, c1, c2, e);
        cur = e;
        return *this;
    }
    PB &Z() { p->CloseFigure(); return *this; }
};

GP ellipsePath(double x, double y, double w, double h) {
    GP p = std::make_unique<GraphicsPath>(FillModeWinding);
    p->AddEllipse(RectF((REAL)x, (REAL)y, (REAL)w, (REAL)h));
    return p;
}
GP rectPath(double x, double y, double w, double h) {
    GP p = std::make_unique<GraphicsPath>(FillModeWinding);
    p->AddRectangle(RectF((REAL)x, (REAL)y, (REAL)w, (REAL)h));
    return p;
}
GP roundRect(double x, double y, double w, double h, double r) {
    GP p = std::make_unique<GraphicsPath>(FillModeWinding);
    REAL d = (REAL)(2 * r), X = (REAL)x, Y = (REAL)y, Wd = (REAL)w, Ht = (REAL)h;
    p->AddArc(X, Y, d, d, 180, 90);
    p->AddArc(X + Wd - d, Y, d, d, 270, 90);
    p->AddArc(X + Wd - d, Y + Ht - d, d, d, 0, 90);
    p->AddArc(X, Y + Ht - d, d, d, 90, 90);
    p->CloseFigure();
    return p;
}

void fillPath(Graphics &g, GraphicsPath &p, const Color &c) { SolidBrush b(c); g.FillPath(&b, &p); }
void fillEllipse(Graphics &g, double x, double y, double w, double h, const Color &c) {
    SolidBrush b(c);
    g.FillEllipse(&b, RectF((REAL)x, (REAL)y, (REAL)w, (REAL)h));
}

struct RoundPen : Pen {
    RoundPen(const Color &c, double width) : Pen(c, (REAL)width) {
        SetLineJoin(LineJoinRound);
        SetStartCap(LineCapRound);
        SetEndCap(LineCapRound);
    }
};

void strokePath(Graphics &g, GraphicsPath &p, const Color &c, double width, bool round = true) {
    if (round) { RoundPen pen(c, width); g.DrawPath(&pen, &p); }
    else { Pen pen(c, (REAL)width); g.DrawPath(&pen, &p); }
}
void line(Graphics &g, double x0, double y0, double x1, double y1, const Color &c, double width) {
    RoundPen pen(c, width);
    g.DrawLine(&pen, pf(x0, y0), pf(x1, y1));
}

/* A linear gradient over the path that keeps its end colours past `from` and `to` (Core Graphics' draws-before and
 * draws-after): GDI+ tiles, so the line is stretched far out and the end colours repeated. Colours evenly spread. */
void fillGradient(Graphics &g, GraphicsPath &path, const std::vector<Color> &cs, PointF from, PointF to) {
    float dx = to.X - from.X, dy = to.Y - from.Y, L = std::hypot(dx, dy);
    if (L < 1e-3f || cs.size() < 2) { fillPath(g, path, cs.front()); return; }
    int N = (int)std::ceil(4000.f / L) + 1;
    PointF a(from.X - dx * N, from.Y - dy * N), b(to.X + dx * N, to.Y + dy * N);
    LinearGradientBrush br(a, b, cs.front(), cs.back());
    float T = 2.f * N + 1;
    std::vector<Color> c{cs.front()};
    std::vector<REAL> pos{0};
    for (size_t i = 0; i < cs.size(); i++) {
        c.push_back(cs[i]);
        pos.push_back((N + (float)i / (float)(cs.size() - 1)) / T);
    }
    c.push_back(cs.back());
    pos.push_back(1);
    br.SetInterpolationColors(c.data(), pos.data(), (INT)c.size());
    g.FillPath(&br, &path);
}
void fillGradientRect(Graphics &g, double x, double y, double w, double h, const std::vector<Color> &cs, PointF from, PointF to) {
    GP p = rectPath(x, y, w, h);
    fillGradient(g, *p, cs, from, to);
}

/* A radial gradient from c (first colour) out to radius r (last colour), squeezed by sy in y. GDI+ counts its
 * positions from the edge in. */
void radialAt(Graphics &g, const std::vector<Color> &cs, const std::vector<double> &ts, double cx, double cy, double r, double sy) {
    if (r < 0.5 || cs.size() < 2) return;
    GraphicsPath p;
    p.AddEllipse(RectF((REAL)(cx - r), (REAL)(cy - r * sy), (REAL)(2 * r), (REAL)(2 * r * sy)));
    PathGradientBrush b(&p);
    b.SetCenterPoint(pf(cx, cy));
    size_t n = cs.size();
    std::vector<Color> c(n);
    std::vector<REAL> pos(n);
    for (size_t i = 0; i < n; i++) {
        c[i] = cs[n - 1 - i];
        pos[i] = (REAL)(1 - ts[n - 1 - i]);
    }
    pos[0] = 0;
    pos[n - 1] = 1;
    b.SetInterpolationColors(c.data(), pos.data(), (INT)n);
    g.FillPath(&b, &p);
}
void radial(Graphics &g, const std::vector<Color> &cs, double cx, double cy, double r, double sy = 1) {
    std::vector<double> ts(cs.size());
    for (size_t i = 0; i < cs.size(); i++) ts[i] = (double)i / (double)(cs.size() - 1);
    radialAt(g, cs, ts, cx, cy, r, sy);
}

/* Box blur of every channel (premultiplied ARGB), three passes, about a Gaussian of sigma. */
void blurAll(unsigned char *p, int w, int h, int stride, double sigma) {
    int r = (int)std::lround((std::sqrt(4 * sigma * sigma + 1) - 1) / 2);
    if (r < 1 || w < 2 || h < 2) return;
    std::vector<int> tmp((size_t)w * h * 4);
    for (int pass = 0; pass < 3; pass++) {
        for (int y = 0; y < h; y++) {
            const unsigned char *row = p + (size_t)y * stride;
            int s[4] = {0, 0, 0, 0}, n = 0;
            for (int x = 0; x <= r && x < w; x++) { for (int c = 0; c < 4; c++) s[c] += row[x * 4 + c]; n++; }
            for (int x = 0; x < w; x++) {
                for (int c = 0; c < 4; c++) tmp[((size_t)y * w + x) * 4 + c] = s[c] / n;
                int o = x - r, i = x + r + 1;
                if (o >= 0) { for (int c = 0; c < 4; c++) s[c] -= row[o * 4 + c]; n--; }
                if (i < w) { for (int c = 0; c < 4; c++) s[c] += row[i * 4 + c]; n++; }
            }
        }
        for (int x = 0; x < w; x++) {
            int s[4] = {0, 0, 0, 0}, n = 0;
            for (int y = 0; y <= r && y < h; y++) { for (int c = 0; c < 4; c++) s[c] += tmp[((size_t)y * w + x) * 4 + c]; n++; }
            for (int y = 0; y < h; y++) {
                for (int c = 0; c < 4; c++) p[(size_t)y * stride + x * 4 + c] = (unsigned char)(s[c] / n);
                int o = y - r, i = y + r + 1;
                if (o >= 0) { for (int c = 0; c < 4; c++) s[c] -= tmp[((size_t)o * w + x) * 4 + c]; n--; }
                if (i < h) { for (int c = 0; c < 4; c++) s[c] += tmp[((size_t)i * w + x) * 4 + c]; n++; }
            }
        }
    }
}
void blurBitmap(Bitmap &b, double sigma) {
    BitmapData d;
    Rect r(0, 0, (INT)b.GetWidth(), (INT)b.GetHeight());
    if (b.LockBits(&r, ImageLockModeRead | ImageLockModeWrite, PixelFormat32bppPARGB, &d) != Ok) return;
    blurAll((unsigned char *)d.Scan0, (int)d.Width, (int)d.Height, d.Stride, sigma);
    b.UnlockBits(&d);
}

/* A soft drop shadow under a shape: the shape is drawn by `draw` in the shadow colour into its own layer, moved by
 * (dx, dy), blurred, and laid down before the shape itself. */
template <class F> void shadow(const FxSprite &s, Graphics &g, double dx, double dy, double blur, const Color &c, F draw) {
    FxSprite layer(s.w, s.h);
    {
        auto lg = layer.gfx();
        lg->TranslateTransform((REAL)dx, (REAL)dy);
        draw(*lg, c);
    }
    blurBitmap(*layer.bmp, blur / 2);
    GraphicsState st = g.Save();
    g.ResetTransform();
    g.ResetClip();
    g.DrawImage(layer.bmp.get(), Rect(0, 0, s.w, s.h), 0, 0, s.w, s.h, UnitPixel);
    g.Restore(st);
}

/* The Mac's seeded generator (xorshift), so every fur strand lands where it does there. */
struct Seeded {
    uint64_t x;
    explicit Seeded(uint64_t s) : x(s * 0x9E3779B97F4A7C15ull | 1) {}
    double next() { x ^= x << 13; x ^= x >> 7; x ^= x << 17; return (double)(x % 10000) / 10000.0; }
};

/* Fur over a shape: a gradient, 900 strands that lean out from the middle, and a dashed rim. */
void fur(Graphics &g, GraphicsPath &path, const Color &light, const Color &dark, const Color &top, const Color &bottom,
         uint64_t seed, bool down = false) {
    RectF b;
    path.GetBounds(&b);
    g.SetClip(&path);
    fillGradientRect(g, b.X - 2, b.Y - 2, b.Width + 4, b.Height + 4, {top, bottom}, pf(b.X, b.Y + b.Height), pf(b.X, b.Y));
    Seeded r(seed);
    double midX = b.X + b.Width / 2.0, w = std::max(1.0, (double)b.Width);
    for (int i = 0; i < 900; i++) {
        double x = b.X + r.next() * b.Width, y = b.Y + r.next() * b.Height, len = 10 + r.next() * 18;
        double ang = (down ? -PI / 2 : PI / 2) + (r.next() - 0.5) * 0.7 + (x - midX) / w * 0.6;
        double a = 0.18 + r.next() * 0.22, width = 1.2 + r.next() * 1.6;
        line(g, x, y, x + std::cos(ang) * len, y + std::sin(ang) * len, withAlpha(i % 2 == 0 ? light : dark, a), width);
    }
    g.ResetClip();
    Pen rim(withAlpha(top, 0.55), 10);
    REAL dash[] = {0.2f, 0.3f};
    rim.SetDashPattern(dash, 2);
    g.DrawPath(&rim, &path);
}

// MARK: sprites (the Mac's Sprites, drawn once)

using SpriteP = std::unique_ptr<FxSprite>;

SpriteP dogEar() {
    auto s = std::make_unique<FxSprite>(420, 360);
    auto g = s->gfx();
    auto shape = [] {
        PB p;
        p.M(344, 74).C(380, 126, 360, 246, 292, 284).C(242, 326, 142, 346, 94, 318).C(46, 306, 20, 268, 32, 226)
            .C(50, 150, 116, 82, 184, 72).C(246, 54, 314, 44, 344, 74).Z();
        return std::move(p.p);
    };
    GP p = shape();
    shadow(*s, *g, 0, -8, 20, col(0.06, 0.025, 0.01, 0.48), [&](Graphics &lg, const Color &c) { fillPath(lg, *p, c); });
    fillPath(*g, *p, col(0.42, 0.26, 0.13));
    fur(*g, *p, col(0.72, 0.51, 0.31), col(0.23, 0.12, 0.045), col(0.67, 0.45, 0.25), col(0.28, 0.145, 0.055), 11);
    g->SetClip(p.get());
    radial(*g, {col(0.92, 0.63, 0.42, 0.48), col(0.47, 0.23, 0.13, 0.28), col(0.24, 0.1, 0.04, 0)}, 170, 228, 154, 0.72);
    radial(*g, {col(0.12, 0.045, 0.015, 0.56), col(0.12, 0.045, 0.015, 0)}, 306, 116, 105, 0.75);
    {
        PB q;
        q.M(58, 255).C(105, 330, 218, 329, 270, 311);
        strokePath(*g, *q.p, col(1, 0.86, 0.68, 0.42), 3);
    }
    Seeded r(111);
    for (int i = 0; i < 260; i++) {
        double u = r.next(), x = 34 + u * 330, crown = 218 + std::sin(u * PI) * 108;
        double y = crown + (r.next() - 0.55) * 18, len = 8 + r.next() * 18;
        double a = 0.28 + r.next() * 0.34, w = 0.65 + r.next();
        double ex = x - 4 + r.next() * 8;
        line(*g, x, y, ex, y + len, col(0.88, 0.67, 0.43, a), w);
    }
    g->ResetClip();
    return s;
}

SpriteP dogNose() {
    auto s = std::make_unique<FxSprite>(280, 220);
    auto g = s->gfx();
    PB pb;
    pb.M(36, 158).C(70, 206, 210, 206, 244, 158).C(262, 96, 182, 34, 140, 30).C(98, 34, 18, 96, 36, 158).Z();
    GP p = std::move(pb.p);
    shadow(*s, *g, 0, -6, 14, col(0, 0, 0, 0.5), [&](Graphics &lg, const Color &c) { fillPath(lg, *p, c); });
    fillPath(*g, *p, col(0.05, 0.04, 0.04));
    g->SetClip(p.get());
    radial(*g, {col(0.42, 0.38, 0.37), col(0.095, 0.07, 0.065), col(0.018, 0.012, 0.012)}, 112, 164, 172, 0.82);
    Seeded r(5);
    for (int i = 0; i < 260; i++) {
        double x = r.next() * 280, y = r.next() * 220, a = 0.05 + r.next() * 0.05;
        fillEllipse(*g, x, y, 3, 3, col(1, 1, 1, a));
    }
    for (int k = 0; k < 2; k++) {
        double x = k == 0 ? 96 : 184, rot = k == 0 ? 0.35 : -0.35;
        GraphicsState st = g->Save();
        g->TranslateTransform((REAL)x, 92);
        g->RotateTransform((REAL)(rot * 180 / PI));
        fillEllipse(*g, -31, -16, 62, 34, col(0.22, 0.17, 0.16));
        fillEllipse(*g, -24, -13, 48, 24, col(0.005, 0.003, 0.003));
        fillEllipse(*g, -18, 3, 24, 6, col(1, 0.72, 0.65, 0.12));
        g->Restore(st);
    }
    g->ResetClip();
    radial(*g, {col(1, 0.98, 0.96, 0.88), col(1, 0.98, 0.96, 0)}, 102, 168, 42, 0.55);
    fillEllipse(*g, 92, 171, 20, 10, col(1, 1, 1, 0.92));
    fillEllipse(*g, 120, 158, 8, 5, col(1, 0.9, 0.86, 0.48));
    return s;
}

SpriteP muzzle() {
    auto s = std::make_unique<FxSprite>(420, 300);
    auto g = s->gfx();
    radial(*g, {col(0.91, 0.72, 0.55, 0.28), col(0.84, 0.64, 0.47, 0.12), col(0.8, 0.59, 0.42, 0)}, 210, 148, 208, 0.68);
    Seeded r(9);
    for (int side = -1; side <= 1; side += 2)
        for (int k = 0; k < 12; k++) {
            double x = 210 + side * (54 + (k % 4) * 22 + r.next() * 7), y = 108 + (k / 4) * 24 + r.next() * 7;
            fillEllipse(*g, x, y, 4.5, 4.5, col(0.24, 0.14, 0.085, 0.22));
        }
    for (int i = 0; i < 180; i++) {
        double x = 58 + r.next() * 304, y = 82 + r.next() * 116, a = 0.07 + r.next() * 0.09;
        double ex = x + (r.next() - 0.5) * 7, ey = y + 5 + r.next() * 7;
        line(*g, x, y, ex, ey, col(1, 0.88, 0.72, a), 0.7);
    }
    return s;
}

SpriteP tongue() {
    auto s = std::make_unique<FxSprite>(220, 340);
    auto g = s->gfx();
    PB pb;
    pb.M(28, 320).L(192, 320).C(212, 160, 178, 18, 110, 18).C(42, 18, 8, 160, 28, 320).Z();
    GP p = std::move(pb.p);
    shadow(*s, *g, 0, -5, 12, col(0.3, 0, 0.05, 0.45), [&](Graphics &lg, const Color &c) { fillPath(lg, *p, c); });
    fillPath(*g, *p, col(0.95, 0.4, 0.5));
    g->SetClip(p.get());
    fillGradientRect(*g, 0, 0, 220, 340, {col(0.68, 0.16, 0.26), col(0.96, 0.42, 0.52), col(1, 0.56, 0.64)}, pf(0, 320), pf(0, 20));
    PB q;
    q.M(110, 318).C(101, 250, 117, 177, 110, 116);
    GP qp = std::move(q.p);
    shadow(*s, *g, 0, 0, 7, col(0.45, 0.035, 0.12, 0.72), [&](Graphics &lg, const Color &c) { strokePath(lg, *qp, c, 6); });
    g->SetClip(p.get());
    strokePath(*g, *qp, col(0.58, 0.1, 0.21, 0.68), 6);
    g->ResetClip();
    radial(*g, {col(1, 0.98, 0.98, 0.62), col(1, 0.92, 0.94, 0)}, 70, 170, 45, 1.65);
    PB h;
    h.M(52, 238).C(42, 186, 48, 137, 61, 108);
    strokePath(*g, *h.p, col(1, 0.86, 0.89, 0.38), 3);
    return s;
}

/* Cat and bunny ears share one recipe: a furred outer ear and a pink inner ear. */
SpriteP softEar(bool bunny) {
    int W = bunny ? 220 : 300, H = bunny ? 600 : 330;
    auto s = std::make_unique<FxSprite>(W, H);
    auto g = s->gfx();
    GP p, q;
    if (bunny) {
        p = ellipsePath(30, 24, W - 60, H - 48);
        q = ellipsePath(70, 70, W - 140, H - 170);
    } else {
        PB a;
        a.M(26, 30).C(40, 150, 118, 300, 150, 304).C(182, 300, 260, 150, 274, 30).C(190, 8, 110, 8, 26, 30).Z();
        p = std::move(a.p);
        PB b;
        b.M(78, 46).C(88, 130, 130, 236, 150, 240).C(170, 236, 212, 130, 222, 46).C(180, 34, 120, 34, 78, 46).Z();
        q = std::move(b.p);
    }
    shadow(*s, *g, 0, -6, 16, col(0, 0, 0, 0.4), [&](Graphics &lg, const Color &c) { fillPath(lg, *p, c); });
    fillPath(*g, *p, bunny ? col(0.93, 0.91, 0.89) : col(0.5, 0.45, 0.42));
    if (bunny) fur(*g, *p, col(1, 1, 1), col(0.78, 0.75, 0.72), col(1, 0.99, 0.98), col(0.85, 0.82, 0.8), 3);
    else fur(*g, *p, col(0.72, 0.66, 0.6), col(0.25, 0.22, 0.2), col(0.62, 0.56, 0.52), col(0.4, 0.36, 0.33), 4);
    g->SetClip(q.get());
    fillGradientRect(*g, 0, 0, W, H, {col(0.68, 0.27, 0.39), col(0.96, 0.58, 0.68), col(1, 0.82, 0.85)}, pf(0, 48), pf(0, H * 0.82));
    radial(*g, {col(1, 0.86, 0.89, 0.72), col(0.78, 0.34, 0.47, 0.18), col(0.65, 0.22, 0.34, 0)}, W * 0.46, H * 0.55, W * 0.38,
           bunny ? 2.5 : 1.7);
    g->ResetClip();
    strokePath(*g, *q, col(1, 0.9, 0.92, 0.55), bunny ? 5 : 4);
    Seeded r(bunny ? 21 : 22);
    int n = bunny ? 90 : 110;
    for (int i = 0; i < n; i++) {
        double x = W / 2.0 + (r.next() - 0.5) * W * 0.78, y = 30 + r.next() * (bunny ? 42 : 34);
        double a = 0.3 + r.next() * 0.45, w = 0.8 + r.next() * 1.4;
        double ex = x + (r.next() - 0.5) * 22, ey = y + 18 + r.next() * (bunny ? 38 : 28);
        line(*g, x, y, ex, ey, col(1, 0.98, 0.96, a), w);
    }
    return s;
}

SpriteP catNose() {
    auto s = std::make_unique<FxSprite>(220, 260);
    auto g = s->gfx();
    PB pb;
    pb.M(40, 230).C(70, 254, 150, 254, 180, 230).C(186, 200, 132, 152, 110, 150).C(88, 152, 34, 200, 40, 230).Z();
    GP p = std::move(pb.p);
    shadow(*s, *g, 0, -4, 10, col(0.3, 0.05, 0.1, 0.45), [&](Graphics &lg, const Color &c) { fillPath(lg, *p, c); });
    fillPath(*g, *p, col(0.95, 0.55, 0.62));
    g->SetClip(p.get());
    radial(*g, {col(1, 0.72, 0.78), col(0.82, 0.38, 0.48)}, 100, 228, 90);
    g->ResetClip();
    radial(*g, {col(1, 1, 1, 0.8), col(1, 1, 1, 0)}, 96, 228, 16);
    PB m;
    m.M(110, 152).L(110, 108).C(100, 84, 70, 82, 52, 92);
    m.M(110, 108).C(120, 84, 150, 82, 168, 92);
    strokePath(*g, *m.p, col(0.25, 0.15, 0.15, 0.75), 5);
    return s;
}

SpriteP whiskers() {
    auto s = std::make_unique<FxSprite>(1000, 320);
    auto g = s->gfx();
    const double rows[3][2] = {{-1, 0.42}, {0, 0.04}, {1, -0.38}};
    for (int side = -1; side <= 1; side += 2)
        for (auto &rw : rows) {
            double k = rw[0], bend = rw[1];
            double ox = 500 + side * 120, oy = 160 + k * 26, ex = 500 + side * 480, ey = 160 + k * 70 + bend * 20;
            double cx = (ox + ex) / 2, cy = (oy + ey) / 2 + 26;
            PB q;
            q.M(ox, oy).Q(cx, cy, ex, ey);
            GP qp = std::move(q.p);
            shadow(*s, *g, 0, -2, 4, col(0, 0, 0, 0.6), [&](Graphics &lg, const Color &c) { strokePath(lg, *qp, c, 3.2); });
            strokePath(*g, *qp, col(1, 1, 1, 0.92), 3.2);
            fillEllipse(*g, ox - 5, oy - 5, 10, 10, col(0.25, 0.18, 0.15, 0.6));
        }
    return s;
}

SpriteP blush() {
    auto s = std::make_unique<FxSprite>(200, 140);
    auto g = s->gfx();
    radial(*g, {col(1, 0.45, 0.55, 0.42), col(1, 0.45, 0.55, 0)}, 100, 70, 96, 0.7);
    return s;
}

SpriteP teeth() {
    auto s = std::make_unique<FxSprite>(200, 150);
    auto g = s->gfx();
    for (double x : {22.0, 102.0}) {
        GP p = roundRect(x, 12, 76, 128, 18);
        shadow(*s, *g, 0, -3, 6, col(0, 0, 0, 0.35), [&](Graphics &lg, const Color &c) { fillPath(lg, *p, c); });
        fillPath(*g, *p, col(0.99, 0.98, 0.94));
        g->SetClip(p.get());
        fillGradientRect(*g, 0, 0, 200, 150, {col(0.86, 0.84, 0.78), col(1, 1, 0.97)}, pf(0, 12), pf(0, 90));
        g->ResetClip();
        strokePath(*g, *p, col(0.6, 0.58, 0.55), 2, false);
    }
    return s;
}

SpriteP shades() {
    auto s = std::make_unique<FxSprite>(800, 220);
    auto g = s->gfx();
    Color black = col(0.02, 0.02, 0.02);
    GP bar = rectPath(0, 160, 800, 40);
    fillPath(*g, *bar, black);
    for (double x : {60.0, 440.0}) { GP l = roundRect(x, 20, 300, 170, 50); fillPath(*g, *l, black); }
    GP a = rectPath(110, 130, 70, 18), b = rectPath(490, 130, 70, 18);
    fillPath(*g, *a, col(0.27, 0.84, 0.17, 0.85));
    fillPath(*g, *b, col(0.27, 0.84, 0.17, 0.85));
    return s;
}

SpriteP crown() {
    auto s = std::make_unique<FxSprite>(600, 340);
    auto g = s->gfx();
    PB p;
    p.M(20, 20).L(20, 250).L(150, 130).L(300, 320).L(450, 130).L(580, 250).L(580, 20).Z();
    fillPath(*g, *p.p, col(1, 0.78, 0.15));
    fillEllipse(*g, 120, 60, 60, 60, col(0.9, 0.1, 0.2));
    fillEllipse(*g, 270, 60, 60, 60, col(0.27, 0.84, 0.17));
    fillEllipse(*g, 420, 60, 60, 60, col(0.2, 0.4, 1));
    return s;
}

SpriteP drop() {
    auto s = std::make_unique<FxSprite>(80, 120);
    auto g = s->gfx();
    PB p;
    p.M(40, 118).C(-30, 30, 10, 4, 40, 4).C(70, 4, 110, 30, 40, 118).Z();
    fillPath(*g, *p.p, col(0.45, 0.75, 1, 0.85));
    fillEllipse(*g, 22, 30, 14, 22, col(1, 1, 1, 0.8));
    return s;
}

SpriteP confettiPiece(int k) {
    static const double pal[6][3] = {{0.27, 0.84, 0.17}, {1, 0.27, 0.33}, {1, 0.8, 0.1}, {0.2, 0.6, 1}, {0.9, 0.3, 0.9}, {1, 1, 1}};
    auto s = std::make_unique<FxSprite>(40, 20);
    auto g = s->gfx();
    const double *c = pal[k % 6];
    g->Clear(col(c[0], c[1], c[2]));
    return s;
}

/* An emoji from the in-box Segoe UI Emoji colour font, drawn by Direct2D into a WIC bitmap. */
SpriteP emoji(const std::wstring &t) {
    auto s = std::make_unique<FxSprite>(200, 200);
    HRESULT ci = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    (void)ci;
    ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return s;
    ComPtr<IWICBitmap> wb;
    if (FAILED(wic->CreateBitmap(200, 200, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &wb))) return s;
    ComPtr<ID2D1Factory> d2;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2.GetAddressOf()))) return s;
    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    ComPtr<ID2D1RenderTarget> rt;
    if (FAILED(d2->CreateWicBitmapRenderTarget(wb.Get(), props, &rt))) return s;
    ComPtr<IDWriteFactory> dw;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown **>(dw.GetAddressOf()))))
        return s;
    ComPtr<IDWriteTextFormat> tf;
    if (FAILED(dw->CreateTextFormat(L"Segoe UI Emoji", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                    DWRITE_FONT_STRETCH_NORMAL, 140.f, L"en-us", &tf)))
        return s;
    tf->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    tf->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    ComPtr<ID2D1SolidColorBrush> br;
    rt->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &br);
    rt->BeginDraw();
    rt->Clear(D2D1::ColorF(0, 0, 0, 0));
    rt->DrawText(t.c_str(), (UINT32)t.size(), tf.Get(), D2D1::RectF(0, 0, 200, 200), br.Get(), D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    if (FAILED(rt->EndDraw())) return s;
    rt.Reset();
    Buf px(200 * 200 * 4);
    if (FAILED(wb->CopyPixels(nullptr, 800, (UINT)px.size(), px.data()))) return s;
    BitmapData d;
    Rect r(0, 0, 200, 200);
    if (s->bmp->LockBits(&r, ImageLockModeWrite, PixelFormat32bppPARGB, &d) == Ok) {
        for (int y = 0; y < 200; y++) std::memcpy((unsigned char *)d.Scan0 + (size_t)y * d.Stride, px.data() + (size_t)y * 800, 800);
        s->bmp->UnlockBits(&d);
    }
    return s;
}

// MARK: pixels

/* Bilinear read of a y-up picture at (x, y), pixel centres at +.5. */
inline void sample(const FxImg &src, float x, float y, unsigned char *out) {
    float fx = x - 0.5f, fy = y - 0.5f;
    int x0 = (int)std::floor(fx), y0 = (int)std::floor(fy);
    float ax = fx - (float)x0, ay = fy - (float)y0;
    int x1 = std::clamp(x0 + 1, 0, src.w - 1), y1 = std::clamp(y0 + 1, 0, src.h - 1);
    x0 = std::clamp(x0, 0, src.w - 1);
    y0 = std::clamp(y0, 0, src.h - 1);
    const unsigned char *a = src.at(x0, y0), *b = src.at(x1, y0), *c = src.at(x0, y1), *d = src.at(x1, y1);
    for (int k = 0; k < 3; k++) out[k] = (unsigned char)(lerpf(lerpf(a[k], b[k], ax), lerpf(c[k], d[k], ax), ay) + 0.5f);
}

/* Redraws the box [x0, x1) x [y0, y1) of img from src, each pixel p read at fn(p). */
template <class F> void warp(FxImg img, const FxImg &src, int x0, int y0, int x1, int y1, F fn) {
    x0 = std::max(0, x0); y0 = std::max(0, y0); x1 = std::min(img.w, x1); y1 = std::min(img.h, y1);
    for (int j = y0; j < y1; j++)
        for (int i = x0; i < x1; i++) {
            P2 q = fn(P2{(float)i + 0.5f, (float)j + 0.5f});
            sample(src, q.x, q.y, img.at(i, j));
        }
}

// MARK: scenes

/* The Mac's bokeh: 26 soft discs from a fixed seed. */
void bokeh(Graphics &g, double w, double h, uint64_t seed, const std::vector<Color> &cs, double k) {
    uint64_t r = seed;
    auto rnd = [&] {
        r = r * 6364136223846793005ull + 1442695040888963407ull;
        return (double)(r >> 33) / (double)(0xFFFFFFFFu >> 1);
    };
    size_t n = cs.size();
    for (int i = 0; i < 26; i++) {
        double rad = (30 + rnd() * 120) * k;
        const Color &c = cs[(size_t)(rnd() * (double)n) % n];
        double x = rnd() * w - rad, y = rnd() * h - rad;
        fillEllipse(g, x, y, 2 * rad, 2 * rad, c);
    }
}

/* A green floor of lines running to the horizon. */
void gridLines(Graphics &g, double w, double h, double step, double offset, double k) {
    double horizon = h * 0.42;
    {
        Pen pen(col(0.27, 0.84, 0.17, 0.55), (REAL)(2 * k));
        for (int i = -14; i <= 14; i++) g.DrawLine(&pen, pf(w / 2 + i * step * 0.35, horizon), pf(w / 2 + i * step * 3, 0));
    }
    double y = horizon, gap = step * 0.15 + offset * 0.15;
    while (y > 0 && gap > 0.5) {
        Pen pen(col(0.27, 0.84, 0.17, 0.25 + 0.4 * (1 - y / horizon)), (REAL)(2 * k));
        g.DrawLine(&pen, pf(0, y), pf(w, y));
        y -= gap;
        gap *= 1.28;
    }
}

void drawScene(const std::string &name, Buf &buf, int W, int H, double extra = 0) {
    buf.assign((size_t)W * H * 4, 255);
    double k = H / 1080.0;
    {
        FxCanvas cv(FxImg{buf.data(), W, H});
        Graphics &g = *cv.g;
        if (name == "grid" || name == "flow") {
            fillGradientRect(g, 0, 0, W, H, {col(0.02, 0.03, 0.02), col(0.03, name == "flow" ? 0.1 : 0.09, 0.04), col(0.01, 0.01, 0.01)},
                             pf(0, H), pf(0, 0));
            gridLines(g, W, H, 120 * k, extra * k, k);
        } else if (name == "sunset") {
            fillGradientRect(g, 0, 0, W, H, {col(0.98, 0.55, 0.25), col(0.85, 0.3, 0.45), col(0.25, 0.12, 0.4)}, pf(0, 0), pf(0, H));
            fillEllipse(g, W * 0.62, H * 0.18, H * 0.32, H * 0.32, col(1, 0.85, 0.5, 0.9));
        } else if (name == "office") {
            fillGradientRect(g, 0, 0, W, H, {col(0.55, 0.5, 0.45), col(0.32, 0.3, 0.28)}, pf(0, H), pf(0, 0));
            bokeh(g, W, H, 7, {col(1, 0.9, 0.7, 0.35), col(0.9, 0.95, 1, 0.3), col(1, 0.8, 0.5, 0.3)}, k);
        } else {  // studio
            Color start = col(0.36, 0.38, 0.42), end = col(0.05, 0.06, 0.08);
            g.Clear(end);
            double r1 = W * 0.75, r0 = 80 * k;
            radialAt(g, {start, start, end}, {0, r0 / r1, 1}, W * 0.5, H * 0.6, r1, 1);
        }
    }
    if (name == "office") fx_blur(buf.data(), W, H, (float)(18 * k));
}

// MARK: particles

struct Part {
    std::wstring emo;   // an emoji, or
    std::string key;    // a drawn sprite (drop, confetti-k)
    P2 p, v;
    double size = 0, rot = 0, spin = 0, life = 0, max = 1, g = 0;
};

struct Ev { std::string name; MpPt at; };

double rnd(std::mt19937 &r, double a, double b) { return std::uniform_real_distribution<double>(a, b)(r); }

}  // namespace

struct FxEngine {
    std::mutex mu;
    double lastRender = -1;
    long long frameNo = 0;
    double aspect = 16.0 / 9;
    std::mt19937 rng{12345};
    // ML results
    MpFace face{};
    bool hasFace = false;
    unsigned long long lastAtFace = 0, lastAtHands = 0, lastAtMask = 0, faceSeen = 0, handsSeen = 0, maskSeen = 0;
    Buf mask = Buf(MP_MASK * MP_MASK, 0);
    Buf bgWork;    // the background drawn this frame, kept to reuse its memory
    Buf fullMask;  // the feathered mask at picture size, rebuilt only when a new mask or size arrives
    unsigned long long fullAt = 0;
    int fullW = 0, fullH = 0;
    double fullCrop[4] = {0, 0, 0, 0};
    int nhands = 0;
    std::vector<Ev> events;
    // gestures and motions
    std::string lastGesture = "none";
    std::map<std::string, int> streak;
    std::vector<std::pair<double, double>> waveTrail;  // wrist x, time
    bool handsApart = false;
    double lastBurst = -10, lastConfetti = -10;
    bool forceConfetti = false;
    // pout to tears
    double db = 0, wb = 0, restT = 0, cry = 0, cryUntil = -1, lastFaceT = -1;
    // drawing
    std::vector<Part> parts;
    std::map<std::string, SpriteP> sprites;
    std::map<std::wstring, SpriteP> emojis;
    std::map<std::string, Buf> scenes;
    std::map<int, Buf> flow;
    std::vector<Buf> bokehLayers;
    int sceneW = 0, sceneH = 0;
    std::unique_ptr<Gdiplus::Bitmap> media;
    std::wstring mediaPath;
    Buf mediaBuf;
    // ear spring (first face)
    double roll = 0, rollV = 0, lift = 0, liftV = 0, lastA = 0, lastY = 0;
    bool earInit = false;
    double shakeUntil = -1;
    // skin metrics
    double texture = -1, wrinkles = 0, acne = 0, lookAge = -1;
    std::wstring skinText;
    FxLooks *looks = looks_new();
};

namespace {

const FxSprite &sprite(FxEngine &e, const std::string &key) {
    auto &s = e.sprites[key];
    if (!s) {
        if (key == "dogEar") s = dogEar();
        else if (key == "dogNose") s = dogNose();
        else if (key == "muzzle") s = muzzle();
        else if (key == "tongue") s = tongue();
        else if (key == "catEar") s = softEar(false);
        else if (key == "bunnyEar") s = softEar(true);
        else if (key == "catNose") s = catNose();
        else if (key == "whiskers") s = whiskers();
        else if (key == "blush") s = blush();
        else if (key == "teeth") s = teeth();
        else if (key == "shades") s = shades();
        else if (key == "crown") s = crown();
        else if (key == "drop") s = drop();
        else if (key.rfind("confetti-", 0) == 0) s = confettiPiece(std::atoi(key.c_str() + 9));
        else s = std::make_unique<FxSprite>(1, 1);
    }
    return *s;
}
const FxSprite &emojiSprite(FxEngine &e, const std::wstring &t) {
    auto &s = e.emojis[t];
    if (!s) s = emoji(t);
    return *s;
}

// MARK: ML side: gestures, motions, a pout

constexpr int WRIST = 0, THUMB_IP = 3, THUMB_TIP = 4, INDEX_PIP = 6, INDEX_TIP = 8, MIDDLE_MCP = 9, MIDDLE_PIP = 10,
              MIDDLE_TIP = 12, RING_PIP = 14, RING_TIP = 16, LITTLE_PIP = 18, LITTLE_TIP = 20;

struct Hand {
    P2 p[21];
    double size() const { return std::max(10.0, (double)dist(p[WRIST], p[MIDDLE_MCP])); }
    bool ext(int tip, int pip) const { return dist(p[tip], p[WRIST]) > dist(p[pip], p[WRIST]) * 1.15f; }
    bool curl(int tip, int pip) const { return dist(p[tip], p[WRIST]) < dist(p[pip], p[WRIST]) * 1.05f; }
    bool open() const {
        return ext(INDEX_TIP, INDEX_PIP) && ext(MIDDLE_TIP, MIDDLE_PIP) && ext(RING_TIP, RING_PIP) && ext(LITTLE_TIP, LITTLE_PIP);
    }
};

MpPt toMp(const FxEngine &e, P2 p) { return MpPt{(float)(p.x / (e.aspect * 1000)), (float)(1 - p.y / 1000.0), 0.f}; }

/* The Mac's isPouting: the mouth's corners droop and it narrows, held for a while, while it stays shut. */
bool isPouting(FxEngine &e, const FxFace &f, double dt) {
    if (f.outerLips.size() < 6) return false;
    std::vector<P2> l;
    for (auto &q : f.outerLips) l.push_back(f.local(q));
    P2 left = l[0], right = l[0];
    double sy = 0, y0 = 1e9, y1 = -1e9;
    for (auto &q : l) {
        if (q.x < left.x) left = q;
        if (q.x > right.x) right = q;
        sy += q.y;
        y0 = std::min(y0, (double)q.y);
        y1 = std::max(y1, (double)q.y);
    }
    double centerY = sy / (double)l.size(), droop = centerY - (left.y + right.y) / 2.0, width = right.x - left.x, height = y1 - y0;
    if (e.restT < 1) {
        if (e.restT == 0) { e.db = droop; e.wb = width; }
        e.db = e.db * 0.8 + droop * 0.2;
        e.wb = e.wb * 0.8 + width * 0.2;
        e.restT += dt;
        return false;
    }
    bool open = width > 1e-6 && height / width > 0.42;
    bool pout = !open && droop - e.db > 0.05 && width < e.wb * 0.93;
    if (pout) e.cry += dt * 30;
    else {
        e.cry = std::max(0.0, e.cry - 2 * dt * 30);
        e.db = e.db * 0.995 + droop * 0.005;
        e.wb = e.wb * 0.995 + width * 0.005;
    }
    if (e.cry >= 18) { e.cry = 18; return true; }
    return false;
}

void gestures(FxEngine &e, const FxSettings &S, const FxMl &ml, double t) {
    std::vector<Hand> hs;
    for (int i = 0; i < ml.nhands && i < 2; i++) {
        if (ml.hands[i].score <= 0.3f) continue;
        Hand h;
        for (int k = 0; k < 21; k++) h.p[k] = pt(ml.hands[i].p[k].x * e.aspect * 1000, (1 - ml.hands[i].p[k].y) * 1000);
        hs.push_back(h);
    }
    e.nhands = (int)hs.size();
    double faceTop = 600;
    if (e.hasFace) {
        const double full[4] = {0, 0, 1, 1};
        faceTop = fx_face_from_mesh(e.face, (int)(e.aspect * 1000), 1000, full).box.maxY();
    }
    std::string found;
    P2 at;
    auto try1 = [&](const char *name, bool on, bool hit, P2 p) {
        if (found.empty() && on && hit) { found = name; at = p; }
    };
    if (hs.size() == 2) {
        const Hand &a = hs[0], &b = hs[1];
        double k = (a.size() + b.size()) / 2;
        bool heart = dist(a.p[INDEX_TIP], b.p[INDEX_TIP]) < 0.7 * k && dist(a.p[THUMB_TIP], b.p[THUMB_TIP]) < 0.7 * k &&
                     (a.p[INDEX_TIP].y + b.p[INDEX_TIP].y) / 2 > (a.p[THUMB_TIP].y + b.p[THUMB_TIP].y) / 2;
        P2 hc = centroid({a.p[INDEX_TIP], b.p[INDEX_TIP], a.p[THUMB_TIP], b.p[THUMB_TIP]});
        try1("heart", S.hearts, heart, hc);
        bool raised = a.open() && b.open() && std::min(a.p[WRIST].y, b.p[WRIST].y) > faceTop;
        try1("confetti", S.confetti, raised, mid(a.p[WRIST], b.p[WRIST]));
    }
    for (auto &h : hs) {
        double sz = h.size();
        bool peace = h.ext(INDEX_TIP, INDEX_PIP) && h.ext(MIDDLE_TIP, MIDDLE_PIP) && h.curl(RING_TIP, RING_PIP) &&
                     h.curl(LITTLE_TIP, LITTLE_PIP) && dist(h.p[INDEX_TIP], h.p[MIDDLE_TIP]) > 0.25 * sz;
        try1("peace", S.peace, peace, h.p[MIDDLE_TIP]);
        bool rock = h.ext(INDEX_TIP, INDEX_PIP) && h.ext(LITTLE_TIP, LITTLE_PIP) && h.curl(MIDDLE_TIP, MIDDLE_PIP) &&
                    h.curl(RING_TIP, RING_PIP);
        try1("rock", S.rock, rock, h.p[INDEX_TIP]);
        bool curled = h.curl(INDEX_TIP, INDEX_PIP) && h.curl(MIDDLE_TIP, MIDDLE_PIP) && h.curl(RING_TIP, RING_PIP) &&
                      h.curl(LITTLE_TIP, LITTLE_PIP);
        double ty = h.p[THUMB_TIP].y, tips = std::max({h.p[INDEX_TIP].y, h.p[MIDDLE_TIP].y, h.p[RING_TIP].y, h.p[LITTLE_TIP].y});
        bool thumbs = curled && ty > h.p[THUMB_IP].y + 0.15 * sz && ty > tips + 0.3 * sz;
        try1("thumbs", S.thumbs, thumbs, h.p[THUMB_TIP]);
    }
    std::string fired;
    if (!found.empty()) {
        int n = ++e.streak[found];
        for (auto &kv : e.streak) if (kv.first != found) kv.second = 0;
        if (n >= 2) { e.events.push_back({found, toMp(e, at)}); fired = found; }
    } else {
        for (auto &kv : e.streak) kv.second = 0;
    }
    // wave: one open hand swinging side to side
    if (S.wave && hs.size() == 1 && hs[0].open()) {
        const Hand &h = hs[0];
        e.waveTrail.push_back({h.p[WRIST].x, t});
        while (!e.waveTrail.empty() && t - e.waveTrail.front().second > 1.6) e.waveTrail.erase(e.waveTrail.begin());
        double anchor = e.waveTrail.front().first, dir = 0;
        int turns = 0;
        for (size_t i = 1; i < e.waveTrail.size(); i++) {
            double d = e.waveTrail[i].first - anchor;
            if (std::fabs(d) <= 0.5 * h.size()) continue;
            if (dir != 0 && (d > 0) != (dir > 0)) turns++;
            dir = d;
            anchor = e.waveTrail[i].first;
        }
        if (turns >= 2) {
            e.events.push_back({"wave", toMp(e, h.p[MIDDLE_TIP])});
            fired = "wave";
            e.waveTrail.clear();
        }
    } else if (!e.waveTrail.empty() && t - e.waveTrail.back().second > 0.6) {
        e.waveTrail.clear();
    }
    // clap: two hands far apart, then together
    if (hs.size() == 2) {
        double k = (hs[0].size() + hs[1].size()) / 2, d = dist(hs[0].p[MIDDLE_MCP], hs[1].p[MIDDLE_MCP]);
        if (d > 2.2 * k) e.handsApart = true;
        else if (e.handsApart && d < 0.9 * k) {
            if (S.clap) { e.events.push_back({"clap", toMp(e, mid(hs[0].p[MIDDLE_MCP], hs[1].p[MIDDLE_MCP]))}); fired = "clap"; }
            e.handsApart = false;
        }
    } else {
        e.handsApart = false;
    }
    e.lastGesture = !fired.empty() ? fired : !found.empty() ? found : "none";
}

/* Smooths the new face toward the last one unless it jumped (a new person or a fast turn). */
void smoothFace(FxEngine &e, const MpFace &nf) {
    auto box = [&](const MpFace &f, double &x0, double &y0, double &x1, double &y1) {
        x0 = y0 = 1e9; x1 = y1 = -1e9;
        for (auto &q : f.p) {
            double x = q.x * e.aspect * 1000, y = q.y * 1000.0;
            x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y);
        }
    };
    if (!e.hasFace) { e.face = nf; return; }
    double a0, b0, a1, b1, c0, d0, c1, d1;
    box(e.face, a0, b0, a1, b1);
    box(nf, c0, d0, c1, d1);
    double nw = c1 - c0, nh = d1 - d0;
    double dmx = (a0 + a1) / 2 - (c0 + c1) / 2, dmy = (b0 + b1) / 2 - (d0 + d1) / 2;
    if (std::fabs(dmx) < 0.35 * nw && std::fabs(dmy) < 0.35 * nh) {
        double jump = std::hypot(dmx, dmy) / std::max(1.0, nw);
        float k = jump > 0.08 ? 0.85f : 0.55f;
        for (int i = 0; i < 468; i++) {
            e.face.p[i].x += (nf.p[i].x - e.face.p[i].x) * k;
            e.face.p[i].y += (nf.p[i].y - e.face.p[i].y) * k;
            e.face.p[i].z += (nf.p[i].z - e.face.p[i].z) * k;
        }
        e.face.score = nf.score;
    } else {
        e.face = nf;
    }
}

// MARK: render side

void stepEars(FxEngine &e, double dt, double a, double y) {
    dt = clampd(dt, 0.001, 0.05);
    if (e.earInit) {
        double da = a - e.lastA;
        while (da > PI) da -= 2 * PI;
        while (da < -PI) da += 2 * PI;
        e.rollV -= da * 18;
        e.liftV += (y - e.lastY) * 3.5;
    }
    e.earInit = true;
    e.lastA = a;
    e.lastY = y;
    double h = dt / 2;
    for (int i = 0; i < 2; i++) {
        e.rollV += (-e.roll * 110 - e.rollV * 9) * h;
        e.roll += e.rollV * h;
        e.liftV += (-e.lift * 110 - e.liftV * 9) * h;
        e.lift += e.liftV * h;
    }
    e.roll = clampd(e.roll, -0.6, 0.6);
    e.lift = clampd(e.lift, -0.5, 0.5);
}

void cuteEyes(FxImg img, const FxImg &src, const FxFace &f, double amount) {
    float r = f.unit() * 0.33f;
    for (const auto *eye : {&f.leftEye, &f.rightEye}) {
        if (eye->size() < 4) continue;
        P2 c = centroid(*eye);
        warp(img, src, (int)(c.x - r) - 1, (int)(c.y - r) - 1, (int)(c.x + r) + 2, (int)(c.y + r) + 2, [&](P2 p) {
            double t = dist(p, c) / r;
            if (t >= 1) return p;
            double k = 1 - amount * (1 - t) * (1 - t);
            return c + (p - c) * (float)k;
        });
    }
}

/* The Mac's eye contact: lifts the iris toward the camera inside a soft ellipse around each eye. */
void eyeContact(FxImg img, const FxImg &src, const FxFace &f, double strength) {
    if (std::fabs(f.yaw) >= 0.6f) return;
    double unit = f.unit(), ang = f.angle(), c = std::cos(ang), s = std::sin(ang);
    const std::vector<P2> *eyes[2] = {&f.leftEye, &f.rightEye};
    P2 pupils[2] = {f.leftPupil, f.rightPupil};
    for (int ei = 0; ei < 2; ei++) {
        const auto &eye = *eyes[ei];
        if (eye.size() < 6) continue;
        double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
        for (auto &q : eye) {
            P2 l = f.local(q);
            x0 = std::min(x0, (double)l.x); x1 = std::max(x1, (double)l.x);
            y0 = std::min(y0, (double)l.y); y1 = std::max(y1, (double)l.y);
        }
        double a = (x1 - x0) * unit / 2, b = (y1 - y0) * unit / 2;
        if (!(a > 5 && b > 0.12 * a)) continue;
        P2 midL = pt((x0 + x1) / 2, (y0 + y1) / 2), m = f.at(midL.x, midL.y);
        P2 iris = pupils[ei];
        if (!std::isfinite(iris.x) || !std::isfinite(iris.y) || dist(iris, m) > 1.5 * a) iris = m;
        P2 ip = f.local(iris);
        double lift = std::min(0.85 * b, std::max(0.45 * b, (midL.y - ip.y) * unit + 0.5 * b)) * strength;
        double centre = (midL.x - ip.x) * unit * 0.4 * strength;
        double dx = centre * c - lift * s, dy = centre * s + lift * c;
        P2 d = pt(dx, dy), tgt = iris + d;
        double exx = c / a, exy = s / a, eyx = -s / (1.3 * b), eyy = c / (1.3 * b), r = std::max(0.75 * a, 4.0);
        double pad = std::max(a, b) * 0.6;
        int bx0 = (int)std::floor(m.x - (a + pad)), bx1 = (int)std::ceil(m.x + a + pad);
        int by0 = (int)std::floor(m.y - (a + pad)), by1 = (int)std::ceil(m.y + a + pad);
        if (!std::isfinite(dx) || !std::isfinite(dy) || std::hypot(dx, dy) >= 2 * b + 1) continue;
        if (bx1 <= 0 || by1 <= 0 || bx0 >= img.w || by0 >= img.h || bx1 - bx0 >= img.w / 3) continue;
        warp(img, src, bx0, by0, bx1, by1, [&](P2 p) {
            double qx = p.x - m.x, qy = p.y - m.y;
            double u = qx * exx + qy * exy, v = qx * eyx + qy * eyy;
            double e = clampd((1 - u * u - v * v) * 2.2, 0, 1);
            e = e * e * (3 - 2 * e);
            double gx = p.x - tgt.x, gy = p.y - tgt.y, g = std::exp(-(gx * gx + gy * gy) / (r * r));
            return pt(p.x - dx * e * g, p.y - dy * e * g);
        });
    }
}

void skins(FxEngine &e, Graphics &g, const FxFace &f, const FxSettings &S, double t, bool first) {
    const std::string &sk = S.skin;
    double a = f.angle(), d = f.unit(), yaw = f.yaw;
    auto lp = [&](const std::vector<P2> &v) { std::vector<P2> o; for (auto &q : v) o.push_back(f.local(q)); return o; };
    std::vector<P2> nose = lp(f.nose), outer = lp(f.outerLips), inner = lp(f.innerLips);
    P2 lnose = {0, -0.8f};
    if (!nose.empty()) {
        double sx = 0, my = 1e9;
        for (auto &q : nose) { sx += q.x; my = std::min(my, (double)q.y); }
        lnose = pt(sx / (double)nose.size(), my + 0.08);
    }
    P2 nosePt = f.at(lnose.x, lnose.y);
    P2 upperLip = f.at(lnose.x, lnose.y - 0.3f);
    if (!outer.empty()) {
        double my = -1e9;
        for (auto &q : outer) my = std::max(my, (double)q.y);
        upperLip = f.at(centroid(outer).x, (float)my);
    }
    P2 mouth = f.innerLips.empty() ? f.at(0, -1.3f) : centroid(f.innerLips);
    double open = 0;
    if (!inner.empty()) {
        double y0 = 1e9, y1 = -1e9;
        for (auto &q : inner) { y0 = std::min(y0, (double)q.y); y1 = std::max(y1, (double)q.y); }
        open = clampd((y1 - y0 - 0.1) / 0.4, 0, 1);
    }
    double nearK = clampd(1 + yaw * 0.6, 0.6, 1.3), farK = clampd(1 - yaw * 0.6, 0.6, 1.3);
    double sway = first ? e.roll : 0, lift = first ? e.lift : 0, idle = 0.025 * std::sin(2.1 * t);
    auto place = [&](const char *key, double ax, double ay, P2 p, double width, double ang, double alpha = 1, bool flip = false,
                     double stretch = 1) {
        fx_place(g, sprite(e, key), pt(ax, ay), p, (float)width, (float)ang, (float)alpha, flip, (float)stretch);
    };
    if (sk == "dog") {
        place("muzzle", 0.5, 0.52, f.at(lnose.x, lnose.y - 0.16f), 1.48 * d, a, 0.74);
        if (open > 0.05) place("tongue", 0.5, 0.95, mouth, 0.5 * d, a + 0.04 * std::sin(7 * t), 1, false, 0.55 + 0.75 * open);
        place("dogEar", 0.82, 0.2, f.at(-0.74f, 0.8f), 1.18 * d * nearK, a + 0.08 + sway - lift * 0.35 + idle);
        place("dogEar", 0.82, 0.2, f.at(0.74f, 0.8f), 1.18 * d * farK, a - 0.08 + sway + lift * 0.35 - idle, 1, true);
        place("dogNose", 0.5, 0.55, nosePt, 0.62 * d, a);
    } else if (sk == "cat") {
        for (int side = -1; side <= 1; side += 2) place("blush", 0.5, 0.5, f.at(side * 0.95f, -0.78f), 0.75 * d, a);
        place("catEar", 0.5, 0.1, f.at(-0.64f, 1.08f), 0.9 * d * nearK, a + 0.16 + sway * 0.4 + idle * 0.5);
        place("catEar", 0.5, 0.1, f.at(0.64f, 1.08f), 0.9 * d * farK, a - 0.16 + sway * 0.4 - idle * 0.5, 1, true);
        place("whiskers", 0.5, 0.5, f.at(lnose.x, lnose.y - 0.2f), 2.7 * d, a + 0.02 * std::sin(3 * t));
        place("catNose", 0.5, 0.84, nosePt, 0.42 * d, a);
    } else if (sk == "bunny") {
        for (int side = -1; side <= 1; side += 2) place("blush", 0.5, 0.5, f.at(side * 0.95f, -0.78f), 0.7 * d, a);
        place("bunnyEar", 0.5, 0.07, f.at(-0.36f, 1.16f), 0.58 * d * nearK, a + 0.1 + sway * 0.8 + lift * 0.5 + idle);
        place("bunnyEar", 0.5, 0.07, f.at(0.36f, 1.16f), 0.58 * d * farK, a - 0.1 + sway * 0.8 - lift * 0.5 - idle, 1, true);
        if (open > 0.05) place("teeth", 0.5, 0.95, upperLip, 0.42 * d, a);
        place("catNose", 0.5, 0.84, nosePt, 0.34 * d, a);
    } else if (sk == "shades") {
        place("shades", 0.5, 0.5, f.at(0, -0.02f), 2.15 * d, a);
    } else if (sk == "crown") {
        place("crown", 0.5, 0.05, f.at(0, 1.35f), 1.9 * d, a);
    }
}

const wchar_t *const HEART[] = {L"\u2764\uFE0F", L"\U0001F496", L"\U0001F495"};
const wchar_t *const THUMBS[] = {L"\U0001F44D", L"\U0001F389"};
const wchar_t *const PEACE[] = {L"\u270C\uFE0F", L"\u2728"};
const wchar_t *const ROCK[] = {L"\U0001F918", L"\U0001F525"};
const wchar_t *const WAVE[] = {L"\U0001F44B", L"\U0001F44B", L"\u2728"};
const wchar_t *const CLAP[] = {L"\U0001F44F", L"\U0001F44F", L"\u2728"};
const wchar_t *const SPARKLE[] = {L"\u2728"};

void confettiBurst(FxEngine &e, int W, int H, double t, bool force) {
    if (!force && t - e.lastConfetti < 2.5) return;
    e.lastConfetti = t;
    double k = H / 1080.0;
    for (int i = 0; i < 70; i++) {
        Part p;
        p.key = "confetti-" + std::to_string(i % 6);
        p.p = pt(rnd(e.rng, 0, W), H + rnd(e.rng, 0, 160) * k);
        p.v = pt(rnd(e.rng, -60, 60) * k, rnd(e.rng, -220, -60) * k);
        p.size = rnd(e.rng, 18, 34) * k;
        p.rot = rnd(e.rng, 0, 6.28);
        p.spin = rnd(e.rng, -6, 6);
        p.max = rnd(e.rng, 2.4, 3.4);
        p.g = -120 * k;
        e.parts.push_back(p);
    }
    if (e.parts.size() > 160) e.parts.erase(e.parts.begin(), e.parts.begin() + (ptrdiff_t)(e.parts.size() - 160));
}

void spawn(FxEngine &e, const Ev &ev, P2 at, int W, int H, double t) {
    if (ev.name == "confetti") { confettiBurst(e, W, H, t, false); return; }
    bool burst = ev.name != "heart";
    if (burst) {
        if (t - e.lastBurst < 1.2) return;
        e.lastBurst = t;
    }
    const wchar_t *const *set = SPARKLE;
    size_t n = 1;
    if (ev.name == "heart") { set = HEART; n = 3; }
    else if (ev.name == "thumbs") { set = THUMBS; n = 2; }
    else if (ev.name == "peace") { set = PEACE; n = 2; }
    else if (ev.name == "rock") { set = ROCK; n = 2; }
    else if (ev.name == "wave") { set = WAVE; n = 3; }
    else if (ev.name == "clap") { set = CLAP; n = 3; }
    double k = H / 1080.0;
    for (int i = 0; i < (burst ? 10 : 2); i++) {
        Part p;
        p.emo = set[std::uniform_int_distribution<size_t>(0, n - 1)(e.rng)];
        double ang = rnd(e.rng, 0.25 * PI, 0.75 * PI), speed = rnd(e.rng, 180, 420) * k;
        p.p = at;
        p.v = pt(std::cos(ang) * speed * (burst ? 1.2 : 0.5), std::sin(ang) * speed);
        p.size = rnd(e.rng, 70, 130) * k;
        p.spin = rnd(e.rng, -1.5, 1.5);
        p.max = rnd(e.rng, 1.4, 2.4);
        p.g = (burst ? -260 : 40) * k;
        e.parts.push_back(p);
    }
    if (e.parts.size() > 120) e.parts.erase(e.parts.begin(), e.parts.begin() + (ptrdiff_t)(e.parts.size() - 120));
}

void tears(FxEngine &e, const FxFace &f) {
    double a = f.angle(), u = f.unit();
    for (const auto *eye : {&f.leftEye, &f.rightEye}) {
        if (eye->empty()) continue;
        P2 low = (*eye)[0];
        float ly = 1e9f;
        for (auto &q : *eye) { float y = f.local(q).y; if (y < ly) { ly = y; low = q; } }
        Part p;
        p.key = "drop";
        p.p = low;
        p.v = pt(std::sin(a) * 60, -std::cos(a) * 60);
        p.size = u * 0.16;
        p.rot = a;
        p.max = 1.6;
        p.g = -120;
        e.parts.push_back(p);
    }
}

void particles(FxEngine &e, Graphics &g, int W, int H, double dt) {
    std::vector<Part> keep;
    for (auto &p : e.parts) {
        p.life += dt;
        p.v.y += (float)(p.g * dt);
        p.p = p.p + p.v * (float)dt;
        p.rot += p.spin * dt;
        if (p.life >= p.max || p.p.x < -200 || p.p.x > W + 200 || p.p.y < -200 || p.p.y > H + 400) continue;
        double fade = std::min(1.0, (p.max - p.life) / 0.4) * std::min(1.0, p.life / 0.12);
        const FxSprite &s = p.emo.empty() ? sprite(e, p.key) : emojiSprite(e, p.emo);
        float hgt = p.emo.empty() ? (float)s.h / (float)s.w : 1.f;
        (void)hgt;
        fx_place(g, s, pt(0.5, 0.5), p.p, (float)p.size, (float)p.rot, (float)fade);
        keep.push_back(p);
    }
    e.parts.swap(keep);
}

/* Cosmetic estimates (never a diagnosis): fine texture and redness on the cheeks, coarse lines on the forehead and
 * beside the eyes, each the mean distance of a channel from its own blur. */
double highPass(FxImg img, const std::vector<std::array<int, 4>> &rects, int mode, double sigma) {
    double sum = 0;
    size_t cnt = 0;
    int r = std::max(1, (int)std::lround((std::sqrt(4 * sigma * sigma + 1) - 1) / 2));
    for (auto &rc : rects) {
        int x0 = std::max(0, rc[0]), y0 = std::max(0, rc[1]), x1 = std::min(img.w, rc[2]), y1 = std::min(img.h, rc[3]);
        int w = x1 - x0, h = y1 - y0;
        if (w < 4 || h < 4) continue;
        std::vector<float> a((size_t)w * h), b, tmp((size_t)w * h);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const unsigned char *p = img.at(x0 + x, y0 + y);
                float B = p[0] / 255.f, G = p[1] / 255.f, R = p[2] / 255.f;
                a[(size_t)y * w + x] = mode == 2 ? R - 0.5f * G - 0.5f * B : 0.299f * R + 0.587f * G + 0.114f * B;
            }
        b = a;
        for (int pass = 0; pass < 3; pass++) {
            for (int y = 0; y < h; y++) {
                float s = 0; int n = 0;
                for (int x = 0; x <= r && x < w; x++) { s += b[(size_t)y * w + x]; n++; }
                for (int x = 0; x < w; x++) {
                    tmp[(size_t)y * w + x] = s / (float)n;
                    int o = x - r, i = x + r + 1;
                    if (o >= 0) { s -= b[(size_t)y * w + o]; n--; }
                    if (i < w) { s += b[(size_t)y * w + i]; n++; }
                }
            }
            for (int x = 0; x < w; x++) {
                float s = 0; int n = 0;
                for (int y = 0; y <= r && y < h; y++) { s += tmp[(size_t)y * w + x]; n++; }
                for (int y = 0; y < h; y++) {
                    b[(size_t)y * w + x] = s / (float)n;
                    int o = y - r, i = y + r + 1;
                    if (o >= 0) { s -= tmp[(size_t)o * w + x]; n--; }
                    if (i < h) { s += tmp[(size_t)i * w + x]; n++; }
                }
            }
        }
        for (size_t i = 0; i < a.size(); i++) sum += std::fabs(a[i] - b[i]);
        cnt += a.size();
    }
    return cnt ? sum / (double)cnt : -1;
}

void measureSkin(FxEngine &e, FxImg img, const FxFace &f, const double crop[4]) {
    double unit = f.unit(), r = unit * 0.28;
    auto box = [&](double u, double v, double s) {
        P2 c = f.at((float)u, (float)v);
        return std::array<int, 4>{(int)(c.x - r * s), (int)(c.y - 0.7 * r * s), (int)(c.x + r * s), (int)(c.y + 0.7 * r * s)};
    };
    std::vector<std::array<int, 4>> cheeks = {box(-0.55, -0.75, 1), box(0.55, -0.75, 1)};
    std::vector<std::array<int, 4>> lines = {box(0, 0.75, 1.3), box(-0.95, 0.05, 0.7), box(0.95, 0.05, 0.7)};
    for (auto &c : cheeks) {
        int w = std::min(img.w, c[2]) - std::max(0, c[0]), h = std::min(img.h, c[3]) - std::max(0, c[1]);
        if (w <= 8 || h <= 8) return;
    }
    double fine = highPass(img, cheeks, 0, unit * 0.012), coarse = highPass(img, lines, 1, unit * 0.04),
           spots = highPass(img, cheeks, 2, unit * 0.03);
    if (fine < 0 || coarse < 0 || spots < 0) return;
    auto score = [](double v, double lo, double hi) { return clampd((v - lo) / (hi - lo), 0, 1) * 100; };
    double tx = score(fine, 0.006, 0.05), wr = score(coarse, 0.01, 0.07), ac = score(spots, 0.004, 0.04);
    if (e.texture < 0) { e.texture = tx; e.wrinkles = wr; e.acne = ac; }
    else {
        e.texture = 0.8 * e.texture + 0.2 * tx;
        e.wrinkles = 0.8 * e.wrinkles + 0.2 * wr;
        e.acne = 0.8 * e.acne + 0.2 * ac;
    }
    /* LOOK AGE (age.h): mesh in picture pixels, rows top down, then the fitted read-out; for fun only. */
    if (age_fitted()) {
        float pts[468][2], feat[AGE_N];
        for (int i = 0; i < 468; i++) {
            pts[i][0] = (float)((e.face.p[i].x - crop[0]) / crop[2] * img.w);
            pts[i][1] = (float)((e.face.p[i].y - crop[1]) / crop[3] * img.h);
        }
        if (age_features(img.px, img.w, img.h, pts, feat)) {
            double a = age_years(feat);
            e.lookAge = e.lookAge < 0 ? a : 0.8 * e.lookAge + 0.2 * a;
        }
    }
    e.skinText = L"texture " + std::to_wstring((int)std::lround(e.texture)) + L" \u00B7 lines " +
                 std::to_wstring((int)std::lround(e.wrinkles)) + L" \u00B7 redness " + std::to_wstring((int)std::lround(e.acne));
    if (e.lookAge > 0) e.skinText += L" \u00B7 look age " + std::to_wstring((int)std::lround(e.lookAge));
}

// MARK: background

/* The picture shown behind the person, at the frame's size (rows top down), or false for none. */
const Buf *background(FxEngine &e, const FxSettings &S, const FxImg &img, double t, Buf &out) {
    int W = img.w, H = img.h;
    double k = H / 1080.0;
    if (W != e.sceneW || H != e.sceneH) {
        e.scenes.clear(); e.flow.clear(); e.bokehLayers.clear(); e.mediaBuf.clear();
        e.sceneW = W; e.sceneH = H;
    }
    auto cached = [&](const std::string &name) -> const Buf & {
        Buf &b = e.scenes[name];
        if (b.empty()) drawScene(name, b, W, H);
        return b;
    };
    if (S.bg == "blur") {
        /* a quarter-size picture blurred by sigma/4 looks the same once scaled back, at 1/16 of the work */
        int hw = std::max(2, W / 4), hh = std::max(2, H / 4);
        Buf half((size_t)hw * hh * 4);
        fx_scale(img.px, W, H, half.data(), hw, hh);
        fx_blur(half.data(), hw, hh, (float)(S.blur / 4));
        out.resize((size_t)W * H * 4);
        fx_scale(half.data(), hw, hh, out.data(), W, H);
        return &out;
    }
    if (S.bg == "custom" && !S.media.empty()) {
        if (e.mediaPath != S.media || e.mediaBuf.empty()) {
            e.mediaPath = S.media;
            e.mediaBuf.clear();
            fx_gdiplus_start();
            std::unique_ptr<Bitmap> pic(Bitmap::FromFile(S.media.c_str()));
            if (pic && pic->GetLastStatus() == Ok && pic->GetWidth() > 0 && pic->GetHeight() > 0) {
                e.mediaBuf.assign((size_t)W * H * 4, 0);
                Bitmap dst(W, H, W * 4, PixelFormat32bppRGB, e.mediaBuf.data());
                Graphics g(&dst);
                g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
                double pw = pic->GetWidth(), ph = pic->GetHeight(), sc = std::max(W / pw, H / ph);
                double dw = pw * sc, dh = ph * sc;
                g.DrawImage(pic.get(), RectF((REAL)((W - dw) / 2), (REAL)((H - dh) / 2), (REAL)dw, (REAL)dh));
            }
        }
        if (!e.mediaBuf.empty()) return &e.mediaBuf;
        return &cached("studio");
    }
    if (S.bg == "fixed") {
        const std::string &n = S.scene;
        return &cached(n == "grid" || n == "sunset" || n == "office" ? n : "studio");
    }
    if (S.bg == "dynamic") {
        const std::string &n = S.scene;
        if (n == "flow") {
            double off = std::fmod(t * 60, 120);
            int o = (int)(off / 4) * 4;
            if (e.flow.size() > 60) e.flow.clear();
            Buf &b = e.flow[o];
            if (b.empty()) drawScene("flow", b, W, H, o);
            return &b;
        } else if (n == "bokeh") {
            out = cached("office");
            int pad = (int)std::lround(120 * k), LW = W + 2 * pad, LH = H + 2 * pad;
            if (e.bokehLayers.empty()) {
                for (int i = 0; i < 3; i++) {
                    FxSprite L(LW, LH);
                    {
                        auto g = L.gfx();
                        bokeh(*g, LW, LH, 11 + (uint64_t)i * 31, {col(0.27, 0.84, 0.17, 0.35), col(0.6, 0.3, 1, 0.3), col(0.2, 0.7, 1, 0.3)}, k);
                    }
                    blurBitmap(*L.bmp, (10 + i * 8) * k);
                    Buf px((size_t)LW * LH * 4);
                    BitmapData d;
                    Rect rr(0, 0, LW, LH);
                    if (L.bmp->LockBits(&rr, ImageLockModeRead, PixelFormat32bppPARGB, &d) == Ok) {
                        for (int y = 0; y < LH; y++) std::memcpy(px.data() + (size_t)y * LW * 4, (unsigned char *)d.Scan0 + (size_t)y * d.Stride, (size_t)LW * 4);
                        L.bmp->UnlockBits(&d);
                    }
                    e.bokehLayers.push_back(std::move(px));
                }
            }
            for (int i = 0; i < 3; i++) {
                double kk = i + 1;
                int dx = (int)std::lround((-120 + std::sin(t * 0.3 * kk) * 110) * k), dy = (int)std::lround((-120 + std::cos(t * 0.23 * kk) * 110) * k);
                const Buf &L = e.bokehLayers[(size_t)i];
                fx_par(H, [&](int ya, int yb) {
                for (int y = ya; y < yb; y++) {
                    int yUp = H - 1 - y, lyUp = yUp - dy, lrow = LH - 1 - lyUp;
                    if (lrow < 0 || lrow >= LH) continue;
                    unsigned char *o = out.data() + (size_t)y * W * 4;
                    const unsigned char *l = L.data() + (size_t)lrow * LW * 4;
                    for (int x = 0; x < W; x++) {
                        int lx = x - dx;
                        if (lx < 0 || lx >= LW) continue;
                        const unsigned char *q = l + lx * 4;
                        int ia = 255 - q[3];
                        if (q[3] == 0) continue;
                        for (int c = 0; c < 3; c++) o[x * 4 + c] = (unsigned char)std::min(255, q[c] + ((o[x * 4 + c] * (ia + (ia >> 7))) >> 8));
                    }
                }
                });
            }
        } else if (n == "pulse") {
            out = cached("grid");
            double hue = std::sin(t * 0.6) * 1.2, gain = std::pow(2.0, 0.4 * std::sin(t * 2.2));
            double c = std::cos(hue), s = std::sin(hue);
            double m[3][3] = {{0.213 + c * 0.787 - s * 0.213, 0.715 - c * 0.715 - s * 0.715, 0.072 - c * 0.072 + s * 0.928},
                              {0.213 - c * 0.213 + s * 0.143, 0.715 + c * 0.285 + s * 0.140, 0.072 - c * 0.072 - s * 0.283},
                              {0.213 - c * 0.213 - s * 0.787, 0.715 - c * 0.715 + s * 0.715, 0.072 + c * 0.928 + s * 0.072}};
            int mi[3][3];
            for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) mi[i][j] = (int)std::lround(m[i][j] * gain * 1024);
            unsigned char *op = out.data();
            fx_par(H, [&](int ya, int yb) {
            for (size_t i = (size_t)ya * W * 4, iend = (size_t)yb * W * 4; i < iend; i += 4) {
                unsigned char *o2 = op;
                int B = o2[i], G = o2[i + 1], R = o2[i + 2];
                int r2 = (mi[0][0] * R + mi[0][1] * G + mi[0][2] * B) >> 10;
                int g2 = (mi[1][0] * R + mi[1][1] * G + mi[1][2] * B) >> 10;
                int b2 = (mi[2][0] * R + mi[2][1] * G + mi[2][2] * B) >> 10;
                o2[i] = (unsigned char)std::clamp(b2, 0, 255);
                o2[i + 1] = (unsigned char)std::clamp(g2, 0, 255);
                o2[i + 2] = (unsigned char)std::clamp(r2, 0, 255);
            }
            });
        } else {  // aurora
            int sw = std::max(8, W / 8), sh = std::max(8, H / 8);
            Buf lowres((size_t)sw * sh * 4, 255);
            const double blobs[3][5] = {{0.2, 0.9, 0.4, 0.21, 0}, {0.1, 0.6, 0.9, 0.17, 2}, {0.6, 0.2, 0.9, 0.13, 4}};
            double cx[3], cy[3], rad = sw * 0.45;
            for (int b = 0; b < 3; b++) {
                cx[b] = sw * (0.5 + 0.35 * std::sin(t * blobs[b][3] + blobs[b][4]));
                cy[b] = sh * (0.55 + 0.3 * std::cos(t * blobs[b][3] * 1.3 + blobs[b][4]));
            }
            for (int y = 0; y < sh; y++)
                for (int x = 0; x < sw; x++) {
                    double rgb[3] = {0.02, 0.03, 0.05};
                    double px = x + 0.5, py = sh - 1 - y + 0.5;
                    for (int b = 0; b < 3; b++) {
                        double d = std::hypot(px - cx[b], py - cy[b]), w = std::max(0.0, 1 - d / rad) * 0.8;
                        for (int c = 0; c < 3; c++) rgb[c] += blobs[b][c] * w;
                    }
                    unsigned char *o = lowres.data() + ((size_t)y * sw + x) * 4;
                    o[0] = (unsigned char)clampd(rgb[2] * 255 + 0.5, 0, 255);
                    o[1] = (unsigned char)clampd(rgb[1] * 255 + 0.5, 0, 255);
                    o[2] = (unsigned char)clampd(rgb[0] * 255 + 0.5, 0, 255);
                }
            out.resize((size_t)W * H * 4);
            fx_scale(lowres.data(), sw, sh, out.data(), W, H);
        }
        return &out;
    }
    return nullptr;
}

void shake(FxImg img, double left) {
    double t = 0.8 - left, fade = left / 0.8, amp = img.w * 0.022 * fade;
    double dx = amp * std::sin(70 * t), dy = 0.6 * amp * std::sin(53 * t + 1);
    Buf copy(img.px, img.px + (size_t)img.w * img.h * 4);
    FxImg src{copy.data(), img.w, img.h};
    double cx = img.w / 2.0, cy = img.h / 2.0;
    fx_par(img.h, [&](int ja, int jb) {
        for (int j = ja; j < jb; j++)
            for (int i = 0; i < img.w; i++) {
                double sx = cx + (i + 0.5 - cx - dx) / 1.06, sy = cy + (j + 0.5 - cy - dy) / 1.06;
                sample(src, (float)sx, (float)sy, img.at(i, j));
            }
    });
}

}  // namespace

FxEngine *fxe_new() {
    fx_gdiplus_start();
    return new FxEngine();
}

void fxe_ml(FxEngine *e, const FxSettings &S, const FxMl &ml) {
    std::lock_guard<std::mutex> lk(e->mu);
    unsigned long long tick = GetTickCount64();
    double t = now_s();
    if (ml.at_face && ml.at_face != e->lastAtFace) {
        e->lastAtFace = ml.at_face;
        e->faceSeen = ml.at_face;
        smoothFace(*e, ml.face);
        e->hasFace = true;
        double dt = e->lastFaceT < 0 ? 0 : std::min(0.5, t - e->lastFaceT);
        if (e->lastFaceT >= 0 && t - e->lastFaceT > 2) e->restT = 0;
        e->lastFaceT = t;
        const double full[4] = {0, 0, 1, 1};
        FxFace f = fx_face_from_mesh(e->face, (int)(e->aspect * 1000), 1000, full);
        if (S.tears && isPouting(*e, f, dt)) e->cryUntil = t + 1.5;
    }
    if (e->hasFace && tick - e->faceSeen > 1000) e->hasFace = false;
    if (ml.at_mask && ml.at_mask != e->lastAtMask) {
        e->lastAtMask = ml.at_mask;
        e->maskSeen = ml.at_mask;
        std::memcpy(e->mask.data(), ml.mask, (size_t)MP_MASK * MP_MASK);
    }
    if (ml.at_hands && ml.at_hands != e->lastAtHands) {
        e->lastAtHands = ml.at_hands;
        if (ml.nhands > 0) e->handsSeen = ml.at_hands;
        gestures(*e, S, ml, t);
    }
}

void fxe_render(FxEngine *e, unsigned char *bgra, int w, int h, const FxSettings &S, const double crop[4]) {
    if (!e || !bgra || w < 16 || h < 16) return;
    std::lock_guard<std::mutex> lk(e->mu);
    double t = now_s();
    double dt = e->lastRender < 0 ? 1.0 / 30 : std::min(0.1, t - e->lastRender);
    e->lastRender = t;
    e->frameNo++;
    e->aspect = (w / crop[2]) / (h / crop[3]);
    unsigned long long tick = GetTickCount64();
    FxImg img{bgra, w, h};
    static const bool prof = GetEnvironmentVariableA("FX_PROF", nullptr, 0) > 0;
    double pt0 = now_s(), ptl = pt0;
    char pbuf[256] = ""; int pn = 0;
    auto lap = [&](const char *nm) { if (!prof) return; double n2 = now_s(); if (pn < (int)sizeof pbuf) { int k = snprintf(pbuf + pn, sizeof pbuf - (size_t)pn, " %s %.1f", nm, (n2 - ptl) * 1000); if (k > 0) pn = std::min(pn + k, (int)sizeof pbuf); } ptl = n2; };
    bool faceLive = e->hasFace && tick - e->faceSeen < 1000;
    bool maskLive = e->maskSeen && tick - e->maskSeen < 1500;
    std::vector<FxFace> faces;
    if (faceLive) faces.push_back(fx_face_from_mesh(e->face, w, h, crop));
    FxMask fm{e->mask.data(), crop, w, h};

    // skin metrics on the raw frame
    if (S.skinMetrics) {
        if (!faces.empty() && e->frameNo % 15 == 0) measureSkin(*e, img, faces[0], crop);
    } else {
        e->skinText.clear();
        e->texture = -1;
        e->lookAge = -1;
    }
    lap("metrics");
    // eye contact
    if (S.eyes && !faces.empty()) {
        Buf copy(bgra, bgra + (size_t)w * h * 4);
        FxImg src{copy.data(), w, h};
        for (auto &f : faces) eyeContact(img, src, f, clampd(S.eyeStrength, 0, 1));
    }
    lap("eyes");
    // background
    if (S.bg != "none" && maskLive) {
        const Buf *bgp = background(*e, S, img, t, e->bgWork);
        if (bgp && bgp->size() == (size_t)w * h * 4) {
            lap("bggen");
            if (e->fullAt != e->maskSeen || e->fullW != w || e->fullH != h || std::memcmp(e->fullCrop, crop, sizeof e->fullCrop)) {
                fm.full(e->fullMask, 3);
                e->fullAt = e->maskSeen; e->fullW = w; e->fullH = h;
                std::memcpy(e->fullCrop, crop, sizeof e->fullCrop);
            }
            lap("mask");
            const unsigned char *m = e->fullMask.data();
            const unsigned char *bp = bgp->data();
            fx_par(h, [&](int ya, int yb) {
                for (size_t i = (size_t)ya * w, n = (size_t)yb * w; i < n; i++) {
                    int a = m[i] + (m[i] >> 7), ia = 256 - a;  // 0..256
                    unsigned char *o = bgra + i * 4;
                    const unsigned char *b = bp + i * 4;
                    for (int c = 0; c < 3; c++) o[c] = (unsigned char)((a * o[c] + ia * b[c] + 128) >> 8);
                }
            });
        }
    }
    lap("bg");
    // looks
    if (S.wantsLooks()) looks_render(e->looks, img, faces, maskLive ? &fm : nullptr, S, (float)dt);
    // cute eyes, then skins
    if (!faces.empty() && (S.skin == "dog" || S.skin == "cat" || S.skin == "bunny")) {
        Buf copy(bgra, bgra + (size_t)w * h * 4);
        FxImg src{copy.data(), w, h};
        for (auto &f : faces) cuteEyes(img, src, f, S.skin == "dog" ? 0.2 : 0.18);
    }
    if (!faces.empty()) stepEars(*e, dt, faces[0].angle(), faces[0].eyeMid().y / std::max(1.f, faces[0].unit()));
    bool crying = t < e->cryUntil;
    bool draw = (S.skin != "none" && !faces.empty()) || !e->events.empty() || !e->parts.empty() || S.debug ||
                (crying && S.tears && !faces.empty()) || e->forceConfetti;
    if (draw) {
        FxCanvas cv(img);
        Graphics &g = *cv.g;
        if (S.skin != "none")
            for (size_t i = 0; i < faces.size(); i++) skins(*e, g, faces[i], S, t, i == 0);
        if (e->forceConfetti) { confettiBurst(*e, w, h, t, true); e->forceConfetti = false; }
        for (auto &ev : e->events) spawn(*e, ev, fx_point(ev.at, w, h, crop), w, h, t);
        e->events.clear();
        if (crying && S.tears && !faces.empty() && e->frameNo % 5 == 0) tears(*e, faces[0]);
        particles(*e, g, w, h, dt);
        if (S.debug)
            for (auto &f : faces) {
                Pen pen(col(0.27, 0.84, 0.17), 4);
                g.DrawRectangle(&pen, RectF(f.box.x, f.box.y, f.box.w, f.box.h));
            }
        g.Flush(FlushIntentionSync);
    }
    lap("draw");
    if (t < e->shakeUntil) shake(img, e->shakeUntil - t);
    lap("shake");
    if (prof) fprintf(stderr, "prof%s total %.1f\n", pbuf, (now_s() - pt0) * 1000);
}

FxStatus fxe_status(FxEngine *e) {
    FxStatus s{};
    if (!e) { s.gesture = "none"; return s; }
    std::lock_guard<std::mutex> lk(e->mu);
    unsigned long long tick = GetTickCount64();
    s.gesture = e->lastGesture;
    s.face = e->hasFace && tick - e->faceSeen < 1000;
    s.hands = e->handsSeen && tick - e->handsSeen < 1000;
    s.mask = e->maskSeen && tick - e->maskSeen < 1500;
    s.crying = now_s() < e->cryUntil;
    s.skin = e->skinText;
    return s;
}

void fxe_confetti(FxEngine *e) {
    if (!e) return;
    std::lock_guard<std::mutex> lk(e->mu);
    e->shakeUntil = now_s() + 0.8;
    e->forceConfetti = true;
}

void fxe_fire(FxEngine *e, const char *name, float x, float y) {
    if (!e || !name) return;
    std::lock_guard<std::mutex> lk(e->mu);
    if (std::strcmp(name, "tears") == 0) { e->cryUntil = now_s() + 1.5; return; }
    MpPt p{x, y, 0};
    std::string n = std::strcmp(name, "hearts") == 0 ? "heart" : name;  /* the panel says hearts, the detector heart */
    e->events.push_back({n, p});
    e->lastGesture = n;
}
