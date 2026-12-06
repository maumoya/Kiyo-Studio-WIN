/* Kiyo Studio for Windows CHECK: the analyzer, ported line for line from the Mac's CheckSignals.swift.
 * The face points come from the MediaPipe face mesh (mp.h) instead of Apple Vision; the groups below pick the
 * mesh points that match Vision's eyes, eyebrows, outer lips and jaw contour. No outside model beyond those,
 * no network: each frame is read in memory and dropped. A heuristic, never proof. */
#define _USE_MATH_DEFINES
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <wchar.h>
#include <algorithm>
#include <string>
#include <vector>
#include "check-signals.h"

namespace {

const double PI_D = 3.14159265358979323846;

// MediaPipe mesh indices for the groups Vision's VNFaceLandmarks2D gave on the Mac.
const int EYE_A[] = {33, 7, 163, 144, 145, 153, 154, 155, 133, 173, 157, 158, 159, 160, 161, 246};
const int EYE_B[] = {263, 249, 390, 373, 374, 380, 381, 382, 362, 398, 384, 385, 386, 387, 388, 466};
const int BROW_A[] = {70, 63, 105, 66, 107, 55, 65, 52, 53, 46};
const int BROW_B[] = {300, 293, 334, 296, 336, 285, 295, 282, 283, 276};
// Jaw contour cheek to cheek through the chin, like Vision's faceContour (no forehead).
const int CONTOUR[] = {234, 93, 132, 58, 172, 136, 150, 149, 176, 148, 152, 377, 400, 378, 379, 365, 397, 288, 361, 323, 454};
const int LIPS[] = {61, 185, 40, 39, 37, 0, 267, 269, 270, 409, 291, 375, 321, 405, 314, 17, 84, 181, 91, 146};
const int NOSE[] = {168, 6, 197, 195, 5, 4, 1, 19, 94, 2, 98, 327, 129, 358};

struct P { double x, y; };
struct Rc {
    double x, y, w, h;
    double minX() const { return x; }
    double minY() const { return y; }
    double maxX() const { return x + w; }
    double maxY() const { return y + h; }
    double midX() const { return x + w / 2; }
    double midY() const { return y + h / 2; }
    Rc off(double dx, double dy) const { return {x + dx, y + dy, w, h}; }
};

CheckRGB operator+(CheckRGB a, CheckRGB b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
CheckRGB operator*(CheckRGB a, double k) { return {a.x * k, a.y * k, a.z * k}; }
CheckRGB operator/(CheckRGB a, double k) { return {a.x / k, a.y / k, a.z / k}; }

double clampd(double x, double lo = 0, double hi = 1) { return std::min(hi, std::max(lo, x)); }

std::wstring fmt(const wchar_t *f, ...) {
    wchar_t b[512];
    va_list a;
    va_start(a, f);
    _vsnwprintf_s(b, 512, _TRUNCATE, f, a);
    va_end(a);
    return b;
}

/* BGRA pixel reads. */
struct Pixels {
    const unsigned char *base;
    int w, h, row;

    float luma(int x, int y) const {
        const unsigned char *p = base + (size_t)std::min(std::max(y, 0), h - 1) * row + (size_t)std::min(std::max(x, 0), w - 1) * 4;
        return 0.114f * (float)p[0] + 0.587f * (float)p[1] + 0.299f * (float)p[2];
    }

    bool inside(const Rc &r) const {
        return r.minX() >= 0 && r.minY() >= 0 && r.maxX() <= w && r.maxY() <= h && r.w >= 8 && r.h >= 8;
    }

    Rc clip(const Rc &r) const {   // CGRect.intersection with the frame (null: zero size)
        double x0 = std::max(r.minX(), 0.0), y0 = std::max(r.minY(), 0.0);
        double x1 = std::min(r.maxX(), (double)w), y1 = std::min(r.maxY(), (double)h);
        if (x1 <= x0 || y1 <= y0) return {0, 0, 0, 0};
        return {x0, y0, x1 - x0, y1 - y0};
    }

    /* Mean R, G, B of a rectangle, sampled on a grid of at most ~24x24 points. */
    bool meanRGB(const Rc &r, CheckRGB &out) const {
        Rc c = clip(r);
        if (!(c.w >= 4 && c.h >= 4)) return false;
        int sx = std::max(1, (int)c.w / 24), sy = std::max(1, (int)c.h / 24);
        CheckRGB s;
        double n = 0;
        for (int y = (int)c.minY(); y < (int)c.maxY(); y += sy)
            for (int x = (int)c.minX(); x < (int)c.maxX(); x += sx) {
                const unsigned char *p = base + (size_t)y * row + (size_t)x * 4;
                s = s + CheckRGB{(double)p[2], (double)p[1], (double)p[0]};
                n += 1;
            }
        if (n <= 0) return false;
        out = s / n;
        return true;
    }

    /* Native-resolution luma of the centre of a rectangle, at most maxSide square (no resampling: keeps noise). */
    bool patch(const Rc &r, std::vector<float> &d, int &pw, int &ph, int maxSide = 96) const {
        Rc c = clip(r);
        pw = std::min((int)c.w, maxSide) & ~7;
        ph = std::min((int)c.h, maxSide) & ~7;
        if (pw < 16 || ph < 16) return false;
        int x0 = (int)c.midX() - pw / 2, y0 = (int)c.midY() - ph / 2;
        d.assign((size_t)pw * ph, 0.f);
        for (int y = 0; y < ph; y++)
            for (int x = 0; x < pw; x++) d[(size_t)y * pw + x] = luma(x0 + x, y0 + y);
        return true;
    }
};

struct Patch { std::vector<float> d; int w = 0, h = 0; };

float g_dct[64];
bool g_dct_ready = false;
void dct_init() {
    if (g_dct_ready) return;
    for (int i = 0; i < 64; i++) {
        int u = i / 8, x = i % 8;
        g_dct[i] = (float)((u == 0 ? sqrt(1.0 / 8) : sqrt(2.0 / 8)) * cos((double)((2 * x + 1) * u) * PI_D / 16));
    }
    g_dct_ready = true;
}

/* vDSP.window(.hanningDenormalized, isHalfWindow: false): 0.5 * (1 - cos(2 pi n / N)). */
std::vector<double> hann(int n) {
    std::vector<double> w((size_t)n);
    for (int i = 0; i < n; i++) w[(size_t)i] = 0.5 * (1 - cos(2 * PI_D * i / n));
    return w;
}
double mean(const std::vector<double> &x) {
    double s = 0;
    for (double v : x) s += v;
    return x.empty() ? 0 : s / (double)x.size();
}
double stdev(const std::vector<double> &x) {
    double m = mean(x), s = 0;
    for (double v : x) s += (v - m) * (v - m);
    return x.empty() ? 0 : sqrt(s / (double)x.size());
}
const double FS = 15.0;

/* Removes slow drift (lighting, movement) under ~0.6 Hz with a 1.6 s moving average. */
void highPass(std::vector<double> &x) {
    int k = (int)(FS * 1.6), n = (int)x.size();
    if (n <= k) return;
    std::vector<double> cum((size_t)n + 1, 0.0);
    for (int i = 0; i < n; i++) cum[(size_t)i + 1] = cum[(size_t)i] + x[(size_t)i];
    std::vector<double> o((size_t)n);
    for (int i = 0; i < n; i++) {
        int a = std::max(0, i - k / 2), b = std::min(n, i + k / 2 + 1);
        o[(size_t)i] = x[(size_t)i] - (cum[(size_t)b] - cum[(size_t)a]) / (double)(b - a);
    }
    x.swap(o);
}

P centre(const std::vector<P> &p) {
    double sx = 0, sy = 0;
    for (auto &q : p) { sx += q.x; sy += q.y; }
    return {sx / (double)p.size(), sy / (double)p.size()};
}
double aspect(const std::vector<P> &p) {
    double x0 = 1e30, x1 = -1e30, y0 = 1e30, y1 = -1e30;
    for (auto &q : p) { x0 = std::min(x0, q.x); x1 = std::max(x1, q.x); y0 = std::min(y0, q.y); y1 = std::max(y1, q.y); }
    return (y1 - y0) / std::max(1.0, x1 - x0);
}

} // namespace

/* ---------- Series ---------- */
void CheckSeries::add(double time, double x, double keep) {
    t.push_back(time);
    v.push_back(x);
    size_t cut = t.size();
    for (size_t i = 0; i < t.size(); i++)
        if (t[i] >= time - keep) { cut = i; break; }
    if (cut > 0) { t.erase(t.begin(), t.begin() + (ptrdiff_t)cut); v.erase(v.begin(), v.begin() + (ptrdiff_t)cut); }
}
double CheckSeries::span() const { return t.empty() ? 0 : t.back() - t.front(); }
bool CheckSeries::median(double last, double &out) const {
    if (t.empty()) return false;
    double end = t.back();
    std::vector<double> xs;
    for (size_t i = 0; i < t.size(); i++)
        if (t[i] >= end - last) xs.push_back(v[i]);
    if (xs.empty()) return false;
    std::sort(xs.begin(), xs.end());
    out = xs[xs.size() / 2];
    return true;
}

std::wstring CheckResult::verdict() const {
    if (!has_score) return faces == 0 ? L"No face in the window" : L"Collecting\x2026 keep the call running";
    return score < 30 ? L"Looks real" : score < 60 ? L"Unclear: some signs of editing" : L"Several signs of a generated or swapped face";
}

/* ---------- Texture: noise level (median absolute Laplacian) and the share of 8x8 DCT energy in high frequencies ---------- */
double check_noise(const std::vector<float> &d, int w, int h) {
    std::vector<float> a;
    a.reserve((size_t)w * h);
    for (int y = 1; y < h - 1; y++)
        for (int x = 1; x < w - 1; x++) {
            size_t i = (size_t)y * w + x;
            a.push_back(fabsf(4 * d[i] - d[i - 1] - d[i + 1] - d[i - (size_t)w] - d[i + (size_t)w]));
        }
    std::sort(a.begin(), a.end());
    return (double)a[a.size() / 2];
}

double check_high_dct(const std::vector<float> &d, int w, int h) {
    dct_init();
    double hi = 0, ac = 0;
    float blk[64], tmp[64], out[64], dctT[64];
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) dctT[c * 8 + r] = g_dct[r * 8 + c];
    for (int by = 0; by < h - 7; by += 8)
        for (int bx = 0; bx < w - 7; bx += 8) {
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++) blk[y * 8 + x] = d[(size_t)(by + y) * w + bx + x];
            for (int r = 0; r < 8; r++)          // C.B
                for (int c = 0; c < 8; c++) {
                    float s = 0;
                    for (int k = 0; k < 8; k++) s += g_dct[r * 8 + k] * blk[k * 8 + c];
                    tmp[r * 8 + c] = s;
                }
            for (int r = 0; r < 8; r++)          // C.B.Ct
                for (int c = 0; c < 8; c++) {
                    float s = 0;
                    for (int k = 0; k < 8; k++) s += tmp[r * 8 + k] * dctT[k * 8 + c];
                    out[r * 8 + c] = s;
                }
            for (int i = 1; i < 64; i++) {
                double e = (double)(out[i] * out[i]);
                ac += e;
                if (i / 8 + i % 8 >= 6) hi += e;
            }
        }
    return ac > 1 ? hi / ac : 0;
}

/* ---------- Pulse: remote photoplethysmography, the pulse seen as tiny skin colour changes (CHROM) ---------- */
/* Beats per minute and an SNR in dB (pulse peak and its harmonic vs. the rest of 0.5-4 Hz). */
bool check_pulse(const std::vector<double> &t, const std::vector<CheckRGB> &c, double &bpm, double &snr) {
    if (t.empty() || c.size() != t.size()) return false;
    double t0 = t.front(), t1 = t.back();
    if (!(t1 - t0 >= 6) || c.size() < 45) return false;
    int n = (int)((t1 - t0) * FS);
    std::vector<double> r((size_t)n), g((size_t)n), b((size_t)n);
    size_t j = 0;
    for (int i = 0; i < n; i++) {
        double tt = t0 + (double)i / FS;
        while (j + 2 < t.size() && t[j + 1] < tt) j++;
        double a = std::min(1.0, std::max(0.0, (tt - t[j]) / std::max(1e-6, t[j + 1] - t[j])));
        CheckRGB v = c[j] * (1 - a) + c[j + 1] * a;
        r[(size_t)i] = v.x; g[(size_t)i] = v.y; b[(size_t)i] = v.z;
    }
    // CHROM in 1.6 s windows, half overlap, added back together: each window gets its own colour balance,
    // so head movement, a smile or auto-exposure in one moment does not swamp the whole 12 s.
    int L = (int)(FS * 1.6), hop = L / 2;
    if (n < 2 * L) return false;
    std::vector<double> wl = hann(L), s((size_t)n, 0.0);
    for (int st = 0; st + L <= n; st += hop) {
        std::vector<double> rr(r.begin() + st, r.begin() + st + L), gg(g.begin() + st, g.begin() + st + L),
            bb(b.begin() + st, b.begin() + st + L);
        double mr = mean(rr), mg = mean(gg), mb = mean(bb);
        if (mr > 1e-6 && mg > 1e-6 && mb > 1e-6) {
            std::vector<double> X((size_t)L), Y((size_t)L);
            for (int i = 0; i < L; i++) {
                rr[(size_t)i] /= mr; gg[(size_t)i] /= mg; bb[(size_t)i] /= mb;
                X[(size_t)i] = 3 * rr[(size_t)i] - 2 * gg[(size_t)i];
                Y[(size_t)i] = 1.5 * rr[(size_t)i] + gg[(size_t)i] + -1.5 * bb[(size_t)i];
            }
            double sy = stdev(Y);
            if (sy > 1e-9) {
                double k = stdev(X) / sy;
                std::vector<double> w((size_t)L);
                for (int i = 0; i < L; i++) w[(size_t)i] = X[(size_t)i] - k * Y[(size_t)i];
                double mw = mean(w);
                for (int i = 0; i < L; i++) s[(size_t)(st + i)] += (w[(size_t)i] - mw) * wl[(size_t)i];
            }
        }
    }
    highPass(s);
    std::vector<double> hn = hann(n);
    for (int i = 0; i < n; i++) s[(size_t)i] *= hn[(size_t)i];
    std::vector<double> freqs, p;
    for (int i = 0;; i++) {   // stride(from: 0.5, through: 4.0, by: 0.05)
        double f = 0.5 + i * 0.05;
        if (f > 4.0) break;
        freqs.push_back(f);
    }
    for (double f : freqs) {
        double w = 2 * PI_D * f, cs = 0, sn = 0;
        for (int i = 0; i < n; i++) {
            double ts = (double)i / FS;
            cs += s[(size_t)i] * cos(w * ts);
            sn += s[(size_t)i] * sin(w * ts);
        }
        p.push_back(cs * cs + sn * sn);
    }
    int best = -1;
    for (int i = 0; i < (int)freqs.size(); i++)
        if (freqs[(size_t)i] >= 0.7 && freqs[(size_t)i] <= 3.0 && (best < 0 || p[(size_t)best] < p[(size_t)i])) best = i;
    if (best < 0) return false;
    double f0 = freqs[(size_t)best], sig = 0, noise = 0;
    for (size_t i = 0; i < freqs.size(); i++) {
        double f = freqs[i];
        if (fabs(f - f0) <= 0.1 || fabs(f - 2 * f0) <= 0.1) sig += p[i]; else noise += p[i];
    }
    if (!(noise > 0 && sig > 0)) return false;
    bpm = f0 * 60;
    snr = 10 * log10(sig / noise);
    return true;
}

/* ---------- the analyzer: give it frames, read back a score with reasons ---------- */
void CheckAnalyzer::reset() {
    pulseT.clear(); forehead.clear(); cheeks.clear(); ear = CheckSeries(); blinks.clear(); closed = false;
    prevX.clear(); prevY.clear(); jitter = CheckSeries(); seam = CheckSeries(); noise = CheckSeries(); dctS = CheckSeries();
    light = CheckSeries();
    firstFace = 0; lastFace = 0; faceFrames = 0; result_ = CheckResult();
}

const CheckResult &CheckAnalyzer::process(const unsigned char *bgra, int W, int H, int row, double time, const MpFace *face, int nfaces) {
    result_.faces = std::max(0, nfaces);
    if (nfaces <= 0 || !face) {
        if (time - lastFace > 2) result_.has_score = false;   // a missed frame or two keeps the score; a real gap clears it
        return result_;
    }
    auto pt = [&](int i) { return P{(double)face->p[i].x * W, (double)face->p[i].y * H}; };
    auto pts = [&](const int *ix, size_t n) {
        std::vector<P> o;
        for (size_t k = 0; k < n; k++) o.push_back(pt(ix[k]));
        return o;
    };
    // The face box: the mesh's extent (Vision's boundingBox on the Mac).
    double bx0 = 1e30, by0 = 1e30, bx1 = -1e30, by1 = -1e30;
    for (int i = 0; i < 468; i++) {
        P q = pt(i);
        bx0 = std::min(bx0, q.x); by0 = std::min(by0, q.y); bx1 = std::max(bx1, q.x); by1 = std::max(by1, q.y);
    }
    Rc fb = {bx0, by0, bx1 - bx0, by1 - by0};
    result_.faceWidth = fb.w / W;
    if (time - lastFace > 2) { reset(); result_.faces = nfaces; result_.faceWidth = fb.w / W; }   // a new person or a gap: start over
    if (firstFace == 0) firstFace = time;
    lastFace = time; faceFrames += 1;

    Pixels px{bgra, W, H, row};
    std::vector<P> le = pts(EYE_A, 16), re = pts(EYE_B, 16), lb = pts(BROW_A, 10), rb = pts(BROW_B, 10);
    if (centre(le).x > centre(re).x) { std::swap(le, re); std::swap(lb, rb); }   // le: the eye on the picture's left
    std::vector<P> contour = pts(CONTOUR, sizeof CONTOUR / sizeof *CONTOUR), lips = pts(LIPS, sizeof LIPS / sizeof *LIPS);
    std::vector<P> all;
    for (auto *g : {&le, &re, &lb, &rb, &contour, &lips}) all.insert(all.end(), g->begin(), g->end());
    for (P q : pts(NOSE, sizeof NOSE / sizeof *NOSE)) all.push_back(q);
    double w = fb.w, h = fb.h;
    P lc = centre(le), rc = centre(re), eyeMid = {(lc.x + rc.x) / 2, (lc.y + rc.y) / 2};
    double iod = std::max(1.0, hypot(rc.x - lc.x, rc.y - lc.y));
    double browTop = 1e30, eyeLow = -1e30;
    for (auto &q : lb) browTop = std::min(browTop, q.y);
    for (auto &q : rb) browTop = std::min(browTop, q.y);
    for (auto &q : le) eyeLow = std::max(eyeLow, q.y);
    for (auto &q : re) eyeLow = std::max(eyeLow, q.y);
    double mouthY = lips.empty() ? fb.minY() + 0.8 * h : centre(lips).y;

    // 1. Pulse: forehead and cheeks.
    Rc fr = {eyeMid.x - 0.2 * w, browTop - 0.17 * h, 0.4 * w, 0.13 * h};
    Rc lcr = {lc.x - 0.1 * w, eyeLow + 0.06 * h, 0.2 * w, 0.14 * h};
    Rc rcr = {rc.x - 0.1 * w, eyeLow + 0.06 * h, 0.2 * w, 0.14 * h};
    {
        CheckRGB f, a, b;
        if (px.meanRGB(fr, f) && px.meanRGB(lcr, a) && px.meanRGB(rcr, b)) {
            pulseT.push_back(time); forehead.push_back(f); cheeks.push_back((a + b) / 2);
            size_t cut = pulseT.size();
            for (size_t i = 0; i < pulseT.size(); i++)
                if (pulseT[i] >= time - 12) { cut = i; break; }
            if (cut > 0 && cut < pulseT.size()) {
                pulseT.erase(pulseT.begin(), pulseT.begin() + (ptrdiff_t)cut);
                forehead.erase(forehead.begin(), forehead.begin() + (ptrdiff_t)cut);
                cheeks.erase(cheeks.begin(), cheeks.begin() + (ptrdiff_t)cut);
            }
        }
    }

    // 2. Blinks: eye opening relative to its recent typical value.
    double open = (aspect(le) + aspect(re)) / 2, typical = 0;
    ear.add(time, open, 60);
    if (ear.median(10, typical)) {
        if (!closed && open < 0.6 * typical) { closed = true; blinkStart = time; }
        else if (closed && open > 0.8 * typical) {
            closed = false;
            if (time - blinkStart < 0.6) blinks.push_back(time);   // longer closures are not blinks
        }
    }
    blinks.erase(std::remove_if(blinks.begin(), blinks.end(), [&](double b) { return b < time - 60; }), blinks.end());

    // 3. Landmark jitter: frame-to-frame acceleration of face-normalised points.
    std::vector<double> nx, ny;
    for (auto &q : all) { nx.push_back((q.x - eyeMid.x) / iod); ny.push_back((q.y - eyeMid.y) / iod); }
    if (time - prevT > 0.25 || prevX.empty() || prevX.front().size() != nx.size()) { prevX.clear(); prevY.clear(); }
    prevX.push_back(nx); prevY.push_back(ny); prevT = time;
    if (prevX.size() > 3) { prevX.erase(prevX.begin()); prevY.erase(prevY.begin()); }
    if (prevX.size() == 3) {
        // Per-point acceleration minus the face's shared motion (head turns move every point together),
        // then the median, so a few lost points do not count as shaking.
        std::vector<P> acc;
        for (size_t i = 0; i < nx.size(); i++)
            acc.push_back({prevX[2][i] - 2 * prevX[1][i] + prevX[0][i], prevY[2][i] - 2 * prevY[1][i] + prevY[0][i]});
        P m = centre(acc);
        std::vector<double> mags;
        for (auto &a : acc) mags.push_back(hypot(a.x - m.x, a.y - m.y));
        std::sort(mags.begin(), mags.end());
        jitter.add(time, mags[mags.size() / 2] * 100, 8);   // % of eye distance
    }

    // 4. Blend seams: radial luma profile from the face centre out through the jaw line.
    P fc = {eyeMid.x, (eyeMid.y + mouthY) / 2};
    std::vector<double> steps;
    for (int i = 0;; i++) { double s = 0.55 + i * 0.05; if (s > 1.0) break; steps.push_back(s); }
    double inner = 0, band = 0;
    for (auto &p : contour) {
        std::vector<double> prof;
        for (double s : steps) prof.push_back((double)px.luma((int)(fc.x + (p.x - fc.x) * s), (int)(fc.y + (p.y - fc.y) * s)));
        for (size_t k = 1; k + 1 < prof.size(); k++) {
            double d2 = fabs(prof[k + 1] - 2 * prof[k] + prof[k - 1]);
            if (steps[k] < 0.76) inner += d2; else if (steps[k] < 0.96) band += d2;
        }
    }
    double nIn = (double)(contour.size() * 4), nBand = (double)(contour.size() * 4);
    seam.add(time, (band / nBand + 1) / (inner / nIn + 1), 8);

    // 5. Noise and DCT residual: face vs background beside the head.
    Rc faceRect = {eyeMid.x - 0.22 * w, eyeLow + 0.02 * h, 0.44 * w, std::max(8.0, mouthY - eyeLow - 0.06 * h)};
    Rc side = {0, faceRect.minY(), 0.5 * w, faceRect.h};
    std::vector<Rc> bgs;
    for (Rc r : {side.off(fb.minX() - 1.0 * w, 0), side.off(fb.maxX() + 0.5 * w, 0), Rc{fb.midX() - 0.3 * w, fb.minY() - 0.9 * h, 0.6 * w, 0.4 * h}})
        if (px.inside(r)) bgs.push_back(r);
    Patch fp;
    if (px.patch(faceRect, fp.d, fp.w, fp.h)) {
        std::vector<Patch> bp;
        for (auto &r : bgs) {
            Patch q;
            if (!px.patch(r, q.d, q.w, q.h)) continue;
            double m = 0;
            for (float v : q.d) m += v;
            m /= (double)q.d.size();
            if (m > 12 && m < 243) bp.push_back(q);
        }
        if (!bp.empty()) {
            double fn = check_noise(fp.d, fp.w, fp.h) + 0.5, fd = check_high_dct(fp.d, fp.w, fp.h) + 0.002;
            std::vector<double> bns, bds;
            for (auto &q : bp) { bns.push_back(check_noise(q.d, q.w, q.h)); bds.push_back(check_high_dct(q.d, q.w, q.h)); }
            std::sort(bns.begin(), bns.end());
            std::sort(bds.begin(), bds.end());
            double bn = bns[bp.size() / 2] + 0.5, bd = bds[bp.size() / 2] + 0.002;
            noise.add(time, log(fn / bn), 8); dctS.add(time, log(fd / bd), 8);
        }
    }

    // 6. Lighting: left/right shading of the face vs the shoulders below it.
    double chin = -1e30;
    for (auto &q : contour) chin = std::max(chin, q.y);
    Rc sl = {fb.midX() - 1.2 * w, chin + 0.35 * h, 0.8 * w, 0.5 * h};
    Rc sr = {fb.midX() + 0.4 * w, chin + 0.35 * h, 0.8 * w, 0.5 * h};
    Rc fl = lcr.off(-0.04 * w, 0), frr = rcr.off(0.04 * w, 0);
    {
        CheckRGB a, b, c, d;
        if (px.inside(sl) && px.inside(sr) && px.meanRGB(fl, a) && px.meanRGB(frr, b) && px.meanRGB(sl, c) && px.meanRGB(sr, d)) {
            auto lum = [](CheckRGB v) { return 0.299 * v.x + 0.587 * v.y + 0.114 * v.z; };
            double hf = (lum(b) - lum(a)) / std::max(1.0, lum(b) + lum(a)), hs = (lum(d) - lum(c)) / std::max(1.0, lum(d) + lum(c));
            light.add(time, (hf * hs < 0 && fabs(hf) > 0.05 && fabs(hs) > 0.05) ? std::min(1.0, (fabs(hf) + fabs(hs)) * 3) : 0, 8);
        }
    }

    result_.signals = signals(time);
    // A small face (under ~15% of the frame width) has too few skin pixels for pulse and noise to mean much:
    // they count less, and say so.
    if (result_.faceWidth < 0.15)
        for (auto &s : result_.signals)
            if ((s.id == "pulse" || s.id == "noise") && s.ready) {
                s.weight *= 0.3;
                s.detail += fmt(L" (face is only %.0f%% of the frame wide: less reliable)", result_.faceWidth * 100);
            }
    int nready = 0;
    double wsum = 0, ws = 0;
    for (auto &s : result_.signals)
        if (s.ready) { nready++; wsum += s.weight; ws += s.weight * s.suspicion; }
    result_.has_score = nready >= 3 && wsum > 0;
    result_.score = result_.has_score ? 100 * ws / wsum : 0;
    return result_;
}

std::vector<CheckSignal> CheckAnalyzer::signals(double now) {
    std::vector<CheckSignal> out;
    // Pulse
    CheckSignal s{"pulse", L"Pulse in the skin", 0, false, L"Collecting 6 s of skin colour\x2026", 0.25};
    {
        std::vector<CheckRGB> mix;
        for (size_t i = 0; i < forehead.size(); i++) mix.push_back((forehead[i] + cheeks[i]) / 2);
        double ab, as, fb, fs, cb, cs;
        if (check_pulse(pulseT, mix, ab, as) && check_pulse(pulseT, forehead, fb, fs) && check_pulse(pulseT, cheeks, cb, cs)) {
            bool agree = fabs(fb - cb) <= 9;
            s.ready = true;
            // A clear pulse is good evidence of real skin. No readable pulse is weak evidence either way: webcams,
            // smiles, movement and call compression often hide it. So it sits at neutral (0.5), never at "fake".
            s.suspicion = clampd((1.5 - as) / 5.5) * 0.5 + (agree || as <= -4 ? 0 : 0.05);
            s.detail = as >= 1.5 ? fmt(L"Steady pulse ~%.0f bpm (SNR %.1f dB)%ls", ab, as, agree ? L", forehead and cheeks agree" : L"")
                     : as > -4 ? fmt(L"Faint pulse ~%.0f bpm (SNR %.1f dB)", ab, as)
                               : fmt(L"No readable pulse (SNR %.1f dB): common on webcams, counts as neutral", as);
        }
    }
    out.push_back(s);
    // Blinks
    s = CheckSignal{"blink", L"Blinking", 0, false, L"Watching the eyes\x2026", 0.15};
    double watched = std::min(60.0, now - firstFace);
    if (watched >= 15) {
        double rate = (double)blinks.size() * 60 / watched;
        s.ready = true;
        // A blink lasts ~0.15 s: below ~12 analysed frames a second many are missed, so few blinks mean little.
        double fps = (double)faceFrames / std::max(1.0, now - firstFace);
        bool slow = fps < 12;
        s.suspicion = (rate < 2 ? 0.9 : rate < 5 ? 0.5 : rate > 50 ? 0.4 : 0) * (slow ? 0.3 : 1);
        s.detail = fmt(L"%.0f blinks a minute (%d in %.0f s)%ls%ls", rate, (int)blinks.size(), watched,
                       rate < 5 ? L": unusually few" : rate > 50 ? L": unusually many" : L": normal",
                       slow ? fmt(L" (only %.0f fps, blinks get missed)", fps).c_str() : L"");
    }
    out.push_back(s);
    // Jitter
    s = CheckSignal{"jitter", L"Landmark jitter", 0, false, L"Tracking face points\x2026", 0.15};
    double j;
    if (jitter.span() >= 3 && jitter.median(5, j)) {
        s.ready = true; s.suspicion = clampd((j - 3) / 4);
        s.detail = fmt(L"Points shake %.1f%% of eye distance per frame%ls", j, j > 3 ? L": jumpy" : L": smooth");
    }
    out.push_back(s);
    // Seams
    s = CheckSignal{"seam", L"Face-edge blend", 0, false, L"Reading the jaw line\x2026", 0.15};
    double r;
    if (seam.span() >= 3 && seam.median(5, r)) {
        s.ready = true; s.suspicion = clampd((r - 1.6) / 1.5);
        s.detail = fmt(L"Edge band vs inner face %.2f\x00D7%ls", r, r > 1.6 ? L": a ring along the jaw" : L": no seam");
    }
    out.push_back(s);
    // Noise / DCT
    s = CheckSignal{"noise", L"Noise and detail", 0, false, L"Needs background beside the head\x2026", 0.2};
    double n, d;
    if (noise.span() >= 3 && noise.median(5, n) && dctS.median(5, d)) {
        s.ready = true;
        double m = std::max(fabs(n), fabs(d) * 0.8);
        s.suspicion = clampd((m - 0.6) / 1.0);
        s.detail = fmt(L"Face vs background: noise %.1f\x00D7, fine detail %.1f\x00D7%ls", exp(n), exp(d),
                       m > 0.6 ? (n < 0 ? L": face is too clean" : L": face is noisier") : L": they match");
    }
    out.push_back(s);
    // Lighting
    s = CheckSignal{"light", L"Lighting direction", 0, false, L"Needs shoulders in view\x2026", 0.05};
    double l;
    if (light.span() >= 3 && light.median(5, l)) {
        s.ready = true; s.suspicion = l * 0.6;   // a window or desk lamp often lights a real face this way too
        s.detail = l > 0 ? L"Face and shoulders lit from opposite sides" : L"Face and shoulders lit from the same side";
    }
    out.push_back(s);
    return out;
}
