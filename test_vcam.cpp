/* test_vcam: loads kiyo-vcam.dll in this process (no install, no admin) and checks the media source:
   it starts, gives 1280x720 NV12 frames at about 30 fps, shows the card with no Studio, shows a fed frame
   when one is written to the shared memory, and stops and shuts down cleanly. Exit 0 = pass. */
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <stdio.h>
#include <string.h>
#include "vcam.h"

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

static int fails;
#define CHECK(c, msg) do { if (c) printf("ok   %s\n", msg); else { printf("FAIL %s\n", msg); fails++; } } while (0)

static bool next_sample(IMFMediaStream *st, IMFSample **out) {
    *out = NULL;
    if (FAILED(st->RequestSample(NULL))) return false;
    for (int i = 0; i < 10; i++) {
        IMFMediaEvent *e = NULL;
        if (FAILED(st->GetEvent(0, &e))) return false;
        MediaEventType t = MEUnknown;
        e->GetType(&t);
        if (t == MEMediaSample) {
            PROPVARIANT v;
            PropVariantInit(&v);
            e->GetValue(&v);
            if (v.vt == VT_UNKNOWN && v.punkVal) v.punkVal->QueryInterface(IID_PPV_ARGS(out));
            PropVariantClear(&v);
        }
        e->Release();
        if (*out) return true;
    }
    return false;
}

/* the Y value at the frame's centre */
static int centre_y(IMFSample *s) {
    IMFMediaBuffer *b = NULL;
    if (FAILED(s->GetBufferByIndex(0, &b))) return -1;
    IMF2DBuffer *b2 = NULL;
    int y = -1;
    BYTE *p = NULL;
    LONG pitch = 0;
    if (SUCCEEDED(b->QueryInterface(IID_PPV_ARGS(&b2))) && SUCCEEDED(b2->Lock2D(&p, &pitch))) {
        y = p[(KIYO_VCAM_H / 2) * pitch + KIYO_VCAM_W / 2];
        b2->Unlock2D();
    }
    if (b2) b2->Release();
    b->Release();
    return y;
}

int main(int argc, char **argv) {
    const char *dll = argc > 1 ? argv[1] : "kiyo-vcam.dll";
    bool studio = argc > 2 && !strcmp(argv[2], "--studio"); /* a real Studio is the writer: skip the fake-writer checks */
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION, MFSTARTUP_LITE);
    HMODULE m = LoadLibraryA(dll);
    CHECK(m != NULL, "loads the DLL");
    if (!m) return 1;
    typedef HRESULT(STDAPICALLTYPE * GetCO)(REFCLSID, REFIID, void **);
    GetCO get = (GetCO)GetProcAddress(m, "DllGetClassObject");
    CHECK(get && GetProcAddress(m, "DllRegisterServer") && GetProcAddress(m, "DllUnregisterServer") && GetProcAddress(m, "DllCanUnloadNow"),
          "exports the four COM entry points");
    if (!get) return 1;
    IClassFactory *cf = NULL;
    CHECK(SUCCEEDED(get(CLSID_KiyoVcam, IID_PPV_ARGS(&cf))), "class factory for the Kiyo CLSID");
    IClassFactory *bad = NULL;
    CHECK(get(GUID_NULL, IID_PPV_ARGS(&bad)) == CLASS_E_CLASSNOTAVAILABLE, "refuses another CLSID");
    IMFActivate *act = NULL;
    CHECK(cf && SUCCEEDED(cf->CreateInstance(NULL, IID_PPV_ARGS(&act))), "creates the IMFActivate");
    if (!act) return 1;
    act->SetUINT32(MF_DEVICESTREAM_FRAMESERVER_SHARED, 1); /* the activate is an attribute store */
    IMFMediaSourceEx *src = NULL;
    CHECK(SUCCEEDED(act->ActivateObject(IID_PPV_ARGS(&src))), "activates the media source");
    if (!src) return 1;
    IUnknown *ks = NULL;
    static const IID IID_IKsControl = {0x28F54685, 0x06FD, 0x11D2, {0xB2, 0x7A, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96}};
    CHECK(SUCCEEDED(src->QueryInterface(IID_IKsControl, (void **)&ks)), "exposes IKsControl (Frame Server needs it)");
    if (ks) ks->Release();
    IMFAttributes *sa = NULL;
    UINT32 shared = 0;
    CHECK(SUCCEEDED(src->GetSourceAttributes(&sa)) && SUCCEEDED(sa->GetUINT32(MF_DEVICESTREAM_FRAMESERVER_SHARED, &shared)) && shared == 1,
          "source attributes are the activate's store");
    if (sa) sa->Release();
    IMFAttributes *sta = NULL;
    GUID cat = GUID_NULL;
    CHECK(SUCCEEDED(src->GetStreamAttributes(0, &sta)) && SUCCEEDED(sta->GetGUID(MF_DEVICESTREAM_STREAM_CATEGORY, &cat)), "stream 0 has a capture category");
    if (sta) sta->Release();
    DWORD ch = 0;
    CHECK(SUCCEEDED(src->GetCharacteristics(&ch)) && (ch & MFMEDIASOURCE_IS_LIVE), "is a live source");

    IMFPresentationDescriptor *pd = NULL;
    CHECK(SUCCEEDED(src->CreatePresentationDescriptor(&pd)), "presentation descriptor");
    if (!pd) return 1;
    PROPVARIANT start;
    PropVariantInit(&start);
    CHECK(SUCCEEDED(src->Start(pd, NULL, &start)), "starts");
    IMFMediaStream *st = NULL;
    bool started = false;
    for (int i = 0; i < 4; i++) {
        IMFMediaEvent *e = NULL;
        if (FAILED(src->GetEvent(MF_EVENT_FLAG_NO_WAIT, &e))) break;
        MediaEventType t = MEUnknown;
        e->GetType(&t);
        if (t == MESourceStarted) started = true;
        if (t == MENewStream) {
            PROPVARIANT v;
            PropVariantInit(&v);
            e->GetValue(&v);
            if (v.vt == VT_UNKNOWN) v.punkVal->QueryInterface(IID_PPV_ARGS(&st));
            PropVariantClear(&v);
        }
        e->Release();
    }
    CHECK(started && st, "MESourceStarted and MENewStream");
    if (!st) return 1;
    IMFMediaEvent *se = NULL;
    MediaEventType stt = MEUnknown;
    if (SUCCEEDED(st->GetEvent(MF_EVENT_FLAG_NO_WAIT, &se))) { se->GetType(&stt); se->Release(); }
    CHECK(stt == MEStreamStarted, "MEStreamStarted on the stream");

    /* no Studio: the card */
    IMFSample *s = NULL;
    CHECK(next_sample(st, &s), "first sample (card)");
    int card_y = s ? centre_y(s) : -1;
    DWORD len = 0;
    IMFMediaBuffer *cb = NULL;
    if (s && SUCCEEDED(s->ConvertToContiguousBuffer(&cb))) { cb->GetCurrentLength(&len); cb->Release(); }
    CHECK(len >= KIYO_VCAM_W * KIYO_VCAM_H * 3 / 2, "frame is 1280x720 NV12");
    LONGLONG t0 = 0;
    if (s) { s->GetSampleTime(&t0); s->Release(); }

    /* pacing: 30 more frames should take about a second */
    ULONGLONG c0 = GetTickCount64();
    LONGLONG t1 = 0;
    for (int i = 0; i < 30; i++)
        if (next_sample(st, &s)) { s->GetSampleTime(&t1); s->Release(); }
    ULONGLONG ms = GetTickCount64() - c0;
    printf("     30 frames in %llu ms (%.1f fps), sample times step %.1f ms\n", ms, 30000.0 / (ms ? ms : 1), (t1 - t0) / 310000.0);
    CHECK(ms >= 850 && ms <= 1400, "paced near 30 fps");
    CHECK(t1 > t0, "sample times move forward");

    /* feed a white frame the way Studio does */
    if (!studio) {
    HANDLE map = OpenFileMappingW(FILE_MAP_WRITE, FALSE, L"Global\\" KIYO_VCAM_MAP);
    if (!map) map = OpenFileMappingW(FILE_MAP_WRITE, FALSE, L"Local\\" KIYO_VCAM_MAP);
    CHECK(map != NULL, "Studio can open the shared memory");
    KiyoVcamHdr *h = map ? (KiyoVcamHdr *)MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, KIYO_VCAM_BYTES) : NULL;
    if (h) {
        InterlockedIncrement(&h->seq);
        h->magic = KIYO_VCAM_MAGIC; h->w = KIYO_VCAM_W; h->h = KIYO_VCAM_H;
        memset((BYTE *)h + sizeof(KiyoVcamHdr), 255, (size_t)KIYO_VCAM_W * KIYO_VCAM_H * 4);
        h->tick = GetTickCount64();
        InterlockedIncrement(&h->seq);
    }
    int live_y = -1;
    if (next_sample(st, &s)) { live_y = centre_y(s); s->Release(); }
    printf("     centre Y: card %d, white frame %d\n", card_y, live_y);
    CHECK(live_y >= 230 && card_y >= 0 && card_y < 200, "sends Studio's frame when fed, the card when not");
    /* a torn write (odd seq) keeps the last good frame */
    if (h) InterlockedIncrement(&h->seq);
    int torn_y = -1;
    if (next_sample(st, &s)) { torn_y = centre_y(s); s->Release(); }
    CHECK(torn_y == live_y, "keeps the last frame during a write");
    if (h) { InterlockedIncrement(&h->seq); h->tick = GetTickCount64() - 5000; }
    int stale_y = -1;
    if (next_sample(st, &s)) { stale_y = centre_y(s); s->Release(); }
    CHECK(stale_y == card_y, "back to the card when Studio stops");
    if (h) UnmapViewOfFile(h);
    if (map) CloseHandle(map);
    }

    /* --studio: a running Kiyo Studio should notice this reader and feed live frames within a few seconds */
    if (studio) {
        HANDLE m2 = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Global\\" KIYO_VCAM_MAP);
        if (!m2) m2 = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Local\\" KIYO_VCAM_MAP);
        KiyoVcamHdr *h2 = m2 ? (KiyoVcamHdr *)MapViewOfFile(m2, FILE_MAP_READ, 0, 0, KIYO_VCAM_BYTES) : NULL;
        LONG seq0 = h2 ? h2->seq : 0;
        int fed = 0;
        for (int i = 0; i < 300 && h2; i++) { /* up to ~10 s */
            if (next_sample(st, &s)) s->Release();
            if (h2->seq - seq0 >= 20 && GetTickCount64() - h2->tick < 500) { fed = (h2->seq - seq0) / 2; break; }
        }
        printf("     Studio wrote %d frames\n", fed);
        CHECK(fed >= 10, "a running Kiyo Studio feeds the camera");
        if (h2) UnmapViewOfFile(h2);
        if (m2) CloseHandle(m2);
    }

    CHECK(SUCCEEDED(src->Stop()), "stops");
    CHECK(src->Pause() == MF_E_INVALID_STATE_TRANSITION, "refuses pause, as a live camera");
    CHECK(SUCCEEDED(act->ShutdownObject()), "shuts down");
    CHECK(st->RequestSample(NULL) == MF_E_SHUTDOWN, "stream is shut down");
    st->Release();
    pd->Release();
    src->Release();
    act->Release();
    cf->Release();
    MFShutdown();
    printf(fails ? "test_vcam: %d failed\n" : "test_vcam: all passed\n", fails);
    return fails ? 1 : 0;
}
