/* Kiyo Studio for Windows CHECK: the analyzer (a port of the Mac's CheckSignals.swift). Internal to check-*.cpp
 * and test_check.cpp; the app itself includes only check.h. Heuristic signs that a face in a video may be
 * generated or face-swapped: pulse in the skin (rPPG, CHROM), blinking, landmark jitter, blend seams at the jaw,
 * noise and DCT detail vs the background, and lighting direction. A heuristic, never proof. Frames are read in
 * memory and dropped: nothing is saved or sent. */
#pragma once
#include <string>
#include <vector>
#include "mp.h"

struct CheckSignal {
    std::string id;
    std::wstring name;
    double suspicion = 0;   // 0 looks natural ... 1 suspicious
    bool ready = false;
    std::wstring detail;
    double weight = 0;
};

struct CheckResult {
    bool has_score = false;
    double score = 0;       // 0...100 when has_score
    std::vector<CheckSignal> signals;
    int faces = 0;
    double faceWidth = 0;   // share of the frame width
    std::wstring verdict() const;
};

/* Time-stamped values, kept for a limited window. */
struct CheckSeries {
    std::vector<double> t, v;
    void add(double time, double x, double keep);
    double span() const;
    bool median(double last, double &out) const;
};

struct CheckRGB { double x = 0, y = 0, z = 0; };   // mean R, G, B

/* rPPG on its own, for tests: beats per minute and SNR (dB), false when there is too little signal. */
bool check_pulse(const std::vector<double> &t, const std::vector<CheckRGB> &c, double &bpm, double &snr);
/* Texture measures on a luma patch (row-major, w*h). */
double check_noise(const std::vector<float> &d, int w, int h);
double check_high_dct(const std::vector<float> &d, int w, int h);

class CheckAnalyzer {
public:
    void reset();
    /* bgra: top-down, row bytes apart. face: the MediaPipe mesh for this frame (nfaces 0: none). time in seconds. */
    const CheckResult &process(const unsigned char *bgra, int w, int h, int row, double time, const MpFace *face, int nfaces);
    const CheckResult &result() const { return result_; }

private:
    std::vector<double> pulseT;
    std::vector<CheckRGB> forehead, cheeks;
    CheckSeries ear;
    std::vector<double> blinks;
    bool closed = false;
    double blinkStart = 0;
    std::vector<std::vector<double>> prevX, prevY;
    double prevT = 0;
    CheckSeries jitter, seam, noise, dctS, light;
    double firstFace = 0, lastFace = 0;
    int faceFrames = 0;
    CheckResult result_;
    std::vector<CheckSignal> signals(double now);
};

/* ---------- capture helpers (check-ui.cpp), shared with test_check.cpp ---------- */
struct CheckWin { void *hwnd; std::wstring app, title; bool call; };
/* Visible top-level windows of other processes, call apps first; all = false lists only call apps. */
void check_list_windows(bool all, std::vector<CheckWin> &out);
/* One frame of a window (PrintWindow, else the screen under it), top-down BGRA, at most maxw pixels wide.
 * Returns "" or why it failed. */
std::wstring check_grab_window(void *hwnd, std::vector<unsigned char> &bgra, int &w, int &h, int maxw = 1280);
/* Loads the face mesh once if nothing loaded it yet, then runs it. -1: off (why says why). */
int check_face(const unsigned char *bgra, int w, int h, MpFace *face, std::wstring &why);
