/* Kiyo Studio for Windows: in-box Windows helpers (no new models, no packages).
 * kiyo-ml.cpp: face boxes (Windows.Media.FaceAnalysis) and text (Windows.Media.Ocr), both part of Windows.
 * kiyo-dev.cpp: the DEVICE tab (SetupAPI, the USB hub IOCTL) and speech (SAPI). */
#pragma once
#include <string>
#include <vector>

struct MlFace { int x, y, w, h; };
struct MlLine { std::wstring text; float x, y, w, h; };

void ml_thread_init();                                                       /* once, on the thread that calls ml_* */
int ml_faces(const unsigned char *gray, int w, int h, MlFace *out, int max);  /* -1: no face detector on this PC */
int ml_ocr(const unsigned char *bgra, int w, int h, std::vector<MlLine> &out); /* -1: no OCR language installed */

struct DevInfo {
    std::wstring name, vidpid, rev, driver, speed; /* vidpid "1532:0e05", rev "0002", speed "USB 3 (5 Gbps)" or "n/a" */
    int speed_code;                                /* -1 unknown, 0 low, 1 full, 2 high (USB 2), 3 super (USB 3), 4 super+ */
};
int dev_list(std::vector<DevInfo> &out);       /* every present USB camera; Razer ones first */
void ml_say(const std::wstring &s);            /* speaks on its own thread; a new line cuts the old one off */
