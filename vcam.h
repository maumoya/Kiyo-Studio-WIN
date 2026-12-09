/* Shared by kiyo-vcam.dll (the virtual camera source) and kiyo-studio.exe (which feeds it).
   Studio writes its effected preview into a named shared memory section; the camera reads it. */
#pragma once
#include <windows.h>

#define KIYO_VCAM_CLSID_STR L"{2741267A-11E1-4FA7-B31F-B5333B6AB84D}"
#define KIYO_VCAM_NAME L"Kiyo Studio"
#define KIYO_VCAM_MAP L"KiyoStudioVcam"
#define KIYO_VCAM_W 1280
#define KIYO_VCAM_H 720
#define KIYO_VCAM_MAGIC 0x3143564Bu /* "KVC1" */
#define KIYO_VCAM_STALE_MS 1500     /* older frames than this show the "open Kiyo Studio" card */
#define KIYO_VCAM_IDLE_MS 3000      /* no app took a frame for this long: Studio stops feeding */

static const CLSID CLSID_KiyoVcam = {0x2741267a, 0x11e1, 0x4fa7, {0xb3, 0x1f, 0xb5, 0x33, 0x3b, 0x6a, 0xb8, 0x4d}};

/* Seqlock: the writer makes seq odd, copies the frame, sets tick, makes seq even.
   A reader that sees an odd seq, or a different seq after its copy, keeps its last frame. */
struct KiyoVcamHdr {
    UINT32 magic, w, h, flags;
    volatile LONG seq;
    LONG pad;
    volatile ULONGLONG tick;   /* GetTickCount64() when Studio wrote the frame (one clock for every session) */
    volatile ULONGLONG reader; /* GetTickCount64() when the camera last sent a frame to an app */
};
#define KIYO_VCAM_BYTES (sizeof(KiyoVcamHdr) + (size_t)KIYO_VCAM_W * KIYO_VCAM_H * 4)
/* The frame follows the header: KIYO_VCAM_W x KIYO_VCAM_H, BGRA, top-down. */
