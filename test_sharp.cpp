/*
 * test_sharp - checks the glare-aware scores in sharp.h on a drawn scene (no camera needed; CI runs it).
 *
 * The scene: a textured subject in focus at stop 2, and a glare spot (a lamp reflection, 16x brighter than
 * white) in focus at stop 6. Each stop blurs both by their distance from it, then clips at 255 like the
 * camera. A focus sweep 0..8 must peak on the subject, not on the glare.
 *
 * Copyright (c) 2026 Mauricio Alonso Moya Tapia. MIT License, see LICENSE.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sharp.h"

enum { W = 320, H = 240, SUBJECT = 2, GLARE_AT = 6, STOPS = 9 };

/* 3x3 box blur, `times` times (about a Gaussian), edges clamped. */
static void blur(float *img, int times) {
    static float tmp[W * H];
    for (int t = 0; t < times; t++) {
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                float s = 0;
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        int yy = y + dy < 0 ? 0 : y + dy >= H ? H - 1 : y + dy, xx = x + dx < 0 ? 0 : x + dx >= W ? W - 1 : x + dx;
                        s += img[yy * W + xx];
                    }
                tmp[y * W + x] = s / 9;
            }
        memcpy(img, tmp, sizeof tmp);
    }
}

/* The score before glare masking, kept here to show the difference. */
static double unmasked(const u8 *p0, long w, long h, long row) {
    double sum = 0;
    long n = 0;
    for (long y = h / 4; y < h * 3 / 4; y += 2)
        for (long x = w / 4; x < w * 3 / 4; x += 2) {
            const u8 *p = p0 + y * row;
            int lap = 4 * p[x] - p[x - 1] - p[x + 1] - p[x - row] - p[x + row];
            sum += (double)lap * lap;
            n++;
        }
    return sum / n;
}

/* The first glare mask, kept to show the text bug: it left out every point within 2 of any blown pixel. */
static double old_mask(const u8 *p0, long w, long h, long row) {
    double sum = 0, all = 0;
    long n = 0, n_all = 0;
    for (long y = h / 4; y < h * 3 / 4; y += 2)
        for (long x = w / 4; x < w * 3 / 4; x += 2) {
            const u8 *p = p0 + y * row;
            int lap = 4 * p[x] - p[x - 1] - p[x + 1] - p[x - row] - p[x + row], near = 0;
            for (long dy = -2; dy <= 2; dy++)
                for (long dx = -2; dx <= 2; dx++) near |= p[dy * row + x + dx] >= KIYO_GLARE;
            all += (double)lap * lap;
            n_all++;
            if (!near) { sum += (double)lap * lap; n++; }
        }
    return n * 4 >= n_all && n ? sum / n : all / n_all;
}

static float subject[W * H], glare[W * H];
static u8 frame[W * H];

static void shoot(int stop) {
    static float a[W * H], b[W * H];
    memcpy(a, subject, sizeof a);
    memcpy(b, glare, sizeof b);
    blur(a, 2 * abs(stop - SUBJECT));
    blur(b, 2 * abs(stop - GLARE_AT));
    for (int i = 0; i < W * H; i++) {
        float v = a[i] + b[i];
        frame[i] = (u8)(v > 255 ? 255 : v < 0 ? 0 : v);
    }
}

int main(void) {
    srand(7);
    for (int by = 0; by < H; by += 4)
        for (int bx = 0; bx < W; bx += 4) {
            float v = (float)(100 + rand() % 24); /* a face or a page: low contrast */
            for (int y = by; y < by + 4; y++)
                for (int x = bx; x < bx + 4; x++) subject[y * W + x] = v;
        }
    /* two lamp reflections in the middle half, 16x brighter than white */
    const int cx[2] = {130, 200}, cy[2] = {100, 140};
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            for (int k = 0; k < 2; k++)
                if ((x - cx[k]) * (x - cx[k]) + (y - cy[k]) * (y - cy[k]) <= 14 * 14) { glare[y * W + x] = 16 * 255; subject[y * W + x] = 0; }

    int best_old = -1, best_new = -1;
    double top_old = -1, top_new = -1, at_subject = 0, at_glare = 0;
    printf("stop  unmasked  glare-aware\n");
    for (int s = 0; s < STOPS; s++) {
        shoot(s);
        double o = unmasked(frame, W, H, W), n = sharpness_of(frame, W, H, W);
        printf("%4d  %8.1f  %11.1f\n", s, o, n);
        if (o > top_old) { top_old = o; best_old = s; }
        if (n > top_new) { top_new = n; best_new = s; }
        if (s == SUBJECT) at_subject = n;
        if (s == GLARE_AT) at_glare = n;
    }
    printf("peak: unmasked at stop %d, glare-aware at stop %d (subject %d, glare %d); glare-aware subject/glare %.1fx\n",
           best_old, best_new, SUBJECT, GLARE_AT, at_subject / at_glare);

    int fails = 0;
    if (best_old != GLARE_AT) { printf("FAIL: the drawn scene should fool the unmasked score (it no longer shows the glare bug)\n"); fails++; }
    if (best_new != SUBJECT) { printf("FAIL: glare-aware score should peak on the subject\n"); fails++; }
    if (at_subject < 2 * at_glare) { printf("FAIL: subject should score at least 2x the glare stop\n"); fails++; }

    /* grid: a zone that is all glare reads 0 (blank); textured zones still read */
    memset(frame, 255, sizeof frame);
    shoot(SUBJECT);
    for (int y = 0; y < H / 3; y++)
        for (int x = 0; x < W / 3; x++) frame[y * W + x] = 255;
    const double roi[4] = {0, 0, 1, 1};
    int z[9];
    if (!grid_of(frame, W, H, W, roi, z)) { printf("FAIL: grid_of refused a full frame\n"); fails++; }
    printf("grid %d %d %d | %d %d %d | %d %d %d\n", z[0], z[1], z[2], z[3], z[4], z[5], z[6], z[7], z[8]);
    if (z[0] != 0) { printf("FAIL: an all-glare zone should read 0\n"); fails++; }
    if (z[8] < 20) { printf("FAIL: a textured zone should read at least 20\n"); fails++; }

    /* bright text (a BIOS screen): white strokes, 2 pixels wide, on blue, in focus at SUBJECT, plus the
       screen's faint pixel texture, in focus at GLARE_AT. The strokes blow out (luma 255) but are thin, so they
       are not glare: masking them leaves only the faint texture, and the score peaked on the wrong stop. */
    {
        static float text[W * H], grain[W * H], a[W * H], b[W * H];
        for (int i = 0; i < W * H; i++) { text[i] = 0; grain[i] = (float)(60 + ((i % W) / 2 + (i / W) / 2) % 2 * 6); }
        for (int y = 24; y < H - 24; y += 24)
            for (int x = 20; x < W - 20; x++)
                if ((x / 8) % 3 != 0) { /* words: a top bar and a stem every 8 pixels */
                    text[y * W + x] = text[(y + 1) * W + x] = 340;
                    if (x % 8 < 2) for (int k = 2; k < 10; k++) text[(y + k) * W + x] = 340;
                }
        int tbest_new = -1, tbest_old = -1;
        double ttop_new = -1, ttop_old = -1;
        for (int s = 0; s < STOPS; s++) {
            memcpy(a, text, sizeof a);
            memcpy(b, grain, sizeof b);
            blur(a, 2 * abs(s - SUBJECT));
            blur(b, 2 * abs(s - GLARE_AT));
            for (int i = 0; i < W * H; i++) { float v = a[i] + b[i]; frame[i] = (u8)(v > 255 ? 255 : v); }
            double v = sharpness_of(frame, W, H, W), o = old_mask(frame, W, H, W);
            if (v > ttop_new) { ttop_new = v; tbest_new = s; }
            if (o > ttop_old) { ttop_old = o; tbest_old = s; }
        }
        printf("bright text: blob mask peaks at stop %d, every-blown-pixel mask at %d (text sharp at %d)\n", tbest_new, tbest_old, SUBJECT);
        if (tbest_old == SUBJECT) { printf("FAIL: the text scene should fool the every-blown-pixel mask (it no longer shows the bug)\n"); fails++; }
        if (tbest_new != SUBJECT) { printf("FAIL: bright thin text is not glare; the score should peak where it is sharp\n"); fails++; }
    }

    /* all glare: falls back to every point (no division by zero, a number comes out) */
    memset(frame, 255, sizeof frame);
    if (sharpness_of(frame, W, H, W) < 0) { printf("FAIL: an all-white frame should still give a number\n"); fails++; }

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
