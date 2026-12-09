/* Kiyo Studio for Windows CHECK: pick a call window (Zoom, Meet, Teams, a browser) or a camera and read a live,
 * heuristic score for how likely the face in it is generated or face-swapped. A heuristic, never proof.
 * Frames stay in memory on this PC: nothing is saved or uploaded. Plain C++14 API for the app; the window is
 * check-ui.cpp and the analyzer check-signals.cpp (a port of the Mac's CheckSignals.swift).
 * Call these from the app's UI thread, except check_feed, which any thread may call. */
#pragma once
#include <windows.h>

/* Opens the CHECK window (or brings it to the front). It runs on the caller's message loop. */
void check_show(HWND owner);
/* Optional: the folder with the MediaPipe .onnx models; default: "models" beside the exe. Used only when the
 * face mesh is not loaded yet (mp_init is then called once, on the CHECK worker thread). */
void check_set_models(const wchar_t *dir);
/* Optional: the app's own camera preview frames (top-down BGRA, stride w*4). When the app feeds them, the picker
 * offers "Kiyo Studio preview", so a camera the app already holds can be checked without opening it twice.
 * Cheap when CHECK is not reading the preview: one atomic load. */
void check_feed(const unsigned char *bgra, int w, int h);
/* True while the CHECK window is open. */
bool check_open();
