/*
 * kiyo-sharp for Windows - print how sharp a camera's picture is right now (bigger = sharper).
 *
 * `kiyoctl autofocus` runs this at each focus stop and keeps the sharpest one.
 * It reads a few frames and measures edge strength in the middle of the picture.
 * Frames stay in memory: nothing is saved, nothing leaves the machine.
 *
 *   kiyo-sharp [vid:pid]     print one number
 *   kiyo-sharp --grid [seconds] [--roi l,t,r,b] [vid:pid]
 *                            keep the camera open and print, twice a second, a time in ms and
 *                            9 numbers: sharpness of a 3x3 grid, left to right, top to bottom
 *                            (99th percentile of the edge strength in each zone, 0 to 255).
 *                            --roi grids only that part of the picture (fractions 0 to 1).
 *                            `kiyoctl straight` reads this to see if the lens sits straight.
 *   kiyo-sharp --check       say whether desktop apps may use the camera (never opens it)
 *   kiyo-sharp --list        the cameras Media Foundation sees: vid:pid and name (never opens one)
 *
 * Same output as the Mac version. In-box Media Foundation only.
 *
 * Copyright (c) 2026 Mauricio Alonso Moya Tapia. MIT License, see LICENSE.
 */
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mf.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")

typedef unsigned char u8;

/* Mean squared Laplacian over the middle half of the picture, on the luma plane. */
static double sharpness_of(const u8 *base, long w, long h, long row) {
    double sum = 0;
    long n = 0;
    if (base && w > 16 && h > 16)
        for (long y = h / 4; y < h * 3 / 4; y += 2) {
            const u8 *p = base + y * row;
            for (long x = w / 4; x < w * 3 / 4; x += 2) {
                int lap = 4 * p[x] - p[x - 1] - p[x + 1] - p[x - row] - p[x + row];
                sum += (double)lap * lap;
                n++;
            }
        }
    return n ? sum / n : -1;
}

/* Sharpness of each zone of a 3x3 grid: the 99th percentile of |Laplacian|, capped at 255. */
static double roi[4] = {0, 0, 1, 1};
static int grid_of(const u8 *base, long w, long h, long row, int out[9]) {
    long L = (long)(w * roi[0]), T = (long)(h * roi[1]), R = (long)(w * roi[2]), B = (long)(h * roi[3]);
    long rw = R - L, rh = B - T;
    int ok = base && rw > 60 && rh > 60;
    for (int j = 0; ok && j < 3; j++)
        for (int i = 0; i < 3; i++) {
            long x0 = L + rw * i / 3 + rw / 50 + 1, x1 = L + rw * (i + 1) / 3 - rw / 50 - 1;
            long y0 = T + rh * j / 3 + rh / 50 + 1, y1 = T + rh * (j + 1) / 3 - rh / 50 - 1;
            unsigned hist[256] = {0};
            long cnt = 0;
            for (long y = y0; y < y1; y++) {
                const u8 *p = base + y * row;
                for (long x = x0; x < x1; x++) {
                    int e = abs(4 * p[x] - p[x - 1] - p[x + 1] - p[x - row] - p[x + row]);
                    hist[e > 255 ? 255 : e]++;
                    cnt++;
                }
            }
            long acc = 0;
            int e = 255;
            for (; e > 0; e--) { acc += hist[e]; if (acc >= cnt / 100) break; }
            out[j * 3 + i] = e;
        }
    return ok;
}

/* Milliseconds since 1970: the same clock kiyoctl uses. */
static double now_ms(void) {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULONGLONG t = ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    return (double)(t / 10000ULL) - 11644473600000.0;
}

static int parse_ids(const wchar_t *path, unsigned *vid, unsigned *pid) {
    wchar_t low[1024];
    size_t i = 0;
    for (; path[i] && i < 1023; i++) low[i] = (wchar_t)towlower(path[i]);
    low[i] = 0;
    const wchar_t *v = wcsstr(low, L"vid_"), *p = wcsstr(low, L"pid_");
    return v && p && swscanf(v + 4, L"%4x", vid) == 1 && swscanf(p + 4, L"%4x", pid) == 1;
}

/* The camera with this vid:pid; with no pick, a Razer Kiyo by id, else one named "Kiyo". */
static IMFMediaSource *find_device(const char *pick) {
    IMFAttributes *a = NULL;
    IMFActivate **devs = NULL;
    UINT32 n = 0;
    IMFMediaSource *src = NULL;
    unsigned want_v = 0x1532, want_p = 0x0E03;
    if (pick) sscanf(pick, "%x:%x", &want_v, &want_p);
    if (FAILED(MFCreateAttributes(&a, 1))) return NULL;
    a->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    if (FAILED(MFEnumDeviceSources(a, &devs, &n))) { a->Release(); return NULL; }
    int hit = -1;
    for (UINT32 i = 0; i < n && hit < 0; i++) {
        WCHAR *link = NULL;
        UINT32 len = 0;
        unsigned v, p;
        if (SUCCEEDED(devs[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &link, &len))) {
            if (parse_ids(link, &v, &p) && v == want_v && p == want_p) hit = (int)i;
            CoTaskMemFree(link);
        }
    }
    for (UINT32 i = 0; i < n && hit < 0 && !pick; i++) {
        WCHAR *name = NULL;
        UINT32 len = 0;
        if (SUCCEEDED(devs[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &len))) {
            if (wcsstr(name, L"Kiyo")) hit = (int)i;
            CoTaskMemFree(name);
        }
    }
    if (hit >= 0) {
        HRESULT hr = devs[hit]->ActivateObject(IID_PPV_ARGS(&src));
        if (FAILED(hr)) fprintf(stderr, "kiyo-sharp: cannot open the camera (0x%08lx)\n", (unsigned long)hr);
    }
    for (UINT32 i = 0; i < n; i++) devs[i]->Release();
    CoTaskMemFree(devs);
    a->Release();
    return src;
}

/* Every camera Media Foundation lists, as vid:pid and name. Opens nothing. */
static int list_devices(void) {
    IMFAttributes *a = NULL;
    IMFActivate **devs = NULL;
    UINT32 n = 0;
    if (FAILED(MFCreateAttributes(&a, 1))) return 1;
    a->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    if (FAILED(MFEnumDeviceSources(a, &devs, &n))) { a->Release(); return 1; }
    for (UINT32 i = 0; i < n; i++) {
        WCHAR *link = NULL, *name = NULL;
        UINT32 len = 0;
        unsigned v = 0, p = 0;
        if (SUCCEEDED(devs[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &link, &len))) parse_ids(link, &v, &p);
        devs[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &len);
        printf("%u  %04x:%04x  %ls\n", i, v, p, name ? name : L"?");
        CoTaskMemFree(link);
        CoTaskMemFree(name);
        devs[i]->Release();
    }
    if (!n) printf("no cameras\n");
    CoTaskMemFree(devs);
    a->Release();
    return 0;
}

/* Windows' camera privacy switch, as desktop apps see it. Read from the registry: opens nothing. */
static int check_access(void) {
    char v[16];
    DWORD sz;
    const char *key = "Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\webcam";
    char nonpk[256];
    snprintf(nonpk, sizeof nonpk, "%s\\NonPackaged", key);
    sz = sizeof v;
    if (RegGetValueA(HKEY_LOCAL_MACHINE, key, "Value", RRF_RT_REG_SZ, NULL, v, &sz) == ERROR_SUCCESS && !strcmp(v, "Deny")) {
        printf("camera access: denied for this device (Settings > Privacy & security > Camera)\n");
        return 1;
    }
    sz = sizeof v;
    if (RegGetValueA(HKEY_CURRENT_USER, key, "Value", RRF_RT_REG_SZ, NULL, v, &sz) == ERROR_SUCCESS && !strcmp(v, "Deny")) {
        printf("camera access: denied (Settings > Privacy & security > Camera)\n");
        return 1;
    }
    sz = sizeof v;
    if (RegGetValueA(HKEY_CURRENT_USER, nonpk, "Value", RRF_RT_REG_SZ, NULL, v, &sz) == ERROR_SUCCESS && !strcmp(v, "Deny")) {
        printf("camera access: denied for desktop apps (Settings > Privacy & security > Camera > Let desktop apps access your camera)\n");
        return 1;
    }
    printf("camera access: allowed\n");
    return 0;
}

static int run(const char *pick, int grid, double grid_s) {
    IMFMediaSource *src = find_device(pick);
    if (!src) { fprintf(stderr, "kiyo-sharp: camera not found\n"); return 1; }
    IMFAttributes *ra = NULL;
    IMFSourceReader *rd = NULL;
    MFCreateAttributes(&ra, 1);
    ra->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    HRESULT hr = MFCreateSourceReaderFromMediaSource(src, ra, &rd);
    ra->Release();
    if (FAILED(hr)) {
        if (hr == E_ACCESSDENIED) fprintf(stderr, "kiyo-sharp: no camera access. Allow desktop apps in Settings > Privacy & security > Camera.\n");
        else fprintf(stderr, "kiyo-sharp: cannot open the camera (0x%08lx)\n", (unsigned long)hr);
        src->Shutdown();
        src->Release();
        return 1;
    }
    IMFMediaType *mt = NULL;
    MFCreateMediaType(&mt);
    mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    mt->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    hr = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, mt);
    mt->Release();
    UINT32 w = 0, h = 0;
    IMFMediaType *cur = NULL;
    if (SUCCEEDED(hr) && SUCCEEDED(rd->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur))) {
        MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &w, &h);
        cur->Release();
    }
    if (FAILED(hr) || !w || !h) { fprintf(stderr, "kiyo-sharp: cannot start a capture\n"); rd->Release(); src->Shutdown(); src->Release(); return 1; }

    int seen = 0, rc = 1;
    double best = -1, last = 0, start = now_ms(), stop = grid ? (grid_s > 0 ? start + grid_s * 1000 : 1e300) : start + 8000;
    while (now_ms() < stop) {
        DWORD flags = 0;
        IMFSample *s = NULL;
        hr = rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, NULL, &flags, NULL, &s);
        if (FAILED(hr)) {
            if (hr == E_ACCESSDENIED) fprintf(stderr, "kiyo-sharp: no camera access. Allow desktop apps in Settings > Privacy & security > Camera.\n");
            else fprintf(stderr, "kiyo-sharp: the camera stopped (0x%08lx)\n", (unsigned long)hr);
            break;
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
        if (!s) continue;
        IMFMediaBuffer *buf = NULL;
        IMF2DBuffer *b2 = NULL;
        BYTE *base = NULL;
        LONG pitch = 0;
        seen++;
        if (SUCCEEDED(s->ConvertToContiguousBuffer(&buf))) {
            int locked2d = SUCCEEDED(buf->QueryInterface(IID_PPV_ARGS(&b2))) && SUCCEEDED(b2->Lock2D(&base, &pitch));
            DWORD maxlen, len;
            if (!locked2d && SUCCEEDED(buf->Lock(&base, &maxlen, &len))) pitch = (LONG)w;
            if (base) {
                if (grid) {
                    double t = now_ms();
                    int z[9];
                    if (seen > 6 && t - last >= 500 && grid_of(base, (long)w, (long)h, (long)pitch, z)) {
                        last = t;
                        printf("%.0f %d %d %d %d %d %d %d %d %d\n", t, z[0], z[1], z[2], z[3], z[4], z[5], z[6], z[7], z[8]);
                        if (fflush(stdout) != 0 || ferror(stdout)) stop = 0; /* the reader went away: stop */
                    }
                } else if (seen > 6) {
                    double v = sharpness_of(base, (long)w, (long)h, (long)pitch);
                    if (v > best) best = v;
                }
                if (locked2d) b2->Unlock2D(); else buf->Unlock();
            }
            if (b2) b2->Release();
            buf->Release();
        }
        s->Release();
        if (!grid && seen >= 12) break;
    }
    rd->Release();
    src->Shutdown();
    src->Release();
    if (grid) rc = seen > 6 ? 0 : 1;
    else if (best < 0) fprintf(stderr, "kiyo-sharp: no frames from the camera\n");
    else { printf("%.1f\n", best); rc = 0; }
    return rc;
}

int main(int argc, char **argv) {
    const char *pick = argc > 1 ? argv[1] : NULL;
    int grid = 0;
    double grid_s = 0;
    if (pick && !strcmp(pick, "--check")) return check_access();
    if (pick && !strcmp(pick, "--grid")) {
        grid = 1;
        int a = 2;
        if (a < argc && !strchr(argv[a], ':') && strncmp(argv[a], "--", 2)) grid_s = atof(argv[a++]);
        if (a + 1 < argc && !strcmp(argv[a], "--roi")) {
            double r[4];
            if (sscanf(argv[a + 1], "%lf,%lf,%lf,%lf", &r[0], &r[1], &r[2], &r[3]) == 4 && r[0] >= 0 && r[1] >= 0 && r[2] <= 1 && r[3] <= 1 && r[0] < r[2] && r[1] < r[3])
                memcpy(roi, r, sizeof roi);
            else { fprintf(stderr, "kiyo-sharp: --roi takes left,top,right,bottom as fractions 0 to 1\n"); return 2; }
            a += 2;
        }
        pick = a < argc ? argv[a] : NULL;
    }
    if (FAILED(CoInitializeEx(NULL, COINIT_MULTITHREADED)) || FAILED(MFStartup(MF_VERSION))) { fprintf(stderr, "kiyo-sharp: cannot start Media Foundation\n"); return 1; }
    int rc = (pick && !strcmp(pick, "--list")) ? list_devices() : run(pick, grid, grid_s);
    MFShutdown();
    return rc;
}
