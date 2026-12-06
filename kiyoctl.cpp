/*
 * kiyoctl for Windows - control a Razer Kiyo (or any UVC webcam) from the command line.
 *
 * The Windows version of kiyoctl in Kiyo Studio for Mac: same command names, same output, same
 * exit codes, same profile format (a profile saved on one works on the other). In-box Windows APIs
 * only: DirectShow camera controls (IAMCameraControl, IAMVideoProcAmp) and Configuration Manager
 * device notifications. Changes no firmware. Works while another app is using the camera.
 *
 * Copyright (c) 2026 Mauricio Alonso Moya Tapia. MIT License, see LICENSE.
 */
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <dshow.h>
#include <ks.h>
#include <ksmedia.h>
#include <cfgmgr32.h>
#include <io.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "parse.h"

#pragma comment(lib, "strmiids.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "cfgmgr32.lib")

#define VERSION "0.5.0"
#define RAZER_VID 0x1532
#define KIYO_PID 0x0E03

/* Same request names as the Mac version, so the command code reads the same. */
enum { GET_CUR, GET_MIN, GET_MAX, GET_DEF };
enum { IF_CAMERA, IF_PROCAMP };
/* How a control maps onto DirectShow:
 *   K_VALUE   the property's value
 *   K_AUTO    the property's Auto flag, as 1 on / 0 off (UVC keeps these as separate controls)
 *   K_AEMODE  the exposure property's Auto flag, as the UVC mode: 1 manual, 8 auto
 *   K_EXPO    the exposure value: DirectShow uses log2 seconds, UVC 0.1 ms; converted both ways */
enum { K_VALUE, K_AUTO, K_AEMODE, K_EXPO };

typedef struct {
    const char *name;
    int iface, prop, kind, size;
    const char *help;
} Control;

/* Order matters for `load` and `reset`: each auto switch comes before the value it governs. */
static const Control CONTROLS[] = {
    {"auto-exposure-mode", IF_CAMERA, CameraControl_Exposure, K_AEMODE, 1, "1 manual, 2 auto, 4 shutter priority, 8 aperture priority"},
    {"auto-exposure-priority", IF_CAMERA, KSPROPERTY_CAMERACONTROL_AUTO_EXPOSURE_PRIORITY, K_VALUE, 1, "1 lets the camera drop frame rate in low light"},
    {"exposure-time-abs", IF_CAMERA, CameraControl_Exposure, K_EXPO, 4, "shutter time, units of 0.1 ms (needs auto-exposure-mode 1)"},
    {"auto-focus", IF_CAMERA, CameraControl_Focus, K_AUTO, 1, "1 on, 0 off"},
    {"focus-abs", IF_CAMERA, CameraControl_Focus, K_VALUE, 2, "focus position (needs auto-focus 0)"},
    {"zoom-abs", IF_CAMERA, CameraControl_Zoom, K_VALUE, 2, "zoom position"},
    {"auto-white-balance-temp", IF_PROCAMP, VideoProcAmp_WhiteBalance, K_AUTO, 1, "1 on, 0 off"},
    {"white-balance-temp", IF_PROCAMP, VideoProcAmp_WhiteBalance, K_VALUE, 2, "kelvin (needs auto-white-balance-temp 0)"},
    {"backlight-compensation", IF_PROCAMP, VideoProcAmp_BacklightCompensation, K_VALUE, 2, ""},
    {"brightness", IF_PROCAMP, VideoProcAmp_Brightness, K_VALUE, 2, ""},
    {"contrast", IF_PROCAMP, VideoProcAmp_Contrast, K_VALUE, 2, ""},
    {"gain", IF_PROCAMP, VideoProcAmp_Gain, K_VALUE, 2, ""},
    {"power-line-frequency", IF_PROCAMP, KSPROPERTY_VIDEOPROCAMP_POWERLINE_FREQUENCY, K_VALUE, 1, "0 off, 1 50 Hz, 2 60 Hz (stops light flicker)"},
    {"hue", IF_PROCAMP, VideoProcAmp_Hue, K_VALUE, 2, ""},
    {"saturation", IF_PROCAMP, VideoProcAmp_Saturation, K_VALUE, 2, ""},
    {"sharpness", IF_PROCAMP, VideoProcAmp_Sharpness, K_VALUE, 2, ""},
    {"gamma", IF_PROCAMP, VideoProcAmp_Gamma, K_VALUE, 2, ""},
};
#define NCONTROLS ((int)(sizeof(CONTROLS) / sizeof(CONTROLS[0])))
#define FLAG_AUTO 0x1   /* CameraControl_Flags_Auto == VideoProcAmp_Flags_Auto */
#define FLAG_MANUAL 0x2 /* CameraControl_Flags_Manual == VideoProcAmp_Flags_Manual */

typedef struct {
    IAMCameraControl *cc;
    IAMVideoProcAmp *pa;
    int vid, pid;
    char name[128];
} Camera;

/* ---------- finding cameras ---------- */

/* vid_XXXX&pid_YYYY out of a device path (parse.h, fuzzed in fuzz/). 0 when it is not a USB device. */
static int parse_ids(const wchar_t *path, int *vid, int *pid) { return kiyo_parse_ids(path, vid, pid); }

static int find_cameras(Camera *out, int max) {
    int n = 0;
    ICreateDevEnum *de = NULL;
    IEnumMoniker *em = NULL;
    if (FAILED(CoCreateInstance(CLSID_SystemDeviceEnum, NULL, CLSCTX_INPROC_SERVER, IID_ICreateDevEnum, (void **)&de))) return 0;
    if (de->CreateClassEnumerator(CLSID_VideoInputDeviceCategory, &em, 0) != S_OK) { de->Release(); return 0; }
    IMoniker *m;
    while (n < max && em->Next(1, &m, NULL) == S_OK) {
        IPropertyBag *bag = NULL;
        Camera c;
        memset(&c, 0, sizeof c);
        int usb = 0;
        if (SUCCEEDED(m->BindToStorage(NULL, NULL, IID_IPropertyBag, (void **)&bag))) {
            VARIANT v;
            VariantInit(&v);
            if (SUCCEEDED(bag->Read(L"DevicePath", &v, NULL)) && v.vt == VT_BSTR) usb = parse_ids(v.bstrVal, &c.vid, &c.pid);
            VariantClear(&v);
            if (SUCCEEDED(bag->Read(L"FriendlyName", &v, NULL)) && v.vt == VT_BSTR)
                WideCharToMultiByte(CP_UTF8, 0, v.bstrVal, -1, c.name, sizeof c.name, NULL, NULL);
            VariantClear(&v);
            bag->Release();
        }
        IBaseFilter *f = NULL;
        if (usb && SUCCEEDED(m->BindToObject(NULL, NULL, IID_IBaseFilter, (void **)&f))) {
            f->QueryInterface(IID_IAMCameraControl, (void **)&c.cc);
            f->QueryInterface(IID_IAMVideoProcAmp, (void **)&c.pa);
            f->Release(); /* the control interfaces keep the filter alive */
            if (c.cc || c.pa) out[n++] = c;
        }
        m->Release();
    }
    em->Release();
    de->Release();
    return n;
}

/* ---------- one control request ---------- */

static HRESULT ds_range(const Camera *cam, int iface, long prop, long *lo, long *hi, long *def, long *caps) {
    long step;
    if (iface == IF_CAMERA) return cam->cc ? cam->cc->GetRange(prop, lo, hi, &step, def, caps) : E_NOINTERFACE;
    return cam->pa ? cam->pa->GetRange(prop, lo, hi, &step, def, caps) : E_NOINTERFACE;
}
static HRESULT ds_get(const Camera *cam, int iface, long prop, long *v, long *flags) {
    if (iface == IF_CAMERA) return cam->cc ? cam->cc->Get(prop, v, flags) : E_NOINTERFACE;
    return cam->pa ? cam->pa->Get(prop, v, flags) : E_NOINTERFACE;
}
static HRESULT ds_set(const Camera *cam, int iface, long prop, long v, long flags) {
    if (iface == IF_CAMERA) return cam->cc ? cam->cc->Set(prop, v, flags) : E_NOINTERFACE;
    return cam->pa ? cam->pa->Set(prop, v, flags) : E_NOINTERFACE;
}

static long expo_to_uvc(long log2s) { return lround(10000.0 * pow(2.0, (double)log2s)); }
static long expo_from_uvc(long t) { return lround(log2((double)t / 10000.0)); }

/* GET_CUR/MIN/MAX/DEF read into *value; SET_CUR is uvc_set. 0 when the camera does not have it. */
static int uvc_request(const Camera *cam, const Control *c, int request, long *value) {
    long lo, hi, def, caps = 0, v, flags = 0;
    if (FAILED(ds_range(cam, c->iface, c->prop, &lo, &hi, &def, &caps))) return 0;
    switch (c->kind) {
    case K_AUTO:
        if (!(caps & FLAG_AUTO)) return 0; /* no auto mode: no auto switch */
        if (request == GET_MIN) { *value = 0; return 1; }
        if (request == GET_MAX) { *value = 1; return 1; }
        if (request == GET_DEF) { *value = 1; return 1; }
        if (FAILED(ds_get(cam, c->iface, c->prop, &v, &flags))) return 0;
        *value = (flags & FLAG_AUTO) ? 1 : 0;
        return 1;
    case K_AEMODE:
        if (!(caps & FLAG_AUTO)) return 0;
        if (request == GET_MIN || request == GET_MAX) return 0; /* a bitmap in UVC: no range */
        if (request == GET_DEF) { *value = 8; return 1; }
        if (FAILED(ds_get(cam, c->iface, c->prop, &v, &flags))) return 0;
        *value = (flags & FLAG_AUTO) ? 8 : 1;
        return 1;
    case K_EXPO:
        if (request == GET_MIN) { *value = expo_to_uvc(lo); return 1; }
        if (request == GET_MAX) { *value = expo_to_uvc(hi); return 1; }
        if (request == GET_DEF) { *value = expo_to_uvc(def); return 1; }
        if (FAILED(ds_get(cam, c->iface, c->prop, &v, &flags))) return 0;
        *value = expo_to_uvc(v);
        return 1;
    default:
        if (lo >= hi) return 0; /* a fixed range: the camera does not really have it */
        if (request == GET_MIN) { *value = lo; return 1; }
        if (request == GET_MAX) { *value = hi; return 1; }
        if (request == GET_DEF) { *value = def; return 1; }
        if (FAILED(ds_get(cam, c->iface, c->prop, &v, &flags))) return 0;
        *value = v;
        return 1;
    }
}

/* Write one control the way a UVC camera takes it: a value governed by an auto switch that is on
   is refused (DirectShow would quietly turn the auto mode off instead). */
static int uvc_set(const Camera *cam, const Control *c, long value) {
    long old = 0, flags = 0, lo, hi, def, caps = 0;
    if (FAILED(ds_range(cam, c->iface, c->prop, &lo, &hi, &def, &caps))) return 0;
    if (FAILED(ds_get(cam, c->iface, c->prop, &old, &flags))) return 0;
    switch (c->kind) {
    case K_AUTO:
        if (!(caps & FLAG_AUTO) || (value != 0 && value != 1)) return 0;
        return SUCCEEDED(ds_set(cam, c->iface, c->prop, old, value ? FLAG_AUTO : FLAG_MANUAL));
    case K_AEMODE:
        if (!(caps & FLAG_AUTO)) return 0;
        if (value == 1) return SUCCEEDED(ds_set(cam, c->iface, c->prop, old, FLAG_MANUAL));
        if (value == 2 || value == 4 || value == 8) return SUCCEEDED(ds_set(cam, c->iface, c->prop, old, FLAG_AUTO));
        return 0;
    case K_EXPO:
        if ((flags & FLAG_AUTO) || value <= 0) return 0;
        return SUCCEEDED(ds_set(cam, c->iface, c->prop, expo_from_uvc(value), FLAG_MANUAL));
    default:
        if ((caps & FLAG_AUTO) && (flags & FLAG_AUTO)) return 0;
        return SUCCEEDED(ds_set(cam, c->iface, c->prop, value, FLAG_MANUAL));
    }
}

static const Control *find_control(const char *name) {
    for (int i = 0; i < NCONTROLS; i++)
        if (!strcmp(CONTROLS[i].name, name)) return &CONTROLS[i];
    return NULL;
}

static int get(const Camera *cam, const char *name, int request, long *v) {
    const Control *c = find_control(name);
    return c && uvc_request(cam, c, request, v);
}

/* Set a control. Checks the range first, so a typo gets a clear message instead of a refusal. */
static int set(const Camera *cam, const char *name, long v, int quiet) {
    const Control *c = find_control(name);
    if (!c) { fprintf(stderr, "kiyoctl: unknown control '%s' (see: kiyoctl show)\n", name); return 0; }
    long lo, hi;
    if (c->size == 1 && (v < 0 || v > 255)) {
        fprintf(stderr, "kiyoctl: %s=%ld is out of range (0 to 255)\n", name, v);
        return 0;
    }
    if (c->size > 1 && uvc_request(cam, c, GET_MIN, &lo) && uvc_request(cam, c, GET_MAX, &hi) && lo < hi && (v < lo || v > hi)) {
        fprintf(stderr, "kiyoctl: %s=%ld is out of range (%ld to %ld)\n", name, v, lo, hi);
        return 0;
    }
    if (!uvc_set(cam, c, v)) {
        if (!quiet) fprintf(stderr, "kiyoctl: the camera refused %s=%ld%s%s\n", name, v, c->help[0] ? " - " : "", c->help);
        return 0;
    }
    return 1;
}

static void pause_ms(int ms) { Sleep((DWORD)ms); }

/* Milliseconds since 1970, the same clock kiyo-sharp prints. */
static double wall_ms(void) {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULONGLONG t = ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    return (double)(t / 10000ULL) - 11644473600000.0;
}

/* ---------- commands ---------- */

static int cmd_list(const Camera *cams, int n) {
    if (!n) { printf("No UVC camera found.\n"); return 1; }
    for (int i = 0; i < n; i++) printf("%d  %04x:%04x  %s\n", i, cams[i].vid, cams[i].pid, cams[i].name);
    return 0;
}

/* Print a string as a JSON string: quotes, backslashes and control bytes escaped. */
static void json_string(const char *s) {
    putchar('"');
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') printf("\\%c", ch);
        else if (ch < 0x20) printf("\\u%04x", ch);
        else putchar(ch);
    }
    putchar('"');
}

static int cmd_show(const Camera *cam, int json) {
    int first = 1;
    if (json) {
        printf("{\"camera\":");
        json_string(cam->name);
        printf(",\"vid\":\"%04x\",\"pid\":\"%04x\",\"controls\":{", cam->vid, cam->pid);
    }
    else printf("%s (%04x:%04x)\n%-26s %8s %8s %8s %8s\n", cam->name, cam->vid, cam->pid, "control", "value", "min", "max", "default");
    for (int i = 0; i < NCONTROLS; i++) {
        const Control *c = &CONTROLS[i];
        long cur, lo = 0, hi = 0, def = 0;
        if (!uvc_request(cam, c, GET_CUR, &cur)) continue; /* this camera does not have it */
        int has_range = uvc_request(cam, c, GET_MIN, &lo) & uvc_request(cam, c, GET_MAX, &hi);
        int has_def = uvc_request(cam, c, GET_DEF, &def);
        if (json) {
            printf("%s\"%s\":{\"value\":%ld", first ? "" : ",", c->name, cur);
            if (has_range) printf(",\"min\":%ld,\"max\":%ld", lo, hi);
            if (has_def) printf(",\"default\":%ld", def);
            printf("}");
        } else {
            printf("%-26s %8ld", c->name, cur);
            if (has_range) printf(" %8ld %8ld", lo, hi); else printf(" %8s %8s", "-", "-");
            if (has_def) printf(" %8ld", def); else printf(" %8s", "-");
            printf("%s%s\n", c->help[0] ? "   " : "", c->help);
        }
        first = 0;
    }
    if (json) printf("}}\n");
    return 0;
}

/*
 * Manual focus that lands where you ask. Measured on a Razer Kiyo: the focus motor does not keep an
 * absolute position, so every move is: home at the bottom, go to the top, then come down to the
 * target in small steps, always from above. Slow (about 8 s) but the same number gives the same picture.
 */
static int focus_to(const Camera *cam, long target, long lo, long hi) {
    long af = 1;
    if (!get(cam, "auto-focus", GET_CUR, &af) || af) { set(cam, "auto-focus", 0, 1); pause_ms(300); }
    if (!set(cam, "focus-abs", lo, 0)) return 0;
    pause_ms(2000);
    if (!set(cam, "focus-abs", hi, 0)) return 0;
    pause_ms(3000);
    for (long f = hi - 8; f > target; f -= 8) { set(cam, "focus-abs", f, 1); pause_ms(250); }
    if (!set(cam, "focus-abs", target, 0)) return 0;
    pause_ms(800);
    return 1;
}

static int focus_range(const Camera *cam, long *lo, long *hi) {
    if (get(cam, "focus-abs", GET_MIN, lo) && get(cam, "focus-abs", GET_MAX, hi) && *lo < *hi) return 1;
    fprintf(stderr, "kiyoctl: this camera has no focus control\n");
    return 0;
}

/* ---------- the Kiyo's floating lens (measured on the Mac; same lens, same numbers) ---------- */
#define KIYO_KICK 232
#define KIYO_STRAIGHT 197
#define KIYO_TILT_LO 178
#define KIYO_TILT_HI 195

static int is_kiyo(const Camera *cam) { return cam->vid == RAZER_VID; }
static int in_tilt(const Camera *cam, long f) { return is_kiyo(cam) && f >= KIYO_TILT_LO && f <= KIYO_TILT_HI; }

static void tilt_warning(long f) {
    fprintf(stderr, "kiyoctl: focus %ld is in the Kiyo's tilt zone (%d to %d): the lens tips and one side goes soft.\n"
                    "         Use %d or higher (kiyoctl straight), or below %d.\n", f, KIYO_TILT_LO, KIYO_TILT_HI, KIYO_TILT_HI + 1, KIYO_TILT_LO);
}

/* Re-seat: kick the lens far up, then bring it to f. */
static int seat(const Camera *cam, long f) {
    long af = 1;
    if (!get(cam, "auto-focus", GET_CUR, &af) || af) { set(cam, "auto-focus", 0, 1); pause_ms(300); }
    if (!set(cam, "focus-abs", KIYO_KICK, 0)) return 0;
    pause_ms(1300);
    return set(cam, "focus-abs", f, 0);
}

static int cmd_focus(const Camera *cam, const char *arg, int force) {
    if (!strcmp(arg, "auto")) return set(cam, "auto-focus", 1, 0) ? 0 : 1;
    char *e;
    long target = strtol(arg, &e, 10), lo, hi, cur;
    if (*e || e == arg) { fprintf(stderr, "kiyoctl: focus takes a number or 'auto'\n"); return 2; }
    if (!focus_range(cam, &lo, &hi)) return 1;
    if (target < lo || target > hi) { fprintf(stderr, "kiyoctl: focus must be %ld to %ld\n", lo, hi); return 2; }
    if (in_tilt(cam, target) && !force) { tilt_warning(target); fprintf(stderr, "         (add --force to move there anyway)\n"); return 2; }
    if (!focus_to(cam, target, lo, hi)) return 1;
    if (get(cam, "focus-abs", GET_CUR, &cur)) printf("focus %ld\n", cur);
    return 0;
}

/* ---------- autofocus by picture sharpness ---------- */

/* Run the scoring command; it must print one number, bigger = sharper. */
static double sharpness(const char *score_cmd) {
    double v = -1;
    FILE *p = _popen(score_cmd, "r");
    if (!p) return -1;
    if (fscanf(p, "%lf", &v) != 1) v = -1;
    return _pclose(p) == 0 ? v : -1;
}

static int home_then(const Camera *cam, long from, long lo, long hi) { return focus_to(cam, from, lo, hi); }

/* Step down from `from` to `to`, scoring each stop. Stops as soon as the picture falls off past the peak. */
static int sweep(const Camera *cam, const char *score_cmd, long from, long to, long step, int settle_ms, long *best_f, double *best) {
    for (long f = from; f >= to; f -= step) {
        if (!set(cam, "focus-abs", f, 0)) return 0;
        pause_ms(settle_ms);
        double s = sharpness(score_cmd);
        if (s < 0) { fprintf(stderr, "kiyoctl: the scoring command gave no number: %s\n", score_cmd); return 0; }
        printf("  focus %3ld  sharpness %.1f\n", f, s);
        fflush(stdout);
        if (s > *best) { *best = s; *best_f = f; }
        else if (*best > 0 && s < *best * 0.5 && f < *best_f) break;
    }
    return 1;
}

/* A coarse pass down from the top, a fine pass around the peak, then a homed move to the winner,
   checked by a last measurement. Auto focus stays off afterwards. */
static int cmd_autofocus(const Camera *cam, const char *score_cmd) {
    long lo, hi, best_f = -1, fine_f = -1;
    double best = -1, fine = -1;
    if (!focus_range(cam, &lo, &hi)) return 1;
    long coarse = (hi - lo) / 16 > 0 ? (hi - lo) / 16 : 1, step = coarse / 6 > 0 ? coarse / 6 : 1;
    printf("coarse pass\n");
    if (!home_then(cam, hi, lo, hi)) return 1;
    if (!sweep(cam, score_cmd, hi, lo, coarse, 800, &best_f, &best)) return 1;
    long top = best_f + coarse > hi ? hi : best_f + coarse, bottom = best_f - coarse < lo ? lo : best_f - coarse;
    printf("fine pass\n");
    if (!home_then(cam, top, lo, hi)) return 1;
    if (!sweep(cam, score_cmd, top, bottom, step, 700, &fine_f, &fine)) return 1;
    if (fine_f < 0 || fine < best * 0.8) { fine_f = best_f; fine = best; }
    double peak = fine > best ? fine : best, end = -1;
    for (int t = 0; t < 3; t++) {
        long f = fine_f + t * step > hi ? hi : fine_f + t * step;
        if (!focus_to(cam, f, lo, hi)) return 1;
        end = sharpness(score_cmd);
        if (end >= peak * 0.7) { printf("focus %ld  sharpness %.1f (peak seen %.1f)\n", f, end, peak); return 0; }
        printf("  landing at %ld gave %.1f, trying again\n", f, end);
        fflush(stdout);
    }
    fprintf(stderr, "kiyoctl: could not land on the sharp point (best seen %.1f at %ld, now %.1f)\n", peak, fine_f, end);
    return 1;
}

/* ---------- straight: re-seat the lens until the picture is evenly sharp ---------- */

static void profile_path(char *buf, size_t n, const char *arg) {
    const char *home = getenv("USERPROFILE");
    if (arg) snprintf(buf, n, "%s", arg);
    else snprintf(buf, n, "%s\\.kiyoctl", home ? home : ".");
}

/* kiyo-sharp.exe next to this program. */
static void sharp_path(char *out, size_t n) {
    char self[MAX_PATH], *slash;
    snprintf(out, n, "kiyo-sharp.exe");
    DWORD len = GetModuleFileNameA(NULL, self, sizeof self);
    if (len && len < sizeof self && (slash = strrchr(self, '\\'))) {
        strcpy(slash + 1, "kiyo-sharp.exe");
        if (GetFileAttributesA(self) != INVALID_FILE_ATTRIBUTES) snprintf(out, n, "%s", self);
    }
}

/* Start kiyo-sharp with its output on a pipe (no shell). */
static HANDLE grid_proc = NULL;
static FILE *grid_open(const char *cmdline) {
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE rd, wr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return NULL;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wr;
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    char cl[2048];
    snprintf(cl, sizeof cl, "%s", cmdline);
    BOOL ok = CreateProcessA(NULL, cl, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi);
    CloseHandle(wr);
    if (!ok) { CloseHandle(rd); return NULL; }
    CloseHandle(pi.hThread);
    grid_proc = pi.hProcess;
    int fd = _open_osfhandle((intptr_t)rd, _O_RDONLY | _O_TEXT);
    return fd < 0 ? NULL : _fdopen(fd, "r");
}
static void grid_close(FILE *p) {
    if (p) fclose(p);
    if (grid_proc) { TerminateProcess(grid_proc, 0); WaitForSingleObject(grid_proc, 5000); CloseHandle(grid_proc); }
    grid_proc = NULL;
}

/* Next grid line from kiyo-sharp taken at or after `after` (ms). 0 when the stream ended. */
static int grid_next(FILE *p, double after, int z[9]) {
    char line[256];
    while (fgets(line, sizeof line, p)) {
        double t;
        if (sscanf(line, "%lf %d %d %d %d %d %d %d %d %d", &t, &z[0], &z[1], &z[2], &z[3], &z[4], &z[5], &z[6], &z[7], &z[8]) == 10 && t >= after) return 1;
    }
    return 0;
}

static int cmp_int(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

/* Median of 3 frames per zone, so one noisy frame does not decide. */
static int grid_median(FILE *p, double after, int z[9]) {
    int f[3][9];
    for (int k = 0; k < 3; k++) if (!grid_next(p, k ? 0 : after, f[k])) return 0;
    for (int i = 0; i < 9; i++) { int v[3] = {f[0][i], f[1][i], f[2][i]}; qsort(v, 3, sizeof v[0], cmp_int); z[i] = v[1]; }
    return 1;
}

/* Zones with almost no edges: a flat, dark or covered picture there, which says nothing about the lens. */
#define KIYO_BLANK 5
static int blank_zones(const int z[9]) {
    int n = 0;
    for (int i = 0; i < 9; i++) if (z[i] < KIYO_BLANK) n++;
    return n;
}

/* Enough textured zones to judge the lens: at least 5, with some on both the left and the right column. */
static int judgeable(const int z[9]) {
    int l = z[0] >= KIYO_BLANK || z[3] >= KIYO_BLANK || z[6] >= KIYO_BLANK;
    int r = z[2] >= KIYO_BLANK || z[5] >= KIYO_BLANK || z[8] >= KIYO_BLANK;
    return 9 - blank_zones(z) >= 5 && l && r;
}

/* Even: over the textured zones, the softest is at least `floor` and at least 0.45 of the sharpest. */
static int grid_even(const int z[9], int floor, int *mn, int *mx) {
    *mn = 255; *mx = 0;
    for (int i = 0; i < 9; i++) {
        if (z[i] < KIYO_BLANK) continue;
        if (z[i] < *mn) *mn = z[i];
        if (z[i] > *mx) *mx = z[i];
    }
    return judgeable(z) && *mn >= floor && *mn >= 0.45 * *mx;
}

static const char *soft_side(const int z[9]) {
    double L = (z[0] + z[3] + z[6]) / 3.0, R = (z[2] + z[5] + z[8]) / 3.0, T = (z[0] + z[1] + z[2]) / 3.0, B = (z[6] + z[7] + z[8]) / 3.0;
    if ((L < R ? L : R) < 0.5 * (L > R ? L : R)) return L < R ? "left" : "right";
    if ((T < B ? T : B) < 0.5 * (T > B ? T : B)) return T < B ? "top" : "bottom";
    return "";
}

static void print_grid(const char *lead, const int z[9], int even, int mn, int mx) {
    printf("%sgrid %3d %3d %3d | %3d %3d %3d | %3d %3d %3d   min %d max %d  %s", lead, z[0], z[1], z[2], z[3], z[4], z[5], z[6], z[7], z[8], mn, mx,
           even ? "even" : "uneven");
    int b = blank_zones(z);
    const char *s = even || !judgeable(z) ? "" : soft_side(z);
    if (!judgeable(z)) printf(" (%d zones blank: screen off, flat or covered, cannot judge the lens)", b);
    else if (b) printf(" (%d blank zone%s left out)", b, b == 1 ? "" : "s");
    if (*s) printf(" (%s side soft)", s);
    printf("\n");
    fflush(stdout);
}

/* Replace (or add) `key=value` in the profile file. Keeps every other line. */
static int profile_put(const char *path, const char *key, const char *value) {
    char tmp[1100], line[256];
    size_t kl = strlen(key);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *in = fopen(path, "r"), *out = fopen(tmp, "w");
    if (!out) { if (in) fclose(in); return 0; }
    int done = 0;
    while (in && fgets(line, sizeof line, in)) {
        if (!strncmp(line, key, kl) && line[kl] == '=') { if (!done) fprintf(out, "%s=%s\n", key, value); done = 1; }
        else fputs(line, out);
    }
    if (!done) fprintf(out, "%s=%s\n", key, value);
    if (in) fclose(in);
    fclose(out);
    return MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING) != 0;
}

/* The straight-roi line of the profile: the part of the picture that should be sharp (the filmed screen). */
static int profile_roi(const char *path, char *roi, size_t n) {
    char line[256];
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    int got = 0;
    while (!got && fgets(line, sizeof line, f))
        if (!strncmp(line, "straight-roi=", 13)) { line[strcspn(line, "\r\n")] = 0; snprintf(roi, n, "%s", line + 13); got = 1; }
    fclose(f);
    return got;
}

/*
 * kiyoctl straight [n] [--check] [--hold s] [--min n] [--roi l,t,r,b] [--profile file] [--force]
 * Keeps one picture stream open the whole time, kicks the lens to 232, sets n (197 by default), and
 * measures a 3x3 sharpness grid. Uneven: kick again with the next value of 197 196 197 198 196 197.
 */
static int cmd_straight(const Camera *cam, int argc, char **argv) {
    long target = KIYO_STRAIGHT, lo = 0, hi = 0;
    int check = 0, force = 0, floor = 20;
    double hold = 0;
    char roi[64] = "", path[1024];
    profile_path(path, sizeof path, NULL);
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--check")) check = 1;
        else if (!strcmp(argv[i], "--force")) force = 1;
        else if (!strcmp(argv[i], "--hold") && i + 1 < argc) hold = atof(argv[++i]);
        else if (!strcmp(argv[i], "--min") && i + 1 < argc) floor = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--roi") && i + 1 < argc) snprintf(roi, sizeof roi, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--profile") && i + 1 < argc) snprintf(path, sizeof path, "%s", argv[++i]);
        else {
            char *e;
            target = strtol(argv[i], &e, 10);
            if (*e || e == argv[i]) { fprintf(stderr, "kiyoctl: straight takes a focus number and --check, --hold s, --min n, --roi l,t,r,b, --profile file, --force\n"); return 2; }
        }
    }
    for (const char *q = roi; *q; q++)
        if (!strchr("0123456789.,", *q)) { fprintf(stderr, "kiyoctl: --roi takes left,top,right,bottom as fractions, e.g. 0.2,0.17,0.79,0.78\n"); return 2; }
    int roi_given = roi[0] != 0;
    if (!roi_given) profile_roi(path, roi, sizeof roi);
    for (const char *q = roi; *q; q++) if (!strchr("0123456789.,", *q)) { roi[0] = 0; break; }
    if (!check) {
        if (!focus_range(cam, &lo, &hi)) return 1;
        if (target < lo || target > hi || KIYO_KICK > hi) { fprintf(stderr, "kiyoctl: focus must be %ld to %ld\n", lo, hi); return 2; }
        if (in_tilt(cam, target) && !force) { tilt_warning(target); fprintf(stderr, "         (add --force to try it anyway)\n"); return 2; }
        if (!is_kiyo(cam)) fprintf(stderr, "kiyoctl: straight is made for the Razer Kiyo's floating lens; trying it on this camera anyway\n");
    }

    char sh[MAX_PATH], cl[1400];
    sharp_path(sh, sizeof sh);
    double budget = check ? 12 : 70 + hold;
    if (roi[0]) snprintf(cl, sizeof cl, "\"%s\" --grid %.0f --roi %s %04x:%04x", sh, budget, roi, cam->vid, cam->pid);
    else snprintf(cl, sizeof cl, "\"%s\" --grid %.0f %04x:%04x", sh, budget, cam->vid, cam->pid);
    FILE *p = grid_open(cl);
    int z[9], mn, mx, even = 0;
    if (!p || !grid_median(p, 0, z)) {
        fprintf(stderr, "kiyoctl: no picture from the camera (kiyo-sharp needs camera access: kiyo-sharp --check)\n");
        grid_close(p);
        return 1;
    }
    even = grid_even(z, floor, &mn, &mx);
    print_grid(check ? "" : "before  ", z, even, mn, mx);
    if (check) {
        long f = -1;
        get(cam, "focus-abs", GET_CUR, &f);
        int blank = !judgeable(z);
        printf("lens %s (focus %ld%s)\n", even ? "straight" : blank ? "unknown, the picture is blank in places" : "crooked", f,
               in_tilt(cam, f) ? ", in the tilt zone" : "");
        grid_close(p);
        return even ? 0 : blank ? 3 : 1;
    }

    const long seq[6] = {0, -1, 0, +1, -1, 0};
    long landed = -1;
    for (int t = 0; t < 6 && landed < 0; t++) {
        long f = target + seq[t];
        if (f < lo || f > hi || in_tilt(cam, f)) f = target;
        printf("try %d: kick to %d, set %ld\n", t + 1, KIYO_KICK, f);
        fflush(stdout);
        if (!seat(cam, f)) { grid_close(p); return 1; }
        double moved = wall_ms() + 2000; /* let the lens settle */
        if (!grid_median(p, moved, z)) { fprintf(stderr, "kiyoctl: the picture stream stopped\n"); grid_close(p); return 1; }
        even = grid_even(z, floor, &mn, &mx);
        print_grid("        ", z, even, mn, mx);
        if (even) landed = f;
    }
    if (landed < 0 && !judgeable(z)) {
        printf("lens unknown after 6 tries: too much of the picture is blank. Aim the camera at a screen full of text and run it again.\n");
        grid_close(p);
        return 3;
    }
    if (landed < 0) {
        printf("lens crooked after 6 tries. Wait a minute and run it again (the lens lands partly at random).\n");
        grid_close(p);
        return 1;
    }
    char v[32];
    snprintf(v, sizeof v, "%ld", landed);
    int saved = !_access(path, 0) && profile_put(path, "focus-abs", v) && profile_put(path, "auto-focus", "0");
    if (saved && roi_given) profile_put(path, "straight-roi", roi);
    printf("lens straight at focus %ld%s%s\n", landed, saved ? ", saved to " : "", saved ? path : "");
    fflush(stdout);
    if (hold <= 0) { grid_close(p); return 0; }

    printf("holding %.0f s without touching the lens\n", hold);
    double start = wall_ms(), next = start + 10000;
    int frames = 0, blanks = 0, uneven = 0, run = 0, worst_run = 0, lowest = 255, zmin[9];
    for (int i = 0; i < 9; i++) zmin[i] = 255;
    while (wall_ms() - start < hold * 1000) {
        if (!grid_next(p, 0, z)) { fprintf(stderr, "kiyoctl: the picture stream stopped\n"); break; }
        int e = grid_even(z, floor, &mn, &mx);
        frames++;
        if (!judgeable(z)) { blanks++; continue; }
        if (!e) { uneven++; run++; if (run > worst_run) worst_run = run; } else run = 0;
        if (mn < lowest) lowest = mn;
        for (int i = 0; i < 9; i++) if (z[i] < zmin[i]) zmin[i] = z[i];
        if (wall_ms() >= next) { char lead[32]; snprintf(lead, sizeof lead, "  %3.0f s ", (wall_ms() - start) / 1000); print_grid(lead, z, e, mn, mx); next += 10000; }
    }
    double held = (wall_ms() - start) / 1000;
    int judged = frames - blanks;
    int ok = judged > 0 && worst_run < 6;
    printf("hold %.0f s: %d frames (%d blank, not judged), %d uneven, longest uneven run %d frames, lowest zone %d\n", held, frames, blanks, uneven, worst_run, lowest);
    printf("lowest per zone %d %d %d | %d %d %d | %d %d %d\n", zmin[0], zmin[1], zmin[2], zmin[3], zmin[4], zmin[5], zmin[6], zmin[7], zmin[8]);
    if (!judged) printf("lens unknown, the picture was blank the whole time\n");
    else printf("lens %s for %.0f s%s\n", ok ? "held straight" : "went crooked", held, blanks ? " (blank frames skipped)" : "");
    grid_close(p);
    return ok ? 0 : 1;
}

/* ---------- reset, preset, save, load ---------- */

static int cmd_reset(const Camera *cam) {
    int n = 0;
    for (int i = 0; i < NCONTROLS; i++) {
        long def;
        if (uvc_request(cam, &CONTROLS[i], GET_DEF, &def) && set(cam, CONTROLS[i].name, def, 1)) n++;
    }
    printf("reset %d controls to the camera's defaults\n", n);
    return 0;
}

static long settle(const Camera *cam, const char *name, int wait_ms, int *steady) {
    long v = 0, last = -1;
    int same = 0;
    *steady = 0;
    for (int t = 0; t < wait_ms; t += 200) {
        pause_ms(200);
        if (!get(cam, name, GET_CUR, &v)) return -1;
        same = (v == last) ? same + 1 : 0;
        last = v;
        if (same >= 3 && t >= 600) { *steady = 1; break; } /* four equal readings in a row */
    }
    return v;
}

static int cmd_autolock(const Camera *cam, int wb, int argc, char **argv) {
    int wait_ms = 2000, json = 0;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--wait") && i + 1 < argc) wait_ms = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--json")) json = 1;
        else { fprintf(stderr, "kiyoctl: unknown option '%s'\n", argv[i]); return 2; }
    }
    if (wait_ms < 200) wait_ms = 200;
    if (wait_ms > 10000) wait_ms = 10000;
    const char *mode = wb ? "auto-white-balance-temp" : "auto-exposure-mode";
    const char *val = wb ? "white-balance-temp" : "exposure-time-abs";
    long cur, before = 0;
    if (!get(cam, mode, GET_CUR, &cur) || !get(cam, val, GET_CUR, &before)) {
        fprintf(stderr, "kiyoctl: this camera has no %s\n", wb ? "white balance control" : "exposure control");
        return 1;
    }
    /* Auto on. Exposure: the camera's own auto mode (its default, else aperture priority 8, else auto 2). */
    long on = 1;
    if (!wb) {
        long def;
        on = get(cam, mode, GET_DEF, &def) && def != 1 ? def : 8;
        if (!set(cam, mode, on, 1) && !set(cam, mode, on = (on == 8 ? 2 : 8), 1)) {
            fprintf(stderr, "kiyoctl: the camera refused auto exposure\n");
            return 1;
        }
    } else if (!set(cam, mode, 1, 0)) return 1;
    int steady = 0;
    long v = settle(cam, val, wait_ms, &steady);
    long g = -1;
    if (!wb && !get(cam, "gain", GET_CUR, &g)) g = -1;
    /* Hold it: auto off, the metered value written back as the manual value. */
    int ok = set(cam, mode, wb ? 0 : 1, 0) && v >= 0 && set(cam, val, v, 0);
    if (ok && g >= 0) set(cam, "gain", g, 1);
    if (json) {
        printf("{\"locked\":%s,\"control\":\"%s\",\"before\":%ld,\"value\":%ld,\"steady\":%s", ok ? "true" : "false",
               val, before, v, steady ? "true" : "false");
        if (g >= 0) printf(",\"gain\":%ld", g);
        printf("}\n");
    } else if (ok) {
        if (wb) printf("white balance locked at %ld K%s\n", v, steady ? "" : " (still moving: is an app filming?)");
        else printf("exposure locked at %ld (%.1f ms)%s%s\n", v, v / 10.0, g >= 0 ? ", gain held" : "",
                    steady ? "" : " (still moving: is an app filming?)");
        printf("undo: kiyoctl set %s %ld\n", mode, wb ? 1L : on);
    }
    return ok ? 0 : 1;
}

static int cmd_preset(const Camera *cam, const char *name) {
    if (!strcmp(name, "screen")) {
        long e = 3, lo, hi;
        if (get(cam, "exposure-time-abs", GET_MIN, &lo) && get(cam, "exposure-time-abs", GET_MAX, &hi) && lo < hi) {
            if (e < lo) e = lo;
            if (e > hi) e = hi;
        }
        int ok = set(cam, "auto-exposure-mode", 1, 0) && set(cam, "exposure-time-abs", e, 0);
        set(cam, "auto-focus", 0, 1);
        if (ok) printf("screen preset on: manual exposure %ld, auto focus off. Now run: kiyoctl autofocus\n", e);
        return ok ? 0 : 1;
    }
    if (!strcmp(name, "default")) return cmd_reset(cam);
    fprintf(stderr, "kiyoctl: presets are: screen, default\n");
    return 2;
}

static int cmd_save(const Camera *cam, const char *arg) {
    char path[1024];
    profile_path(path, sizeof path, arg);
    char keep[4096] = "", line[256]; /* `straight` and zoom preset lines survive a save */
    FILE *old = fopen(path, "r");
    while (old && fgets(line, sizeof line, old))
        if ((!strncmp(line, "straight-", 9) || !strncmp(line, "zoom-preset-", 12)) && strlen(keep) + strlen(line) < sizeof keep) strcat(keep, line);
    if (old) fclose(old);
    FILE *f = fopen(path, "w");
    if (!f) { perror(path); return 1; }
    fprintf(f, "# kiyoctl profile for %s (%04x:%04x)\n", cam->name, cam->vid, cam->pid);
    int n = 0;
    for (int i = 0; i < NCONTROLS; i++) {
        long v;
        if (!uvc_request(cam, &CONTROLS[i], GET_CUR, &v)) continue;
        if (!strcmp(CONTROLS[i].name, "focus-abs") && in_tilt(cam, v)) {
            fprintf(stderr, "kiyoctl: focus %ld is in the tilt zone, saving %d instead\n", v, KIYO_STRAIGHT);
            v = KIYO_STRAIGHT;
        }
        fprintf(f, "%s=%ld\n", CONTROLS[i].name, v);
        n++;
    }
    fputs(keep, f);
    fclose(f);
    printf("saved %d controls to %s\n", n, path);
    return 0;
}

/* A webcam forgets its settings when it is unplugged. `load` puts them back. */
static int cmd_load(const Camera *cam, const char *arg) {
    char path[1024], line[256];
    profile_path(path, sizeof path, arg);
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); return 1; }
    int n = 0, skipped = 0;
    long focus = -1;
    while (fgets(line, sizeof line, f)) {
        char *key;
        long v;
        if (!kiyo_profile_line(line, &key, &v)) continue; /* parse.h, fuzzed in fuzz/ */
        if (!strncmp(key, "straight-", 9) || !strncmp(key, "zoom-preset-", 12)) continue; /* not camera controls */
        if (!strcmp(key, "pan-tilt")) { skipped++; continue; } /* not in the Windows version yet */
        if (!find_control(key)) { skipped++; continue; }
        if (!strcmp(key, "focus-abs")) { focus = v; continue; } /* done last, with the slack-free move */
        if (set(cam, key, v, 1)) n++; else skipped++;       /* a value governed by an auto switch is refused: fine */
    }
    fclose(f);
    long af = 1, flo, fhi;
    if (focus >= 0 && get(cam, "auto-focus", GET_CUR, &af) && af == 0 && get(cam, "focus-abs", GET_MIN, &flo) && get(cam, "focus-abs", GET_MAX, &fhi)) {
        if (in_tilt(cam, focus)) { fprintf(stderr, "kiyoctl: saved focus %ld is in the tilt zone, using %d\n", focus, KIYO_STRAIGHT); focus = KIYO_STRAIGHT; }
        int moved = is_kiyo(cam) ? seat(cam, focus) : focus_to(cam, focus, flo, fhi);
        if (focus >= flo && focus <= fhi && moved) n++; else skipped++;
    }
    printf("loaded %d controls from %s (%d skipped)\n", n, path, skipped);
    return n ? 0 : 1;
}

/* ---------- watch: put the settings back whenever the camera is plugged in ---------- */

static struct { int vid, pid; char file[1024]; volatile LONG busy; ULONGLONG last; } W;

/* Run `kiyoctl -d vid:pid load file` as a fresh process, a few times: a camera that was just
   plugged in can refuse the first requests. */
static DWORD WINAPI reload(LPVOID unused) {
    (void)unused;
    char self[MAX_PATH], cl[2400];
    if (!GetModuleFileNameA(NULL, self, sizeof self) || _access(W.file, 4) != 0) { InterlockedExchange(&W.busy, 0); return 0; }
    snprintf(cl, sizeof cl, "\"%s\" -d %04x:%04x load \"%s\"", self, W.vid, W.pid, W.file);
    for (int attempt = 0; attempt < 4; attempt++) {
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        memset(&si, 0, sizeof si);
        si.cb = sizeof si;
        char buf[2400];
        snprintf(buf, sizeof buf, "%s", cl);
        if (CreateProcessA(self, buf, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            DWORD code = 1;
            WaitForSingleObject(pi.hProcess, INFINITE);
            GetExitCodeProcess(pi.hProcess, &code);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
            if (code == 0) break;
        }
        Sleep(2000);
    }
    InterlockedExchange(&W.busy, 0);
    return 0;
}

static DWORD WINAPI arrived(LPVOID unused) {
    (void)unused;
    Sleep(2500); /* the camera needs a moment before it takes control requests */
    printf("camera %04x:%04x plugged in, loading settings\n", W.vid, W.pid);
    fflush(stdout);
    return reload(NULL);
}

static DWORD CALLBACK on_device(HCMNOTIFICATION h, PVOID ctx, CM_NOTIFY_ACTION action, PCM_NOTIFY_EVENT_DATA data, DWORD size) {
    (void)h; (void)ctx; (void)size;
    int v = 0, p = 0;
    if (action != CM_NOTIFY_ACTION_DEVICEINTERFACEARRIVAL || !parse_ids(data->u.DeviceInterface.SymbolicLink, &v, &p)) return ERROR_SUCCESS;
    if (v != W.vid || p != W.pid) return ERROR_SUCCESS;
    /* One plug-in can announce several interfaces: act once. */
    if (InterlockedCompareExchange(&W.busy, 1, 0) != 0) return ERROR_SUCCESS;
    HANDLE t = CreateThread(NULL, 0, arrived, NULL, 0, NULL);
    if (t) CloseHandle(t); else InterlockedExchange(&W.busy, 0);
    return ERROR_SUCCESS;
}

static int cmd_watch(int vid, int pid, const char *file, int present) {
    W.vid = vid; W.pid = pid;
    profile_path(W.file, sizeof W.file, file);
    if (_access(W.file, 4) != 0) fprintf(stderr, "kiyoctl: no saved settings at %s yet (run: kiyoctl save). Watching anyway.\n", W.file);
    CM_NOTIFY_FILTER filter;
    memset(&filter, 0, sizeof filter);
    filter.cbSize = sizeof filter;
    filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE;
    filter.u.DeviceInterface.ClassGuid = KSCATEGORY_VIDEO_CAMERA;
    HCMNOTIFICATION note = NULL;
    if (CM_Register_Notification(&filter, NULL, on_device, &note) != CR_SUCCESS) {
        fprintf(stderr, "kiyoctl: cannot watch USB\n");
        return 1;
    }
    printf("watching for camera %04x:%04x, settings from %s (Ctrl-C to stop)\n", vid, pid, W.file);
    if (present) printf("camera is plugged in, loading settings\n");
    fflush(stdout);
    if (present && InterlockedCompareExchange(&W.busy, 1, 0) == 0) reload(NULL);
    for (;;) Sleep(INFINITE);
}

/* ---------- main ---------- */

/* ---------- lens: info, models, fov, pan/tilt, zoom presets ---------- */

enum { RAZER_NONE = 0, RAZER_ULTRA = 1, RAZER_PRO = 2 };
typedef struct { int pid; const char *name, *video; int razer; } Model;
static const Model MODELS[] = {
    {0x0E03, "Razer Kiyo", "1080p30, USB 2", RAZER_NONE},
    {0x0E05, "Razer Kiyo Pro", "1080p60, USB 3", RAZER_PRO},
    {0x0E08, "Razer Kiyo Pro Ultra", "4K30, USB 3", RAZER_ULTRA},
    {0x0E0A, "Razer Kiyo V2 Pro", "USB 3", 0},
    {0x0E0C, "Razer Kiyo V2 X", "1080p, USB 2", 0},
};
#define NMODELS ((int)(sizeof(MODELS) / sizeof(MODELS[0])))
static const Model *model_of(const Camera *cam) {
    if (cam->vid != RAZER_VID) return NULL;
    for (int i = 0; i < NMODELS; i++) if (MODELS[i].pid == cam->pid) return &MODELS[i];
    return NULL;
}
#define KPI 3.14159265358979323846
#define FULL_FOV_DEG (2 * atan(2 * tan(22 * KPI / 180)) * 180 / KPI)
static double fov_deg(long zoom) { return 2 * atan(tan(FULL_FOV_DEG / 2 * KPI / 180) * 100.0 / (zoom > 0 ? zoom : 100)) * 180 / KPI; }

/* Pan/tilt through DirectShow: CameraControl_Pan and _Tilt, in degrees (the Mac shows UVC arc seconds). */
static int pantilt_get(const Camera *cam, long *pan, long *tilt) {
    long f;
    return SUCCEEDED(ds_get(cam, IF_CAMERA, CameraControl_Pan, pan, &f)) && SUCCEEDED(ds_get(cam, IF_CAMERA, CameraControl_Tilt, tilt, &f));
}
static int pantilt_set(const Camera *cam, long pan, long tilt) {
    return SUCCEEDED(ds_set(cam, IF_CAMERA, CameraControl_Pan, pan, FLAG_MANUAL)) && SUCCEEDED(ds_set(cam, IF_CAMERA, CameraControl_Tilt, tilt, FLAG_MANUAL));
}

static int cmd_models(void) {
    printf("%-6s %-22s %-16s %s\n", "pid", "model", "video", "razer settings");
    for (int i = 0; i < NMODELS; i++)
        printf("%04x   %-22s %-16s %s\n", MODELS[i].pid, MODELS[i].name, MODELS[i].video,
               MODELS[i].razer == RAZER_PRO ? "lens: fov, hdr, af (Mac only for now)" : MODELS[i].razer ? "picture: iso, ev, ... (Mac only for now)" : "no");
    return 0;
}

static int cmd_info(const Camera *cam) {
    const Model *m = model_of(cam);
    long lo, hi, p, t;
    printf("camera     %s (%04x:%04x)\n", cam->name, cam->vid, cam->pid);
    printf("model      %s%s%s\n", m ? m->name : "not a known Razer model", m ? ", " : "", m ? m->video : "");
    if (get(cam, "zoom-abs", GET_MIN, &lo) && get(cam, "zoom-abs", GET_MAX, &hi))
        printf("zoom       %ld to %ld (about %.0f to %.0f degrees wide)\n", lo, hi, fov_deg(lo), fov_deg(hi));
    else printf("zoom       no\n");
    printf("pan/tilt   %s\n", pantilt_get(cam, &p, &t) ? "yes" : "no");
    printf("razer      %s\n", m && m->razer ? "has Razer-only settings: kiyoctl razer is Mac only for now" : "no");
    return 0;
}

static int cmd_pantilt(const Camera *cam, const char *x, const char *y) {
    long pan, tilt, lp, hp, lt, ht, d, c;
    if (!pantilt_get(cam, &pan, &tilt)) { fprintf(stderr, "kiyoctl: this camera has no pan/tilt\n"); return 1; }
    if (!x) {
        printf("pan %ld tilt %ld", pan, tilt);
        if (SUCCEEDED(ds_range(cam, IF_CAMERA, CameraControl_Pan, &lp, &hp, &d, &c)) && SUCCEEDED(ds_range(cam, IF_CAMERA, CameraControl_Tilt, &lt, &ht, &d, &c)))
            printf("  (pan %ld to %ld, tilt %ld to %ld; degrees; zoom in first to have room)", lp, hp, lt, ht);
        printf("\n");
        return 0;
    }
    if (!strcmp(x, "center")) pan = tilt = 0;
    else {
        char *e1, *e2 = NULL;
        pan = strtol(x, &e1, 10);
        tilt = y ? strtol(y, &e2, 10) : 0;
        if (*e1 || e1 == x || !y || *e2 || e2 == y) { fprintf(stderr, "kiyoctl: pantilt <pan> <tilt> | center\n"); return 2; }
    }
    if (!pantilt_set(cam, pan, tilt)) { fprintf(stderr, "kiyoctl: the camera refused pan/tilt\n"); return 1; }
    pantilt_get(cam, &pan, &tilt);
    printf("pan %ld tilt %ld\n", pan, tilt);
    return 0;
}

static int cmd_fov(const Camera *cam, const char *x) {
    static const struct { const char *name; long zoom; } F[] = {{"wide", 100}, {"medium", 140}, {"narrow", 200}};
    long z, lo, hi;
    if (!get(cam, "zoom-abs", GET_CUR, &z)) { fprintf(stderr, "kiyoctl: this camera has no zoom\n"); return 1; }
    if (!x) { printf("zoom %ld, about %.0f degrees wide\n", z, fov_deg(z)); return 0; }
    for (int i = 0; i < 3; i++) {
        if (strcmp(x, F[i].name)) continue;
        long want = F[i].zoom;
        if (get(cam, "zoom-abs", GET_MIN, &lo) && get(cam, "zoom-abs", GET_MAX, &hi) && lo < hi) {
            if (want < lo) want = lo;
            if (want > hi) want = hi;
        }
        if (!set(cam, "zoom-abs", want, 0)) return 1;
        printf("%s: zoom %ld, about %.0f degrees wide%s\n", x, want, fov_deg(want), want != F[i].zoom ? " (as far as this camera goes)" : "");
        return 0;
    }
    fprintf(stderr, "kiyoctl: fov wide | medium | narrow\n");
    return 2;
}

static int cmd_zoom_preset(const Camera *cam, int argc, char **argv) {
    char path[1024], line[256], key[32];
    const char *file = NULL;
    for (int i = 0; i + 1 < argc; i++) if (!strcmp(argv[i], "--profile")) file = argv[i + 1];
    profile_path(path, sizeof path, file);
    int slot = argc > 0 ? atoi(argv[0]) : 0;
    if (argc > 0 && !strcmp(argv[0], "list")) {
        FILE *f = fopen(path, "r");
        int any = 0;
        while (f && fgets(line, sizeof line, f))
            if (!strncmp(line, "zoom-preset-", 12)) { fputs(line + 12, stdout); any = 1; }
        if (f) fclose(f);
        if (!any) printf("no zoom presets in %s yet (kiyoctl zoom-preset <1-5> save)\n", path);
        return 0;
    }
    if (slot < 1 || slot > 5) { fprintf(stderr, "kiyoctl: zoom-preset <1-5> [save] | list\n"); return 2; }
    snprintf(key, sizeof key, "zoom-preset-%d", slot);
    long z = 0, pan = 0, tilt = 0;
    if (argc > 1 && !strcmp(argv[1], "save")) {
        char val[96];
        if (!get(cam, "zoom-abs", GET_CUR, &z)) { fprintf(stderr, "kiyoctl: this camera has no zoom\n"); return 1; }
        pantilt_get(cam, &pan, &tilt);
        snprintf(val, sizeof val, "%ld,%ld,%ld", z, pan, tilt);
        if (!profile_put(path, key, val)) { perror(path); return 1; }
        printf("zoom preset %d = zoom %ld, pan %ld, tilt %ld (in %s)\n", slot, z, pan, tilt, path);
        return 0;
    }
    FILE *f = fopen(path, "r");
    int got = 0;
    size_t kl = strlen(key);
    while (f && !got && fgets(line, sizeof line, f))
        if (!strncmp(line, key, kl) && line[kl] == '=') got = sscanf(line + kl + 1, "%ld,%ld,%ld", &z, &pan, &tilt) >= 1;
    if (f) fclose(f);
    if (!got) { fprintf(stderr, "kiyoctl: no zoom preset %d in %s (save one: kiyoctl zoom-preset %d save)\n", slot, path, slot); return 1; }
    if (!set(cam, "zoom-abs", z, 0)) return 1;
    pantilt_set(cam, pan, tilt); /* a camera without pan/tilt still gets the zoom */
    printf("zoom preset %d: zoom %ld, pan %ld, tilt %ld\n", slot, z, pan, tilt);
    return 0;
}

static void usage(void) {
    printf(
        "kiyoctl %s - control a Razer Kiyo (or any UVC webcam) on Windows\n\n"
        "  kiyoctl list                 cameras that are plugged in\n"
        "  kiyoctl show [--json]        every control: value, range, default\n"
        "  kiyoctl get <control>        print one value\n"
        "  kiyoctl set <control> <n>    change one value ('default' puts it back)\n"
        "  kiyoctl focus <n|auto>       manual focus that lands exactly, or auto focus on\n"
        "  kiyoctl autofocus [--score \"cmd\"]  find the sharpest focus by measuring the picture\n"
        "  kiyoctl straight [n]         Kiyo: kick the lens to 232, set n (197), check the 3x3 sharpness\n"
        "                               grid is even, retry up to 6 times, save n to the profile\n"
        "      --check                  only measure: say if the lens sits straight or crooked\n"
        "      --hold <s>               then watch for s seconds and report how it held\n"
        "      --roi l,t,r,b            measure only this part of the picture (fractions), e.g. the\n"
        "                               filmed screen; saved in the profile as straight-roi\n"
        "      --min <n>                softest zone must be at least n (default 20)\n"
        "  kiyoctl autoexpose [--wait ms]  one-shot exposure: meter once, then hold it (no pumping)\n"
        "  kiyoctl autowb [--wait ms]   one-shot white balance: meter once, then hold the colour\n"
        "  kiyoctl preset screen        filming a monitor: short manual exposure, no glow\n"
        "  kiyoctl preset default       everything back to the camera's defaults\n"
        "  kiyoctl save [file]          write the current settings (default %%USERPROFILE%%\\.kiyoctl)\n"
        "  kiyoctl load [file]          put saved settings back, e.g. after a replug\n"
        "  kiyoctl watch [file]         stay running and load them every time the camera is plugged in\n"
        "  kiyoctl info                 model, zoom range (degrees wide), pan/tilt\n"
        "  kiyoctl models               the Razer Kiyo models kiyoctl knows\n"
        "  kiyoctl fov [wide|medium|narrow]  field of view through zoom\n"
        "  kiyoctl pantilt [<pan> <tilt> | center]  move the digital pan/tilt (degrees)\n"
        "  kiyoctl zoom-preset <1-5> [save] | list  keep and recall zoom + pan/tilt\n\n"
        "  -d <n | vid:pid>             pick a camera (default: a Razer Kiyo, else the first)\n\n"
        "Works while another app is using the camera. Changes no firmware.\n"
        "Not in the Windows version yet: razer, guard, privacy, allow, verify\n"
        "(see docs/PARITY.md).\n", VERSION);
}

int main(int argc, char **argv) {
    const char *pick = NULL;
    int a = 1;
    if (a + 1 < argc && !strcmp(argv[a], "-d")) { pick = argv[a + 1]; a += 2; }
    const char *cmd = a < argc ? argv[a++] : "help";
    if (!strcmp(cmd, "help") || !strcmp(cmd, "-h") || !strcmp(cmd, "--help")) { usage(); return 0; }
    if (!strcmp(cmd, "version") || !strcmp(cmd, "--version")) { printf("%s\n", VERSION); return 0; }
    const char *later[] = {"razer", "guard", "privacy", "allow", "verify"};
    for (size_t i = 0; i < sizeof later / sizeof later[0]; i++)
        if (!strcmp(cmd, later[i])) { fprintf(stderr, "kiyoctl: '%s' is not in the Windows version yet (see docs/PARITY.md)\n", cmd); return 2; }

    if (!strcmp(cmd, "models")) return cmd_models();
    if (FAILED(CoInitializeEx(NULL, COINIT_MULTITHREADED))) { fprintf(stderr, "kiyoctl: cannot start COM\n"); return 1; }
    Camera cams[16];
    int n = find_cameras(cams, 16);
    if (!strcmp(cmd, "list")) return cmd_list(cams, n);
    if (!strcmp(cmd, "watch")) { /* works with the camera unplugged too */
        unsigned v = RAZER_VID, p = KIYO_PID;
        if (pick && strchr(pick, ':')) sscanf(pick, "%x:%x", &v, &p);
        else if (pick && atoi(pick) >= 0 && atoi(pick) < n) { v = (unsigned)cams[atoi(pick)].vid; p = (unsigned)cams[atoi(pick)].pid; }
        int present = 0;
        for (int i = 0; i < n; i++) if (cams[i].vid == (int)v && cams[i].pid == (int)p) present = 1;
        return cmd_watch((int)v, (int)p, a < argc ? argv[a] : NULL, present);
    }
    if (!n) { fprintf(stderr, "kiyoctl: no UVC camera found. Is it plugged in?\n"); return 1; }

    const Camera *cam = NULL;
    if (pick && strchr(pick, ':')) {
        unsigned v = 0, p = 0;
        sscanf(pick, "%x:%x", &v, &p);
        for (int i = 0; i < n && !cam; i++) if (cams[i].vid == (int)v && cams[i].pid == (int)p) cam = &cams[i];
    } else if (pick) {
        int i = atoi(pick);
        if (i >= 0 && i < n) cam = &cams[i];
    } else {
        for (int i = 0; i < n && !cam; i++) if (cams[i].vid == RAZER_VID && cams[i].pid == KIYO_PID) cam = &cams[i];
        if (!cam) cam = &cams[0];
    }
    if (!cam) { fprintf(stderr, "kiyoctl: no camera matches -d %s (see: kiyoctl list)\n", pick); return 1; }

    const char *x = a < argc ? argv[a] : NULL, *y = a + 1 < argc ? argv[a + 1] : NULL;
    if (!strcmp(cmd, "show")) return cmd_show(cam, x && !strcmp(x, "--json"));
    if (!strcmp(cmd, "save")) return cmd_save(cam, x);
    if (!strcmp(cmd, "load")) return cmd_load(cam, x);
    if (!strcmp(cmd, "focus") && x) return cmd_focus(cam, x, y && !strcmp(y, "--force"));
    if (!strcmp(cmd, "straight")) return cmd_straight(cam, argc - a, argv + a);
    if (!strcmp(cmd, "autofocus")) {
        char sh[MAX_PATH], def[MAX_PATH + 64];
        sharp_path(sh, sizeof sh);
        /* cmd.exe drops the outer quotes, so the quoted path survives */
        snprintf(def, sizeof def, "\"\"%s\" %04x:%04x\"", sh, cam->vid, cam->pid);
        return cmd_autofocus(cam, x && !strcmp(x, "--score") && y ? y : def);
    }
    if (!strcmp(cmd, "autoexpose")) return cmd_autolock(cam, 0, argc - a, argv + a);
    if (!strcmp(cmd, "autowb")) return cmd_autolock(cam, 1, argc - a, argv + a);
    if (!strcmp(cmd, "preset") && x) return cmd_preset(cam, x);
    if (!strcmp(cmd, "info")) return cmd_info(cam);
    if (!strcmp(cmd, "pantilt")) return cmd_pantilt(cam, x, y);
    if (!strcmp(cmd, "fov")) return cmd_fov(cam, x);
    if (!strcmp(cmd, "zoom-preset")) return cmd_zoom_preset(cam, argc - a, argv + a);
    if (!strcmp(cmd, "get") && x) {
        long v;
        if (!find_control(x)) { fprintf(stderr, "kiyoctl: unknown control '%s' (see: kiyoctl show)\n", x); return 2; }
        if (!get(cam, x, GET_CUR, &v)) { fprintf(stderr, "kiyoctl: this camera has no %s\n", x); return 1; }
        printf("%ld\n", v);
        return 0;
    }
    if (!strcmp(cmd, "set") && x && y) {
        long v;
        char *e;
        if (!strcmp(y, "default")) {
            if (!get(cam, x, GET_DEF, &v)) { fprintf(stderr, "kiyoctl: no default for %s\n", x); return 1; }
        } else {
            v = strtol(y, &e, 10);
            if (*e || e == y) { fprintf(stderr, "kiyoctl: '%s' is not a number\n", y); return 2; }
            if (!strcmp(x, "focus-abs") && in_tilt(cam, v)) tilt_warning(v);
        }
        return set(cam, x, v, 0) ? 0 : 1;
    }
    usage();
    return 2;
}
