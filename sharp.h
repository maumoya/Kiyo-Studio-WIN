/*
 * sharp.h - the sharpness scores kiyo-sharp prints, on one luma (Y) plane. No camera, no I/O: test_sharp.cpp
 * checks them on drawn pictures.
 *
 * Glare: a blown-out spot (a lamp, a window, a ring light in glasses or on a screen) is luma 235 or more.
 * Its rim is the strongest edge in the picture and it hardly changes with focus, so autofocus locked on it
 * or hunted. Every score leaves out the points within 2 pixels of glare.
 *
 * Copyright (c) 2026 Mauricio Alonso Moya Tapia. MIT License, see LICENSE.
 */
#ifndef KIYO_SHARP_H
#define KIYO_SHARP_H
#include <stdlib.h>

typedef unsigned char u8;

enum { KIYO_GLARE = 235 };

/* 1 when a pixel within 2 of p[x] (a 5x5 square) is blown out. */
static int near_glare(const u8 *p, long x, long row) {
    for (long dy = -2; dy <= 2; dy++) {
        const u8 *q = p + dy * row + x;
        for (long dx = -2; dx <= 2; dx++)
            if (q[dx] >= KIYO_GLARE) return 1;
    }
    return 0;
}

/* Mean squared Laplacian over the middle half of the picture, glare left out. When glare covers
   nearly all of it (under a quarter of the points left), every point counts, as before. */
static double sharpness_of(const u8 *base, long w, long h, long row) {
    double sum = 0, all = 0;
    long n = 0, n_all = 0;
    if (base && w > 16 && h > 16)
        for (long y = h / 4; y < h * 3 / 4; y += 2) {
            const u8 *p = base + y * row;
            for (long x = w / 4; x < w * 3 / 4; x += 2) {
                int lap = 4 * p[x] - p[x - 1] - p[x + 1] - p[x - row] - p[x + row];
                double e = (double)lap * lap;
                all += e;
                n_all++;
                if (!near_glare(p, x, row)) { sum += e; n++; }
            }
        }
    if (n * 4 >= n_all && n) return sum / n;
    return n_all ? all / n_all : -1;
}

/* Sharpness of each zone of a 3x3 grid inside roi (left, top, right, bottom as fractions): the 99th
   percentile of |Laplacian|, capped at 255, glare left out. A zone that is mostly glare reads 0 (blank). */
static int grid_of(const u8 *base, long w, long h, long row, const double roi[4], int out[9]) {
    long L = (long)(w * roi[0]), T = (long)(h * roi[1]), R = (long)(w * roi[2]), B = (long)(h * roi[3]);
    long rw = R - L, rh = B - T;
    int ok = base && rw > 60 && rh > 60;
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
                    if (near_glare(p, x, row)) continue;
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
    return ok;
}
#endif
