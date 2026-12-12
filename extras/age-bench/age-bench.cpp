/* age-bench: fits and measures LOOK AGE (age.h) on FairFace (CC BY 4.0) face pictures, never on user frames.
 *   extract MODELS LABELS.csv IMAGEDIR OUT.tsv [N]   mesh from the admitted face_landmark_detector.onnx + age.h features
 *   fit TRAIN.tsv age-weights.h                       ridge read-out on the train split (lambda picked on a 10% slice)
 *   eval VAL.tsv                                      mean absolute error in years on the held-out split
 * FairFace labels ages in bins (0-2 ... 70+), so the target is the bin middle; "in-bin" error counts 0 inside the
 * bin. Same bins, lambdas and report as the Mac's extras/age-bench, so the two numbers compare. */
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <wincodec.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include "../../mp.h"
#include "../../ml.h"
#include "../../age.h"

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

struct Bin { const char *name; double lo, hi, mid; };
static const Bin BINS[] = {{"0-2", 0, 2.99, 1}, {"3-9", 3, 9.99, 6}, {"10-19", 10, 19.99, 14.5}, {"20-29", 20, 29.99, 24.5},
    {"30-39", 30, 39.99, 34.5}, {"40-49", 40, 49.99, 44.5}, {"50-59", 50, 59.99, 54.5}, {"60-69", 60, 69.99, 64.5},
    {"more than 70", 70, 90, 75}};
static const Bin *bin_of(const std::string &s) {
    for (const Bin &b : BINS) if (s == b.name) return &b;
    return nullptr;
}

static bool load_pic(const wchar_t *p, std::vector<unsigned char> &px, int &w, int &h) {
    IWICImagingFactory *f = nullptr;
    IWICBitmapDecoder *d = nullptr;
    IWICBitmapFrameDecode *fr = nullptr;
    IWICFormatConverter *cv = nullptr;
    bool ok = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
        SUCCEEDED(f->CreateDecoderFromFilename(p, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &d)) &&
        SUCCEEDED(d->GetFrame(0, &fr)) && SUCCEEDED(f->CreateFormatConverter(&cv)) &&
        SUCCEEDED(cv->Initialize(fr, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
        UINT uw = 0, uh = 0;
        cv->GetSize(&uw, &uh);
        w = (int)uw; h = (int)uh;
        px.resize((size_t)w * h * 4);
        ok = SUCCEEDED(cv->CopyPixels(nullptr, (UINT)w * 4, (UINT)px.size(), px.data()));
    }
    if (cv) cv->Release();
    if (fr) fr->Release();
    if (d) d->Release();
    if (f) f->Release();
    return ok;
}

static std::vector<std::string> split(const std::string &s, char c) {
    std::vector<std::string> out;
    size_t a = 0;
    for (;;) {
        size_t b = s.find(c, a);
        out.push_back(s.substr(a, b == std::string::npos ? std::string::npos : b - a));
        if (b == std::string::npos) return out;
        a = b + 1;
    }
}
static std::vector<std::string> lines(const char *path) {
    std::vector<std::string> out;
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "cannot read %s\n", path); exit(1); }
    std::string cur;
    int ch;
    while ((ch = fgetc(f)) != EOF) {
        if (ch == '\n') { out.push_back(cur); cur.clear(); }
        else if (ch != '\r') cur += (char)ch;
    }
    if (!cur.empty()) out.push_back(cur);
    fclose(f);
    return out;
}

/* ---------- extract ---------- */
static int extract(const char *models, const char *labels, const char *imgdir, const char *out, size_t limit) {
    ml_thread_init();
    wchar_t wm[MAX_PATH];
    MultiByteToWideChar(CP_UTF8, 0, models, -1, wm, MAX_PATH);
    if (!(mp_init(wm) & MP_FACE)) { fwprintf(stderr, L"face mesh off: %s\n", mp_why()); return 1; }
    std::vector<std::string> rows = lines(labels);
    FILE *o = fopen(out, "wb");
    if (!o) { fprintf(stderr, "cannot write %s\n", out); return 1; }
    std::vector<unsigned char> src, img;
    std::vector<float> f(AGE_N);
    size_t done = 0, faces = 0;
    DWORD t0 = GetTickCount();
    for (size_t i = 1; i < rows.size() && done < limit; i++) {
        std::vector<std::string> c = split(rows[i], ',');
        if (c.size() < 2 || !bin_of(c[1])) continue;
        std::string path = std::string(imgdir) + "\\" + c[0];
        for (char &ch : path) if (ch == '/') ch = '\\';
        wchar_t wp[MAX_PATH];
        MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wp, MAX_PATH);
        int w = 0, h = 0;
        if (!load_pic(wp, src, w, h)) continue;
        done++;
        /* The chips are tight crops; put them on a grey canvas twice the size so the face has room, as in a frame
         * (the Mac bench does the same). */
        int W = w * 2, H = h * 2;
        img.assign((size_t)W * H * 4, 128);
        for (int y = 0; y < h; y++) memcpy(&img[((size_t)(y + h / 2) * W + w / 2) * 4], &src[(size_t)y * w * 4], (size_t)w * 4);
        mp_reset();
        MpFace face{};
        bool ok = mp_face(img.data(), W, H, &face) > 0 && age_features_mesh(img.data(), W, H, face, f.data());
        fprintf(o, "%s\t%s\t", c[0].c_str(), c[1].c_str());
        if (ok) {
            faces++;
            for (int k = 0; k < AGE_N; k++) fprintf(o, k ? ",%.5g" : "%.5g", f[k]);
        }
        fputc('\n', o);
        if (done % 2000 == 0) printf("%zu pictures, %zu faces, %.0f s\n", done, faces, (GetTickCount() - t0) / 1000.0);
    }
    fclose(o);
    printf("extract: %zu pictures, %zu with a face (%.1f%%), %.0f s\n", done, faces, done ? 100.0 * faces / done : 0,
           (GetTickCount() - t0) / 1000.0);
    return 0;
}

/* ---------- load a TSV ---------- */
struct Row { const Bin *bin; std::vector<double> f; };
static std::vector<Row> load(const char *path, size_t *nofeat) {
    std::vector<Row> out;
    *nofeat = 0;
    for (const std::string &l : lines(path)) {
        std::vector<std::string> p = split(l, '\t');
        if (p.size() != 3) continue;
        const Bin *b = bin_of(p[1]);
        if (!b) continue;
        Row r{b, {}};
        if (!p[2].empty())
            for (const std::string &v : split(p[2], ',')) r.f.push_back(atof(v.c_str()));
        if ((int)r.f.size() != AGE_N) { ++*nofeat; r.f.clear(); }
        out.push_back(r);
    }
    return out;
}

/* ---------- fit ---------- */
/* Solves (A + lambda I) w = b by Cholesky; A is d x d, symmetric. */
static std::vector<double> solve(const std::vector<double> &A, const std::vector<double> &b, int d, double lambda) {
    std::vector<double> L((size_t)d * d, 0), z(d), w(d);
    for (int i = 0; i < d; i++)
        for (int j = 0; j <= i; j++) {
            double s = A[(size_t)i * d + j] + (i == j ? lambda : 0);
            for (int k = 0; k < j; k++) s -= L[(size_t)i * d + k] * L[(size_t)j * d + k];
            L[(size_t)i * d + j] = i == j ? sqrt(s > 1e-12 ? s : 1e-12) : s / L[(size_t)j * d + j];
        }
    for (int i = 0; i < d; i++) {
        double s = b[i];
        for (int k = 0; k < i; k++) s -= L[(size_t)i * d + k] * z[k];
        z[i] = s / L[(size_t)i * d + i];
    }
    for (int i = d - 1; i >= 0; i--) {
        double s = z[i];
        for (int k = i + 1; k < d; k++) s -= L[(size_t)k * d + i] * w[k];
        w[i] = s / L[(size_t)i * d + i];
    }
    return w;
}
static void gram(const std::vector<std::vector<double>> &X, const std::vector<double> &y, const std::vector<size_t> &idx,
                 int d, std::vector<double> &A, std::vector<double> &b) {
    A.assign((size_t)d * d, 0);
    b.assign(d, 0);
    for (size_t n : idx) {
        const double *x = X[n].data();
        for (int i = 0; i < d; i++) {
            double xi = x[i];
            b[i] += xi * y[n];
            double *a = &A[(size_t)i * d];
            for (int j = i; j < d; j++) a[j] += xi * x[j];
        }
    }
    for (int i = 0; i < d; i++)
        for (int j = 0; j < i; j++) A[(size_t)i * d + j] = A[(size_t)j * d + i];
}
static double clampy(double v) { return v < 1 ? 1 : (v > 90 ? 90 : v); }

static int fit(const char *path, const char *out) {
    size_t nofeat = 0;
    std::vector<Row> all = load(path, &nofeat), rows;
    for (Row &r : all) if (!r.f.empty()) rows.push_back(r);
    if (rows.empty()) { fprintf(stderr, "no rows with features in %s\n", path); return 1; }
    const int d = AGE_N;
    const size_t N = rows.size();
    std::vector<double> mean(d, 0), scale(d, 0);
    for (Row &r : rows) for (int i = 0; i < d; i++) mean[i] += r.f[i];
    for (int i = 0; i < d; i++) mean[i] /= (double)N;
    for (Row &r : rows) for (int i = 0; i < d; i++) scale[i] += (r.f[i] - mean[i]) * (r.f[i] - mean[i]);
    for (int i = 0; i < d; i++) { scale[i] = sqrt(scale[i] / (double)N); if (scale[i] < 1e-6) scale[i] = 1e-6; }
    std::vector<std::vector<double>> X(N, std::vector<double>(d));
    std::vector<double> y(N), yc(N);
    double bias = 0;
    for (size_t n = 0; n < N; n++) {
        for (int i = 0; i < d; i++) X[n][i] = (rows[n].f[i] - mean[i]) / scale[i];
        y[n] = rows[n].bin->mid;
        bias += y[n];
    }
    bias /= (double)N;
    for (size_t n = 0; n < N; n++) yc[n] = y[n] - bias;
    /* Pick lambda on a fixed 10% slice of train (every 10th row); the validation split stays unseen. */
    std::vector<size_t> tr, ho, everyone;
    for (size_t n = 0; n < N; n++) { (n % 10 ? tr : ho).push_back(n); everyone.push_back(n); }
    std::vector<double> A, b;
    gram(X, yc, tr, d, A, b);
    double bestL = 0, bestM = 1e30;
    for (double lambda : {10.0, 100.0, 1000.0, 3000.0, 10000.0, 30000.0}) {
        std::vector<double> w = solve(A, b, d, lambda);
        double mae = 0;
        for (size_t n : ho) {
            double p = bias;
            for (int i = 0; i < d; i++) p += X[n][i] * w[i];
            mae += fabs(clampy(p) - y[n]);
        }
        mae /= (double)ho.size();
        printf("lambda %7.0f  train-slice MAE %.2f\n", lambda, mae);
        if (mae < bestM) { bestM = mae; bestL = lambda; }
    }
    gram(X, yc, everyone, d, A, b);
    std::vector<double> w = solve(A, b, d, bestL);
    FILE *o = fopen(out, "wb");
    if (!o) { fprintf(stderr, "cannot write %s\n", out); return 1; }
    fprintf(o, "/* LOOK AGE read-out. Generated by extras/age-bench (fit) from the FairFace train split (%zu faces, CC BY 4.0,\n"
               " * Karkkainen and Joo, WACV 2021). Ridge on age.h features (mesh shape, HOG, fine detail), lambda %.0f. */\n"
               "#pragma once\nstatic const int AGE_FIT_N = %d;\nstatic const double AGE_BIAS = %.9g;\n", N, bestL, d, bias);
    const char *names[3] = {"AGE_MEAN", "AGE_SCALE", "AGE_W"};
    const std::vector<double> *vals[3] = {&mean, &scale, &w};
    for (int a = 0; a < 3; a++) {
        fprintf(o, "static const float %s[%d] = {", names[a], d);
        for (int i = 0; i < d; i++) {
            char num[32];
            snprintf(num, sizeof num, "%.7g", (*vals[a])[i]);
            fprintf(o, "%s%s%s%sf", i ? "," : "", i % 8 ? "" : "\n    ", num, strpbrk(num, ".e") ? "" : ".");
        }
        fprintf(o, "};\n");
    }
    fclose(o);
    printf("lambda %.0f, %d weights from %zu faces (%zu rows had no face) written to %s\n", bestL, d, N, nofeat, out);
    return 0;
}

/* ---------- eval ---------- */
static void report(const char *name, const std::vector<std::pair<double, const Bin *>> &p) {
    double mae = 0, inb = 0, hit = 0;
    for (auto &q : p) {
        mae += fabs(q.first - q.second->mid);
        inb += q.first < q.second->lo ? q.second->lo - q.first : (q.first > q.second->hi ? q.first - q.second->hi : 0);
        hit += q.first >= q.second->lo && q.first <= q.second->hi;
    }
    double n = p.empty() ? 1 : (double)p.size();
    printf("%-30s n %5zu  MAE %5.2f y  in-bin MAE %5.2f y  right bin %4.1f%%\n", name, p.size(), mae / n, inb / n, hit / n * 100);
}
static int eval(const char *path) {
    if (!age_fitted()) { fprintf(stderr, "age-weights.h is not fitted for this feature set\n"); return 1; }
    size_t nofeat = 0;
    std::vector<Row> rows = load(path, &nofeat);
    for (int adults = 0; adults < 2; adults++) {
        std::vector<std::pair<double, const Bin *>> base, model;
        double sum = 0; size_t cnt = 0;
        for (Row &r : rows) if (!adults || r.bin->lo >= 20) { sum += r.bin->mid; cnt++; }
        for (Row &r : rows) {
            if (adults && r.bin->lo < 20) continue;
            base.push_back({cnt ? sum / cnt : 0, r.bin});  // a constant guess: the mean bin of this split
            if (r.f.empty()) continue;
            float f[AGE_N];
            for (int i = 0; i < AGE_N; i++) f[i] = (float)r.f[i];
            model.push_back({age_years(f), r.bin});
        }
        report(adults ? "constant guess, adults 20+" : "constant guess, all ages", base);
        report(adults ? "LOOK AGE, adults 20+" : "LOOK AGE, all ages", model);
    }
    printf("held-out pictures %zu; no face found on %zu (left out of LOOK AGE rows)\n", rows.size(), nofeat);
    return 0;
}

int main(int argc, char **argv) {
    std::string m = argc > 1 ? argv[1] : "";
    if (m == "extract" && argc >= 6) return extract(argv[2], argv[3], argv[4], argv[5], argc > 6 ? (size_t)atoll(argv[6]) : (size_t)-1);
    if (m == "fit" && argc >= 4) return fit(argv[2], argv[3]);
    if (m == "eval" && argc >= 3) return eval(argv[2]);
    fprintf(stderr, "usage: age-bench extract MODELS LABELS.csv IMAGEDIR OUT.tsv [N] | fit TRAIN.tsv age-weights.h | eval VAL.tsv\n");
    return 2;
}
