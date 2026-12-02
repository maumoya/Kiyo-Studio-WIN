// Phase 0 spike tool (throwaway). Subcommands:
//   list                         video capture devices: name + symbolic link (the device ID)
//   stream <match> <sec> [stamp] read frames, report fps (and added delay from the in-picture stamp)
//   focus <match> <n>            set manual focus n times while others may stream; count read-back matches
//   get <match>                  print focus value and auto/manual flag
//   setfocus <match> <value>     set manual focus once
//   feed <match> <sec>           capture 1920x1080 NV12 and write it to the shared-memory ring
//   vcam <sec> <clsid>           create a Session virtual camera named "Kiyo Pro", keep it for <sec>
// <match> is a case-insensitive substring of the symbolic link (e.g. "vid_1532&pid_0e03" or "vcamdevapi").
// Our own camera is found by device ID, never by its friendly name (a real Razer Kiyo Pro has the same name).
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <mfvirtualcamera.h>
#include <strmif.h>
#include <ks.h>
#include <ksmedia.h>
#include <sddl.h>
#include <stdio.h>
#include <wchar.h>
#include <string>
#include <vector>
#include <algorithm>
#include "shared.h"
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mf.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "mfsensorgroup.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")

#define CHECK(x) do { HRESULT _hr = (x); if (FAILED(_hr)) { wprintf(L"FAIL %S -> 0x%08X (line %d)\n", #x, _hr, __LINE__); exit(2); } } while (0)

template <class T> struct Ptr {
    T* p = nullptr;
    ~Ptr() { if (p) p->Release(); }
    T** operator&() { return &p; }
    T* operator->() { return p; }
    operator T*() { return p; }
};

static std::wstring Lower(std::wstring s) { std::transform(s.begin(), s.end(), s.begin(), ::towlower); return s; }

struct Dev { std::wstring name, link; };

static std::vector<Dev> ListDevices() {
    std::vector<Dev> out;
    Ptr<IMFAttributes> a; CHECK(MFCreateAttributes(&a, 1));
    CHECK(a->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID));
    IMFActivate** devs = nullptr; UINT32 n = 0;
    CHECK(MFEnumDeviceSources(a, &devs, &n));
    for (UINT32 i = 0; i < n; i++) {
        WCHAR* nm = nullptr; WCHAR* ln = nullptr; UINT32 len;
        devs[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &nm, &len);
        devs[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &ln, &len);
        out.push_back({nm ? nm : L"", ln ? ln : L""});
        CoTaskMemFree(nm); CoTaskMemFree(ln); devs[i]->Release();
    }
    CoTaskMemFree(devs);
    return out;
}

static IMFMediaSource* OpenByMatch(const wchar_t* match) {
    std::wstring m = Lower(match);
    for (auto& d : ListDevices()) {
        if (Lower(d.link).find(m) == std::wstring::npos) continue;
        Ptr<IMFAttributes> a; CHECK(MFCreateAttributes(&a, 2));
        CHECK(a->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID));
        CHECK(a->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, d.link.c_str()));
        IMFMediaSource* src = nullptr;
        CHECK(MFCreateDeviceSource(a, &src));
        wprintf(L"opened: %s\n", d.name.c_str());
        return src;
    }
    wprintf(L"no device matches '%s'\n", match); exit(3);
}

// Pick the native type with the largest frame <= 1920x1080 and the best fps; ask the reader for NV12.
static IMFSourceReader* OpenReader(IMFMediaSource* src, UINT32* ow, UINT32* oh, double* ofps) {
    Ptr<IMFAttributes> a; CHECK(MFCreateAttributes(&a, 1));
    CHECK(a->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE));
    IMFSourceReader* r = nullptr;
    CHECK(MFCreateSourceReaderFromMediaSource(src, a, &r));
    DWORD best = MAXDWORD; UINT64 bestScore = 0;
    for (DWORD i = 0;; i++) {
        Ptr<IMFMediaType> t;
        if (FAILED(r->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, i, &t))) break;
        UINT32 w, h, fn, fd; MFGetAttributeSize(t, MF_MT_FRAME_SIZE, &w, &h);
        MFGetAttributeRatio(t, MF_MT_FRAME_RATE, &fn, &fd);
        if (w > KIYO_W || h > KIYO_H || !fd) continue;
        UINT64 score = (UINT64)w * h * 1000 + fn * 10 / fd;
        if (score > bestScore) { bestScore = score; best = i; }
    }
    if (best == MAXDWORD) { wprintf(L"no usable media type\n"); exit(4); }
    Ptr<IMFMediaType> nt; CHECK(r->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, best, &nt));
    CHECK(r->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, nt));
    UINT32 fn, fd; MFGetAttributeSize(nt, MF_MT_FRAME_SIZE, ow, oh); MFGetAttributeRatio(nt, MF_MT_FRAME_RATE, &fn, &fd);
    *ofps = (double)fn / fd;
    GUID sub; nt->GetGUID(MF_MT_SUBTYPE, &sub);
    Ptr<IMFMediaType> out; CHECK(MFCreateMediaType(&out));
    CHECK(out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    CHECK(out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12));
    CHECK(MFSetAttributeSize(out, MF_MT_FRAME_SIZE, *ow, *oh));
    CHECK(r->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, out));
    wprintf(L"native %ux%u @ %.2f fps, subtype %08X -> NV12\n", *ow, *oh, *ofps, sub.Data1);
    return r;
}

static int CmdStream(const wchar_t* match, int sec, bool stamp) {
    Ptr<IMFMediaSource> src; src.p = OpenByMatch(match);
    UINT32 w, h; double fps;
    Ptr<IMFSourceReader> r; r.p = OpenReader(src, &w, &h, &fps);
    LONG64 t0 = 0, end = 0; LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    int frames = 0, warm = 0; std::vector<double> delays;
    while (true) {
        DWORD idx, flags; LONGLONG ts; Ptr<IMFSample> s;
        CHECK(r->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &idx, &flags, &ts, &s));
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
        if (!s.p) continue;
        LONG64 now = QpcNow();
        if (warm < 15) { warm++; if (warm == 15) { t0 = now; end = now + sec * f.QuadPart; } continue; }
        frames++;
        if (stamp) {
            Ptr<IMFMediaBuffer> b; CHECK(s->ConvertToContiguousBuffer(&b));
            BYTE* p; DWORD len; CHECK(b->Lock(&p, nullptr, &len));
            LONG64 st = StampRead(p); b->Unlock();
            double d = QpcMs(now - st);
            if (d >= 0 && d < 2000) delays.push_back(d);
        }
        if (now >= end) break;
    }
    double secs = QpcMs(QpcNow() - t0) / 1000.0;
    wprintf(L"RESULT stream %ux%u frames=%d secs=%.2f fps=%.2f\n", w, h, frames, secs, frames / secs);
    if (stamp) {
        if (delays.empty()) wprintf(L"RESULT delay: no stamps decoded\n");
        else {
            std::sort(delays.begin(), delays.end());
            double sum = 0; for (double d : delays) sum += d;
            wprintf(L"RESULT delay_ms avg=%.2f p50=%.2f p95=%.2f n=%zu\n", sum / delays.size(),
                    delays[delays.size() / 2], delays[delays.size() * 95 / 100], delays.size());
        }
    }
    return 0;
}

static IAMCameraControl* CamCtl(IMFMediaSource* src) {
    IAMCameraControl* c = nullptr;
    HRESULT hr = src->QueryInterface(IID_PPV_ARGS(&c));
    if (FAILED(hr)) { wprintf(L"no IAMCameraControl: 0x%08X\n", hr); exit(5); }
    return c;
}

static int CmdGet(const wchar_t* match) {
    Ptr<IMFMediaSource> src; src.p = OpenByMatch(match);
    Ptr<IAMCameraControl> c; c.p = CamCtl(src);
    long mn, mx, step, def, caps, v, fl;
    CHECK(c->GetRange(CameraControl_Focus, &mn, &mx, &step, &def, &caps));
    CHECK(c->Get(CameraControl_Focus, &v, &fl));
    wprintf(L"RESULT focus=%ld mode=%s range=%ld..%ld step=%ld default=%ld\n", v,
            (fl & CameraControl_Flags_Auto) ? L"auto" : L"manual", mn, mx, step, def);
    return 0;
}

static int CmdSetFocus(const wchar_t* match, long val) {
    Ptr<IMFMediaSource> src; src.p = OpenByMatch(match);
    Ptr<IAMCameraControl> c; c.p = CamCtl(src);
    CHECK(c->Set(CameraControl_Focus, val, CameraControl_Flags_Manual));
    Sleep(300);
    long v, fl; CHECK(c->Get(CameraControl_Focus, &v, &fl));
    wprintf(L"RESULT setfocus want=%ld got=%ld mode=%s\n", val, v, (fl & CameraControl_Flags_Auto) ? L"auto" : L"manual");
    return 0;
}

static int CmdFocus(const wchar_t* match, int n) {
    Ptr<IMFMediaSource> src; src.p = OpenByMatch(match);
    Ptr<IAMCameraControl> c; c.p = CamCtl(src);
    long mn, mx, step, def, caps;
    CHECK(c->GetRange(CameraControl_Focus, &mn, &mx, &step, &def, &caps));
    wprintf(L"focus range %ld..%ld step %ld\n", mn, mx, step);
    int ok = 0;
    for (int i = 0; i < n; i++) {
        long want = mn + (long)((mx - mn) * ((i % 5) + 1) / 6.0);
        if (step > 1) want -= (want - mn) % step;
        HRESULT hr = c->Set(CameraControl_Focus, want, CameraControl_Flags_Manual);
        Sleep(400);
        long v = -1, fl = 0; HRESULT hg = c->Get(CameraControl_Focus, &v, &fl);
        bool pass = SUCCEEDED(hr) && SUCCEEDED(hg) && v == want && !(fl & CameraControl_Flags_Auto);
        ok += pass;
        wprintf(L"set %2d want=%ld got=%ld hr=0x%08X %s\n", i + 1, want, v, hr, pass ? L"ok" : L"MISS");
    }
    wprintf(L"RESULT focus_sets ok=%d/%d\n", ok, n);
    return 0;
}

static int CmdFeed(const wchar_t* match, int sec) {
    // Readable by the Frame Server account (LocalService) and admins; this is spike-only.
    SECURITY_ATTRIBUTES sa{sizeof(sa)}; PSECURITY_DESCRIPTOR sd = nullptr;
    ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;OW)(A;;GR;;;LS)(A;;GR;;;IU)", SDDL_REVISION_1, &sd, nullptr);
    sa.lpSecurityDescriptor = sd;
    HANDLE m = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, (DWORD)KIYO_SHM_SIZE, KIYO_SHM_NAME);
    if (!m) { wprintf(L"CreateFileMapping failed %lu\n", GetLastError()); return 6; }
    auto* hdr = (KiyoShmHeader*)MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, KIYO_SHM_SIZE);
    BYTE* dst = (BYTE*)(hdr + 1);
    Ptr<IMFMediaSource> src; src.p = OpenByMatch(match);
    UINT32 w, h; double fps;
    Ptr<IMFSourceReader> r; r.p = OpenReader(src, &w, &h, &fps);
    if (w != KIYO_W || h != KIYO_H) wprintf(L"note: camera gives %ux%u; frame is placed top-left in 1920x1080\n", w, h);
    hdr->w = KIYO_W; hdr->h = KIYO_H;
    memset(dst, 0, KIYO_W * KIYO_H); memset(dst + KIYO_W * KIYO_H, 128, KIYO_W * KIYO_H / 2);
    LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    LONG64 end = QpcNow() + sec * f.QuadPart; int frames = 0;
    while (QpcNow() < end) {
        DWORD idx, flags; LONGLONG ts; Ptr<IMFSample> s;
        CHECK(r->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &idx, &flags, &ts, &s));
        if (!s.p) continue;
        LONG64 now = QpcNow();
        Ptr<IMFMediaBuffer> b; CHECK(s->ConvertToContiguousBuffer(&b));
        BYTE* p; DWORD len; CHECK(b->Lock(&p, nullptr, &len));
        InterlockedIncrement64(&hdr->seq);  // odd: writing
        UINT32 cw = min(w, (UINT32)KIYO_W), ch = min(h, (UINT32)KIYO_H);
        for (UINT32 y = 0; y < ch; y++) memcpy(dst + y * KIYO_W, p + y * w, cw);
        for (UINT32 y = 0; y < ch / 2; y++) memcpy(dst + KIYO_W * KIYO_H + y * KIYO_W, p + w * h + y * w, cw);
        b->Unlock();
        StampWrite(dst, now);
        hdr->qpc = now;
        InterlockedIncrement64(&hdr->seq);  // even: ready
        frames++;
    }
    wprintf(L"RESULT feed frames=%d\n", frames);
    UnmapViewOfFile(hdr); CloseHandle(m); LocalFree(sd);
    return 0;
}

static int CmdVcam(int sec, const wchar_t* clsid) {
    Ptr<IMFVirtualCamera> vc;
    CHECK(MFCreateVirtualCamera(MFVirtualCameraType_SoftwareCameraSource, MFVirtualCameraLifetime_Session,
                                MFVirtualCameraAccess_CurrentUser, L"Kiyo Pro", clsid, nullptr, 0, &vc));
    CHECK(vc->Start(nullptr));
    wprintf(L"virtual camera \"Kiyo Pro\" started for %d s\n", sec);
    for (auto& d : ListDevices()) wprintf(L"  %s | %s\n", d.name.c_str(), d.link.c_str());
    Sleep(sec * 1000);
    vc->Remove();
    vc->Shutdown();
    wprintf(L"RESULT vcam removed\n");
    return 0;
}

int wmain(int argc, wchar_t** argv) {
    CHECK(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    CHECK(MFStartup(MF_VERSION));
    std::wstring cmd = argc > 1 ? argv[1] : L"";
    int rc = 1;
    if (cmd == L"list") { for (auto& d : ListDevices()) wprintf(L"%s | %s\n", d.name.c_str(), d.link.c_str()); rc = 0; }
    else if (cmd == L"stream" && argc >= 4) rc = CmdStream(argv[2], _wtoi(argv[3]), argc > 4);
    else if (cmd == L"focus" && argc >= 4) rc = CmdFocus(argv[2], _wtoi(argv[3]));
    else if (cmd == L"get" && argc >= 3) rc = CmdGet(argv[2]);
    else if (cmd == L"setfocus" && argc >= 4) rc = CmdSetFocus(argv[2], _wtol(argv[3]));
    else if (cmd == L"feed" && argc >= 4) rc = CmdFeed(argv[2], _wtoi(argv[3]));
    else if (cmd == L"vcam" && argc >= 4) rc = CmdVcam(_wtoi(argv[2]), argv[3]);
    else wprintf(L"usage: camtool list | stream <match> <sec> [stamp] | focus <match> <n> | get <match> | setfocus <match> <v> | feed <match> <sec> | vcam <sec> <clsid>\n");
    MFShutdown(); CoUninitialize();
    return rc;
}
