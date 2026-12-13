/* Kiyo Studio for Windows: face mesh, hand joints and a person mask from the MediaPipe models (Apache-2.0),
 * run by the in-box Windows ML. The models are not shipped: tools\fetch-models.ps1 puts them in models\ beside
 * the exe, and mp_init loads each one only when its SHA-256 matches the admitted hash. Plain C++ API so the
 * C++14 app can include it; the WinRT code lives in kiyo-mp.cpp. Any thread may call (after ml_thread_init on
 * it); one model runs at a time. Points are in the full frame, normalized: x 0..1 left to right, y 0..1 top to bottom. */
#pragma once

struct MpPt { float x, y, z; };
struct MpFace { MpPt p[468]; float score; };
struct MpHand { MpPt p[21]; float score, right; };

enum { MP_FACE = 1, MP_HAND = 2, MP_SEG = 4 };
enum { MP_MASK = 256 };  // the person mask is MP_MASK x MP_MASK, stretched over the whole frame

/* Loads what is there and valid; returns the MP_* bits that work. dir holds the five .onnx files. */
int mp_init(const wchar_t *dir);
/* Why a feature is off ("hand_detector.onnx: hash differs"), or "" when all loaded. */
const wchar_t *mp_why();
/* bgra: top-down, 4 bytes a pixel, stride w*4. Each returns the number found (0 or more), or -1 when off. */
int mp_face(const unsigned char *bgra, int w, int h, MpFace *out);
int mp_hands(const unsigned char *bgra, int w, int h, MpHand *out, int max);
int mp_mask(const unsigned char *bgra, int w, int h, unsigned char *mask /* MP_MASK*MP_MASK, 255 = person */);
/* Forget the tracked face, so the next mp_face looks again (one still picture after another). */
void mp_reset();
/* Last inference times in ms (face, hands, mask), for the measured report. */
void mp_times(float *face, float *hands, float *mask);
