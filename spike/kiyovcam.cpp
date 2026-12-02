// Phase 0 spike (throwaway): minimal Media Foundation virtual camera source, loaded by Frame Server.
// Design (b) of ADR 0246: frames come from the user-side feeder through the shared-memory ring
// (KIYO_SHM_NAME); with no feeder it sends a moving test pattern at 30 fps. Output: NV12 1920x1080 @ 30.
#include <windows.h>
#include <wrl.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <ks.h>
#include <ksmedia.h>
#include <ksproxy.h>
#include <mutex>
#include <deque>
#include <thread>
#include <condition_variable>
#include <atomic>
#include "shared.h"
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")

using namespace Microsoft::WRL;

// {6B3C2E8A-4D1F-4C7A-9E2B-5A1D7F0C3B91}
static const CLSID CLSID_KiyoVcam = {0x6b3c2e8a, 0x4d1f, 0x4c7a, {0x9e, 0x2b, 0x5a, 0x1d, 0x7f, 0x0c, 0x3b, 0x91}};
static const wchar_t* CLSID_KiyoVcam_Str = L"{6B3C2E8A-4D1F-4C7A-9E2B-5A1D7F0C3B91}";
static HMODULE g_module;
static std::atomic<long> g_objects{0};

#define RIF(x) do { HRESULT _hr = (x); if (FAILED(_hr)) return _hr; } while (0)

static HRESULT MakeType(IMFMediaType** out) {
    ComPtr<IMFMediaType> t;
    RIF(MFCreateMediaType(&t));
    RIF(t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    RIF(t->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12));
    RIF(MFSetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, KIYO_W, KIYO_H));
    RIF(MFSetAttributeRatio(t.Get(), MF_MT_FRAME_RATE, 30, 1));
    RIF(MFSetAttributeRatio(t.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
    RIF(t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
    RIF(t->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE));
    RIF(t->SetUINT32(MF_MT_FIXED_SIZE_SAMPLES, TRUE));
    RIF(t->SetUINT32(MF_MT_DEFAULT_STRIDE, KIYO_W));
    RIF(t->SetUINT32(MF_MT_SAMPLE_SIZE, KIYO_NV12_SIZE));
    RIF(t->SetUINT32(MF_MT_AVG_BITRATE, KIYO_NV12_SIZE * 8 * 30));
    *out = t.Detach();
    return S_OK;
}

static HRESULT SetStreamAttrs(IMFAttributes* a) {
    RIF(a->SetGUID(MF_DEVICESTREAM_STREAM_CATEGORY, PINNAME_VIDEO_CAPTURE));
    RIF(a->SetUINT32(MF_DEVICESTREAM_STREAM_ID, 0));
    RIF(a->SetUINT32(MF_DEVICESTREAM_FRAMESERVER_SHARED, 1));
    RIF(a->SetUINT32(MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES, MFFrameSourceTypes_Color));
    return S_OK;
}

class Source;

class Stream : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
        ChainInterfaces<IMFMediaStream2, IMFMediaStream, IMFMediaEventGenerator>, IKsControl> {
public:
    ComPtr<IMFMediaEventQueue> q;
    ComPtr<IMFStreamDescriptor> sd;
    ComPtr<IMFAttributes> attrs;
    IMFMediaSource* parent = nullptr;  // weak; the source outlives the stream
    MF_STREAM_STATE state = MF_STREAM_STATE_STOPPED;
    std::mutex mu;
    std::condition_variable cv;
    std::deque<ComPtr<IUnknown>> requests;  // tokens (may be null)
    std::deque<bool> pending;
    bool quit = false;
    std::thread worker;
    HANDLE shm = nullptr; KiyoShmHeader* hdr = nullptr; LONG64 lastSeq = -1;
    LONG64 nextDue = 0; int frameNo = 0;

    ~Stream() { Stop(); }
    HRESULT Init(IMFMediaSource* src) {
        parent = src;
        RIF(MFCreateEventQueue(&q));
        ComPtr<IMFMediaType> t; RIF(MakeType(&t));
        IMFMediaType* types[] = {t.Get()};
        RIF(MFCreateStreamDescriptor(0, 1, types, &sd));
        ComPtr<IMFMediaTypeHandler> h; RIF(sd->GetMediaTypeHandler(&h));
        RIF(h->SetCurrentMediaType(t.Get()));
        RIF(SetStreamAttrs(sd.Get()));
        RIF(MFCreateAttributes(&attrs, 4));
        RIF(SetStreamAttrs(attrs.Get()));
        worker = std::thread([this] { Loop(); });
        return S_OK;
    }
    void Stop() {
        { std::lock_guard<std::mutex> l(mu); quit = true; }
        cv.notify_all();
        if (worker.joinable()) worker.join();
        if (hdr) UnmapViewOfFile(hdr); if (shm) CloseHandle(shm); hdr = nullptr; shm = nullptr;
    }

    // Fill one frame: from the feeder ring if present (wait up to 100 ms for a new one), else a test pattern.
    void Fill(BYTE* p) {
        if (!hdr) {
            shm = OpenFileMappingW(FILE_MAP_READ, FALSE, KIYO_SHM_NAME);
            if (shm) hdr = (KiyoShmHeader*)MapViewOfFile(shm, FILE_MAP_READ, 0, 0, KIYO_SHM_SIZE);
        }
        if (hdr) {
            for (int i = 0; i < 100; i++) {
                LONG64 s1 = hdr->seq;
                if (!(s1 & 1) && s1 != lastSeq) {
                    memcpy(p, hdr + 1, KIYO_NV12_SIZE);
                    if (hdr->seq == s1) { lastSeq = s1; return; }
                }
                Sleep(1);
            }
            memcpy(p, hdr + 1, KIYO_NV12_SIZE);  // feeder stalled: repeat the last frame
            return;
        }
        // Test pattern, paced to 30 fps.
        LARGE_INTEGER f; QueryPerformanceFrequency(&f);
        LONG64 now = QpcNow();
        if (nextDue == 0) nextDue = now;
        if (now < nextDue) Sleep((DWORD)QpcMs(nextDue - now));
        nextDue += f.QuadPart / 30;
        int bar = (frameNo++ * 16) % KIYO_W;
        for (int y = 0; y < KIYO_H; y++) {
            BYTE* row = p + y * KIYO_W;
            memset(row, 60, KIYO_W);
            memset(row + bar, 220, min(64, KIYO_W - bar));
        }
        memset(p + KIYO_W * KIYO_H, 128, KIYO_W * KIYO_H / 2);
        StampWrite(p, QpcNow());
    }

    void Loop() {
        for (;;) {
            ComPtr<IUnknown> token;
            {
                std::unique_lock<std::mutex> l(mu);
                cv.wait(l, [this] { return quit || !requests.empty(); });
                if (quit) return;
                token = requests.front(); requests.pop_front();
            }
            ComPtr<IMFSample> s; ComPtr<IMFMediaBuffer> b;
            if (FAILED(MFCreateSample(&s)) || FAILED(MFCreateMemoryBuffer(KIYO_NV12_SIZE, &b))) continue;
            BYTE* p; if (FAILED(b->Lock(&p, nullptr, nullptr))) continue;
            Fill(p);
            b->Unlock(); b->SetCurrentLength(KIYO_NV12_SIZE);
            s->AddBuffer(b.Get());
            s->SetSampleTime(MFGetSystemTime());
            s->SetSampleDuration(333333);
            if (token) s->SetUnknown(MFSampleExtension_Token, token.Get());
            std::lock_guard<std::mutex> l(mu);
            if (state == MF_STREAM_STATE_RUNNING && q) q->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, s.Get());
        }
    }

    // IMFMediaEventGenerator
    STDMETHODIMP GetEvent(DWORD f, IMFMediaEvent** e) override { ComPtr<IMFMediaEventQueue> qq; { std::lock_guard<std::mutex> l(mu); qq = q; } return qq ? qq->GetEvent(f, e) : MF_E_SHUTDOWN; }
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* c, IUnknown* s) override { std::lock_guard<std::mutex> l(mu); return q ? q->BeginGetEvent(c, s) : MF_E_SHUTDOWN; }
    STDMETHODIMP EndGetEvent(IMFAsyncResult* r, IMFMediaEvent** e) override { std::lock_guard<std::mutex> l(mu); return q ? q->EndGetEvent(r, e) : MF_E_SHUTDOWN; }
    STDMETHODIMP QueueEvent(MediaEventType t, REFGUID g, HRESULT h, const PROPVARIANT* v) override { std::lock_guard<std::mutex> l(mu); return q ? q->QueueEventParamVar(t, g, h, v) : MF_E_SHUTDOWN; }
    // IMFMediaStream
    STDMETHODIMP GetMediaSource(IMFMediaSource** s) override { if (!parent) return MF_E_SHUTDOWN; *s = parent; parent->AddRef(); return S_OK; }
    STDMETHODIMP GetStreamDescriptor(IMFStreamDescriptor** d) override { return sd.CopyTo(d); }
    STDMETHODIMP RequestSample(IUnknown* token) override {
        std::lock_guard<std::mutex> l(mu);
        if (!q) return MF_E_SHUTDOWN;
        if (state != MF_STREAM_STATE_RUNNING) return MF_E_INVALIDREQUEST;
        requests.push_back(token);
        cv.notify_one();
        return S_OK;
    }
    // IMFMediaStream2
    STDMETHODIMP SetStreamState(MF_STREAM_STATE v) override { std::lock_guard<std::mutex> l(mu); state = v; return S_OK; }
    STDMETHODIMP GetStreamState(MF_STREAM_STATE* v) override { std::lock_guard<std::mutex> l(mu); *v = state; return S_OK; }
    // IKsControl: no custom properties
    STDMETHODIMP KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG*) override { return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND); }
    STDMETHODIMP KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG*) override { return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND); }
    STDMETHODIMP KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG*) override { return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND); }

    HRESULT Start() { std::lock_guard<std::mutex> l(mu); state = MF_STREAM_STATE_RUNNING; return q->QueueEventParamVar(MEStreamStarted, GUID_NULL, S_OK, nullptr); }
    HRESULT StopStream() { std::lock_guard<std::mutex> l(mu); state = MF_STREAM_STATE_STOPPED; requests.clear(); return q ? q->QueueEventParamVar(MEStreamStopped, GUID_NULL, S_OK, nullptr) : S_OK; }
    void Shutdown() { Stop(); std::lock_guard<std::mutex> l(mu); if (q) { q->Shutdown(); q.Reset(); } parent = nullptr; }
};

class Source : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
        ChainInterfaces<IMFMediaSourceEx, IMFMediaSource, IMFMediaEventGenerator>, IMFGetService, IKsControl> {
public:
    std::mutex mu;
    ComPtr<IMFMediaEventQueue> q;
    ComPtr<IMFAttributes> attrs;
    ComPtr<IMFPresentationDescriptor> pd;
    ComPtr<Stream> stream;
    bool started = false;

    Source() { g_objects++; }
    ~Source() { g_objects--; }
    HRESULT Init(IMFAttributes* from) {
        RIF(MFCreateEventQueue(&q));
        RIF(MFCreateAttributes(&attrs, 4));
        if (from) from->CopyAllItems(attrs.Get());
        stream = Make<Stream>();
        if (!stream) return E_OUTOFMEMORY;
        RIF(stream->Init(this));
        IMFStreamDescriptor* sds[] = {stream->sd.Get()};
        RIF(MFCreatePresentationDescriptor(1, sds, &pd));
        RIF(pd->SelectStream(0));
        return S_OK;
    }
    // IMFMediaEventGenerator
    STDMETHODIMP GetEvent(DWORD f, IMFMediaEvent** e) override { ComPtr<IMFMediaEventQueue> qq; { std::lock_guard<std::mutex> l(mu); qq = q; } return qq ? qq->GetEvent(f, e) : MF_E_SHUTDOWN; }
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* c, IUnknown* s) override { std::lock_guard<std::mutex> l(mu); return q ? q->BeginGetEvent(c, s) : MF_E_SHUTDOWN; }
    STDMETHODIMP EndGetEvent(IMFAsyncResult* r, IMFMediaEvent** e) override { std::lock_guard<std::mutex> l(mu); return q ? q->EndGetEvent(r, e) : MF_E_SHUTDOWN; }
    STDMETHODIMP QueueEvent(MediaEventType t, REFGUID g, HRESULT h, const PROPVARIANT* v) override { std::lock_guard<std::mutex> l(mu); return q ? q->QueueEventParamVar(t, g, h, v) : MF_E_SHUTDOWN; }
    // IMFMediaSource
    STDMETHODIMP GetCharacteristics(DWORD* c) override { *c = MFMEDIASOURCE_IS_LIVE; return q ? S_OK : MF_E_SHUTDOWN; }
    STDMETHODIMP CreatePresentationDescriptor(IMFPresentationDescriptor** p) override { std::lock_guard<std::mutex> l(mu); return q ? pd->Clone(p) : MF_E_SHUTDOWN; }
    STDMETHODIMP Start(IMFPresentationDescriptor* p, const GUID*, const PROPVARIANT*) override {
        std::lock_guard<std::mutex> l(mu);
        if (!q) return MF_E_SHUTDOWN;
        if (!p) return E_POINTER;
        DWORD n = 0; RIF(p->GetStreamDescriptorCount(&n));
        for (DWORD i = 0; i < n; i++) {
            BOOL sel; ComPtr<IMFStreamDescriptor> d; RIF(p->GetStreamDescriptorByIndex(i, &sel, &d));
            if (sel) RIF(pd->SelectStream(i)); else RIF(pd->DeselectStream(i));
        }
        RIF(q->QueueEventParamUnk(started ? MEUpdatedStream : MENewStream, GUID_NULL, S_OK, static_cast<IMFMediaStream2*>(stream.Get())));
        started = true;
        RIF(stream->Start());
        PROPVARIANT t; PropVariantInit(&t); t.vt = VT_I8; t.hVal.QuadPart = MFGetSystemTime();
        return q->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, &t);
    }
    STDMETHODIMP Stop() override {
        std::lock_guard<std::mutex> l(mu);
        if (!q) return MF_E_SHUTDOWN;
        stream->StopStream();
        return q->QueueEventParamVar(MESourceStopped, GUID_NULL, S_OK, nullptr);
    }
    STDMETHODIMP Pause() override { return MF_E_INVALID_STATE_TRANSITION; }
    STDMETHODIMP Shutdown() override {
        std::lock_guard<std::mutex> l(mu);
        if (!q) return MF_E_SHUTDOWN;
        if (stream) stream->Shutdown();
        q->Shutdown(); q.Reset();
        return S_OK;
    }
    // IMFMediaSourceEx
    STDMETHODIMP GetSourceAttributes(IMFAttributes** a) override { return attrs.CopyTo(a); }
    STDMETHODIMP GetStreamAttributes(DWORD id, IMFAttributes** a) override { if (id != 0) return MF_E_INVALIDSTREAMNUMBER; return stream->attrs.CopyTo(a); }
    STDMETHODIMP SetD3DManager(IUnknown*) override { return S_OK; }
    // IMFGetService
    STDMETHODIMP GetService(REFGUID, REFIID, LPVOID*) override { return MF_E_UNSUPPORTED_SERVICE; }
    // IKsControl
    STDMETHODIMP KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG*) override { return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND); }
    STDMETHODIMP KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG*) override { return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND); }
    STDMETHODIMP KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG*) override { return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND); }
};

// Frame Server creates the CLSID and asks it for the media source through IMFActivate.
class Activator : public RuntimeClass<RuntimeClassFlags<ClassicCom>, ChainInterfaces<IMFActivate, IMFAttributes>> {
public:
    ComPtr<IMFAttributes> a;
    ComPtr<Source> src;
    Activator() { g_objects++; MFCreateAttributes(&a, 1); }
    ~Activator() { g_objects--; }
    STDMETHODIMP ActivateObject(REFIID riid, void** ppv) override {
        if (!src) {
            src = Make<Source>();
            if (!src) return E_OUTOFMEMORY;
            RIF(src->Init(a.Get()));
        }
        return src->QueryInterface(riid, ppv);
    }
    STDMETHODIMP ShutdownObject() override { if (src) { src->Shutdown(); src.Reset(); } return S_OK; }
    STDMETHODIMP DetachObject() override { src.Reset(); return S_OK; }
    // IMFAttributes: forward everything
    STDMETHODIMP GetItem(REFGUID k, PROPVARIANT* v) override { return a->GetItem(k, v); }
    STDMETHODIMP GetItemType(REFGUID k, MF_ATTRIBUTE_TYPE* t) override { return a->GetItemType(k, t); }
    STDMETHODIMP CompareItem(REFGUID k, REFPROPVARIANT v, BOOL* r) override { return a->CompareItem(k, v, r); }
    STDMETHODIMP Compare(IMFAttributes* o, MF_ATTRIBUTES_MATCH_TYPE m, BOOL* r) override { return a->Compare(o, m, r); }
    STDMETHODIMP GetUINT32(REFGUID k, UINT32* v) override { return a->GetUINT32(k, v); }
    STDMETHODIMP GetUINT64(REFGUID k, UINT64* v) override { return a->GetUINT64(k, v); }
    STDMETHODIMP GetDouble(REFGUID k, double* v) override { return a->GetDouble(k, v); }
    STDMETHODIMP GetGUID(REFGUID k, GUID* v) override { return a->GetGUID(k, v); }
    STDMETHODIMP GetStringLength(REFGUID k, UINT32* v) override { return a->GetStringLength(k, v); }
    STDMETHODIMP GetString(REFGUID k, LPWSTR s, UINT32 n, UINT32* l) override { return a->GetString(k, s, n, l); }
    STDMETHODIMP GetAllocatedString(REFGUID k, LPWSTR* s, UINT32* l) override { return a->GetAllocatedString(k, s, l); }
    STDMETHODIMP GetBlobSize(REFGUID k, UINT32* v) override { return a->GetBlobSize(k, v); }
    STDMETHODIMP GetBlob(REFGUID k, UINT8* b, UINT32 n, UINT32* l) override { return a->GetBlob(k, b, n, l); }
    STDMETHODIMP GetAllocatedBlob(REFGUID k, UINT8** b, UINT32* l) override { return a->GetAllocatedBlob(k, b, l); }
    STDMETHODIMP GetUnknown(REFGUID k, REFIID r, LPVOID* p) override { return a->GetUnknown(k, r, p); }
    STDMETHODIMP SetItem(REFGUID k, REFPROPVARIANT v) override { return a->SetItem(k, v); }
    STDMETHODIMP DeleteItem(REFGUID k) override { return a->DeleteItem(k); }
    STDMETHODIMP DeleteAllItems() override { return a->DeleteAllItems(); }
    STDMETHODIMP SetUINT32(REFGUID k, UINT32 v) override { return a->SetUINT32(k, v); }
    STDMETHODIMP SetUINT64(REFGUID k, UINT64 v) override { return a->SetUINT64(k, v); }
    STDMETHODIMP SetDouble(REFGUID k, double v) override { return a->SetDouble(k, v); }
    STDMETHODIMP SetGUID(REFGUID k, REFGUID v) override { return a->SetGUID(k, v); }
    STDMETHODIMP SetString(REFGUID k, LPCWSTR v) override { return a->SetString(k, v); }
    STDMETHODIMP SetBlob(REFGUID k, const UINT8* b, UINT32 n) override { return a->SetBlob(k, b, n); }
    STDMETHODIMP SetUnknown(REFGUID k, IUnknown* p) override { return a->SetUnknown(k, p); }
    STDMETHODIMP LockStore() override { return a->LockStore(); }
    STDMETHODIMP UnlockStore() override { return a->UnlockStore(); }
    STDMETHODIMP GetCount(UINT32* n) override { return a->GetCount(n); }
    STDMETHODIMP GetItemByIndex(UINT32 i, GUID* k, PROPVARIANT* v) override { return a->GetItemByIndex(i, k, v); }
    STDMETHODIMP CopyAllItems(IMFAttributes* d) override { return a->CopyAllItems(d); }
};

class Factory : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IClassFactory> {
public:
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override {
        if (outer) return CLASS_E_NOAGGREGATION;
        auto act = Make<Activator>();
        return act ? act->QueryInterface(riid, ppv) : E_OUTOFMEMORY;
    }
    STDMETHODIMP LockServer(BOOL) override { return S_OK; }
};

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void** ppv) {
    if (clsid != CLSID_KiyoVcam) return CLASS_E_CLASSNOTAVAILABLE;
    auto f = Make<Factory>();
    return f ? f->QueryInterface(riid, ppv) : E_OUTOFMEMORY;
}
STDAPI DllCanUnloadNow() { return g_objects == 0 ? S_OK : S_FALSE; }

static HRESULT RegKey(const wchar_t* sub, const wchar_t* name, const wchar_t* val) {
    HKEY k; LSTATUS s = RegCreateKeyExW(HKEY_LOCAL_MACHINE, sub, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr);
    if (s) return HRESULT_FROM_WIN32(s);
    s = RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)val, (DWORD)((wcslen(val) + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
    return HRESULT_FROM_WIN32(s);
}
STDAPI DllRegisterServer() {
    wchar_t path[MAX_PATH]; GetModuleFileNameW(g_module, path, MAX_PATH);
    wchar_t key[200]; swprintf_s(key, L"Software\\Classes\\CLSID\\%s", CLSID_KiyoVcam_Str);
    RIF(RegKey(key, nullptr, L"Kiyo Studio virtual camera (spike)"));
    wcscat_s(key, L"\\InprocServer32");
    RIF(RegKey(key, nullptr, path));
    return RegKey(key, L"ThreadingModel", L"Both");
}
STDAPI DllUnregisterServer() {
    wchar_t key[200]; swprintf_s(key, L"Software\\Classes\\CLSID\\%s", CLSID_KiyoVcam_Str);
    return HRESULT_FROM_WIN32(RegDeleteTreeW(HKEY_LOCAL_MACHINE, key));
}
BOOL WINAPI DllMain(HINSTANCE h, DWORD r, LPVOID) { if (r == DLL_PROCESS_ATTACH) { g_module = h; DisableThreadLibraryCalls(h); } return TRUE; }
