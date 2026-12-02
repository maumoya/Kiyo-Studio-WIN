// Phase 0 spike: shared-memory frame ring between the user-side feeder and the virtual camera source.
// Throwaway spike code, not the product. See ADR 0246 (VISION) for the kill criteria it measures.
#pragma once
#include <windows.h>
#include <stdint.h>

#define KIYO_SHM_NAME L"Global\\KiyoVcamFrames"
#define KIYO_W 1920
#define KIYO_H 1080
#define KIYO_NV12_SIZE (KIYO_W * KIYO_H * 3 / 2)

struct KiyoShmHeader {
    volatile LONG64 seq;  // odd while the feeder writes a frame (seqlock)
    LONG64 qpc;           // QueryPerformanceCounter when the feeder got the frame
    uint32_t w, h;
};
#define KIYO_SHM_SIZE (sizeof(KiyoShmHeader) + KIYO_NV12_SIZE)

// The capture time rides inside the picture: 64 luma bytes of row 0, one bit each (0 or 255).
inline void StampWrite(uint8_t* y, LONG64 v) {
    for (int i = 0; i < 64; i++) y[i] = ((uint64_t)v >> i) & 1 ? 255 : 0;
}
inline LONG64 StampRead(const uint8_t* y) {
    uint64_t v = 0;
    for (int i = 0; i < 64; i++) if (y[i] >= 128) v |= (uint64_t)1 << i;
    return (LONG64)v;
}
inline LONG64 QpcNow() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
inline double QpcMs(LONG64 d) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return d * 1000.0 / f.QuadPart; }
