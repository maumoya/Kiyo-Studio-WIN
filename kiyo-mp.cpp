/* Kiyo Studio for Windows: MediaPipe face mesh, hands and selfie mask on the in-box Windows ML
 * (Windows.AI.MachineLearning). No package, no network. Each model is read into memory, checked against
 * its admitted SHA-256 (VISION admission 2026-12-06, release v0.68.0 after onnxfix) and loaded from those
 * same bytes, so a file swapped after the check is never run. */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <chrono>
#include <mutex>
#include <string>
#include <vector>
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.AI.MachineLearning.h>
#include <winrt/Windows.Storage.Streams.h>
#include <windows.ai.machinelearning.native.h>
#include "mp.h"

#pragma comment(lib, "windowsapp.lib")
#pragma comment(lib, "bcrypt.lib")

using namespace winrt;
using namespace winrt::Windows::AI::MachineLearning;
using namespace winrt::Windows::Storage::Streams;

namespace {

const float PI = 3.14159265f;

struct Spec { const wchar_t *file; const char *sha; bool gpu; };
// The hashes the app loads (admission report, "File the app loads").
const Spec SPECS[5] = {
    {L"face_detector.onnx", "c3cf232b4cdeaf97a3e6fa527cd0272420b80e81b54ca031e3e474d56e733862", true},
    {L"face_landmark_detector.onnx", "cc1758f806f67890395af3f63c19a4898880f02ea92d8e82fc94aa2208bd6821", true},
    {L"hand_detector.onnx", "9cd36c33b0d750957f7884ac08a0c8c57c8fe6229d224c68e2ac22061f8817c7", true},
    {L"hand_landmark_detector.onnx", "1709720323fd0902cfd36264fc229ab7097e1e1454d600bcf25ed56f9f74727d", true},
    {L"mediapipe_selfie.onnx", "fe2235fed513c7deee8eb194cb0c892730b8a6e5d0dc4cb0aef2a3eeb758a114", true},
};
enum { FDET, FLM, HDET, HLM, SEG };

struct Net {
    LearningModel model{nullptr};
    LearningModelSession sess{nullptr};
    hstring in;
    std::vector<hstring> outs;
};
Net g_net[5];
std::wstring g_why;
float g_ms[3];

std::string sha256(const std::vector<uint8_t> &b) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    unsigned char d[32] = {};
    std::string hex;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return hex;
    if (BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0) {
        if (BCryptHashData(h, (PUCHAR)b.data(), (ULONG)b.size(), 0) == 0 && BCryptFinishHash(h, d, 32, 0) == 0) {
            char x[65];
            for (int i = 0; i < 32; i++) sprintf_s(x + 2 * i, 3, "%02x", d[i]);
            hex = x;
        }
        BCryptDestroyHash(h);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    return hex;
}

bool read_all(const std::wstring &p, std::vector<uint8_t> &out) {
    HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    bool ok = GetFileSizeEx(f, &sz) && sz.QuadPart > 0 && sz.QuadPart < (64LL << 20);
    if (ok) {
        out.resize((size_t)sz.QuadPart);
        DWORD got = 0;
        ok = ReadFile(f, out.data(), (DWORD)out.size(), &got, nullptr) && got == out.size();
    }
    CloseHandle(f);
    return ok;
}

void note(const wchar_t *file, const wchar_t *what) {
    if (!g_why.empty()) g_why += L"; ";
    g_why += file;
    g_why += L": ";
    g_why += what;
}

bool load(int k, const std::wstring &dir) {
    const Spec &s = SPECS[k];
    std::vector<uint8_t> bytes;
    if (!read_all(dir + L"\\" + s.file, bytes)) { note(s.file, L"model missing"); return false; }
    if (sha256(bytes) != s.sha) { note(s.file, L"hash differs, not loaded"); return false; }
    try {
        InMemoryRandomAccessStream st;
        Buffer buf((uint32_t)bytes.size());
        buf.Length((uint32_t)bytes.size());
        memcpy(buf.data(), bytes.data(), bytes.size());
        st.WriteAsync(buf).get();
        st.Seek(0);
        Net &n = g_net[k];
        n.model = LearningModel::LoadFromStream(RandomAccessStreamReference::CreateFromStream(st));
        bool gpu = s.gpu;
        char dev[8] = "";  // MP_DEV=ggcgc: test override, one letter a model (g = GPU, c = CPU)
        if (GetEnvironmentVariableA("MP_DEV", dev, sizeof dev) > (DWORD)k) gpu = dev[k] == 'g';
        // 4 threads a session (measured on the MSI, 5 models interleaved: 337 ms default, 102 ms at 4; the pools
        // left spinning after a run starved the next model). MP_THREADS overrides it for tests.
        LearningModelSessionOptions opt;
        char th[8] = "";
        uint32_t nth = GetEnvironmentVariableA("MP_THREADS", th, sizeof th) ? (uint32_t)atoi(th) : 4;
        if (nth) opt.as<ILearningModelSessionOptionsNative>()->SetIntraOpNumThreadsOverride(nth);
        if (gpu) {
            try { n.sess = LearningModelSession(n.model, LearningModelDevice(LearningModelDeviceKind::DirectXHighPerformance), opt); }
            catch (...) { n.sess = nullptr; }
        }
        if (!n.sess) n.sess = LearningModelSession(n.model, LearningModelDevice(LearningModelDeviceKind::Cpu), opt);
        n.in = n.model.InputFeatures().GetAt(0).Name();
        for (auto const &f : n.model.OutputFeatures()) n.outs.push_back(f.Name());
        return true;
    } catch (hresult_error const &e) {
        note(s.file, e.message().c_str());
    } catch (...) {
        note(s.file, L"load failed");
    }
    g_net[k] = Net{};
    return false;
}

double ms_since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}

// Runs one net; outputs come back in the model's own order.
bool run(int k, const std::vector<float> &x, int res, std::vector<std::vector<float>> &out) {
    Net &n = g_net[k];
    if (!n.sess) return false;
    try {
        LearningModelBinding b(n.sess);
        b.Bind(n.in, TensorFloat::CreateFromArray(std::vector<int64_t>{1, 3, res, res}, x));
        auto t0 = std::chrono::steady_clock::now();
        auto r = n.sess.Evaluate(b, L"");
        if (GetEnvironmentVariableA("MP_TRACE", nullptr, 0)) printf("net %d eval %.1f ms\n", k, ms_since(t0));
        out.resize(n.outs.size());
        for (size_t i = 0; i < n.outs.size(); i++) {
            auto v = r.Outputs().Lookup(n.outs[i]).as<TensorFloat>().GetAsVectorView();
            out[i].resize(v.Size());
            v.GetMany(0, out[i]);
        }
        return true;
    } catch (...) {
        return false;
    }
}

const std::vector<float> *pick(const std::vector<std::vector<float>> &o, int k, const wchar_t *name) {
    const Net &n = g_net[k];
    for (size_t i = 0; i < n.outs.size() && i < o.size(); i++)
        if (n.outs[i] == name) return &o[i];
    return nullptr;
}

float sigm(float v) { v = std::max(-100.f, std::min(100.f, v)); return 1.f / (1.f + expf(-v)); }
// Scores may come as logits or already squashed; squash only when they are not probabilities.
void to_prob(std::vector<float> &v) {
    bool raw = false;
    for (float f : v) if (f < 0.f || f > 1.f) { raw = true; break; }
    if (raw) for (float &f : v) f = sigm(f);
}

// A square region of the frame in pixels: centre, side, rotation (y down, radians).
struct Roi { float cx, cy, s, th; };

// Samples the region into a res x res planar RGB tensor in 0..1; outside the frame is black.
void crop(const uint8_t *px, int w, int h, const Roi &r, int res, std::vector<float> &x) {
    x.assign((size_t)3 * res * res, 0.f);
    float c = cosf(r.th), sn = sinf(r.th), k = r.s / res, half = r.s * 0.5f;
    float *R = x.data(), *G = R + res * res, *B = G + res * res;
    for (int v = 0; v < res; v++) {
        float ly = (v + 0.5f) * k - half;
        for (int u = 0; u < res; u++) {
            float lx = (u + 0.5f) * k - half;
            float fx = r.cx + c * lx - sn * ly - 0.5f, fy = r.cy + sn * lx + c * ly - 0.5f;
            int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
            if (x0 < -1 || y0 < -1 || x0 >= w || y0 >= h) continue;
            float ax = fx - x0, ay = fy - y0, acc[3] = {0, 0, 0};
            for (int j = 0; j < 2; j++)
                for (int i = 0; i < 2; i++) {
                    int xx = x0 + i, yy = y0 + j;
                    if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
                    float wt = (i ? ax : 1 - ax) * (j ? ay : 1 - ay);
                    const uint8_t *p = px + ((size_t)yy * w + xx) * 4;
                    acc[0] += wt * p[2]; acc[1] += wt * p[1]; acc[2] += wt * p[0];
                }
            size_t o = (size_t)v * res + u;
            R[o] = acc[0] / 255.f; G[o] = acc[1] / 255.f; B[o] = acc[2] / 255.f;
        }
    }
}

// Region-normalized (0..1) to frame pixels.
void to_frame(const Roi &r, float u, float v, float &fx, float &fy) {
    float c = cosf(r.th), sn = sinf(r.th), lx = (u - 0.5f) * r.s, ly = (v - 0.5f) * r.s;
    fx = r.cx + c * lx - sn * ly;
    fy = r.cy + sn * lx + c * ly;
}

std::vector<float> anchors(const int *grid, const int *per, int layers) {
    std::vector<float> a;
    for (int l = 0; l < layers; l++)
        for (int y = 0; y < grid[l]; y++)
            for (int x = 0; x < grid[l]; x++)
                for (int k = 0; k < per[l]; k++) { a.push_back((x + 0.5f) / grid[l]); a.push_back((y + 0.5f) / grid[l]); }
    return a;
}

struct Det { float cx, cy, w, h, score; float kp[14]; };

// Decodes raw boxes against the anchors (detector input size res); keeps those over thr, best first, NMS.
std::vector<Det> decode(const float *box, int stride, const float *score, const std::vector<float> &anc, int n, int nkp,
                        int res, float thr, int maxn) {
    std::vector<Det> d;
    for (int i = 0; i < n; i++) {
        if (score[i] < thr) continue;
        const float *b = box + (size_t)i * stride;
        Det e{};
        float ax = anc[2 * i], ay = anc[2 * i + 1];
        e.cx = ax + b[0] / res; e.cy = ay + b[1] / res; e.w = b[2] / res; e.h = b[3] / res; e.score = score[i];
        for (int k = 0; k < nkp && k < 7; k++) { e.kp[2 * k] = ax + b[4 + 2 * k] / res; e.kp[2 * k + 1] = ay + b[5 + 2 * k] / res; }
        d.push_back(e);
    }
    std::sort(d.begin(), d.end(), [](const Det &a, const Det &b) { return a.score > b.score; });
    std::vector<Det> keep;
    for (auto &e : d) {
        bool dup = false;
        for (auto &k : keep) {
            float ix = std::max(0.f, std::min(e.cx + e.w / 2, k.cx + k.w / 2) - std::max(e.cx - e.w / 2, k.cx - k.w / 2));
            float iy = std::max(0.f, std::min(e.cy + e.h / 2, k.cy + k.h / 2) - std::max(e.cy - e.h / 2, k.cy - k.h / 2));
            float in = ix * iy, un = e.w * e.h + k.w * k.h - in;
            if (un > 0 && in / un > 0.3f) { dup = true; break; }
        }
        if (!dup) keep.push_back(e);
        if ((int)keep.size() >= maxn) break;
    }
    return keep;
}

// Detection (in the letterboxed whole-frame region) to a landmark region, as MediaPipe does.
Roi det_roi(const Roi &whole, const Det &d, int a, int b, float th0, float dscale, float dy) {
    float cx, cy, ax, ay, bx, by;
    to_frame(whole, d.cx, d.cy, cx, cy);
    to_frame(whole, d.kp[2 * a], d.kp[2 * a + 1], ax, ay);
    to_frame(whole, d.kp[2 * b], d.kp[2 * b + 1], bx, by);
    float th = atan2f(ay - by, ax - bx) - th0, s = std::max(d.w, d.h) * whole.s;
    float c = cosf(th), sn = sinf(th);
    cx += -sn * dy * s;
    cy += c * dy * s;
    return Roi{cx, cy, s * dscale, th};
}

Roi whole_frame(int w, int h) { return Roi{w * 0.5f, h * 0.5f, (float)std::max(w, h), 0.f}; }


// Landmarks from a landmark net: normalized to the region, or in its pixels; both handled.
void land(const std::vector<float> &l, int n, int res, const Roi &r, int w, int h, MpPt *out) {
    float mx = 0;
    for (int i = 0; i < n * 3; i += 3) mx = std::max(mx, std::max(fabsf(l[i]), fabsf(l[i + 1])));
    float k = mx > 2.f ? 1.f / res : 1.f;
    for (int i = 0; i < n; i++) {
        float fx, fy;
        to_frame(r, l[3 * i] * k, l[3 * i + 1] * k, fx, fy);
        out[i] = MpPt{fx / w, fy / h, l[3 * i + 2] * k * r.s / w};
    }
}

bool g_track = false;
Roi g_face{};

std::mutex g_mx;  // one model run at a time: the camera's ML thread and CHECK both call in

} // namespace

int mp_init(const wchar_t *dir) {
    std::lock_guard<std::mutex> lk(g_mx);
    g_why.clear();
    std::wstring d = dir;
    for (int k = 0; k < 5; k++) g_net[k] = Net{};
    bool ok[5];
    for (int k = 0; k < 5; k++) ok[k] = load(k, d);
    return (ok[FDET] && ok[FLM] ? MP_FACE : 0) | (ok[HDET] && ok[HLM] ? MP_HAND : 0) | (ok[SEG] ? MP_SEG : 0);
}

const wchar_t *mp_why() { return g_why.c_str(); }

void mp_reset() { std::lock_guard<std::mutex> lk(g_mx); g_track = false; }

void mp_times(float *f, float *hd, float *m) { *f = g_ms[0]; *hd = g_ms[1]; *m = g_ms[2]; }

int mp_face(const unsigned char *px, int w, int h, MpFace *out) {
    std::lock_guard<std::mutex> lk(g_mx);
    if (!g_net[FDET].sess || !g_net[FLM].sess || w < 16 || h < 16) return -1;
    auto t0 = std::chrono::steady_clock::now();
    std::vector<float> x;
    std::vector<std::vector<float>> o;
    for (int pass = 0; pass < 2; pass++) {
        if (!g_track) {
            static const int grid[2] = {16, 8}, per[2] = {2, 6};
            static const std::vector<float> anc = anchors(grid, per, 2);
            Roi whole = whole_frame(w, h);
            crop(px, w, h, whole, 256, x);
            if (!run(FDET, x, 256, o)) return -1;
            auto *b1 = pick(o, FDET, L"box_coords_1"), *b2 = pick(o, FDET, L"box_coords_2");
            auto *s1 = pick(o, FDET, L"box_scores_1"), *s2 = pick(o, FDET, L"box_scores_2");
            if (!b1 || !b2 || !s1 || !s2 || b1->size() < 512 * 16 || b2->size() < 384 * 16) return -1;
            std::vector<float> box(*b1), sc(*s1);
            box.insert(box.end(), b2->begin(), b2->end());
            sc.insert(sc.end(), s2->begin(), s2->end());
            to_prob(sc);
            auto d = decode(box.data(), 16, sc.data(), anc, 896, 6, 256, 0.6f, 1);
            if (d.empty()) { g_ms[0] = (float)ms_since(t0); return 0; }
            g_face = det_roi(whole, d[0], 1, 0, 0.f, 1.5f, 0.f);
        }
        crop(px, w, h, g_face, 192, x);
        if (!run(FLM, x, 192, o)) return -1;
        auto *sc = pick(o, FLM, L"scores"), *lm = pick(o, FLM, L"landmarks");
        if (!sc || !lm || sc->empty() || lm->size() < 468 * 3) return -1;
        std::vector<float> s1(*sc);
        to_prob(s1);
        if (s1[0] < 0.5f) {
            bool was = g_track;
            g_track = false;
            if (was) continue;  // lost it: look for the face again in this frame
            g_ms[0] = (float)ms_since(t0);
            return 0;
        }
        land(*lm, 468, 192, g_face, w, h, out->p);
        out->score = s1[0];
        // Next region from this mesh: eye corners 33 and 263 give the roll, the rotated bounds the size.
        float ex = (out->p[263].x - out->p[33].x) * w, ey = (out->p[263].y - out->p[33].y) * h;
        float th = atan2f(ey, ex), c = cosf(th), sn = sinf(th);
        float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
        for (int i = 0; i < 468; i++) {
            float fx = out->p[i].x * w, fy = out->p[i].y * h, u = c * fx + sn * fy, v = -sn * fx + c * fy;
            lo[0] = std::min(lo[0], u); hi[0] = std::max(hi[0], u);
            lo[1] = std::min(lo[1], v); hi[1] = std::max(hi[1], v);
        }
        float mu = (lo[0] + hi[0]) / 2, mv = (lo[1] + hi[1]) / 2;
        g_face = Roi{c * mu - sn * mv, sn * mu + c * mv, std::max(hi[0] - lo[0], hi[1] - lo[1]) * 1.5f, th};
        g_track = true;
        g_ms[0] = (float)ms_since(t0);
        return 1;
    }
    g_ms[0] = (float)ms_since(t0);
    return 0;
}

int mp_hands(const unsigned char *px, int w, int h, MpHand *out, int max) {
    std::lock_guard<std::mutex> lk(g_mx);
    if (!g_net[HDET].sess || !g_net[HLM].sess || w < 16 || h < 16) return -1;
    auto t0 = std::chrono::steady_clock::now();
    static const int grid[3] = {32, 16, 8}, per[3] = {2, 2, 6};
    static const std::vector<float> anc = anchors(grid, per, 3);
    std::vector<float> x;
    std::vector<std::vector<float>> o;
    Roi whole = whole_frame(w, h);
    crop(px, w, h, whole, 256, x);
    if (!run(HDET, x, 256, o)) return -1;
    auto *bx = pick(o, HDET, L"box_coords"), *sc = pick(o, HDET, L"box_scores");
    if (!bx || !sc || bx->size() < 2944 * 18 || sc->size() < 2944) return -1;
    std::vector<float> s(*sc);
    to_prob(s);
    auto d = decode(bx->data(), 18, s.data(), anc, 2944, 7, 256, 0.5f, std::min(max, 2));
    int n = 0;
    for (auto &e : d) {
        Roi r = det_roi(whole, e, 0, 2, PI / 2, 2.6f, -0.5f);
        crop(px, w, h, r, 256, x);
        if (!run(HLM, x, 256, o)) break;
        auto *hs = pick(o, HLM, L"scores"), *lr = pick(o, HLM, L"lr"), *lm = pick(o, HLM, L"landmarks");
        if (!hs || !lr || !lm || hs->empty() || lr->empty() || lm->size() < 21 * 3) break;
        std::vector<float> s1(*hs), l1(*lr);
        to_prob(s1);
        to_prob(l1);
        if (s1[0] < 0.5f) continue;
        land(*lm, 21, 256, r, w, h, out[n].p);
        out[n].score = s1[0];
        out[n].right = l1[0];
        if (++n >= max) break;
    }
    g_ms[1] = (float)ms_since(t0);
    return n;
}

int mp_mask(const unsigned char *px, int w, int h, unsigned char *mask) {
    std::lock_guard<std::mutex> lk(g_mx);
    if (!g_net[SEG].sess || w < 16 || h < 16) return -1;
    auto t0 = std::chrono::steady_clock::now();
    const int R = MP_MASK;
    std::vector<float> x((size_t)3 * R * R);
    float *pr = x.data(), *pg = pr + R * R, *pb = pg + R * R;
    for (int v = 0; v < R; v++) {
        float fy = (v + 0.5f) * h / R - 0.5f;
        int y0 = std::max(0, std::min(h - 2, (int)fy));
        float ay = std::max(0.f, std::min(1.f, fy - y0));
        for (int u = 0; u < R; u++) {
            float fx = (u + 0.5f) * w / R - 0.5f;
            int x0 = std::max(0, std::min(w - 2, (int)fx));
            float ax = std::max(0.f, std::min(1.f, fx - x0));
            const uint8_t *a = px + ((size_t)y0 * w + x0) * 4, *b = a + (size_t)w * 4;
            float c[3];
            for (int k = 0; k < 3; k++)
                c[k] = (a[k] * (1 - ax) + a[4 + k] * ax) * (1 - ay) + (b[k] * (1 - ax) + b[4 + k] * ax) * ay;
            size_t o = (size_t)v * R + u;
            pr[o] = c[2] / 255.f; pg[o] = c[1] / 255.f; pb[o] = c[0] / 255.f;
        }
    }
    std::vector<std::vector<float>> o;
    if (!run(SEG, x, R, o) || o.empty() || o[0].size() < (size_t)R * R) return -1;
    std::vector<float> m(o[0].begin(), o[0].begin() + R * R);
    to_prob(m);
    for (int i = 0; i < R * R; i++) mask[i] = (unsigned char)(std::max(0.f, std::min(1.f, m[i])) * 255.f + 0.5f);
    g_ms[2] = (float)ms_since(t0);
    return 1;
}
