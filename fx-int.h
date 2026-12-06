/* Inside the effects engine (fx-core.cpp, fx-engine.cpp, fx-looks.cpp; C++20). Coordinates follow the Mac:
 * picture pixels with y UP (origin bottom left, like Core Image and Core Graphics), so the Swift math ports line
 * for line. FxCanvas gives a GDI+ Graphics over the frame whose world is y up as well. */
#pragma once
#include <functional>
#include <condition_variable>
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objidl.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <thread>
#include <vector>
namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>
#include "fx.h"

struct P2 { float x = 0, y = 0; };
inline P2 operator+(P2 a, P2 b) { return {a.x + b.x, a.y + b.y}; }
inline P2 operator-(P2 a, P2 b) { return {a.x - b.x, a.y - b.y}; }
inline P2 operator*(P2 a, float k) { return {a.x * k, a.y * k}; }
inline float dist(P2 a, P2 b) { return std::hypot(a.x - b.x, a.y - b.y); }
inline P2 mid(P2 a, P2 b) { return {(a.x + b.x) / 2, (a.y + b.y) / 2}; }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
P2 centroid(const std::vector<P2> &p);

struct Rf { float x = 0, y = 0, w = 0, h = 0; float maxX() const { return x + w; } float maxY() const { return y + h; }
            float midX() const { return x + w / 2; } float midY() const { return y + h / 2; } };

/* One face, the Mac's FaceInfo, built from the 468-point mesh (fx_face_from_mesh). Pupils: the mesh has none, so
 * each is its eye's centre. yaw: about -1..1 (sign as on the Mac: positive turns toward the picture's right). */
struct FxFace {
    Rf box;
    std::vector<P2> leftEye, rightEye, nose, innerLips, outerLips, leftBrow, rightBrow, contour;
    P2 leftPupil, rightPupil;
    float yaw = 0;
    P2 eyeA() const { return leftEye.empty() ? P2{box.x, box.y} : centroid(leftEye); }
    P2 eyeB() const { return rightEye.empty() ? P2{box.maxX(), box.y} : centroid(rightEye); }
    void eyes(P2 &a, P2 &b) const { P2 p = eyeA(), q = eyeB(); if (p.x < q.x) { a = p; b = q; } else { a = q; b = p; } }
    float angle() const { P2 a, b; eyes(a, b); return std::atan2(b.y - a.y, b.x - a.x); }
    P2 eyeMid() const { P2 a, b; eyes(a, b); return mid(a, b); }
    float unit() const { P2 a, b; eyes(a, b); return std::max(dist(a, b), box.w * 0.35f); }
    /* A point in the face's own frame (x along the eyes, y up the face), in units of eye distance. */
    P2 at(float u, float v) const { float c = std::cos(angle()), s = std::sin(angle()), d = unit(); P2 m = eyeMid();
                                    return {m.x + (u * c - v * s) * d, m.y + (u * s + v * c) * d}; }
    /* A picture point in the face frame (units of eye distance). */
    P2 local(P2 p) const { float c = std::cos(-angle()), s = std::sin(-angle()), d = unit(); P2 m = eyeMid();
                           float x = p.x - m.x, y = p.y - m.y; return {(x * c - y * s) / d, (x * s + y * c) / d}; }
};
/* crop: the part of the full frame the picture shows (x0, y0, w, h, 0..1). */
FxFace fx_face_from_mesh(const MpFace &f, int w, int h, const double crop[4]);
P2 fx_point(const MpPt &p, int w, int h, const double crop[4]);  /* one ML point to picture pixels, y up */

/* A frame: BGRA, rows top down, stride w*4. px(x, yUp) is the pixel at a y-up position. */
struct FxImg {
    unsigned char *px; int w, h;
    unsigned char *at(int x, int yUp) const { return px + ((size_t)(h - 1 - yUp) * w + x) * 4; }
};

/* The person mask (MP_MASK square, stretched over the full frame, row 0 at the top), read at picture pixels. */
struct FxMask {
    const unsigned char *m = nullptr; const double *crop = nullptr; int w = 0, h = 0;
    float at(float x, float yUp) const;  /* 0..1, bilinear */
    /* The mask for every pixel of the picture (0..255, rows top down), feathered by `soft` pixels. */
    void full(std::vector<unsigned char> &out, int soft) const;
};

/* GDI+ over the frame, world y up: draw with the Mac's coordinates. */
struct FxCanvas {
    std::unique_ptr<Gdiplus::Bitmap> bmp;
    std::unique_ptr<Gdiplus::Graphics> g;
    explicit FxCanvas(FxImg img);
};
void fx_gdiplus_start();
inline Gdiplus::Color rgba(float r, float g, float b, float a = 1) {
    auto c = [](float v) { return (BYTE)clampf(v * 255.f + 0.5f, 0, 255); };
    return Gdiplus::Color(c(a), c(r), c(g), c(b));
}
/* An ARGB picture drawn once (a sprite), then placed with place(). Drawn y up as well. */
struct FxSprite {
    std::unique_ptr<Gdiplus::Bitmap> bmp; int w = 0, h = 0;
    FxSprite(int w, int h);                      /* transparent */
    std::unique_ptr<Gdiplus::Graphics> gfx();    /* y up, antialiased */
};
/* Draws s onto the canvas so its point `anchor` (0..1 of the sprite, y up) lands on p, `width` pixels wide,
 * turned by `angle` radians (counter-clockwise, y up), with `alpha`; `flip` mirrors it about the anchor and `stretch`
 * scales its height. */
void fx_place(Gdiplus::Graphics &g, const FxSprite &s, P2 anchor, P2 p, float width, float angle, float alpha = 1,
              bool flip = false, float stretch = 1);

/* Runs f(y0, y1) over [0, n) split into strips on up to 8 threads (this one included); small jobs stay on this one.
 * The helpers are a pool made once (starting a thread costs about as much as a strip of work); while another
 * thread has the pool, this call runs on its own thread. */
void fx_par_run(int n, const std::function<void(int, int)> &f, int minPer);
template <class F> void fx_par(int n, F &&f, int minPer = 32) {
    std::function<void(int, int)> g = std::ref(f);
    fx_par_run(n, g, minPer);
}

/* Box blur 3 passes (about a Gaussian of `sigma`), on a BGRA buffer at its own size. */
void fx_blur(unsigned char *bgra, int w, int h, float sigma);
/* Scales src (sw x sh) into dst (dw x dh), bilinear. */
void fx_scale(const unsigned char *src, int sw, int sh, unsigned char *dst, int dw, int dh);

/* Looks (fx-looks.cpp): characters, try-on hair, outfit and tone, the cosmetic skin view. */
struct FxLooks;
FxLooks *looks_new();
void looks_render(FxLooks *l, FxImg img, const std::vector<FxFace> &faces, const FxMask *mask, const FxSettings &s, float dt);
