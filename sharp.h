/*
 * sharp.h - the sharpness scores kiyo-sharp prints, on one luma (Y) plane. No camera, no I/O: test_sharp.cpp
 * checks them on drawn pictures.
 *
 * Glare: a blown-out spot (a lamp, a window, a ring light in glasses or on a screen) is luma 235 or more.
 * Its rim is the strongest edge in the picture and it hardly changes with focus, so autofocus locked on it
 * or hunted. Every score leaves out the points within 2 pixels of a glare blob.
 *
 * Only big blobs are glare: a square of side 2r+1 (r = width/160, 12 at 1080p) that is 90% blown. Bright
 * thin text (white on a BIOS screen) also reaches 235, but it is the focus signal, not glare: masking every
 * blown pixel threw the text edges away and the meter picked a blurry stop (a live 1080p sweep on a BIOS
 * screen: peak at 220 instead of the sharp 200; with blobs only it peaks at 200, about 3x above 220).
 *
 * Copyright (c) 2026 Mauricio Alonso Moya Tapia. MIT License, see LICENSE.
 */
#ifndef KIYO_SHARP_H
#define KIYO_SHARP_H
#include <stdlib.h>

typedef unsigned char u8;

enum { KIYO_GLARE = 235 };

/* Where the glare blobs are. core = integral image of blob centres (squares of side 2r+1, 90% blown);
   a point is glare when a centre lies within r+2 of it (inside the blob or on its 2-pixel rim). */
typedef struct { long w, h, r; unsigned *core; } kiyo_glare;

static inline unsigned kiyo_box(const unsigned *ii, long w, long h, long x0, long y0, long x1, long y1) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    if (x0 >= x1 || y0 >= y1) return 0;
    return ii[y1 * (w + 1) + x1] - ii[y0 * (w + 1) + x1] - ii[y1 * (w + 1) + x0] + ii[y0 * (w + 1) + x0];
}

/* Builds the map; core stays NULL when nothing is blown (or memory runs out: then nothing is masked). */
static inline kiyo_glare kiyo_glare_of(const u8 *base, long w, long h, long row) {
    kiyo_glare g = {w, h, w / 160 < 2 ? 2 : w / 160, NULL};
    unsigned *ii = (unsigned *)calloc((size_t)(w + 1) * (h + 1), sizeof *ii);
    if (!ii) return g;
    long blown = 0;
    for (long y = 0; y < h; y++) {
        unsigned run = 0;
        for (long x = 0; x < w; x++) {
            int b = base[y * row + x] >= KIYO_GLARE;
            run += b;
            blown += b;
            ii[(y + 1) * (w + 1) + x + 1] = ii[y * (w + 1) + x + 1] + run;
        }
    }
    if (!blown) { free(ii); return g; }
    long r = g.r, need = (2 * r + 1) * (2 * r + 1) * 9 / 10;
    unsigned *core = (unsigned *)calloc((size_t)(w + 1) * (h + 1), sizeof *core);
    if (!core) { free(ii); return g; }
    for (long y = 0; y < h; y++) {
        unsigned run = 0;
        for (long x = 0; x < w; x++) {
            run += kiyo_box(ii, w, h, x - r, y - r, x + r + 1, y + r + 1) >= (unsigned)need;
            core[(y + 1) * (w + 1) + x + 1] = core[y * (w + 1) + x + 1] + run;
        }
    }
    free(ii);
    g.core = core;
    return g;
}

static inline int kiyo_is_glare(const kiyo_glare *g, long x, long y) {
    long d = g->r + 2;
    return g->core && kiyo_box(g->core, g->w, g->h, x - d, y - d, x + d + 1, y + d + 1) > 0;
}

static inline void kiyo_glare_free(kiyo_glare *g) { free(g->core); g->core = NULL; }

/* Mean squared Laplacian over the middle half of the picture, glare left out. When glare covers
   nearly all of it (under a quarter of the points left), every point counts, as before. */
static inline double sharpness_of(const u8 *base, long w, long h, long row) {
    double sum = 0, all = 0;
    long n = 0, n_all = 0;
    if (!base || w <= 16 || h <= 16) return -1;
    kiyo_glare g = kiyo_glare_of(base, w, h, row);
    for (long y = h / 4; y < h * 3 / 4; y += 2) {
        const u8 *p = base + y * row;
        for (long x = w / 4; x < w * 3 / 4; x += 2) {
            int lap = 4 * p[x] - p[x - 1] - p[x + 1] - p[x - row] - p[x + row];
            double e = (double)lap * lap;
            all += e;
            n_all++;
            if (!kiyo_is_glare(&g, x, y)) { sum += e; n++; }
        }
    }
    kiyo_glare_free(&g);
    if (n * 4 >= n_all && n) return sum / n;
    return n_all ? all / n_all : -1;
}

/* Sharpness of each zone of a 3x3 grid inside roi (left, top, right, bottom as fractions): the 99th
   percentile of |Laplacian|, capped at 255, glare left out. A zone that is mostly glare reads 0 (blank). */
static inline int grid_of(const u8 *base, long w, long h, long row, const double roi[4], int out[9]) {
    long L = (long)(w * roi[0]), T = (long)(h * roi[1]), R = (long)(w * roi[2]), B = (long)(h * roi[3]);
    long rw = R - L, rh = B - T;
    int ok = base && rw > 60 && rh > 60;
    kiyo_glare g = {0};
    if (ok) g = kiyo_glare_of(base, w, h, row);
    for (int j = 0; ok && j < 3; j++)
        for (int i = 0; i < 3; i++) {
            long x0 = L + rw * i / 3 + rw / 50 + 1, x1 = L + rw * (i + 1) / 3 - rw / 50 - 1;
            long y0 = T + rh * j / 3 + rh / 50 + 1, y1 = T + rh * (j + 1) / 3 - rh / 50 - 1;
            unsigned hist[256] = {0};
            long cnt = 0, total = 0;
            for (long y = y0; y < y1; y++) {
                const u8 *p = base + y * row;
                for (long x = x0; x < x1; x++) {
                    total++;
                    if (kiyo_is_glare(&g, x, y)) continue;
                    int e = abs(4 * p[x] - p[x - 1] - p[x + 1] - p[x - row] - p[x + row]);
                    hist[e > 255 ? 255 : e]++;
                    cnt++;
                }
            }
            if (cnt * 4 < total) { out[j * 3 + i] = 0; continue; }
            long acc = 0;
            int e = 255;
            for (; e > 0; e--) { acc += hist[e]; if (acc >= cnt / 100) break; }
            out[j * 3 + i] = e;
        }
    kiyo_glare_free(&g);
    return ok;
}
#endif
