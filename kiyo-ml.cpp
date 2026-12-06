/* Kiyo Studio for Windows: face boxes and on-screen text with what ships in Windows 10/11.
 * Windows.Media.FaceAnalysis.FaceDetector and Windows.Media.Ocr.OcrEngine run on this PC, offline;
 * no model file, no download, no package. Every call is guarded: a PC without them just gets -1. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>
#include <algorithm>
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.FaceAnalysis.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>
#include "ml.h"

#pragma comment(lib, "windowsapp.lib")

using namespace winrt;
using namespace winrt::Windows::Graphics::Imaging;
using namespace winrt::Windows::Media::FaceAnalysis;
using namespace winrt::Windows::Media::Ocr;
using namespace winrt::Windows::Storage::Streams;

void ml_thread_init() {
    try { init_apartment(apartment_type::multi_threaded); } catch (...) {}
}

static SoftwareBitmap make_bitmap(BitmapPixelFormat fmt, const unsigned char *px, int w, int h, int bpp) {
    uint32_t n = (uint32_t)w * (uint32_t)h * (uint32_t)bpp;
    Buffer buf(n);
    buf.Length(n);
    memcpy(buf.data(), px, n);
    return SoftwareBitmap::CreateCopyFromBuffer(buf, fmt, w, h);
}

int ml_faces(const unsigned char *gray, int w, int h, MlFace *out, int max) {
    static thread_local FaceDetector det{nullptr};
    static thread_local bool tried = false;
    try {
        if (!tried) {
            tried = true;
            if (FaceDetector::IsSupported()) det = FaceDetector::CreateAsync().get();
        }
        if (!det) return -1;
        auto faces = det.DetectFacesAsync(make_bitmap(BitmapPixelFormat::Gray8, gray, w, h, 1)).get();
        int n = 0;
        for (auto const &f : faces) {
            if (n >= max) break;
            BitmapBounds b = f.FaceBox();
            out[n++] = {(int)b.X, (int)b.Y, (int)b.Width, (int)b.Height};
        }
        return n;
    } catch (...) {
        return -1;
    }
}

int ml_ocr(const unsigned char *bgra, int w, int h, std::vector<MlLine> &out) {
    static thread_local OcrEngine eng{nullptr};
    static thread_local bool tried = false;
    out.clear();
    try {
        if (!tried) { tried = true; eng = OcrEngine::TryCreateFromUserProfileLanguages(); }
        if (!eng) return -1;
        auto res = eng.RecognizeAsync(make_bitmap(BitmapPixelFormat::Bgra8, bgra, w, h, 4)).get();
        for (auto const &ln : res.Lines()) {
            float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
            for (auto const &wd : ln.Words()) {
                auto r = wd.BoundingRect();
                x0 = (std::min)(x0, r.X); y0 = (std::min)(y0, r.Y);
                x1 = (std::max)(x1, r.X + r.Width); y1 = (std::max)(y1, r.Y + r.Height);
            }
            if (x1 < x0) continue;
            out.push_back({std::wstring(ln.Text()), x0, y0, x1 - x0, y1 - y0});
        }
        return (int)out.size();
    } catch (...) {
        return -1;
    }
}
