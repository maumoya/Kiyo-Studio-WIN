/* kiyo-vcam.dll: the opt-in Windows virtual camera for Kiyo Studio ("Kiyo Studio Windows Virtual Camera").
 *
 * A Media Foundation custom media source (Windows 11, build 22000+), run by the Windows Camera Frame Server.
 * It sends what Kiyo Studio shows (with its effects) to any app that picks the "Kiyo Studio" camera; with
 * Studio closed it sends a card that says so. It never opens the real camera itself.
 *
 * Installing needs an administrator, once: `regsvr32 kiyo-vcam.dll` (install-vcam.ps1 asks Windows for it with
 * a visible UAC prompt). DllRegisterServer writes HKLM\Software\Classes\CLSID\{2741267A-...} and registers the
 * camera with MFCreateVirtualCamera; DllUnregisterServer (`regsvr32 /u`) removes both. Nothing else is written.
 *
 * Follows "Frame Server Custom Media Source" (learn.microsoft.com): IMFActivate -> IMFMediaSourceEx + IKsControl,
 * one IMFMediaStream2, MF-allocated buffers, QPC sample times, no end-of-stream events.
 */
#include <windows.h>
#include <sddl.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <mfvirtualcamera.h>
#include <new>
#include <vector>
#include "vcam.h"

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "mfsensorgroup.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

static HMODULE g_mod;
static volatile LONG g_objs, g_locks;

/* PINNAME_VIDEO_CAPTURE, from ksmedia.h, so the KS headers stay out */
static const GUID kPinCapture = {0xfb6c4281, 0x0353, 0x11d1, {0x90, 0x5f, 0x00, 0x00, 0xc0, 0xcc, 0x16, 0xba}};

/* IKsControl, declared here so ksproxy.h (and DirectShow) stay out; same IID and vtable */
MIDL_INTERFACE("28F54685-06FD-11D2-B27A-00A0C9223196")
IKsCtl : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE KsProperty(void *p, ULONG pl, void *d, ULONG dl, ULONG *ret) = 0;
    virtual HRESULT STDMETHODCALLTYPE KsMethod(void *p, ULONG pl, void *d, ULONG dl, ULONG *ret) = 0;
    virtual HRESULT STDMETHODCALLTYPE KsEvent(void *p, ULONG pl, void *d, ULONG dl, ULONG *ret) = 0;
};

struct Lock {
    CRITICAL_SECTION *c;
    explicit Lock(CRITICAL_SECTION *x) : c(x) { EnterCriticalSection(c); }
    ~Lock() { LeaveCriticalSection(c); }
};

template <class T> static void rel(T *&p) { if (p) { p->Release(); p = NULL; } }

/* ---------- frames: Studio's shared memory, or the card ---------- */

struct Frames {
    HANDLE map = NULL;
    KiyoVcamHdr *hdr = NULL;
    std::vector<BYTE> last, card; /* BGRA top-down, KIYO_VCAM_W x KIYO_VCAM_H */
    bool have = false;

    void open() {
        PSECURITY_DESCRIPTOR sd = NULL;
        /* SYSTEM, LocalService (the Frame Server), admins and the owner: all; signed-in users: read + write */
        ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;GA;;;SY)(A;;GA;;;LS)(A;;GA;;;BA)(A;;GA;;;OW)(A;;GRGW;;;IU)",
                                                             SDDL_REVISION_1, &sd, NULL);
        SECURITY_ATTRIBUTES sa = {sizeof sa, sd, FALSE};
        map = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, (DWORD)KIYO_VCAM_BYTES, L"Global\\" KIYO_VCAM_MAP);
        if (!map) /* no SeCreateGlobalPrivilege (a test run as a plain user): this session only */
            map = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, (DWORD)KIYO_VCAM_BYTES, L"Local\\" KIYO_VCAM_MAP);
        if (sd) LocalFree(sd);
        if (map) hdr = (KiyoVcamHdr *)MapViewOfFile(map, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, KIYO_VCAM_BYTES);
        last.assign((size_t)KIYO_VCAM_W * KIYO_VCAM_H * 4, 0);
        make_card();
    }
    void close() {
        if (hdr) UnmapViewOfFile((void *)hdr);
        if (map) CloseHandle(map);
        hdr = NULL;
        map = NULL;
    }
    void make_card() {
        const int w = KIYO_VCAM_W, h = KIYO_VCAM_H;
        card.resize((size_t)w * h * 4);
        for (int y = 0; y < h; y++) /* dark violet, as the Studio window */
            for (int x = 0; x < w; x++) {
                BYTE *p = &card[((size_t)y * w + x) * 4];
                p[0] = (BYTE)(26 + 30 * y / h); p[1] = (BYTE)(10 + 6 * x / w); p[2] = (BYTE)(18 + 22 * x / w); p[3] = 255;
            }
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        void *bits = NULL;
        HDC dc = CreateCompatibleDC(NULL);
        HBITMAP bm = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0) : NULL;
        if (bm && bits) {
            memcpy(bits, card.data(), card.size());
            HGDIOBJ old = SelectObject(dc, bm);
            SetBkMode(dc, TRANSPARENT);
            HFONT big = CreateFontW(-84, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
            HFONT sub = CreateFontW(-34, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
            RECT r1 = {0, h / 2 - 110, w, h / 2}, r2 = {0, h / 2 + 10, w, h / 2 + 70};
            SelectObject(dc, big);
            SetTextColor(dc, RGB(0xC0, 0x84, 0xFC));
            DrawTextW(dc, L"KIYO STUDIO", -1, &r1, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
            SelectObject(dc, sub);
            SetTextColor(dc, RGB(0xE6, 0xE1, 0xF0));
            DrawTextW(dc, L"Open Kiyo Studio to send your camera here", -1, &r2, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
            SelectObject(dc, old);
            GdiFlush();
            memcpy(card.data(), bits, card.size());
            for (size_t i = 3; i < card.size(); i += 4) card[i] = 255;
            if (big) DeleteObject(big);
            if (sub) DeleteObject(sub);
        }
        if (bm) DeleteObject(bm);
        if (dc) DeleteDC(dc);
    }
    /* the frame to send now: Studio's newest, else its last good one for a moment, else the card */
    const BYTE *now(bool *live) {
        *live = false;
        if (hdr) hdr->reader = GetTickCount64(); /* tells Studio an app is watching */
        if (hdr && hdr->magic == KIYO_VCAM_MAGIC && hdr->w == KIYO_VCAM_W && hdr->h == KIYO_VCAM_H) {
            LONG s1 = hdr->seq;
            ULONGLONG t = hdr->tick;
            if (GetTickCount64() - t < KIYO_VCAM_STALE_MS) {
                if (!(s1 & 1)) {
                    MemoryBarrier();
                    memcpy(last.data(), (const BYTE *)hdr + sizeof(KiyoVcamHdr), last.size());
                    MemoryBarrier();
                    if (hdr->seq == s1) have = true;
                }
                if (have) { *live = true; return last.data(); }
            }
        }
        have = false;
        return card.data();
    }
};

/* BGRA top-down -> NV12 (BT.601, studio range) or RGB32, into an MF 2D buffer */
static HRESULT fill(IMFMediaBuffer *buf, const BYTE *src, bool nv12) {
    const int w = KIYO_VCAM_W, h = KIYO_VCAM_H;
    IMF2DBuffer2 *b2 = NULL;
    HRESULT hr = buf->QueryInterface(IID_PPV_ARGS(&b2));
    if (FAILED(hr)) return hr;
    BYTE *p = NULL, *start = NULL;
    LONG pitch = 0;
    DWORD len = 0;
    hr = b2->Lock2DSize(MF2DBuffer_LockFlags_Write, &p, &pitch, &start, &len);
    if (SUCCEEDED(hr)) {
        if (!nv12) {
            for (int y = 0; y < h; y++) memcpy(p + (LONG_PTR)y * pitch, src + (size_t)y * w * 4, (size_t)w * 4);
        } else {
            for (int y = 0; y < h; y++) {
                const BYTE *s = src + (size_t)y * w * 4;
                BYTE *d = p + (LONG_PTR)y * pitch;
                for (int x = 0; x < w; x++, s += 4) d[x] = (BYTE)(((66 * s[2] + 129 * s[1] + 25 * s[0] + 128) >> 8) + 16);
            }
            BYTE *uv = p + (LONG_PTR)h * pitch;
            for (int y = 0; y < h; y += 2) {
                const BYTE *s0 = src + (size_t)y * w * 4, *s1 = s0 + (size_t)w * 4;
                BYTE *d = uv + (LONG_PTR)(y / 2) * pitch;
                for (int x = 0; x < w; x += 2) {
                    int b = (s0[x * 4] + s0[x * 4 + 4] + s1[x * 4] + s1[x * 4 + 4] + 2) >> 2;
                    int g = (s0[x * 4 + 1] + s0[x * 4 + 5] + s1[x * 4 + 1] + s1[x * 4 + 5] + 2) >> 2;
                    int r = (s0[x * 4 + 2] + s0[x * 4 + 6] + s1[x * 4 + 2] + s1[x * 4 + 6] + 2) >> 2;
                    d[x] = (BYTE)(((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128);
                    d[x + 1] = (BYTE)(((112 * r - 94 * g - 18 * b + 128) >> 8) + 128);
                }
            }
        }
        b2->Unlock2D();
        DWORD n = 0; /* readers of the plain buffer see the whole frame */
        if (SUCCEEDED(b2->GetContiguousLength(&n))) buf->SetCurrentLength(n);
    }
    b2->Release();
    return hr;
}

class Source;

/* ---------- the one video stream ---------- */

class Stream : public IMFMediaStream2 {
    volatile LONG m_ref = 1;
    CRITICAL_SECTION m_cs;
    IMFMediaEventQueue *m_q = NULL;
    IMFStreamDescriptor *m_sd = NULL;
    IMFAttributes *m_attr = NULL;
    Source *m_src; /* holds a reference until Shutdown, which breaks the cycle */
    MF_STREAM_STATE m_state = MF_STREAM_STATE_STOPPED;
    bool m_down = false;
    LONGLONG m_next = 0;
    Frames m_frames;

  public:
    ULONGLONG sent = 0, live_sent = 0;
    Stream(Source *src);
    ~Stream() {
        m_frames.close();
        rel(m_q); rel(m_sd); rel(m_attr);
        DeleteCriticalSection(&m_cs);
        InterlockedDecrement(&g_objs);
    }
    HRESULT init() {
        HRESULT hr = MFCreateEventQueue(&m_q);
        IMFMediaType *t[2] = {};
        for (int i = 0; SUCCEEDED(hr) && i < 2; i++) {
            hr = MFCreateMediaType(&t[i]);
            if (FAILED(hr)) break;
            t[i]->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            t[i]->SetGUID(MF_MT_SUBTYPE, i == 0 ? MFVideoFormat_NV12 : MFVideoFormat_RGB32);
            MFSetAttributeSize(t[i], MF_MT_FRAME_SIZE, KIYO_VCAM_W, KIYO_VCAM_H);
            MFSetAttributeRatio(t[i], MF_MT_FRAME_RATE, 30, 1);
            MFSetAttributeRatio(t[i], MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
            t[i]->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            t[i]->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
            t[i]->SetUINT32(MF_MT_DEFAULT_STRIDE, i == 0 ? KIYO_VCAM_W : KIYO_VCAM_W * 4);
            t[i]->SetUINT32(MF_MT_SAMPLE_SIZE, i == 0 ? KIYO_VCAM_W * KIYO_VCAM_H * 3 / 2 : KIYO_VCAM_W * KIYO_VCAM_H * 4);
            t[i]->SetUINT32(MF_MT_AVG_BITRATE, (i == 0 ? KIYO_VCAM_W * KIYO_VCAM_H * 12 : KIYO_VCAM_W * KIYO_VCAM_H * 32) * 30);
        }
        if (SUCCEEDED(hr)) hr = MFCreateStreamDescriptor(0, 2, t, &m_sd);
        IMFMediaTypeHandler *mth = NULL;
        if (SUCCEEDED(hr)) hr = m_sd->GetMediaTypeHandler(&mth);
        if (SUCCEEDED(hr)) hr = mth->SetCurrentMediaType(t[0]);
        rel(mth);
        for (IMFMediaType *x : t) if (x) x->Release();
        if (SUCCEEDED(hr)) hr = MFCreateAttributes(&m_attr, 4);
        IMFAttributes *both[2] = {m_attr, m_sd};
        for (int i = 0; SUCCEEDED(hr) && i < 2; i++) {
            both[i]->SetGUID(MF_DEVICESTREAM_STREAM_CATEGORY, kPinCapture);
            both[i]->SetUINT32(MF_DEVICESTREAM_STREAM_ID, 0);
            both[i]->SetUINT32(MF_DEVICESTREAM_FRAMESERVER_SHARED, 1);
            hr = both[i]->SetUINT32(MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES, MFFrameSourceTypes_Color);
        }
        if (SUCCEEDED(hr)) m_frames.open();
        return hr;
    }
    IMFStreamDescriptor *sd() { return m_sd; }
    IMFAttributes *attrs() { return m_attr; }
    void shutdown();

    /* IUnknown */
    STDMETHODIMP QueryInterface(REFIID iid, void **pp) override {
        if (!pp) return E_POINTER;
        if (iid == IID_IUnknown || iid == __uuidof(IMFMediaEventGenerator) || iid == __uuidof(IMFMediaStream) || iid == __uuidof(IMFMediaStream2))
            *pp = static_cast<IMFMediaStream2 *>(this);
        else { *pp = NULL; return E_NOINTERFACE; }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&m_ref); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG r = InterlockedDecrement(&m_ref);
        if (!r) delete this;
        return (ULONG)r;
    }
    /* IMFMediaEventGenerator */
    STDMETHODIMP GetEvent(DWORD f, IMFMediaEvent **e) override {
        IMFMediaEventQueue *q;
        { Lock l(&m_cs); if (m_down) return MF_E_SHUTDOWN; q = m_q; q->AddRef(); }
        HRESULT hr = q->GetEvent(f, e); /* may block: not under the lock */
        q->Release();
        return hr;
    }
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback *cb, IUnknown *st) override { Lock l(&m_cs); return m_down ? MF_E_SHUTDOWN : m_q->BeginGetEvent(cb, st); }
    STDMETHODIMP EndGetEvent(IMFAsyncResult *r, IMFMediaEvent **e) override { Lock l(&m_cs); return m_down ? MF_E_SHUTDOWN : m_q->EndGetEvent(r, e); }
    STDMETHODIMP QueueEvent(MediaEventType t, REFGUID g, HRESULT s, const PROPVARIANT *v) override {
        Lock l(&m_cs);
        return m_down ? MF_E_SHUTDOWN : m_q->QueueEventParamVar(t, g, s, v);
    }
    /* IMFMediaStream */
    STDMETHODIMP GetMediaSource(IMFMediaSource **pp) override;
    STDMETHODIMP GetStreamDescriptor(IMFStreamDescriptor **pp) override {
        Lock l(&m_cs);
        if (m_down) return MF_E_SHUTDOWN;
        if (!pp) return E_POINTER;
        *pp = m_sd;
        m_sd->AddRef();
        return S_OK;
    }
    STDMETHODIMP RequestSample(IUnknown *token) override {
        Lock l(&m_cs);
        if (m_down) return MF_E_SHUTDOWN;
        if (m_state != MF_STREAM_STATE_RUNNING) return MF_E_MEDIA_SOURCE_WRONGSTATE;
        /* 30 fps: wait for this frame's slot (the pipeline asks again as soon as it has the last one) */
        LONGLONG now = MFGetSystemTime();
        if (m_next > now) { Sleep((DWORD)((m_next - now) / 10000)); now = MFGetSystemTime(); }
        m_next = (m_next > now - 333333 ? m_next : now) + 333333;
        GUID sub = GUID_NULL;
        IMFMediaTypeHandler *mth = NULL;
        IMFMediaType *mt = NULL;
        if (SUCCEEDED(m_sd->GetMediaTypeHandler(&mth)) && SUCCEEDED(mth->GetCurrentMediaType(&mt))) mt->GetGUID(MF_MT_SUBTYPE, &sub);
        rel(mt); rel(mth);
        bool nv12 = sub != MFVideoFormat_RGB32;
        IMFSample *s = NULL;
        IMFMediaBuffer *b = NULL;
        HRESULT hr = MFCreateSample(&s);
        if (SUCCEEDED(hr)) hr = MFCreate2DMediaBuffer(KIYO_VCAM_W, KIYO_VCAM_H, nv12 ? MAKEFOURCC('N', 'V', '1', '2') : 22 /* D3DFMT_X8R8G8B8 */, FALSE, &b);
        bool live = false;
        if (SUCCEEDED(hr)) hr = fill(b, m_frames.now(&live), nv12);
        if (SUCCEEDED(hr)) hr = s->AddBuffer(b);
        if (SUCCEEDED(hr)) hr = s->SetSampleTime(now);
        if (SUCCEEDED(hr)) hr = s->SetSampleDuration(333333);
        if (SUCCEEDED(hr) && token) hr = s->SetUnknown(MFSampleExtension_Token, token);
        if (SUCCEEDED(hr)) hr = m_q->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, s);
        if (SUCCEEDED(hr)) { sent++; if (live) live_sent++; }
        rel(b); rel(s);
        return hr;
    }
    /* IMFMediaStream2 */
    STDMETHODIMP SetStreamState(MF_STREAM_STATE v) override {
        Lock l(&m_cs);
        if (m_down) return MF_E_SHUTDOWN;
        if (v == m_state) return S_OK;
        if (v == MF_STREAM_STATE_PAUSED) return MF_E_INVALID_STATE_TRANSITION;
        m_state = v;
        if (v == MF_STREAM_STATE_RUNNING) m_next = 0;
        return S_OK;
    }
    STDMETHODIMP GetStreamState(MF_STREAM_STATE *v) override {
        Lock l(&m_cs);
        if (m_down) return MF_E_SHUTDOWN;
        if (!v) return E_POINTER;
        *v = m_state;
        return S_OK;
    }
};

/* ---------- the media source ---------- */

class Source : public IMFMediaSourceEx, public IMFGetService, public IKsCtl {
    volatile LONG m_ref = 1;
    CRITICAL_SECTION m_cs;
    IMFMediaEventQueue *m_q = NULL;
    IMFPresentationDescriptor *m_pd = NULL;
    IMFAttributes *m_attr; /* the activate's store, as the doc recommends */
    Stream *m_stream = NULL;
    bool m_down = false, m_started = false, m_was_selected = false;

  public:
    explicit Source(IMFAttributes *a) : m_attr(a) {
        InitializeCriticalSection(&m_cs);
        m_attr->AddRef();
        InterlockedIncrement(&g_objs);
        MFStartup(MF_VERSION, MFSTARTUP_LITE);
    }
    ~Source() {
        rel(m_q); rel(m_pd); rel(m_attr);
        if (m_stream) m_stream->Release();
        DeleteCriticalSection(&m_cs);
        MFShutdown();
        InterlockedDecrement(&g_objs);
    }
    HRESULT init() {
        HRESULT hr = MFCreateEventQueue(&m_q);
        if (SUCCEEDED(hr)) { m_stream = new (std::nothrow) Stream(this); if (!m_stream) hr = E_OUTOFMEMORY; }
        if (SUCCEEDED(hr)) hr = m_stream->init();
        IMFStreamDescriptor *sd = SUCCEEDED(hr) ? m_stream->sd() : NULL;
        if (SUCCEEDED(hr)) hr = MFCreatePresentationDescriptor(1, &sd, &m_pd);
        if (SUCCEEDED(hr)) hr = m_pd->SelectStream(0);
        return hr;
    }
    Stream *stream() { return m_stream; }

    /* IUnknown */
    STDMETHODIMP QueryInterface(REFIID iid, void **pp) override {
        if (!pp) return E_POINTER;
        if (iid == IID_IUnknown || iid == __uuidof(IMFMediaEventGenerator) || iid == __uuidof(IMFMediaSource) || iid == __uuidof(IMFMediaSourceEx))
            *pp = static_cast<IMFMediaSourceEx *>(this);
        else if (iid == __uuidof(IMFGetService)) *pp = static_cast<IMFGetService *>(this);
        else if (iid == __uuidof(IKsCtl)) *pp = static_cast<IKsCtl *>(this);
        else { *pp = NULL; return E_NOINTERFACE; }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&m_ref); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG r = InterlockedDecrement(&m_ref);
        if (!r) delete this;
        return (ULONG)r;
    }
    /* IMFMediaEventGenerator */
    STDMETHODIMP GetEvent(DWORD f, IMFMediaEvent **e) override {
        IMFMediaEventQueue *q;
        { Lock l(&m_cs); if (m_down) return MF_E_SHUTDOWN; q = m_q; q->AddRef(); }
        HRESULT hr = q->GetEvent(f, e);
        q->Release();
        return hr;
    }
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback *cb, IUnknown *st) override { Lock l(&m_cs); return m_down ? MF_E_SHUTDOWN : m_q->BeginGetEvent(cb, st); }
    STDMETHODIMP EndGetEvent(IMFAsyncResult *r, IMFMediaEvent **e) override { Lock l(&m_cs); return m_down ? MF_E_SHUTDOWN : m_q->EndGetEvent(r, e); }
    STDMETHODIMP QueueEvent(MediaEventType t, REFGUID g, HRESULT s, const PROPVARIANT *v) override {
        Lock l(&m_cs);
        return m_down ? MF_E_SHUTDOWN : m_q->QueueEventParamVar(t, g, s, v);
    }
    /* IMFMediaSource */
    STDMETHODIMP GetCharacteristics(DWORD *c) override {
        Lock l(&m_cs);
        if (m_down) return MF_E_SHUTDOWN;
        if (!c) return E_POINTER;
        *c = MFMEDIASOURCE_IS_LIVE;
        return S_OK;
    }
    STDMETHODIMP CreatePresentationDescriptor(IMFPresentationDescriptor **pp) override {
        Lock l(&m_cs);
        if (m_down) return MF_E_SHUTDOWN;
        if (!pp) return E_POINTER;
        return m_pd->Clone(pp);
    }
    STDMETHODIMP Start(IMFPresentationDescriptor *pd, const GUID *fmt, const PROPVARIANT *) override {
        Lock l(&m_cs);
        if (m_down) return MF_E_SHUTDOWN;
        if (!pd) return E_INVALIDARG;
        if (fmt && *fmt != GUID_NULL) return MF_E_UNSUPPORTED_TIME_FORMAT;
        DWORD n = 0;
        HRESULT hr = pd->GetStreamDescriptorCount(&n);
        if (FAILED(hr)) return hr;
        if (n != 1) return E_INVALIDARG;
        BOOL sel = FALSE;
        IMFStreamDescriptor *sd = NULL;
        hr = pd->GetStreamDescriptorByIndex(0, &sel, &sd);
        if (FAILED(hr)) return hr;
        DWORD id = 99;
        sd->GetStreamIdentifier(&id);
        /* take the type the caller picked on its copy of the descriptor */
        IMFMediaTypeHandler *h = NULL, *mine = NULL;
        IMFMediaType *mt = NULL;
        if (SUCCEEDED(sd->GetMediaTypeHandler(&h)) && SUCCEEDED(h->GetCurrentMediaType(&mt)) && SUCCEEDED(m_stream->sd()->GetMediaTypeHandler(&mine)))
            mine->SetCurrentMediaType(mt);
        rel(mt); rel(h); rel(mine); rel(sd);
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        PROPVARIANT t;
        PropVariantInit(&t);
        t.vt = VT_I8;
        t.hVal.QuadPart = MFGetSystemTime();
        hr = m_q->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, &t);
        if (SUCCEEDED(hr) && sel) {
            m_pd->SelectStream(0);
            hr = m_stream->SetStreamState(MF_STREAM_STATE_RUNNING);
            if (SUCCEEDED(hr)) hr = m_q->QueueEventParamUnk(m_was_selected ? MEUpdatedStream : MENewStream, GUID_NULL, S_OK, static_cast<IMFMediaStream2 *>(m_stream));
            if (SUCCEEDED(hr)) hr = m_stream->QueueEvent(MEStreamStarted, GUID_NULL, S_OK, &t);
        }
        m_was_selected = sel != FALSE;
        m_started = SUCCEEDED(hr);
        return hr;
    }
    STDMETHODIMP Stop() override {
        Lock l(&m_cs);
        if (m_down) return MF_E_SHUTDOWN;
        PROPVARIANT t;
        PropVariantInit(&t);
        t.vt = VT_I8;
        t.hVal.QuadPart = MFGetSystemTime();
        m_stream->SetStreamState(MF_STREAM_STATE_STOPPED);
        m_stream->QueueEvent(MEStreamStopped, GUID_NULL, S_OK, &t);
        m_started = false;
        return m_q->QueueEventParamVar(MESourceStopped, GUID_NULL, S_OK, &t);
    }
    STDMETHODIMP Pause() override { return MF_E_INVALID_STATE_TRANSITION; }
    STDMETHODIMP Shutdown() override {
        Stream *s;
        {
            Lock l(&m_cs);
            if (m_down) return MF_E_SHUTDOWN;
            m_down = true;
            m_q->Shutdown();
            s = m_stream;
        }
        if (s) s->shutdown(); /* drops the stream's reference to us */
        return S_OK;
    }
    /* IMFMediaSourceEx */
    STDMETHODIMP GetSourceAttributes(IMFAttributes **pp) override {
        Lock l(&m_cs);
        if (m_down) return MF_E_SHUTDOWN;
        if (!pp) return E_POINTER;
        *pp = m_attr;
        m_attr->AddRef();
        return S_OK;
    }
    STDMETHODIMP GetStreamAttributes(DWORD id, IMFAttributes **pp) override {
        Lock l(&m_cs);
        if (m_down) return MF_E_SHUTDOWN;
        if (!pp) return E_POINTER;
        if (id != 0) return MF_E_INVALIDSTREAMNUMBER;
        *pp = m_stream->attrs();
        (*pp)->AddRef();
        return S_OK;
    }
    STDMETHODIMP SetD3DManager(IUnknown *) override { return S_OK; /* system-memory frames only */ }
    /* IMFGetService */
    STDMETHODIMP GetService(REFGUID, REFIID, void **pp) override {
        if (pp) *pp = NULL;
        return MF_E_UNSUPPORTED_SERVICE;
    }
    /* IKsControl: no camera controls, as a driver with no KS handlers */
    STDMETHODIMP KsProperty(void *, ULONG, void *, ULONG, ULONG *) override { return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND); }
    STDMETHODIMP KsMethod(void *, ULONG, void *, ULONG, ULONG *) override { return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND); }
    STDMETHODIMP KsEvent(void *, ULONG, void *, ULONG, ULONG *) override { return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND); }
};

Stream::Stream(Source *src) : m_src(src) {
    InitializeCriticalSection(&m_cs);
    m_src->AddRef();
    InterlockedIncrement(&g_objs);
}
void Stream::shutdown() {
    Source *s;
    {
        Lock l(&m_cs);
        if (m_down) return;
        m_down = true;
        m_state = MF_STREAM_STATE_STOPPED;
        if (m_q) m_q->Shutdown();
        s = m_src;
        m_src = NULL;
    }
    if (s) s->Release();
}
STDMETHODIMP Stream::GetMediaSource(IMFMediaSource **pp) {
    Lock l(&m_cs);
    if (m_down) return MF_E_SHUTDOWN;
    if (!pp) return E_POINTER;
    *pp = m_src;
    m_src->AddRef();
    return S_OK;
}

/* ---------- IMFActivate: what the Frame Server creates from the CLSID ---------- */

#define FWD(name, params, args) STDMETHODIMP name params override { return m_a->name args; }
class Activate : public IMFActivate {
    volatile LONG m_ref = 1;
    IMFAttributes *m_a = NULL;
    Source *m_src = NULL;
    CRITICAL_SECTION m_cs;

  public:
    Activate() { InitializeCriticalSection(&m_cs); InterlockedIncrement(&g_objs); }
    ~Activate() {
        if (m_src) { m_src->Shutdown(); m_src->Release(); }
        rel(m_a);
        DeleteCriticalSection(&m_cs);
        InterlockedDecrement(&g_objs);
    }
    HRESULT init() { return MFCreateAttributes(&m_a, 4); }
    STDMETHODIMP QueryInterface(REFIID iid, void **pp) override {
        if (!pp) return E_POINTER;
        if (iid == IID_IUnknown || iid == __uuidof(IMFAttributes) || iid == __uuidof(IMFActivate)) *pp = static_cast<IMFActivate *>(this);
        else { *pp = NULL; return E_NOINTERFACE; }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&m_ref); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG r = InterlockedDecrement(&m_ref);
        if (!r) delete this;
        return (ULONG)r;
    }
    STDMETHODIMP ActivateObject(REFIID iid, void **pp) override {
        Lock l(&m_cs);
        if (!pp) return E_POINTER;
        *pp = NULL;
        if (!m_src) {
            Source *s = new (std::nothrow) Source(m_a);
            if (!s) return E_OUTOFMEMORY;
            HRESULT hr = s->init();
            if (FAILED(hr)) { s->Shutdown(); s->Release(); return hr; }
            m_src = s;
        }
        return m_src->QueryInterface(iid, pp);
    }
    STDMETHODIMP ShutdownObject() override {
        Lock l(&m_cs);
        if (m_src) { m_src->Shutdown(); rel(m_src); }
        return S_OK;
    }
    STDMETHODIMP DetachObject() override { return E_NOTIMPL; }
    /* IMFAttributes, kept in an MF attribute store */
    FWD(GetItem, (REFGUID k, PROPVARIANT *v), (k, v))
    FWD(GetItemType, (REFGUID k, MF_ATTRIBUTE_TYPE *t), (k, t))
    FWD(CompareItem, (REFGUID k, REFPROPVARIANT v, BOOL *r), (k, v, r))
    FWD(Compare, (IMFAttributes *o, MF_ATTRIBUTES_MATCH_TYPE m, BOOL *r), (o, m, r))
    FWD(GetUINT32, (REFGUID k, UINT32 *v), (k, v))
    FWD(GetUINT64, (REFGUID k, UINT64 *v), (k, v))
    FWD(GetDouble, (REFGUID k, double *v), (k, v))
    FWD(GetGUID, (REFGUID k, GUID *v), (k, v))
    FWD(GetStringLength, (REFGUID k, UINT32 *n), (k, n))
    FWD(GetString, (REFGUID k, LPWSTR s, UINT32 n, UINT32 *l), (k, s, n, l))
    FWD(GetAllocatedString, (REFGUID k, LPWSTR *s, UINT32 *l), (k, s, l))
    FWD(GetBlobSize, (REFGUID k, UINT32 *n), (k, n))
    FWD(GetBlob, (REFGUID k, UINT8 *b, UINT32 n, UINT32 *l), (k, b, n, l))
    FWD(GetAllocatedBlob, (REFGUID k, UINT8 **b, UINT32 *l), (k, b, l))
    FWD(GetUnknown, (REFGUID k, REFIID i, LPVOID *p), (k, i, p))
    FWD(SetItem, (REFGUID k, REFPROPVARIANT v), (k, v))
    FWD(DeleteItem, (REFGUID k), (k))
    FWD(DeleteAllItems, (), ())
    FWD(SetUINT32, (REFGUID k, UINT32 v), (k, v))
    FWD(SetUINT64, (REFGUID k, UINT64 v), (k, v))
    FWD(SetDouble, (REFGUID k, double v), (k, v))
    FWD(SetGUID, (REFGUID k, REFGUID v), (k, v))
    FWD(SetString, (REFGUID k, LPCWSTR v), (k, v))
    FWD(SetBlob, (REFGUID k, const UINT8 *b, UINT32 n), (k, b, n))
    FWD(SetUnknown, (REFGUID k, IUnknown *u), (k, u))
    FWD(LockStore, (), ())
    FWD(UnlockStore, (), ())
    FWD(GetCount, (UINT32 * n), (n))
    FWD(GetItemByIndex, (UINT32 i, GUID *k, PROPVARIANT *v), (i, k, v))
    FWD(CopyAllItems, (IMFAttributes * d), (d))
};

class Factory : public IClassFactory {
  public:
    STDMETHODIMP QueryInterface(REFIID iid, void **pp) override {
        if (!pp) return E_POINTER;
        if (iid == IID_IUnknown || iid == IID_IClassFactory) { *pp = this; AddRef(); return S_OK; }
        *pp = NULL;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { InterlockedIncrement(&g_locks); return 2; }
    STDMETHODIMP_(ULONG) Release() override { InterlockedDecrement(&g_locks); return 1; }
    STDMETHODIMP CreateInstance(IUnknown *outer, REFIID iid, void **pp) override {
        if (!pp) return E_POINTER;
        *pp = NULL;
        if (outer) return CLASS_E_NOAGGREGATION;
        Activate *a = new (std::nothrow) Activate();
        if (!a) return E_OUTOFMEMORY;
        HRESULT hr = a->init();
        if (SUCCEEDED(hr)) hr = a->QueryInterface(iid, pp);
        a->Release();
        return hr;
    }
    STDMETHODIMP LockServer(BOOL lock) override {
        if (lock) InterlockedIncrement(&g_locks); else InterlockedDecrement(&g_locks);
        return S_OK;
    }
};
static Factory g_factory;

/* ---------- DLL entry points ---------- */

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID) {
    if (why == DLL_PROCESS_ATTACH) { g_mod = h; DisableThreadLibraryCalls(h); }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID clsid, REFIID iid, LPVOID *pp) {
    if (!pp) return E_POINTER;
    *pp = NULL;
    if (clsid != CLSID_KiyoVcam) return CLASS_E_CLASSNOTAVAILABLE;
    return g_factory.QueryInterface(iid, pp);
}

STDAPI DllCanUnloadNow() { return (g_objs == 0 && g_locks == 0) ? S_OK : S_FALSE; }

static const wchar_t kKey[] = L"Software\\Classes\\CLSID\\" KIYO_VCAM_CLSID_STR;

static HRESULT camera(IMFVirtualCamera **vc) {
    return MFCreateVirtualCamera(MFVirtualCameraType_SoftwareCameraSource, MFVirtualCameraLifetime_System,
                                 MFVirtualCameraAccess_AllUsers, KIYO_VCAM_NAME, KIYO_VCAM_CLSID_STR, NULL, 0, vc);
}

/* regsvr32 kiyo-vcam.dll (as administrator): the COM class, then the camera itself */
STDAPI DllRegisterServer() {
    wchar_t path[MAX_PATH];
    if (!GetModuleFileNameW(g_mod, path, MAX_PATH)) return HRESULT_FROM_WIN32(GetLastError());
    wchar_t ip[128];
    wsprintfW(ip, L"%s\\InprocServer32", kKey);
    LSTATUS e = RegSetKeyValueW(HKEY_LOCAL_MACHINE, kKey, NULL, REG_SZ, L"Kiyo Studio virtual camera", (DWORD)sizeof(L"Kiyo Studio virtual camera"));
    if (!e) e = RegSetKeyValueW(HKEY_LOCAL_MACHINE, ip, NULL, REG_SZ, path, (DWORD)((wcslen(path) + 1) * sizeof(wchar_t)));
    if (!e) e = RegSetKeyValueW(HKEY_LOCAL_MACHINE, ip, L"ThreadingModel", REG_SZ, L"Both", (DWORD)sizeof(L"Both"));
    if (e) return HRESULT_FROM_WIN32(e);
    HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    if (FAILED(hr)) return hr;
    IMFVirtualCamera *vc = NULL;
    hr = camera(&vc);
    if (SUCCEEDED(hr)) hr = vc->Start(NULL);
    if (vc) { vc->Shutdown(); vc->Release(); } /* a System-lifetime camera stays until Remove */
    MFShutdown();
    if (FAILED(hr)) RegDeleteTreeW(HKEY_LOCAL_MACHINE, kKey);
    return hr;
}

/* regsvr32 /u kiyo-vcam.dll (as administrator): remove the camera, then the COM class */
STDAPI DllUnregisterServer() {
    HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    if (SUCCEEDED(hr)) {
        IMFVirtualCamera *vc = NULL;
        if (SUCCEEDED(camera(&vc))) { vc->Remove(); vc->Release(); }
        MFShutdown();
    }
    LSTATUS e = RegDeleteTreeW(HKEY_LOCAL_MACHINE, kKey);
    return (e == ERROR_SUCCESS || e == ERROR_FILE_NOT_FOUND) ? S_OK : HRESULT_FROM_WIN32(e);
}
