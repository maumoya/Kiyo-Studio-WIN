/* Kiyo Studio for Windows: LOOK AGE, a cosmetic guess for fun, not a measurement and not a diagnosis.
 * No model file of its own: it reads the 468-point face mesh the admitted face_landmark_detector.onnx already gives
 * (mp.h), plus plain image math on a level face crop, and a linear read-out (age-weights.h) fitted on the FairFace
 * training set (CC BY 4.0, Kärkkäinen and Joo, WACV 2021). extras/age-bench builds this same file to fit the
 * weights and to measure the error on the held-out FairFace set. The crop lives in memory for one call.
 * Features: face shape (key mesh points in eye units, eyes level), HOG edges of a 64 px level grey crop (same
 * square as the Mac's AgeModel: 3.2 eye distances, centred 0.3 below the eyes), and fine-detail energy per region.
 * Header only, C++14, no Windows calls, so the app, the bench and the tests share it. */
#pragma once
#include <math.h>
#include <string.h>
#include "mp.h"
#include "age-weights.h"

static const int AGE_SIDE = 64, AGE_CELL = 8, AGE_BINS = 9, AGE_GRID = 4;
/* Key mesh points: face oval, brows, eye corners and lids, nose, lips, cheeks. */
static const int AGE_PTS[] = {10, 338, 297, 332, 284, 251, 389, 356, 454, 323, 361, 288, 397, 365, 379, 378, 400,
    377, 152, 148, 176, 149, 150, 136, 172, 58, 132, 93, 234, 127, 162, 21, 54, 103, 67, 109, 70, 63, 105, 66, 107,
    336, 296, 334, 293, 300, 33, 133, 159, 145, 263, 362, 386, 374, 1, 4, 98, 327, 168, 6, 61, 291, 0, 17, 13, 14,
    50, 280, 205, 425, 118, 347};
static const int AGE_NPTS = (int)(sizeof AGE_PTS / sizeof *AGE_PTS),
                 AGE_GEO = AGE_NPTS * 2,
                 AGE_HOG = (AGE_SIDE / AGE_CELL) * (AGE_SIDE / AGE_CELL) * AGE_BINS,
                 AGE_TEX = AGE_GRID * AGE_GRID * 2,
                 AGE_N = AGE_GEO + AGE_HOG + AGE_TEX;

/* bgra: top-down, stride w*4. pts: the 468 mesh points in pixels of this picture (y down). out: AGE_N numbers.
 * Returns false when the face is too small or the crop is flat. */
static inline bool age_features(const unsigned char *bgra, int w, int h, const float (*pts)[2], float *out) {
    float rx = (pts[33][0] + pts[133][0]) / 2, ry = (pts[33][1] + pts[133][1]) / 2;
    float lx = (pts[263][0] + pts[362][0]) / 2, ly = (pts[263][1] + pts[362][1]) / 2;
    if (lx < rx) { float t = lx; lx = rx; rx = t; t = ly; ly = ry; ry = t; }
    float unit = sqrtf((lx - rx) * (lx - rx) + (ly - ry) * (ly - ry));
    if (unit < 8) return false;
    float ang = atan2f(ly - ry, lx - rx), c = cosf(ang), s = sinf(ang);
    float mx = (lx + rx) / 2, my = (ly + ry) / 2;
    /* 1. shape: each key point in eye units, eyes level, origin between the eyes */
    for (int i = 0; i < AGE_NPTS; i++) {
        float dx = pts[AGE_PTS[i]][0] - mx, dy = pts[AGE_PTS[i]][1] - my;
        out[2 * i] = (c * dx + s * dy) / unit;
        out[2 * i + 1] = (-s * dx + c * dy) / unit;
    }
    /* 2. level grey crop, bilinear, clamped at the edges */
    static const int S = AGE_SIDE;
    float g[S * S];
    float cx = mx - s * unit * 0.3f, cy = my + c * unit * 0.3f, k = unit * 3.2f / S;
    double sum = 0, sq = 0;
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            float u = (x + 0.5f - S / 2.f) * k, v = (y + 0.5f - S / 2.f) * k;
            float px = cx + c * u - s * v - 0.5f, py = cy + s * u + c * v - 0.5f;
            int x0 = (int)floorf(px), y0 = (int)floorf(py);
            float fx = px - x0, fy = py - y0, acc = 0;
            for (int j = 0; j < 2; j++)
                for (int i = 0; i < 2; i++) {
                    int xx = x0 + i < 0 ? 0 : (x0 + i >= w ? w - 1 : x0 + i);
                    int yy = y0 + j < 0 ? 0 : (y0 + j >= h ? h - 1 : y0 + j);
                    const unsigned char *p = bgra + ((size_t)yy * w + xx) * 4;
                    float l = 0.114f * p[0] + 0.587f * p[1] + 0.299f * p[2];
                    acc += l * (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
                }
            g[y * S + x] = acc;
            sum += acc; sq += (double)acc * acc;
        }
    double mean = sum / (S * S), var = sq / (S * S) - mean * mean;
    if (var < 4) return false;
    float inv = (float)(1 / sqrt(var));
    for (int i = 0; i < S * S; i++) g[i] = (g[i] - (float)mean) * inv;
    /* 3. HOG: 8 px cells, 9 unsigned orientations, each cell L2-normalised */
    float *hog = out + AGE_GEO;
    memset(hog, 0, sizeof(float) * AGE_HOG);
    const int NC = S / AGE_CELL;
    for (int y = 1; y < S - 1; y++)
        for (int x = 1; x < S - 1; x++) {
            float gx = g[y * S + x + 1] - g[y * S + x - 1], gy = g[(y + 1) * S + x] - g[(y - 1) * S + x];
            float m = sqrtf(gx * gx + gy * gy), a = atan2f(gy, gx);
            if (a < 0) a += 3.14159265f;
            int b = (int)(a / 3.14159265f * AGE_BINS);
            if (b >= AGE_BINS) b = AGE_BINS - 1;
            hog[((y / AGE_CELL) * NC + x / AGE_CELL) * AGE_BINS + b] += m;
        }
    for (int cell = 0; cell < NC * NC; cell++) {
        float n = 1e-3f;
        for (int b = 0; b < AGE_BINS; b++) n += hog[cell * AGE_BINS + b] * hog[cell * AGE_BINS + b];
        n = 1 / sqrtf(n);
        for (int b = 0; b < AGE_BINS; b++) hog[cell * AGE_BINS + b] *= n;
    }
    /* 4. fine detail (lines, texture): mean |picture - 3x3 blur| and |3x3 blur - 7x7 blur| per region */
    float *tex = out + AGE_GEO + AGE_HOG;
    float b3[S * S], b7[S * S];
    auto box = [&](const float *src, float *dst, int r) {
        for (int y = 0; y < S; y++)
            for (int x = 0; x < S; x++) {
                float a = 0; int n = 0;
                for (int j = -r; j <= r; j++)
                    for (int i = -r; i <= r; i++) {
                        int xx = x + i, yy = y + j;
                        if (xx < 0 || yy < 0 || xx >= S || yy >= S) continue;
                        a += src[yy * S + xx]; n++;
                    }
                dst[y * S + x] = a / n;
            }
    };
    box(g, b3, 1);
    box(g, b7, 3);
    const int R = S / AGE_GRID;
    for (int i = 0; i < AGE_TEX; i++) tex[i] = 0;
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            int r = (y / R) * AGE_GRID + x / R;
            tex[2 * r] += fabsf(g[y * S + x] - b3[y * S + x]) / (R * R);
            tex[2 * r + 1] += fabsf(b3[y * S + x] - b7[y * S + x]) / (R * R);
        }
    return true;
}

/* The same, from a mesh normalised to the frame (mp_face's points, x and y 0..1). */
static inline bool age_features_mesh(const unsigned char *bgra, int w, int h, const MpFace &f, float *out) {
    float p[468][2];
    for (int i = 0; i < 468; i++) { p[i][0] = f.p[i].x * w; p[i][1] = f.p[i].y * h; }
    return age_features(bgra, w, h, p, out);
}

/* Years from the features, 1..90; -1 when no weights were fitted for this feature set. */
/* True once extras/age-bench has fitted age-weights.h for this feature set. */
static inline bool age_fitted() { return AGE_FIT_N == AGE_N; }
static inline double age_years(const float *f) {
    if (!age_fitted()) return -1;
    double y = AGE_BIAS;
    for (int i = 0; i < AGE_N; i++) y += (f[i] - AGE_MEAN[i]) / AGE_SCALE[i] * AGE_W[i];
    return y < 1 ? 1 : (y > 90 ? 90 : y);
}
