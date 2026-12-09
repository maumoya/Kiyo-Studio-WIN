/* fx-looks.cpp: Kiyo Studio looks, ported line for line from the Mac's Looks.swift. Original characters that
 * follow the mouth, eyes and brows, plus try-on (skin tone, haircut, clothes) and a cosmetic skin view. Every
 * shape is drawn here in code; nothing is downloaded. Frames stay on this PC and nothing is saved.
 * The skin view is cosmetic only (texture and evenness). It is never a medical reading.
 * Face units: 1 = the distance between the eyes; (0, 0) = between the eyes, v grows up the face. Canvases are
 * GDI+ sprites drawn y up (as Core Graphics), placed on the frame with fx_place. Core Image filters become
 * per-pixel loops in linear light (Core Image's working space). */
#include "fx-int.h"
#include <chrono>
#include <cstdint>
#include <cstring>
#include <map>

using namespace Gdiplus;

namespace {

constexpr double K = 80, U0 = 3, V0 = 3.5;   // face canvas: pixels per face unit, covers u -3...3, v -3.5...3.2
constexpr int W = 480, H = 536;
constexpr double KB = 60, BU0 = 4.5, BV0 = 9; // body canvas: u -4.5...4.5, v -9...-1.3
constexpr int BW = 540, BH = 462;
constexpr double PI = 3.14159265358979323846;
constexpr int MM = (int)MP_MASK;

using GP = std::unique_ptr<GraphicsPath>;
struct D2 { double x = 0, y = 0; };

/* What the face is doing right now, in face units. */
struct State {
    double open = 0;  // mouth 0...1
    double blinkL = 0, blinkR = 0;
    double brow = 0;  // -1 frown ... 1 raised
    D2 mouth{0, -1.3}, nose{0, -0.8};
    double t = 0;
    double blink() const { return (blinkL + blinkR) / 2; }
};

// MARK: drawing helpers

inline PointF pf(double x, double y) { return PointF((REAL)x, (REAL)y); }
inline Color col(double r, double g, double b, double a = 1) { return rgba((float)r, (float)g, (float)b, (float)a); }
inline Color withAlpha(const Color &c, double a) {
    return Color((BYTE)clampf((float)a * 255.f + 0.5f, 0, 255), c.GetR(), c.GetG(), c.GetB());
}

/* Face units to canvas pixels (y up). */
struct Map {
    double k, u0, v0;
    PointF operator()(double u, double v) const { return pf((u + u0) * k, (v + v0) * k); }
};

RectF ellipse(const Map &P, double u, double v, double rx, double ry) {
    PointF a = P(u - rx, v - ry), b = P(u + rx, v + ry);
    return RectF(a.X, a.Y, b.X - a.X, b.Y - a.Y);
}

GP newPath(bool evenOdd = false) { return std::make_unique<GraphicsPath>(evenOdd ? FillModeAlternate : FillModeWinding); }

/* A smooth curve through the points (Catmull-Rom). */
GP smooth(const std::vector<PointF> &pts, bool closed = true) {
    GP p = newPath();
    int n = (int)pts.size();
    if (n <= 2) return p;
    auto at = [&](int i) { return closed ? pts[(i + n) % n] : pts[std::max(0, std::min(n - 1, i))]; };
    p->StartFigure();
    for (int i = 0; i < (closed ? n : n - 1); i++) {
        PointF p0 = at(i - 1), p1 = at(i), p2 = at(i + 1), p3 = at(i + 2);
        p->AddBezier(p1, PointF(p1.X + (p2.X - p0.X) / 6, p1.Y + (p2.Y - p0.Y) / 6),
                     PointF(p2.X - (p3.X - p1.X) / 6, p2.Y - (p3.Y - p1.Y) / 6), p2);
    }
    if (closed) p->CloseFigure();
    return p;
}

GP polygon(const std::vector<PointF> &pts) {
    GP p = newPath();
    p->AddLines(pts.data(), (INT)pts.size());
    p->CloseFigure();
    return p;
}

void fillPath(Graphics &g, GraphicsPath &p, const Color &c) { SolidBrush b(c); g.FillPath(&b, &p); }
void fillEllipse(Graphics &g, const RectF &r, const Color &c) { SolidBrush b(c); g.FillEllipse(&b, r); }

/* Round joins and caps, as the Mac canvas sets. */
struct RoundPen : Pen {
    RoundPen(const Color &c, double width) : Pen(c, (REAL)width) {
        SetLineJoin(LineJoinRound);
        SetStartCap(LineCapRound);
        SetEndCap(LineCapRound);
    }
};

/* A linear gradient over the path that keeps its end colours past `from` and `to` (as Core Graphics'
 * drawsBeforeStartLocation / drawsAfterEndLocation): GDI+ tiles, so the line is stretched far out and the end
 * colours repeated. Colours are spread evenly (locations nil). */
void fillGradient(Graphics &g, GraphicsPath &path, const std::vector<Color> &cs, PointF from, PointF to, bool evenOdd = false) {
    FillMode old = path.GetFillMode();
    path.SetFillMode(evenOdd ? FillModeAlternate : FillModeWinding);
    float dx = to.X - from.X, dy = to.Y - from.Y, L = std::hypot(dx, dy);
    if (L < 1e-3f || cs.size() < 2) {
        fillPath(g, path, cs.front());
    } else {
        int N = (int)std::ceil(1500.f / L) + 1;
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
    path.SetFillMode(old);
}

/* A radial glow: `color` at the middle fading to clear at the rect's half width. */
void glow(Graphics &g, const RectF &r, const Color &color) {
    float cx = r.X + r.Width / 2, cy = r.Y + r.Height / 2, rad = std::fabs(r.Width / 2);
    if (rad < 0.5f) return;
    GraphicsPath ep;
    ep.AddEllipse(cx - rad, cy - rad, 2 * rad, 2 * rad);
    PathGradientBrush pb(&ep);
    pb.SetCenterPoint(PointF(cx, cy));
    pb.SetCenterColor(color);
    Color edge = withAlpha(color, 0);
    INT n = 1;
    pb.SetSurroundColors(&edge, &n);
    g.FillPath(&pb, &ep);
}

void star(Graphics &g, const Color &c, PointF at, double r, int points = 5, double inner = 0.45, double rot = 0) {
    std::vector<PointF> p;
    for (int i = 0; i < points * 2; i++) {
        double a = rot + PI / 2 + i * PI / points, rr = i % 2 == 0 ? r : r * inner;
        p.push_back(pf(at.X + std::cos(a) * rr, at.Y + std::sin(a) * rr));
    }
    SolidBrush b(c);
    g.FillPolygon(&b, p.data(), (INT)p.size());
}

void line(Graphics &g, const std::vector<PointF> &pts, const Color &c, double width) {
    if (pts.size() < 2) return;
    RoundPen pen(c, width);
    g.DrawLines(&pen, pts.data(), (INT)pts.size());
}

GP roundedRect(const RectF &r, float rad) {
    GP p = newPath();
    float d = 2 * rad;
    p->StartFigure();
    p->AddArc(r.X, r.Y, d, d, 180, 90);
    p->AddArc(r.X + r.Width - d, r.Y, d, d, 270, 90);
    p->AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0, 90);
    p->AddArc(r.X, r.Y + r.Height - d, d, d, 90, 90);
    p->CloseFigure();
    return p;
}

/* Multiplies the sprite by another sprite's coverage (its alpha), or by 1 - coverage: Core Graphics' anti-aliased
 * clip and the clear blend mode, which GDI+ clips do not do smoothly. */
void mulCoverage(FxSprite &dst, FxSprite &m, bool invert) {
    Rect r(0, 0, dst.w, dst.h);
    BitmapData a{}, b{};
    if (dst.bmp->LockBits(&r, ImageLockModeRead | ImageLockModeWrite, PixelFormat32bppPARGB, &a) != Ok) return;
    if (m.bmp->LockBits(&r, ImageLockModeRead, PixelFormat32bppPARGB, &b) != Ok) { dst.bmp->UnlockBits(&a); return; }
    for (int y = 0; y < dst.h; y++) {
        unsigned char *d = (unsigned char *)a.Scan0 + (size_t)y * a.Stride;
        const unsigned char *s = (const unsigned char *)b.Scan0 + (size_t)y * b.Stride;
        for (int x = 0; x < dst.w; x++) {
            unsigned k = s[x * 4 + 3];
            if (invert) k = 255 - k;
            if (k == 255) continue;
            for (int c = 0; c < 4; c++) d[x * 4 + c] = (unsigned char)((d[x * 4 + c] * k + 127) / 255);
        }
    }
    m.bmp->UnlockBits(&b);
    dst.bmp->UnlockBits(&a);
}

/* sRGB <-> linear light, as Core Image's working space. */
struct Lin {
    float s2l[256];
    unsigned char l2s[16384];
    Lin() {
        for (int i = 0; i < 256; i++) {
            double c = i / 255.0;
            s2l[i] = (float)(c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4));
        }
        for (int i = 0; i < 16384; i++) {
            double l = i / 16383.0, c = l <= 0.0031308 ? l * 12.92 : 1.055 * std::pow(l, 1 / 2.4) - 0.055;
            l2s[i] = (unsigned char)std::clamp((int)std::lround(c * 255), 0, 255);
        }
    }
    unsigned char out(float v) const { return l2s[std::clamp((int)(v * 16383.f + 0.5f), 0, 16383)]; }
    static float lin(double s) { return (float)(s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4)); }
};
const Lin &LIN() { static Lin l; return l; }

/* A soft oval over the face, `strength` at the middle fading to 0 at the edge (the Mac's CIRadialGradient
 * 55...100 scaled 1.3 x 1.85 face units, turned with the head, centred at at(0, -0.55)). Bounds are in y-up pixels. */
struct FaceOval {
    double cx, cy, c, s, sx, sy, strength;
    int x0, y0, x1, y1;
    FaceOval(const FxFace &f, int w, int h, double strength_) : strength(strength_) {
        P2 m = f.at(0, -0.55f);
        cx = m.x; cy = m.y;
        double a = f.angle(), u = f.unit();
        c = std::cos(a); s = std::sin(a);
        sx = 1.3 * u / 100; sy = 1.85 * u / 100;
        double A = 100 * sx, B = 100 * sy;
        double ex = std::sqrt(A * c * A * c + B * s * B * s), ey = std::sqrt(A * s * A * s + B * c * B * c);
        x0 = std::clamp((int)std::floor(cx - ex), 0, w); x1 = std::clamp((int)std::ceil(cx + ex), 0, w);
        y0 = std::clamp((int)std::floor(cy - ey), 0, h); y1 = std::clamp((int)std::ceil(cy + ey), 0, h);
    }
    float at(double x, double y) const {
        double dx = x - cx, dy = y - cy, lx = (dx * c + dy * s) / sx, ly = (-dx * s + dy * c) / sy;
        double r = std::sqrt(lx * lx + ly * ly);
        return (float)(r <= 55 ? strength : r >= 100 ? 0 : strength * (100 - r) / 45);
    }
};

} // namespace

struct FxLooks {
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    double browBase[2] = {0, 0};
    bool hasBase[2] = {false, false};
    std::map<std::string, std::unique_ptr<FxSprite>> cache;
    std::map<std::string, std::vector<unsigned char>> raw;  // the cached sprites' PARGB pixels (top down)
    std::unique_ptr<FxSprite> art;      // the character, drawn every frame
    std::vector<unsigned char> artPx;   // its pixels
    std::vector<unsigned char> tmp;     // the dressed frame (outfit)
    std::vector<unsigned char> blurred; // the blurred face region (skin view)
    std::vector<float> mu;              // mask column weights (outfit)
    std::vector<int> mx0, mx1;
};

FxLooks *looks_new() { return new FxLooks(); }

namespace {

// MARK: face reading

State readState(FxLooks *l, const FxFace &f, int index, double t) {
    State st;
    st.t = t;
    if (!f.innerLips.empty()) {
        double lo = 1e9, hi = -1e9, sx = 0;
        for (auto &p : f.innerLips) { P2 q = f.local(p); lo = std::min(lo, (double)q.y); hi = std::max(hi, (double)q.y); sx += q.x; }
        st.open = std::min(1.0, std::max(0.0, (hi - lo - 0.1) / 0.4));
        st.mouth = {sx / f.innerLips.size(), (hi + lo) / 2};
    }
    if (!f.nose.empty()) {
        P2 low = f.local(f.nose[0]);
        for (auto &p : f.nose) { P2 q = f.local(p); if (q.y < low.y) low = q; }
        st.nose = {low.x, low.y};
    }
    auto blink = [&](const std::vector<P2> &e) -> double {
        if (e.size() < 4) return 0;
        double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
        for (auto &p : e) { P2 q = f.local(p); x0 = std::min(x0, (double)q.x); x1 = std::max(x1, (double)q.x); y0 = std::min(y0, (double)q.y); y1 = std::max(y1, (double)q.y); }
        if (!(x1 > x0)) return 0;
        return std::min(1.0, std::max(0.0, (0.25 - (y1 - y0) / (x1 - x0)) / 0.13));
    };
    P2 a, b;
    f.eyes(a, b);
    P2 ea = f.eyeA();
    bool leftIsA = ea.x == a.x && ea.y == a.y;
    st.blinkL = blink(leftIsA ? f.leftEye : f.rightEye);
    st.blinkR = blink(leftIsA ? f.rightEye : f.leftEye);
    size_t nb = f.leftBrow.size() + f.rightBrow.size();
    if (nb) {
        double y = 0;
        for (auto &p : f.leftBrow) y += f.local(p).y;
        for (auto &p : f.rightBrow) y += f.local(p).y;
        y /= (double)nb;
        double base = l->hasBase[index] ? l->browBase[index] : y;
        st.brow = std::max(-1.0, std::min(1.0, (y - base) / 0.08));
        l->browBase[index] = base * 0.98 + y * 0.02;  // learns this person's resting brows (~2 s)
        l->hasBase[index] = true;
    }
    return st;
}

// MARK: placing a canvas on the face

/* Reads a sprite's premultiplied pixels (top down) once, so placing it is a plain loop, not a GDI+ DrawImage over
 * the whole frame (that cost 25-50 ms a call at 1280x720). */
void grab(const FxSprite &spr, std::vector<unsigned char> &out) {
    out.assign((size_t)spr.w * spr.h * 4, 0);
    Rect r(0, 0, spr.w, spr.h);
    BitmapData bd{};
    if (spr.bmp->LockBits(&r, ImageLockModeRead, PixelFormat32bppPARGB, &bd) != Ok) return;
    for (int y = 0; y < spr.h; y++) memcpy(&out[(size_t)y * spr.w * 4], (unsigned char *)bd.Scan0 + (size_t)y * bd.Stride, (size_t)spr.w * 4);
    spr.bmp->UnlockBits(&bd);
}

/* Places sprite pixels (sw x sh, PARGB top down) on the picture the way fx_place does: the sprite point `anchor`
 * (0..1, y up) lands on p, `width` pixels wide, turned by `angle` (y up). Bilinear, premultiplied source-over, only
 * over the sprite's footprint. */
void blit(FxImg img, const unsigned char *sp, int sw, int sh, double ax, double ay, P2 p, double width, double angle) {
    if (!sp || sw <= 1 || sh <= 1 || width <= 0.5) return;
    double k = width / sw, c = std::cos(angle), s = std::sin(angle);
    double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
    for (int cy : {0, sh}) for (int cx : {0, sw}) {
        double dx = (cx - ax * sw) * k, dy = (cy - ay * sh) * k;
        double px = p.x + dx * c - dy * s, py = p.y + dx * s + dy * c;
        x0 = std::min(x0, px); x1 = std::max(x1, px); y0 = std::min(y0, py); y1 = std::max(y1, py);
    }
    int ix0 = std::clamp((int)std::floor(x0) - 1, 0, img.w), ix1 = std::clamp((int)std::ceil(x1) + 1, 0, img.w);
    int iy0 = std::clamp((int)std::floor(y0) - 1, 0, img.h), iy1 = std::clamp((int)std::ceil(y1) + 1, 0, img.h);
    // Inverse map: picture (x, y up) -> sprite (u right, v up), in sprite pixels; sample at pixel centres.
    const double ik = 1 / k;
    const double ux = c * ik, uy = s * ik, vx = -s * ik, vy = c * ik;
    for (int y = iy0; y < iy1; y++) {
        unsigned char *row = img.at(0, y);
        double qy = y + 0.5 - p.y, qx = ix0 + 0.5 - p.x;
        double u = qx * ux + qy * uy + ax * sw - 0.5;
        double v = qx * vx + qy * vy + ay * sh;  // y up
        for (int x = ix0; x < ix1; x++, u += ux, v += vx) {
            double r = sh - v - 0.5;  // row, top down
            if (u <= -1 || r <= -1 || u >= sw || r >= sh) continue;
            int u0 = (int)std::floor(u), r0 = (int)std::floor(r);
            int fu = (int)((u - u0) * 256), fr = (int)((r - r0) * 256);
            int w00 = (256 - fu) * (256 - fr), w10 = fu * (256 - fr), w01 = (256 - fu) * fr, w11 = fu * fr;
            if (u0 < 0) { w00 = w01 = 0; }
            if (u0 + 1 >= sw) { w10 = w11 = 0; }
            if (r0 < 0) { w00 = w10 = 0; }
            if (r0 + 1 >= sh) { w01 = w11 = 0; }
            int uc = std::max(u0, 0), rc = std::max(r0, 0), uc1 = std::min(u0 + 1, sw - 1), rc1 = std::min(r0 + 1, sh - 1);
            const unsigned char *a = sp + ((size_t)rc * sw + uc) * 4, *b = sp + ((size_t)rc * sw + uc1) * 4;
            const unsigned char *d = sp + ((size_t)rc1 * sw + uc) * 4, *e = sp + ((size_t)rc1 * sw + uc1) * 4;
            int al = (a[3] * w00 + b[3] * w10 + d[3] * w01 + e[3] * w11 + 32768) >> 16;
            if (al <= 0) continue;
            unsigned char *o = row + (size_t)x * 4;
            int inv = 255 - al;
            for (int ch = 0; ch < 3; ch++) {
                int sv = (a[ch] * w00 + b[ch] * w10 + d[ch] * w01 + e[ch] * w11 + 32768) >> 16;
                o[ch] = (unsigned char)std::min(255, sv + (o[ch] * inv + 127) / 255);
            }
        }
    }
}

/* Maps a face canvas (or a body canvas) onto the picture so it turns and scales with the head. */
void place(FxImg img, const std::vector<unsigned char> &px, int sw, int sh, const FxFace &f, bool body) {
    double k = body ? KB : K, u0 = body ? BU0 : U0, v0 = body ? BV0 : V0;
    blit(img, px.data(), sw, sh, u0 * k / sw, v0 * k / sh, f.eyeMid(), (double)sw * f.unit() / k, body ? f.angle() * 0.3 : f.angle());
}

// MARK: characters (original designs only)

void drawCharacter(Graphics &g, const std::string &kind, const State &st) {
    const Map P{K, U0, V0};
    const double k = K, t = st.t;
    if (kind == "wizard") {
        // A teal pointed hat with gold stars and a moon, a star-dotted high collar, sparkles when you talk.
        double lift = 0.15 * st.brow, sway = 0.08 * std::sin(t * 1.3);
        GP cone = smooth({P(-1.25, 1.2 + lift), P(-0.6, 2.0 + lift), P(0.35 + sway, 2.9 + lift), P(0.75 + sway, 3.1 + lift),
                          P(0.55, 2.3 + lift), P(1.25, 1.2 + lift)});
        fillGradient(g, *cone, {col(0.12, 0.6, 0.62), col(0.03, 0.24, 0.34)}, P(-1, 1.2), P(1, 3));
        fillEllipse(g, ellipse(P, 0, 1.15 + lift, 1.95, 0.3), col(0.03, 0.3, 0.38));
        fillEllipse(g, ellipse(P, 0, 1.2 + lift, 1.75, 0.2), col(0.07, 0.45, 0.5));
        GP band = smooth({P(-1.2, 1.25 + lift), P(0, 1.33 + lift), P(1.2, 1.25 + lift), P(1.08, 1.52 + lift), P(0, 1.6 + lift), P(-1.08, 1.52 + lift)});
        fillPath(g, *band, col(0.6, 0.48, 0.9));
        double twinkle = 0.6 + 0.4 * std::max(st.blink(), (std::sin(t * 3) + 1) / 2);
        const double sts[5][3] = {{-0.6, 1.85, 0.12}, {0.1, 2.15, 0.09}, {0.35, 1.75, 0.07}, {-0.2, 2.45, 0.07}, {0.7, 1.6, 0.06}};
        for (auto &q : sts) star(g, col(1, 0.84, 0.35, twinkle), P(q[0] + (q[1] - 1.2) * sway, q[1] + lift), q[2] * k, 5, 0.45, t * 0.3);
        {
            RectF moon = ellipse(P, 0.55, 2.15 + lift, 0.17, 0.17);
            fillEllipse(g, moon, col(1, 0.86, 0.45));
            GraphicsState gs = g.Save();
            GraphicsPath clip;
            clip.AddEllipse(moon);
            g.SetClip(&clip, CombineModeIntersect);
            fillEllipse(g, ellipse(P, 0.62, 2.2 + lift, 0.15, 0.15), col(0.06, 0.38, 0.45));
            g.Restore(gs);
        }
        for (double side : {-1.0, 1.0}) {
            GP wing = smooth({P(side * 0.55, -1.75), P(side * 1.4, -1.6), P(side * 2.1, -2.2), P(side * 1.9, -3.4), P(side * 0.25, -2.7)});
            fillGradient(g, *wing, {col(0.25, 0.18, 0.55), col(0.12, 0.08, 0.32)}, P(0, -1.6), P(0, -3.4));
            for (int i = 0; i < 6; i++)
                star(g, col(1, 0.84, 0.4, 0.9), P(side * (0.8 + (i % 3) * 0.38), -2.0 - (i / 3) * 0.55 - (i % 3) * 0.12), 0.06 * k);
        }
        if (st.open > 0.15) {
            for (int i = 0; i < 7; i++) {
                double ph = std::fmod(t * 0.9 + i / 7.0, 1.0);
                PointF p = P(st.mouth.x + std::sin(i * 2.3 + t * 2) * (0.2 + ph * 0.5), st.mouth.y + 0.1 + ph * 1.4);
                star(g, col(1, 0.95, 0.6, st.open * (1 - ph)), p, (0.05 + 0.05 * (1 - ph)) * k, 4, 0.3, t);
            }
        }
    } else if (kind == "strongman") {
        // An emerald cape on the shoulders, a gold domino mask that follows the brows and blinks, a headband.
        double b = 0.12 * st.brow, flutter = 0.08 * std::sin(t * 4) * (0.4 + st.open);
        for (double side : {-1.0, 1.0}) {
            GP cape = smooth({P(side * 0.7, -2.05), P(side * 1.6, -1.95), P(side * (2.8 + flutter), -2.8),
                              P(side * (3.0 + flutter), -3.6), P(side * 1.0, -3.6)});
            fillGradient(g, *cape, {col(0.08, 0.62, 0.4), col(0.02, 0.3, 0.2)}, P(0, -2), P(side * 3, -3.5));
        }
        fillEllipse(g, ellipse(P, 0, -2.15, 0.2, 0.2), col(1, 0.82, 0.3));
        GP band = smooth({P(-1.25, 0.95 + b), P(0, 1.1 + b), P(1.25, 0.95 + b), P(1.2, 1.22 + b), P(0, 1.38 + b), P(-1.2, 1.22 + b)});
        fillGradient(g, *band, {col(0.1, 0.65, 0.42), col(0.03, 0.38, 0.25)}, P(0, 1.4), P(0, 0.95));
        star(g, col(1, 0.85, 0.35), P(0, 1.22 + b), 0.11 * k, 4, 0.5);
        GP mask = smooth({P(-1.2, 0.05), P(-0.95, 0.4 + b), P(-0.3, 0.33 + b * 0.8), P(0, 0.2), P(0.3, 0.33 + b * 0.8),
                          P(0.95, 0.4 + b), P(1.2, 0.05), P(0.85, -0.36), P(0.3, -0.28), P(0, -0.12), P(-0.3, -0.28), P(-0.85, -0.36)});
        mask->AddEllipse(ellipse(P, -0.5, 0, 0.28, std::max(0.03, 0.18 * (1 - st.blinkL * 0.85))));
        mask->AddEllipse(ellipse(P, 0.5, 0, 0.28, std::max(0.03, 0.18 * (1 - st.blinkR * 0.85))));
        fillGradient(g, *mask, {col(1, 0.86, 0.4), col(0.78, 0.55, 0.12)}, P(0, 0.4), P(0, -0.35), true);
        RoundPen pen(col(0.45, 0.3, 0.05, 0.8), 2);
        g.DrawPath(&pen, mask.get());
    } else if (kind == "techsuit") {
        // A white and teal helmet frame with light lines; the chin guard opens when you talk.
        Color teal = col(0.18, 0.92, 0.85);
        double pulse = 0.55 + 0.45 * (std::sin(t * 3) + 1) / 2;
        GP shell = newPath();
        shell->AddEllipse(ellipse(P, 0, -0.2, 1.8, 2.3));
        shell->AddEllipse(ellipse(P, 0, -0.2, 1.24, 1.68));
        fillGradient(g, *shell, {col(0.96, 0.98, 1), col(0.6, 0.66, 0.74)}, P(-1.5, 2), P(1.5, -2.4), true);
        {
            RoundPen pen(withAlpha(teal, 0.5 + 0.5 * (1 - st.blink())), 0.05 * k);
            g.DrawEllipse(&pen, ellipse(P, 0, -0.2, 1.3, 1.74));
        }
        for (double side : {-1.0, 1.0}) {
            fillEllipse(g, ellipse(P, side * 1.72, -0.2, 0.36, 0.36), col(0.85, 0.88, 0.92));
            glow(g, ellipse(P, side * 1.72, -0.2, 0.3, 0.3), withAlpha(teal, pulse * (0.5 + st.open * 0.5)));
            line(g, {P(side * 0.25, 1.05 + 0.12 * st.brow), P(side * 0.9, 0.95 + 0.15 * st.brow)}, teal, 0.07 * k);
        }
        double drop = st.open * 0.38;
        GP chin = roundedRect(ellipse(P, 0, -2.0 - drop, 0.8, 0.25), (float)(0.2 * k));
        fillGradient(g, *chin, {col(0.95, 0.97, 1), col(0.62, 0.68, 0.76)}, P(0, -1.75 - drop), P(0, -2.25 - drop));
        line(g, {P(-0.5, -2.0 - drop), P(0.5, -2.0 - drop)}, teal, 0.05 * k);
    } else if (kind == "fox") {
        // A silver-lavender speedy fox: tall ears that perk up with the brows, cheek tufts, speed lines.
        double perk = 0.15 * st.brow;
        for (double side : {-1.0, 1.0}) {
            GP ear = smooth({P(side * 1.3, 0.95), P(side * (1.2 - perk), 2.6 + perk), P(side * 0.35, 1.5)});
            fillGradient(g, *ear, {col(0.88, 0.88, 0.96), col(0.6, 0.57, 0.75)}, P(0, 2.6), P(0, 1));
            GP inner = smooth({P(side * 1.12, 1.15), P(side * (1.12 - perk), 2.25 + perk), P(side * 0.6, 1.5)});
            fillPath(g, *inner, col(0.66, 0.5, 0.9));
            GP tuft = smooth({P(side * 1.05, -0.45), P(side * 1.75, -0.7), P(side * 1.45, -0.95), P(side * 1.8, -1.2),
                              P(side * 1.35, -1.35), P(side * 1.0, -1.25)});
            fillGradient(g, *tuft, {col(0.97, 0.97, 1, 0.95), col(0.78, 0.76, 0.9, 0.95)}, P(side * 1, -0.5), P(side * 1.8, -1.3));
        }
        D2 n = st.nose;
        fillEllipse(g, ellipse(P, n.x, n.y + 0.06, 0.16, 0.11), col(0.22, 0.16, 0.32));
        fillEllipse(g, ellipse(P, n.x - 0.05, n.y + 0.1, 0.04, 0.025), col(1, 1, 1, 0.7));
        double speed = 0.35 + st.open * 0.65;
        for (int i = 0; i < 6; i++) {
            double v = -1.6 + i * 0.55, ph = std::fmod(t * 2.5 + i * 0.37, 1.0);
            double x0 = -2.95 + ph * 0.6;
            line(g, {P(x0, v), P(x0 + 0.7 + (i % 2) * 0.3, v)}, col(0.72, 0.62, 1, speed * (1 - ph)), 0.05 * k);
        }
    } else if (kind == "mechanic") {
        // Goggles on the forehead that lift with the brows, a teal bandana and work smudges.
        double lift = 0.12 * st.brow;
        line(g, {P(-1.4, 0.95 + lift), P(0, 1.05 + lift), P(1.4, 0.95 + lift)}, col(0.25, 0.22, 0.2), 0.2 * k);
        for (double side : {-1.0, 1.0}) {
            fillEllipse(g, ellipse(P, side * 0.48, 1.05 + lift, 0.34, 0.34), col(0.42, 0.45, 0.5));
            GP lens = newPath();
            lens->AddEllipse(ellipse(P, side * 0.48, 1.05 + lift, 0.26, 0.26));
            fillGradient(g, *lens, {col(0.45, 0.85, 0.9), col(0.08, 0.35, 0.45)}, P(0, 1.35), P(0, 0.8));
            fillEllipse(g, ellipse(P, side * 0.48 - 0.1, 1.15 + lift, 0.07, 0.05), col(1, 1, 1, 0.55 + 0.4 * st.blink()));
        }
        GP scarf = smooth({P(-1.35, -1.85), P(0, -2.05), P(1.35, -1.85), P(0.4, -2.9), P(0, -3.1), P(-0.4, -2.9)});
        fillGradient(g, *scarf, {col(0.12, 0.62, 0.64), col(0.04, 0.38, 0.42)}, P(0, -1.8), P(0, -3.1));
        const double dots[7][2] = {{-0.7, -2.1}, {-0.25, -2.35}, {0.25, -2.35}, {0.7, -2.1}, {0, -2.7}, {-0.35, -2.75}, {0.35, -2.75}};
        for (auto &d : dots) fillEllipse(g, ellipse(P, d[0], d[1], 0.04, 0.04), col(1, 1, 1, 0.75));
        fillEllipse(g, ellipse(P, 1.15, -1.9, 0.18, 0.13), col(0.04, 0.38, 0.42));
        const double sm[3][3] = {{-0.95, -0.85, 0.22}, {0.85, -1.0, 0.15}, {-0.35, 0.65, 0.12}};
        for (auto &q : sm) glow(g, ellipse(P, q[0], q[1], q[2], q[2]), col(0.15, 0.13, 0.12, 0.38));
    } else if (kind == "bughero") {
        // An iridescent teal-green beetle helmet with curly spring antennae and goggle rims.
        GP dome = smooth({P(-1.35, 0.7), P(-1.2, 1.7), P(-0.6, 2.3), P(0, 2.45), P(0.6, 2.3), P(1.2, 1.7), P(1.35, 0.7),
                          P(0.9, 0.95), P(0, 0.85), P(-0.9, 0.95)});
        fillGradient(g, *dome, {col(0.12, 0.78, 0.66), col(0.22, 0.6, 0.22), col(0.42, 0.28, 0.7)}, P(-1.3, 2.3), P(1.3, 0.7));
        {
            GraphicsState gs = g.Save();
            g.SetClip(dome.get(), CombineModeIntersect);
            glow(g, ellipse(P, -0.45, 1.9, 0.55, 0.3), col(1, 1, 1, 0.45));
            g.Restore(gs);
        }
        line(g, {P(0, 0.88), P(0, 2.43)}, col(0.04, 0.22, 0.16, 0.8), 0.05 * k);
        for (double side : {-1.0, 1.0}) {
            double blink = side < 0 ? st.blinkL : st.blinkR;
            {
                RoundPen pen(col(0.05, 0.28, 0.17), 0.09 * k);
                g.DrawEllipse(&pen, ellipse(P, side * 0.5, 0, 0.36, 0.27));
            }
            glow(g, ellipse(P, side * 0.5, 0.27, 0.12, 0.12), col(0.4, 1, 0.8, 0.3 + 0.6 * blink));
            // Spring antenna: a coil that bounces when you talk or raise your brows.
            D2 base{side * 0.35, 2.35};
            double bounce = 0.18 * std::sin(t * 5 + side) * (0.3 + st.open + std::fabs(st.brow));
            std::vector<PointF> pts;
            for (int i = 0; i <= 40; i++) {
                double s = i / 40.0;
                D2 dir{side * 0.45 + bounce * s, 1.0};
                double coil = std::sin(s * 6 * PI) * 0.1;
                pts.push_back(P(base.x + dir.x * s + coil, base.y + dir.y * s + 0.04 * std::cos(s * 6 * PI)));
            }
            line(g, pts, col(0.08, 0.4, 0.3), 0.045 * k);
            PointF tip = pts.back();
            glow(g, RectF((REAL)(tip.X - 0.2 * k), (REAL)(tip.Y - 0.2 * k), (REAL)(0.4 * k), (REAL)(0.4 * k)), col(0.4, 1, 0.75, 0.6));
            fillEllipse(g, RectF((REAL)(tip.X - 0.09 * k), (REAL)(tip.Y - 0.09 * k), (REAL)(0.18 * k), (REAL)(0.18 * k)), col(0.15, 0.8, 0.6));
        }
    }
}

// MARK: try-on: hair

void hairRGB(const std::string &name, double &r, double &g, double &b) {
    if (name == "black") { r = 0.08; g = 0.07; b = 0.07; }
    else if (name == "blonde") { r = 0.85; g = 0.7; b = 0.42; }
    else if (name == "auburn") { r = 0.55; g = 0.24; b = 0.12; }
    else if (name == "silver") { r = 0.8; g = 0.8; b = 0.84; }
    else if (name == "teal") { r = 0.1; g = 0.6; b = 0.6; }
    else if (name == "pink") { r = 0.95; g = 0.52; b = 0.72; }
    else { r = 0.36; g = 0.22; b = 0.12; }
}

FxSprite &hair(FxLooks *l, const std::string &style, const std::string &color) {
    std::string key = "hair-" + style + "-" + color;
    auto it = l->cache.find(key);
    if (it != l->cache.end()) return *it->second;
    double r, g, b;
    hairRGB(color, r, g, b);
    const Map P{K, U0, V0};
    Color base = col(r, g, b), light = col(std::min(1.0, r * 1.35 + 0.08), std::min(1.0, g * 1.35 + 0.08), std::min(1.0, b * 1.35 + 0.08));
    Color dark = col(r * 0.55, g * 0.55, b * 0.55);
    auto cap = [&](double lng, double wide) {
        return smooth({P(-wide, lng), P(-1.55, 0.3), P(-1.3, 1.5), P(-0.7, 2.15), P(0, 2.3), P(0.7, 2.15), P(1.3, 1.5), P(1.55, 0.3),
                       P(wide, lng), P(1.15, lng + 0.05), P(1.15, 0.3), P(0.9, 1.0), P(0.5, 0.75), P(0, 0.8), P(-0.5, 0.75),
                       P(-0.9, 1.0), P(-1.15, 0.3), P(-1.15, lng + 0.05)});
    };
    GP path;
    if (style == "buzz" || style == "mohawk") {
        path = smooth({P(-1.22, 0.4), P(-1.2, 1.3), P(-0.7, 1.95), P(0, 2.1), P(0.7, 1.95), P(1.2, 1.3), P(1.22, 0.4),
                       P(1.05, 0.55), P(0.8, 1.05), P(0, 1.25), P(-0.8, 1.05), P(-1.05, 0.55)});
    } else if (style == "long") {
        path = cap(-3.3, 1.75);
    } else if (style == "afro") {
        path = newPath();
        for (int i = 0; i < 26; i++) {
            double a = i / 26.0 * 2 * PI;
            path->AddEllipse(ellipse(P, std::cos(a) * 1.75, 1.0 + std::sin(a) * 1.6, 0.55, 0.55));
        }
        path->AddEllipse(ellipse(P, 0, 1.0, 1.8, 1.6));
    } else {
        path = cap(-1.3, 1.5);  // bob, curls
    }
    auto spr = std::make_unique<FxSprite>(W, H);
    {
        auto gg = spr->gfx();
        Graphics &c = *gg;
        SolidBrush fill(style == "mohawk" ? withAlpha(base, 0.45) : (style == "buzz" ? withAlpha(base, 0.8) : base));
        c.FillRectangle(&fill, RectF(0, 0, (REAL)W, (REAL)H));
        // Strands: short lines in lighter and darker shades, the same every frame.
        uint64_t x = 0x9E3779B97F4A7C15ull;
        auto rnd = [&]() { x ^= x << 13; x ^= x >> 7; x ^= x << 17; return (double)(x % 10000) / 10000; };
        int n = style == "buzz" ? 300 : 700;
        for (int i = 0; i < n; i++) {
            double px = rnd() * W, py = rnd() * H;
            double len = (style == "buzz" ? 3 : 10) + rnd() * (style == "afro" || style == "curls" ? 8 : 22);
            double ang = -PI / 2 + (px - W / 2.0) / W * 1.2 + (rnd() - 0.5) * (style == "afro" ? 3 : 0.5);
            Color sc = withAlpha(i % 2 == 0 ? light : dark, 0.25 + rnd() * 0.3);
            double lw = 1 + rnd() * 1.5;
            RoundPen pen(sc, lw);
            c.DrawLine(&pen, pf(px, py), pf(px + std::cos(ang) * len, py + std::sin(ang) * len));
        }
    }
    {
        FxSprite clip(W, H);  // the clip, anti-aliased
        {
            auto gg = clip.gfx();
            fillPath(*gg, *path, Color(255, 255, 255, 255));
        }
        mulCoverage(*spr, clip, false);
    }
    if (style == "afro") {
        // Clear the face so the hair sits around it.
        FxSprite hole(W, H);
        {
            auto gg = hole.gfx();
            fillEllipse(*gg, ellipse(P, 0, -0.45, 1.12, 1.62), Color(255, 255, 255, 255));
        }
        mulCoverage(*spr, hole, true);
    }
    if (style == "curls" || style == "mohawk") {
        auto gg = spr->gfx();
        Graphics &c = *gg;
        if (style == "curls") {
            RoundPen pen(withAlpha(light, 0.7), 3);
            for (int i = 0; i < 34; i++) {
                double a = i / 34.0 * 2 * PI, u = std::cos(a) * 1.45, v = 0.5 + std::sin(a) * 1.8;
                if (!(v > -1.3) || (std::fabs(u) < 1.1 && v < 1.0)) continue;
                c.DrawEllipse(&pen, ellipse(P, u, v, 0.18, 0.18));
            }
        } else {
            std::vector<PointF> pts{P(-0.28, 1.2)};
            for (int i = 0; i < 7; i++) {
                double u = -0.28 + i * 0.09;
                pts.push_back(P(u + 0.02, 2.2 + (i % 3) * 0.25 + 0.4));
                pts.push_back(P(u + 0.07, 2.05));
            }
            pts.push_back(P(0.32, 1.2));
            GP crest = polygon(pts);
            fillGradient(c, *crest, {light, base, dark}, P(0, 2.9), P(0, 1.2));
        }
    }
    FxSprite &ref = *spr;
    grab(ref, l->raw[key]);
    l->cache[key] = std::move(spr);
    return ref;
}

// MARK: try-on: clothes

FxSprite &outfitArt(FxLooks *l, const std::string &kind) {
    std::string key = "outfit-" + kind;
    auto it = l->cache.find(key);
    if (it != l->cache.end()) return *it->second;
    auto spr = std::make_unique<FxSprite>(BW, BH);
    {
        auto gg = spr->gfx();
        Graphics &c = *gg;
        const Map P{KB, BU0, BV0};
        const double k = KB;
        GP body = smooth({P(-0.6, -1.75), P(-1.4, -2.3), P(-2.7, -2.9), P(-3.1, -4.2), P(-3.1, -9), P(3.1, -9), P(3.1, -4.2),
                          P(2.7, -2.9), P(1.4, -2.3), P(0.6, -1.75), P(0, -2.2)});
        if (kind == "suit") {
            fillGradient(c, *body, {col(0.14, 0.17, 0.28), col(0.06, 0.08, 0.15)}, P(0, -2), P(0, -9));
            GP shirt = smooth({P(-0.6, -1.85), P(0, -2.1), P(0.6, -1.85), P(0.1, -4.4), P(-0.1, -4.4)});
            fillPath(c, *shirt, col(0.96, 0.96, 0.97));
            GP tie = polygon({P(-0.14, -2.1), P(0.14, -2.1), P(0.22, -4.6), P(0, -5), P(-0.22, -4.6)});
            fillGradient(c, *tie, {col(0.1, 0.6, 0.6), col(0.04, 0.38, 0.4)}, P(0, -2), P(0, -5));
            for (double side : {-1.0, 1.0}) {
                GP lapel = polygon({P(side * 0.62, -1.85), P(side * 1.25, -2.4), P(side * 0.85, -2.9), P(side * 1.0, -3.2), P(side * 0.12, -4.5)});
                fillPath(c, *lapel, col(0.09, 0.11, 0.2));
            }
            for (double v : {-5.6, -6.6}) fillEllipse(c, ellipse(P, 0.25, v, 0.08, 0.08), col(0.3, 0.32, 0.4));
        } else if (kind == "hoodie") {
            fillGradient(c, *body, {col(0.48, 0.45, 0.58), col(0.3, 0.28, 0.38)}, P(0, -2), P(0, -9));
            GP hood = smooth({P(-1.35, -1.6), P(-0.9, -2.45), P(0, -2.6), P(0.9, -2.45), P(1.35, -1.6), P(0.7, -2.1), P(0, -2.25), P(-0.7, -2.1)});
            fillGradient(c, *hood, {col(0.56, 0.53, 0.66), col(0.36, 0.34, 0.45)}, P(0, -1.6), P(0, -2.6));
            for (double side : {-1.0, 1.0}) {
                line(c, {P(side * 0.3, -2.3), P(side * 0.35, -3.6)}, col(0.95, 0.95, 0.97), 0.05 * k);
                fillEllipse(c, ellipse(P, side * 0.35, -3.65, 0.06, 0.09), col(0.95, 0.95, 0.97));
            }
            GP pocket = smooth({P(-1.6, -6.2), P(1.6, -6.2), P(2.0, -8), P(-2.0, -8)});
            RoundPen pen(col(0.25, 0.23, 0.32, 0.7), 0.04 * k);
            c.DrawPath(&pen, pocket.get());
        } else if (kind == "sweater") {
            fillGradient(c, *body, {col(0.92, 0.87, 0.76), col(0.76, 0.7, 0.58)}, P(0, -2), P(0, -9));
            {
                GraphicsState gs = c.Save();
                c.SetClip(body.get(), CombineModeIntersect);
                for (int i = -8; i <= 8; i++) {
                    double u = i * 0.38;
                    std::vector<PointF> pts;
                    for (int j = 0; j <= 30; j++) { double v = -2 - j * 0.24; pts.push_back(P(u + 0.06 * std::sin(j * 1.6), v)); }
                    line(c, pts, col(0.62, 0.56, 0.44, 0.45), 0.05 * k);
                }
                c.Restore(gs);
            }
            line(c, {P(-0.65, -1.85), P(0, -2.3), P(0.65, -1.85)}, col(0.7, 0.64, 0.52), 0.22 * k);
        } else {  // tee
            fillGradient(c, *body, {col(0.25, 0.5, 0.6), col(0.14, 0.32, 0.42)}, P(0, -2), P(0, -9));
            line(c, {P(-0.6, -1.8), P(0, -2.25), P(0.6, -1.8)}, col(0.16, 0.36, 0.46), 0.14 * k);
            for (double side : {-1.0, 1.0}) line(c, {P(side * 2.35, -2.75), P(side * 2.5, -4.6)}, col(0.12, 0.3, 0.38, 0.6), 0.03 * k);
        }
    }
    FxSprite &ref = *spr;
    grab(ref, l->raw[key]);
    l->cache[key] = std::move(spr);
    return ref;
}

void outfit(FxLooks *l, FxImg img, const FxFace &f, const std::string &kind, const FxMask *mask) {
    FxSprite &art = outfitArt(l, kind);
    // Where the body canvas lands (y up), so only that part is copied, dressed and blended.
    double k = KB, u = f.unit() / k, a = f.angle() * 0.3, c = std::cos(a), s = std::sin(a);
    P2 m = f.eyeMid();
    double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
    for (int cy : {0, BH}) for (int cx : {0, BW}) {
        double dx = (cx - BU0 * k) * u, dy = (cy - BV0 * k) * u;
        double px = m.x + dx * c - dy * s, py = m.y + dx * s + dy * c;
        x0 = std::min(x0, px); x1 = std::max(x1, px); y0 = std::min(y0, py); y1 = std::max(y1, py);
    }
    int bx0 = std::clamp((int)std::floor(x0) - 2, 0, img.w), bx1 = std::clamp((int)std::ceil(x1) + 2, 0, img.w);
    int by0 = std::clamp((int)std::floor(y0) - 2, 0, img.h), by1 = std::clamp((int)std::ceil(y1) + 2, 0, img.h);
    if (bx0 >= bx1 || by0 >= by1) return;
    int r0 = img.h - by1, r1 = img.h - by0;  // rows, top down
    size_t rowBytes = (size_t)(bx1 - bx0) * 4;
    l->tmp.resize((size_t)img.w * img.h * 4);
    for (int r = r0; r < r1; r++) memcpy(&l->tmp[((size_t)r * img.w + bx0) * 4], img.px + ((size_t)r * img.w + bx0) * 4, rowBytes);
    place(FxImg{l->tmp.data(), img.w, img.h}, l->raw["outfit-" + kind], art.w, art.h, f, true);
    if (!mask || !mask->m || !mask->crop) {
        for (int r = r0; r < r1; r++) memcpy(img.px + ((size_t)r * img.w + bx0) * 4, &l->tmp[((size_t)r * img.w + bx0) * 4], rowBytes);
        return;
    }
    // Only on the person: the person mask keeps the clothes off the background (CIBlendWithMask).
    const double *cr = mask->crop;
    int bw = bx1 - bx0;
    l->mu.resize(bw); l->mx0.resize(bw); l->mx1.resize(bw);
    for (int i = 0; i < bw; i++) {
        double uu = (cr[0] + (bx0 + i + 0.5) / img.w * cr[2]) * MM - 0.5;
        int xa = (int)std::floor(uu);
        l->mu[i] = clampf((float)(uu - xa), 0, 1);
        l->mx0[i] = std::clamp(xa, 0, MM - 1);
        l->mx1[i] = std::clamp(xa + 1, 0, MM - 1);
    }
    for (int r = r0; r < r1; r++) {
        double vv = (cr[1] + (r + 0.5) / img.h * cr[3]) * MM - 0.5;
        int ya = (int)std::floor(vv);
        float av = clampf((float)(vv - ya), 0, 1);
        const unsigned char *ma = mask->m + (size_t)std::clamp(ya, 0, MM - 1) * MM, *mb = mask->m + (size_t)std::clamp(ya + 1, 0, MM - 1) * MM;
        unsigned char *o = img.px + ((size_t)r * img.w + bx0) * 4;
        const unsigned char *d = &l->tmp[((size_t)r * img.w + bx0) * 4];
        for (int i = 0; i < bw; i++, o += 4, d += 4) {
            float au = l->mu[i];
            float q = lerpf(lerpf(ma[l->mx0[i]], ma[l->mx1[i]], au), lerpf(mb[l->mx0[i]], mb[l->mx1[i]], au), av) / 255.f;
            q = clampf((q - 0.25f) / 0.5f, 0, 1);  // a firmer edge, as Vision's balanced mask (as FxMask::full)
            if (q <= 0) continue;
            for (int ch = 0; ch < 3; ch++) o[ch] = (unsigned char)(o[ch] + (d[ch] - o[ch]) * q + 0.5f);
        }
    }
}

// MARK: try-on: skin tone and the cosmetic skin view

void tone(FxImg img, const FxFace &f, const std::string &kind) {
    float m[4];
    auto set = [&](float a, float b, float c, float d) { m[0] = a; m[1] = b; m[2] = c; m[3] = d; };
    if (kind == "porcelain") set(1.04f, 1.04f, 1.07f, 0.04f);
    else if (kind == "warm") set(1.08f, 1.0f, 0.9f, 0);
    else if (kind == "olive") set(0.98f, 1.03f, 0.88f, 0);
    else if (kind == "tan") set(0.98f, 0.9f, 0.78f, 0);
    else if (kind == "deep") set(0.8f, 0.7f, 0.62f, 0);
    else set(1.06f, 1.04f, 1.0f, 0.05f);  // glow
    const float mul[3] = {m[2], m[1], m[0]};  // B, G, R
    const Lin &L = LIN();
    FaceOval ov(f, img.w, img.h, 0.75);
    for (int y = ov.y0; y < ov.y1; y++) {
        unsigned char *p = img.at(0, y);
        for (int x = ov.x0; x < ov.x1; x++) {
            float a = ov.at(x + 0.5, y + 0.5);
            if (a <= 0) continue;
            unsigned char *q = p + (size_t)x * 4;
            for (int c = 0; c < 3; c++) {
                float v = L.s2l[q[c]];
                q[c] = L.out(v + (v * mul[c] + m[3] - v) * a);
            }
        }
    }
}

void skinView(FxLooks *l, FxImg img, const FxFace &f, const std::string &kind) {
    const Lin &L = LIN();
    float sigma = f.unit() * 0.035f;
    FaceOval ov(f, img.w, img.h, kind == "even" ? 0.6 : 1.0);
    if (ov.x0 >= ov.x1 || ov.y0 >= ov.y1) return;
    // The blurred region (rows top down), with a margin so the blur near the oval's edge sees real pixels.
    int mg = (int)std::ceil(3 * sigma) + 2;
    int rx0 = std::max(0, ov.x0 - mg), rx1 = std::min(img.w, ov.x1 + mg);
    int rr0 = std::max(0, img.h - ov.y1 - mg), rr1 = std::min(img.h, img.h - ov.y0 + mg);
    int rw = rx1 - rx0, rh = rr1 - rr0;
    l->blurred.resize((size_t)rw * rh * 4);
    for (int r = 0; r < rh; r++) memcpy(&l->blurred[(size_t)r * rw * 4], img.px + ((size_t)(rr0 + r) * img.w + rx0) * 4, (size_t)rw * 4);
    fx_blur(l->blurred.data(), rw, rh, sigma);
    const float c0[3] = {Lin::lin(0.08), Lin::lin(0.04), Lin::lin(0.02)};  // B, G, R
    const float c1[3] = {Lin::lin(0.9), Lin::lin(1.0), Lin::lin(0.3)};
    const float lw[3] = {0.0721f, 0.7154f, 0.2125f};
    for (int y = ov.y0; y < ov.y1; y++) {
        int row = img.h - 1 - y;
        unsigned char *p = img.at(0, y);
        const unsigned char *bp = &l->blurred[(size_t)(row - rr0) * rw * 4];
        for (int x = ov.x0; x < ov.x1; x++) {
            float a = ov.at(x + 0.5, y + 0.5);
            if (a <= 0) continue;
            unsigned char *q = p + (size_t)x * 4;
            const unsigned char *b = bp + (size_t)(x - rx0) * 4;
            float im[3] = {L.s2l[q[0]], L.s2l[q[1]], L.s2l[q[2]]}, bl[3] = {L.s2l[b[0]], L.s2l[b[1]], L.s2l[b[2]]};
            float v[3];
            if (kind == "even") {
                // Soft-focus preview: what the skin looks like with a little evening out.
                for (int c = 0; c < 3; c++) v[c] = bl[c];
            } else {
                // Texture map: fine detail (pores, lines, dry patches) glows teal; smooth areas stay dark.
                float d = 3 * (std::fabs(im[0] - bl[0]) + std::fabs(im[1] - bl[1]) + std::fabs(im[2] - bl[2]));
                float lum = clampf(d, 0, 1);  // all channels equal, so the luminance is d
                float lm = im[0] * lw[0] + im[1] * lw[1] + im[2] * lw[2];
                for (int c = 0; c < 3; c++) {
                    float det = lerpf(c0[c], c1[c], lum);
                    float bg = lm + (im[c] - lm) * 0.3f - 0.15f;  // saturation 0.3, brightness -0.15
                    v[c] = det + bg - det * bg;                   // screen
                }
            }
            for (int c = 0; c < 3; c++) q[c] = L.out(im[c] + (v[c] - im[c]) * a);
        }
    }
}

} // namespace

void looks_render(FxLooks *l, FxImg img, const std::vector<FxFace> &faces, const FxMask *mask, const FxSettings &s, float dt) {
    (void)dt;
    if (!l || !img.px || img.w <= 0 || img.h <= 0 || faces.empty() || !s.wantsLooks()) return;
    double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - l->t0).count();
    for (int i = 0; i < (int)std::min<size_t>(2, faces.size()); i++) {
        const FxFace &f = faces[i];
        State st = readState(l, f, i, t);
        if (s.skinView != "off") skinView(l, img, f, s.skinView);
        if (s.tone != "none") tone(img, f, s.tone);
        if (s.outfit != "none") outfit(l, img, f, s.outfit, mask);
        if (s.hair != "none") {
            FxSprite &hs = hair(l, s.hair, s.hairColor);
            place(img, l->raw["hair-" + s.hair + "-" + s.hairColor], hs.w, hs.h, f, false);
        }
        if (s.character != "none") {
            if (!l->art) l->art = std::make_unique<FxSprite>(W, H);
            {
                auto g = l->art->gfx();
                g->Clear(Color(0, 0, 0, 0));
                drawCharacter(*g, s.character, st);
            }
            grab(*l->art, l->artPx);
            place(img, l->artPx, l->art->w, l->art->h, f, false);
        }
    }
}
