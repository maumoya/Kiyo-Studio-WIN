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
#include <ksproxy.h>
#include <vidcap.h>
#include <bcrypt.h>
#include <softpub.h>
#include <wintrust.h>
#include <shellapi.h>
#include <time.h>
#include <ctype.h>
#include <cfgmgr32.h>
#include <io.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "parse.h"
#include "gamer.h"

#pragma comment(lib, "strmiids.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "cfgmgr32.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "wintrust.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")

#include "version.h"
#define VERSION KIYOCTL_VER_STR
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
    IKsControl *ks;   /* the Razer settings unit (an extension unit), when the camera has one */
    ULONG xu_node;
    int has_xu;
    int vid, pid;
    char name[128];
} Camera;

/* The Razer extension unit's GUID (d09ee423-7811-314f-ae52-d2fb8a8d3b48 as USB bytes). Windows' UVC driver shows
   it as a topology node of that type; its controls are KS properties of the same set. */
static const GUID RAZER_XU = {0x23e49ed0, 0x7811, 0x4f31, {0xae, 0x52, 0xd2, 0xfb, 0x8a, 0x8d, 0x3b, 0x48}};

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
            IKsTopologyInfo *topo = NULL;
            if (SUCCEEDED(f->QueryInterface(__uuidof(IKsTopologyInfo), (void **)&topo))) {
                DWORD nn = 0;
                topo->get_NumNodes(&nn);
                for (DWORD i = 0; i < nn && !c.has_xu; i++) {
                    GUID t;
                    if (SUCCEEDED(topo->get_NodeType(i, &t)) && IsEqualGUID(t, RAZER_XU) &&
                        SUCCEEDED(f->QueryInterface(__uuidof(IKsControl), (void **)&c.ks))) { c.xu_node = i; c.has_xu = 1; }
                }
                topo->Release();
            }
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
static int sweep(const Camera *cam, const char *score_cmd, long from, long to, long step, int settle_ms, long *best_f, double *best, double *low) {
    for (long f = from; f >= to; f -= step) {
        if (!set(cam, "focus-abs", f, 0)) return 0;
        pause_ms(settle_ms);
        double s = sharpness(score_cmd);
        if (s < 0) { fprintf(stderr, "kiyoctl: the scoring command gave no number: %s\n", score_cmd); return 0; }
        printf("  focus %3ld  sharpness %.1f\n", f, s);
        fflush(stdout);
        if (low && (*low < 0 || s < *low)) *low = s;
        if (s > *best) { *best = s; *best_f = f; }
        else if (*best > 0 && s < *best * 0.5 && f < *best_f) break;
    }
    return 1;
}

/* Wait after each focus move before scoring. kiyo-sharp already drops its first 6 frames. */
#ifndef AF_SETTLE_MS
#define AF_SETTLE_MS 500
#endif

/* A real subject gives a sharp peak: measured 36x to 43x over the softest stop on a lit screen (Mac,
   same Kiyo), 2.6x on a dark one. Below this there is nothing to focus on. */
#define AF_MIN_CONTRAST 4

/*
 * Come down from `top` toward `bottom` one motor step at a time, scoring each stop, and stay on
 * the first stop that reaches `want`. The lens has play: the same number lands somewhere else
 * depending on the path that led there, so a homed jump to the best number often misses. Coming
 * down slowly and stopping where the picture is measured sharp makes the result repeatable.
 * Returns the stop, or -1; *got is the best score seen.
 */
static long land(const Camera *cam, const char *score_cmd, long top, long bottom, double want, int settle_ms, double *got) {
    *got = -1;
    for (long f = top; f >= bottom; f--) {
        if (!set(cam, "focus-abs", f, 1)) return -1;
        pause_ms(settle_ms);
        double s = sharpness(score_cmd);
        if (s < 0) return -1;
        printf("  landing %3ld  sharpness %.1f\n", f, s);
        fflush(stdout);
        if (s > *got) *got = s;
        if (s >= want) return f;
    }
    return -1;
}

/*
 * The Kiyo's own autofocus hunts, and it locks onto the wrong thing when you film a screen.
 * This finds the sharpest position by measuring the picture: a coarse pass down from the top,
 * a fine pass around the peak, then a landing that comes down one step at a time and stays on
 * the first stop within 10% of the fine peak; after a miss it aims for 95% of the best landing seen.
 * A flat picture (screen off, covered, too dark) is refused instead of guessed. Auto focus stays off.
 */
static int cmd_autofocus(const Camera *cam, const char *score_cmd) {
    long lo, hi, best_f = -1, fine_f = -1;
    double best = -1, fine = -1, end = -1, low = -1, t0 = wall_ms();
    if (!focus_range(cam, &lo, &hi)) return 1;
    long coarse = (hi - lo) / 16 > 0 ? (hi - lo) / 16 : 1, step = coarse / 6 > 0 ? coarse / 6 : 1;
    printf("coarse pass\n");
    fflush(stdout);
    if (!home_then(cam, hi, lo, hi)) return 1;
    if (!sweep(cam, score_cmd, hi, lo, coarse, AF_SETTLE_MS, &best_f, &best, &low)) return 1;
    if (best < low * AF_MIN_CONTRAST) {
        fprintf(stderr, "kiyoctl: nothing to focus on: the sharpest stop scored %.1f, the softest %.1f (screen off, covered or too dark?)\n", best, low);
        return 1;
    }
    long top = best_f + coarse > hi ? hi : best_f + coarse, bottom = best_f - coarse < lo ? lo : best_f - coarse;
    printf("fine pass\n");
    fflush(stdout);
    if (!home_then(cam, top, lo, hi)) return 1;
    if (!sweep(cam, score_cmd, top, bottom, step, AF_SETTLE_MS, &fine_f, &fine, NULL)) return 1;
    if (fine_f < 0) { fine_f = best_f; fine = best; }
    static const double share[3] = { 0.9, 0.85, 0.8 };
    double reach = -1; /* best score any landing pass reached */
    for (int t = 0; t < 3; t++) {
        long from = fine_f + 2 * step > hi ? hi : fine_f + 2 * step;
        long to = fine_f - 2 * step < lo ? lo : fine_f - 2 * step;
        if (!home_then(cam, from, lo, hi)) return 1;
        double want = fine * share[t];
        /* The fine pass can read high: after a miss, aim for 95% of what a landing really reached. */
        if (reach > 0 && reach * 0.95 < want) want = reach * 0.95;
        long f = land(cam, score_cmd, from, to, want, AF_SETTLE_MS, &end);
        if (end > reach) reach = end;
        if (f >= 0) {
            printf("focus %ld  sharpness %.1f (fine peak %.1f at %ld, %.0f%%)  took %.0f s\n",
                   f, end, fine, fine_f, 100 * end / fine, (wall_ms() - t0) / 1000);
            return 0;
        }
        printf("  no stop reached %.1f (best %.1f), trying again\n", want, end);
        fflush(stdout);
    }
    fprintf(stderr, "kiyoctl: could not land on the sharp point (fine peak %.1f at %ld, best landing %.1f)\n", fine, fine_f, end);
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

static int cmd_save(const Camera *cam, const char *arg);
static int cmd_load(const Camera *cam, const char *arg);

/* The sharp screen settings (exposure + the focus autofocus measured) live in their own profile,
   so `preset screen` brings the measured focus back instead of starting from a guess. */
static void screen_profile(char *buf, size_t n) {
    snprintf(buf, n, "%s\\.kiyoctl-screen", getenv("USERPROFILE") ? getenv("USERPROFILE") : ".");
}

static int cmd_preset(const Camera *cam, const char *name, const char *opt) {
    char sp[1024];
    screen_profile(sp, sizeof sp);
    if (!strcmp(name, "screen") && opt && !strcmp(opt, "save")) {
        long af = 1;
        if (get(cam, "auto-focus", GET_CUR, &af) && af != 0) {
            fprintf(stderr, "kiyoctl: auto focus is on: run kiyoctl preset screen fresh, then kiyoctl autofocus, then save\n");
            return 1;
        }
        int r = cmd_save(cam, sp);
        if (!r) printf("screen focus saved: kiyoctl preset screen puts it back\n");
        return r;
    }
    if (!strcmp(name, "screen") && !_access(sp, 4) && !(opt && !strcmp(opt, "fresh"))) {
        printf("using your saved screen settings (%s); kiyoctl preset screen fresh ignores them\n", sp);
        return cmd_load(cam, sp);
    }
    if (!strcmp(name, "screen")) {
        /* 1.5 ms, kept inside what this camera offers. Measured on a Razer Kiyo filming a BIOS screen:
           0.3 and 0.6 ms give a black frame (mean luma 3); 1.5 ms keeps the text and cuts blown pixels
           from 11.8% (auto exposure) to 2.0%; longer times read the same. */
        long e = 15, lo, hi;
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

/* GAMER safety net: if Kiyo Studio dies while it has apps lowered, put them back within 2 s. */
static int gamer_replay_if_orphan(void) {
    wchar_t j[MAX_PATH];
    gamer_home_path(j, MAX_PATH, L".kiyo-gamer-journal");
    if (GetFileAttributesW(j) == INVALID_FILE_ATTRIBUTES || gamer_owner_alive(j)) return 0;
    int n = gamer_replay(j);
    printf("GAMER: Kiyo Studio is gone, put %d app(s) back to normal priority\n", n);
    fflush(stdout);
    return n;
}
static DWORD WINAPI gamer_net(LPVOID) {
    for (;;) { gamer_replay_if_orphan(); Sleep(2000); }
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
    HANDLE gt = CreateThread(NULL, 0, gamer_net, NULL, 0, NULL);
    if (gt) CloseHandle(gt);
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
               MODELS[i].razer == RAZER_PRO ? "lens: fov, hdr, af" : MODELS[i].razer ? "picture: iso, ev, ..." : "no");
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
    printf("razer      %s\n", m && m->razer && cam->has_xu ? (m->razer == RAZER_PRO ? "yes: kiyoctl razer fov|hdr|hdr-mode|af ..." : "yes: kiyoctl razer ...")
                         : m && m->razer ? "Razer model, but Windows shows no settings unit" : "no");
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


/* ---------- razer: the Kiyo Pro / Pro Ultra settings unit (same bytes as the Mac) ---------- */
static const long ISO_STEPS[] = {100, 200, 400, 800, 1600, 3200, 6400};

static int on_off(const char *v, int *out) {
    if (!v) return 0;
    if (!strcmp(v, "on") || !strcmp(v, "1")) { *out = 1; return 1; }
    if (!strcmp(v, "off") || !strcmp(v, "0")) { *out = 0; return 1; }
    return 0;
}

static void put(BYTE *cmd, const BYTE *c, size_t n) { memcpy(cmd, c, n); }

/* Kiyo Pro Ultra: one 8-byte command. 1 on success, 0 on a bad value (message printed). */
static int razer_bytes(const char *what, const char *v, BYTE cmd[8]) {
    int b;
    memset(cmd, 0, 8);
    if (!what) return 0;
    if (!strcmp(what, "mirror") && on_off(v, &b)) { BYTE c[] = {0xC0, 0x0E, 0x03, (BYTE)b}; put(cmd, c, 4); return 1; }
    if (!strcmp(what, "denoise-3d") && on_off(v, &b)) { BYTE c[] = {0xC0, 0x0E, 0x01, (BYTE)b}; put(cmd, c, 4); return 1; }
    if (!strcmp(what, "denoise-2d") && on_off(v, &b)) { BYTE c[] = {0xC0, 0x0E, 0x02, (BYTE)b}; put(cmd, c, 4); return 1; }
    if (!strcmp(what, "lens-correction") && on_off(v, &b)) { BYTE c[] = {0xFF, 0x01, (BYTE)b, 0x03}; put(cmd, c, 4); return 1; }
    if (!strcmp(what, "face-focus") && on_off(v, &b)) { BYTE c[] = {0xC0, 0x0A, 0x01, (BYTE)b}; put(cmd, c, 4); return 1; }
    if (!strcmp(what, "metering") && v) {
        int m = !strcmp(v, "average") ? 0 : !strcmp(v, "center") ? 1 : !strcmp(v, "face") ? 5 : -1;
        if (m >= 0) { BYTE c[] = {0xC0, 0x0E, 0x04, (BYTE)m}; put(cmd, c, 4); return 1; }
    }
    if (!strcmp(what, "tracking") && v) {
        int t = !strcmp(v, "responsive") ? 0 : !strcmp(v, "smooth") ? 1 : -1;
        if (t >= 0) { BYTE c[] = {0xFF, 0x06, (BYTE)t}; put(cmd, c, 3); return 1; }
    }
    if (!strcmp(what, "ev") && v) {
        char *e;
        double d = strtod(v, &e);
        long tenths = lround(d * 10);
        if (!*e && e != v && tenths >= -30 && tenths <= 30) { BYTE c[] = {0xC0, 0x0E, 0x05, (BYTE)(tenths + 30)}; put(cmd, c, 4); return 1; }
        fprintf(stderr, "kiyoctl: ev is -3.0 to 3.0 (face metering: -1.0 to 3.0)\n");
        return 0;
    }
    if (!strcmp(what, "iso") && v) {
        long iso = strtol(v, NULL, 10);
        for (int i = 0; i < 7; i++) if (ISO_STEPS[i] == iso) { BYTE c[] = {0xC0, 0x09, 0x01, (BYTE)(i + 1)}; put(cmd, c, 4); return 1; }
        fprintf(stderr, "kiyoctl: iso is one of 100 200 400 800 1600 3200 6400\n");
        return 0;
    }
    if (!strcmp(what, "shutter") && v) {
        char *e;
        long us = strtol(v, &e, 10);
        if (!*e && e != v && us >= 500 && us <= 100000) {
            BYTE c[] = {0xC0, 0x09, 0x05, 0x00, (BYTE)(us >> 16), (BYTE)(us >> 8), (BYTE)us};
            put(cmd, c, 7);
            return 1;
        }
        fprintf(stderr, "kiyoctl: shutter is 500 to 100000 microseconds\n");
        return 0;
    }
    fprintf(stderr, "kiyoctl: razer mirror|denoise-3d|denoise-2d|lens-correction|face-focus on|off,\n"
                    "         metering average|center|face, tracking responsive|smooth, ev <-3.0..3.0>,\n"
                    "         iso <100..6400>, shutter <500..100000 us>, save-to-camera --yes\n");
    return 0;
}

/* Kiyo Pro (1532:0e05) lens commands. Field of view: medium and narrow write apply 0, then apply 1. */
static const struct { const char *name; int deg; } PRO_FOV[] = {{"wide", 103}, {"medium", 90}, {"narrow", 80}};

static int razer_pro_bytes(const char *what, const char *v, BYTE cmd[2][8]) {
    int b;
    memset(cmd, 0, 16);
    if (what && !strcmp(what, "fov") && v)
        for (int i = 0; i < 3; i++) {
            if (strcmp(v, PRO_FOV[i].name)) continue;
            BYTE c[] = {0xFF, 0x01, 0x00, 0x03, (BYTE)i};
            put(cmd[0], c, 5);
            if (!i) return 1;
            put(cmd[1], c, 5);
            cmd[1][2] = 0x01;
            return 2;
        }
    if (what && !strcmp(what, "hdr") && on_off(v, &b)) { BYTE c[] = {0xFF, 0x02, (BYTE)b}; put(cmd[0], c, 3); return 1; }
    if (what && !strcmp(what, "hdr-mode") && v) {
        int h = !strcmp(v, "dark") ? 0 : !strcmp(v, "bright") ? 1 : -1;
        if (h >= 0) { BYTE c[] = {0xFF, 0x07, (BYTE)h}; put(cmd[0], c, 3); return 1; }
    }
    if (what && !strcmp(what, "af") && v) {
        int a = !strcmp(v, "responsive") ? 0 : !strcmp(v, "passive") ? 1 : -1;
        if (a >= 0) { BYTE c[] = {0xFF, 0x06, (BYTE)a}; put(cmd[0], c, 3); return 1; }
    }
    fprintf(stderr, "kiyoctl: Kiyo Pro: razer fov wide|medium|narrow (103/90/80 degrees), hdr on|off,\n"
                    "         hdr-mode dark|bright, af responsive|passive, save-to-camera --yes\n");
    return 0;
}

/* Settings memory, not firmware. The Kiyo Pro takes the one store command; the Ultra a prepare and a store. */
static const BYTE RAZER_SAVE_PREP[8] = {0xC0, 0x09, 0x0A}, RAZER_SAVE[8] = {0xC0, 0x03, 0xA8};

/* One extension-unit request: selector sel, GET or SET, through the driver's KS property for that node. */
static int xu_raw(const Camera *cam, ULONG sel, int get_it, BYTE *buf, ULONG len) {
    KSP_NODE p;
    memset(&p, 0, sizeof p);
    p.Property.Set = RAZER_XU;
    p.Property.Id = sel;
    p.Property.Flags = (get_it ? KSPROPERTY_TYPE_GET : KSPROPERTY_TYPE_SET) | KSPROPERTY_TYPE_TOPOLOGY;
    p.NodeId = cam->xu_node;
    ULONG got = 0;
    return SUCCEEDED(cam->ks->KsProperty((PKSPROPERTY)&p, sizeof p, buf, len, &got));
}

static int razer_send(const Camera *cam, const BYTE cmd[8]) {
    BYTE out[8], reply[8] = {0};
    memcpy(out, cmd, 8);
    if (!xu_raw(cam, 1, 0, out, 8)) return 0;
    xu_raw(cam, 2, 1, reply, 8); /* the answer; some commands send none */
    return 1;
}

static void print_cmd(const BYTE cmd[8]) { for (int i = 0; i < 8; i++) printf("%02x%s", cmd[i], i < 7 ? " " : "\n"); }

/* `kiyoctl razer --bytes [--pro] <setting> <value>` prints the command(s) and sends nothing (needs no camera). */
static int cmd_razer_bytes(int pro, const char *what, const char *v) {
    BYTE cmd[2][8];
    if (!what) return 2;
    if (!strcmp(what, "save-to-camera")) {
        if (!pro) print_cmd(RAZER_SAVE_PREP);
        print_cmd(RAZER_SAVE);
        return 0;
    }
    int n = pro ? razer_pro_bytes(what, v, cmd) : razer_bytes(what, v, cmd[0]);
    for (int i = 0; i < n; i++) print_cmd(cmd[i]);
    return n ? 0 : 2;
}

static int cmd_razer(const Camera *cam, const char *what, const char *v) {
    const Model *m = model_of(cam);
    if (!m || !m->razer || !cam->has_xu) {
        fprintf(stderr, "kiyoctl: %s has no Razer settings unit; only the Kiyo Pro (1532:0e05) and Kiyo Pro Ultra (1532:0e08) have them\n", m ? m->name : cam->name);
        return 1;
    }
    BYTE cmd[2][8];
    if (what && !strcmp(what, "save-to-camera")) {
        if (!v || strcmp(v, "--yes")) { fprintf(stderr, "kiyoctl: save-to-camera stores the current settings in the camera's memory (not firmware); run it with --yes\n"); return 2; }
        if ((m->razer == RAZER_ULTRA && !razer_send(cam, RAZER_SAVE_PREP)) || !razer_send(cam, RAZER_SAVE)) { fprintf(stderr, "kiyoctl: the camera refused save-to-camera\n"); return 1; }
        printf("settings saved in the camera\n");
        return 0;
    }
    if (!what) return 2;
    int n = m->razer == RAZER_PRO ? razer_pro_bytes(what, v, cmd) : razer_bytes(what, v, cmd[0]);
    if (!n) return 2;
    for (int i = 0; i < n; i++)
        if (!razer_send(cam, cmd[i])) { fprintf(stderr, "kiyoctl: the camera refused %s %s\n", what, v); return 1; }
    if (m->razer == RAZER_PRO && !strcmp(what, "fov"))
        for (int i = 0; i < 3; i++) if (!strcmp(v, PRO_FOV[i].name)) { printf("fov %s (about %d degrees, lens setting)\n", v, PRO_FOV[i].deg); return 0; }
    printf("%s %s\n", what, v);
    return 0;
}

/* ---------- guard: which camera ran, which app used it, in a log nobody can quietly edit ----------
 *
 * Same file format as the Mac: seq TAB time TAB event TAB detail TAB prev TAB hash, where hash = SHA-256 of the
 * first five fields and prev the hash of the line before (64 zeros for the first). `kiyoctl guard verify` says
 * where a changed, added or removed line breaks the chain. Nothing about the picture is recorded.
 *
 * Which app uses a camera comes from Windows itself: the camera privacy store (the same data Settings > Privacy >
 * Camera shows as "currently in use"). Windows does not say which camera an app has open, only that it uses one.
 */
#define GUARD_ZERO "0000000000000000000000000000000000000000000000000000000000000000"

static void guard_path(char *buf, size_t n) {
    const char *e = getenv("KIYOCTL_GUARD_LOG");
    if (e && *e) snprintf(buf, n, "%s", e);
    else snprintf(buf, n, "%s\\.kiyoctl-guard.log", getenv("USERPROFILE") ? getenv("USERPROFILE") : ".");
}

static void hex32(const BYTE d[32], char out[65]) { for (int i = 0; i < 32; i++) snprintf(out + 2 * i, 3, "%02x", d[i]); }

static void sha256_hex(const char *s, char out[65]) {
    BYTE d[32] = {0};
    BCryptHash(BCRYPT_SHA256_ALG_HANDLE, NULL, 0, (PUCHAR)s, (ULONG)strlen(s), d, 32);
    hex32(d, out);
}

static int file_sha256_hex(const char *path, char out[65]) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    BCRYPT_HASH_HANDLE h = NULL;
    if (BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &h, NULL, 0, NULL, 0, 0) != 0) { fclose(f); return 0; }
    static BYTE buf[65536];
    size_t r;
    while ((r = fread(buf, 1, sizeof buf, f)) > 0) BCryptHashData(h, buf, (ULONG)r, 0);
    int err = ferror(f);
    fclose(f);
    BYTE d[32];
    BCryptFinishHash(h, d, 32, 0);
    BCryptDestroyHash(h);
    if (err) return 0;
    hex32(d, out);
    return 1;
}

static void clean_field(char *s) { for (; *s; s++) if (*s == '\t' || *s == '\n' || *s == '\r') *s = ' '; }

static int guard_fields(char *line, char *f[6]) {
    int n = 0;
    line[strcspn(line, "\r\n")] = 0;
    for (char *p = line; n < 6; n++) {
        f[n] = p;
        char *t = strchr(p, '\t');
        if (!t) { n++; break; }
        *t = 0;
        p = t + 1;
    }
    return n;
}

static CRITICAL_SECTION guard_cs;
static int guard_cs_ready, guard_notify;

static DWORD WINAPI alert_box(LPVOID text) {
    MessageBoxA(NULL, (const char *)text, "kiyoctl guard", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND | MB_TOPMOST);
    free(text);
    return 0;
}
static void guard_alert(const char *text) {
    if (!guard_notify) return;
    HANDLE t = CreateThread(NULL, 0, alert_box, _strdup(text), 0, NULL); /* the watch keeps running under the box */
    if (t) CloseHandle(t);
}

/* Append one event. The whole-file lock keeps two guards (or a guard and a test) from forking the chain. */
static int guard_append(const char *event, const char *detail_in) {
    char path[1024], last[2048] = "", detail[1024], ts[40], body[1400], hash[65], prev[65] = GUARD_ZERO;
    long seq = 1;
    if (!guard_cs_ready) { InitializeCriticalSection(&guard_cs); guard_cs_ready = 1; }
    guard_path(path, sizeof path);
    snprintf(detail, sizeof detail, "%s", detail_in ? detail_in : "");
    clean_field(detail);
    EnterCriticalSection(&guard_cs);
    HANDLE h = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    OVERLAPPED ov;
    memset(&ov, 0, sizeof ov);
    if (h == INVALID_HANDLE_VALUE || !LockFileEx(h, LOCKFILE_EXCLUSIVE_LOCK, 0, MAXDWORD, MAXDWORD, &ov)) {
        fprintf(stderr, "kiyoctl: cannot write %s (error %lu)\n", path, GetLastError());
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        LeaveCriticalSection(&guard_cs);
        return 0;
    }
    LARGE_INTEGER size;
    GetFileSizeEx(h, &size);
    if (size.QuadPart > 0) {
        LONGLONG from = size.QuadPart > (LONGLONG)sizeof last - 1 ? size.QuadPart - (LONGLONG)sizeof last + 1 : 0;
        LARGE_INTEGER at;
        at.QuadPart = from;
        SetFilePointerEx(h, at, NULL, FILE_BEGIN);
        DWORD got = 0;
        ReadFile(h, last, (DWORD)(sizeof last - 1), &got, NULL);
        last[got] = 0;
        char *e = last + strlen(last);
        while (e > last && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
        char *l = strrchr(last, '\n');
        char *f[6];
        if (guard_fields(l ? l + 1 : last, f) == 6) { seq = atol(f[0]) + 1; snprintf(prev, sizeof prev, "%s", f[5]); }
    }
    time_t now = time(NULL);
    struct tm tm;
    localtime_s(&tm, &now);
    long off = 0;
    { struct tm g; gmtime_s(&g, &now); g.tm_isdst = tm.tm_isdst; off = (long)difftime(mktime(&tm), mktime(&g)) / 60; }
    strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%S", &tm);
    snprintf(ts + strlen(ts), sizeof ts - strlen(ts), "%c%02ld%02ld", off < 0 ? '-' : '+', labs(off) / 60, labs(off) % 60);
    snprintf(body, sizeof body, "%ld\t%s\t%s\t%s\t%s", seq, ts, event, detail, prev);
    sha256_hex(body, hash);
    char out[1500];
    int len = snprintf(out, sizeof out, "%s\t%s\n", body, hash);
    LARGE_INTEGER zero;
    zero.QuadPart = 0;
    SetFilePointerEx(h, zero, NULL, FILE_END);
    DWORD wrote = 0;
    WriteFile(h, out, (DWORD)len, &wrote, NULL);
    UnlockFileEx(h, 0, MAXDWORD, MAXDWORD, &ov);
    CloseHandle(h);
    printf("%s  %-14s %s\n", ts, event, detail);
    fflush(stdout);
    LeaveCriticalSection(&guard_cs);
    return wrote == (DWORD)len;
}

static int cmd_guard_verify(void) {
    char path[1024], line[4096], expect[65] = GUARD_ZERO, last[65] = GUARD_ZERO;
    guard_path(path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "kiyoctl: no guard log at %s yet (run: kiyoctl guard)\n", path); return 1; }
    long n = 0;
    while (fgets(line, sizeof line, f)) {
        n++;
        char copy[4096], *fl[6], body[4096], hash[65];
        snprintf(copy, sizeof copy, "%s", line);
        const char *why = NULL;
        if (guard_fields(copy, fl) != 6) why = "not a guard line";
        else if (atol(fl[0]) != n) why = "line number is wrong (a line was added or removed)";
        else if (strcmp(fl[4], expect)) why = "does not follow the line before it";
        else {
            snprintf(body, sizeof body, "%s\t%s\t%s\t%s\t%s", fl[0], fl[1], fl[2], fl[3], fl[4]);
            sha256_hex(body, hash);
            if (strcmp(hash, fl[5])) why = "was changed after it was written";
        }
        if (why) {
            printf("BROKEN at line %ld of %s: %s\n", n, path, why);
            fclose(f);
            return 1;
        }
        snprintf(expect, sizeof expect, "%s", fl[5]);
        snprintf(last, sizeof last, "%s", fl[5]);
    }
    fclose(f);
    printf("ok: %ld entries, chain intact\nlast hash %s (keep it elsewhere to also catch a cut-off end)\n", n, last);
    return 0;
}

static int cmd_guard_log(const char *count) {
    char path[1024], line[4096];
    guard_path(path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "kiyoctl: no guard log at %s yet (run: kiyoctl guard)\n", path); return 1; }
    long total = 0, want = count ? atol(count) : 0;
    while (fgets(line, sizeof line, f)) total++;
    rewind(f);
    for (long i = 0; fgets(line, sizeof line, f); i++) {
        char *fl[6];
        if (want > 0 && i < total - want) continue;
        if (guard_fields(line, fl) == 6) printf("%s  %-14s %s\n", fl[1], fl[2], fl[3]);
    }
    fclose(f);
    return 0;
}

/* --- apps using a camera, from Windows' camera privacy store --- */
#define CONSENT L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\webcam"

/* Short app name: a packaged app's name, or a desktop app's file name ("C:#Program Files#x#Teams.exe" -> Teams.exe). */
static void app_short(const wchar_t *key, char *out, size_t n) {
    const wchar_t *p = wcsrchr(key, L'#');
    WideCharToMultiByte(CP_UTF8, 0, p ? p + 1 : key, -1, out, (int)n, NULL, NULL);
}

typedef struct { char name[160]; char key[600]; int on; ULONGLONG last; char allow[16]; } AppUse;

static int read_apps_in(HKEY root, const wchar_t *sub, AppUse *out, int n, int max) {
    HKEY k;
    if (RegOpenKeyExW(root, sub, 0, KEY_READ, &k) != ERROR_SUCCESS) return n;
    wchar_t name[512];
    for (DWORD i = 0; n < max; i++) {
        DWORD nl = 512;
        if (RegEnumKeyExW(k, i, name, &nl, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
        if (!wcscmp(name, L"NonPackaged")) continue;
        HKEY a;
        if (RegOpenKeyExW(k, name, 0, KEY_READ, &a) != ERROR_SUCCESS) continue;
        ULONGLONG start = 0, stop = 0;
        DWORD sz = sizeof start;
        RegQueryValueExW(a, L"LastUsedTimeStart", NULL, NULL, (BYTE *)&start, &sz);
        sz = sizeof stop;
        RegQueryValueExW(a, L"LastUsedTimeStop", NULL, NULL, (BYTE *)&stop, &sz);
        wchar_t val[32] = L"";
        sz = sizeof val;
        RegQueryValueExW(a, L"Value", NULL, NULL, (BYTE *)val, &sz);
        RegCloseKey(a);
        AppUse *u = &out[n++];
        memset(u, 0, sizeof *u);
        app_short(name, u->name, sizeof u->name);
        WideCharToMultiByte(CP_UTF8, 0, name, -1, u->key, sizeof u->key, NULL, NULL);
        u->on = start != 0 && stop == 0;
        u->last = start > stop ? start : stop;
        WideCharToMultiByte(CP_UTF8, 0, val, -1, u->allow, sizeof u->allow, NULL, NULL);
    }
    RegCloseKey(k);
    return n;
}
static int read_apps(AppUse *out, int max) {
    int n = read_apps_in(HKEY_CURRENT_USER, CONSENT, out, 0, max);
    return read_apps_in(HKEY_CURRENT_USER, CONSENT L"\\NonPackaged", out, n, max);
}

/* --- cameras that are plugged in, by name (DirectShow's list: the one every desktop app sees) --- */
static int camera_names(char names[][128], int max) {
    int n = 0;
    ICreateDevEnum *de = NULL;
    IEnumMoniker *em = NULL;
    if (FAILED(CoCreateInstance(CLSID_SystemDeviceEnum, NULL, CLSCTX_INPROC_SERVER, IID_ICreateDevEnum, (void **)&de))) return 0;
    if (de->CreateClassEnumerator(CLSID_VideoInputDeviceCategory, &em, 0) != S_OK) { de->Release(); return 0; }
    IMoniker *m;
    while (n < max && em->Next(1, &m, NULL) == S_OK) {
        IPropertyBag *bag = NULL;
        if (SUCCEEDED(m->BindToStorage(NULL, NULL, IID_IPropertyBag, (void **)&bag))) {
            VARIANT v;
            VariantInit(&v);
            if (SUCCEEDED(bag->Read(L"FriendlyName", &v, NULL)) && v.vt == VT_BSTR)
                WideCharToMultiByte(CP_UTF8, 0, v.bstrVal, -1, names[n++], 128, NULL, NULL);
            VariantClear(&v);
            bag->Release();
        }
        m->Release();
    }
    em->Release();
    de->Release();
    return n;
}

/* An app started using a camera: if %USERPROFILE%\.kiyoctl.d\<app> exists, load it (same as the Mac). */
static volatile ULONGLONG quiet_until; /* our own profile load is not a "setting changed" */
static void profile_hook(const char *app) {
    const char *home = getenv("USERPROFILE");
    char path[1024], self[MAX_PATH], cmdl[2200], d[1300];
    if (!home || !app[0] || app[0] == '.' || strpbrk(app, "\\/:")) return;
    snprintf(path, sizeof path, "%s\\.kiyoctl.d\\%s", home, app);
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES || !GetModuleFileNameA(NULL, self, MAX_PATH)) return;
    quiet_until = GetTickCount64() + 15000;
    snprintf(cmdl, sizeof cmdl, "\"%s\" load \"%s\"", self, path);
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    int ok = CreateProcessA(NULL, cmdl, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    if (ok) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
    snprintf(d, sizeof d, "app=%s; file=%s; started=%s", app, path, ok ? "yes" : "no");
    guard_append("profile-loaded", d);
}

/* Settings: who changed one cannot be seen, only that it changed. Values an auto mode drives are skipped. */
static int auto_driven(const char *name, const long *cur, const int *ok) {
    long af = 0, ae = 0, awb = 0;
    for (int c = 0; c < NCONTROLS; c++) {
        if (!ok[c]) continue;
        if (!strcmp(CONTROLS[c].name, "auto-focus")) af = cur[c];
        if (!strcmp(CONTROLS[c].name, "auto-exposure-mode")) ae = cur[c];
        if (!strcmp(CONTROLS[c].name, "auto-white-balance-temp")) awb = cur[c];
    }
    return (!strcmp(name, "focus-abs") && af == 1) || (!strcmp(name, "exposure-time-abs") && ae != 1) ||
           (!strcmp(name, "gain") && ae != 1) || (!strcmp(name, "white-balance-temp") && awb == 1);
}
static void release_cams(Camera *cams, int n) {
    for (int i = 0; i < n; i++) {
        if (cams[i].cc) cams[i].cc->Release();
        if (cams[i].pa) cams[i].pa->Release();
        if (cams[i].ks) cams[i].ks->Release();
    }
}
static DWORD WINAPI watch_settings(LPVOID unused) {
    (void)unused;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    static long last[NCONTROLS];
    static int had[NCONTROLS];
    int have = 0;
    for (;;) {
        Camera cams[16];
        int n = find_cameras(cams, 16);
        const Camera *k = NULL;
        for (int i = 0; i < n && !k; i++) if (is_kiyo(&cams[i])) k = &cams[i];
        if (k) {
            long cur[NCONTROLS];
            int ok[NCONTROLS];
            char d[1500] = "";
            for (int c = 0; c < NCONTROLS; c++) ok[c] = get(k, CONTROLS[c].name, GET_CUR, &cur[c]);
            for (int c = 0; have && GetTickCount64() >= quiet_until && c < NCONTROLS; c++) {
                if (!ok[c] || !had[c] || cur[c] == last[c] || auto_driven(CONTROLS[c].name, cur, ok)) continue;
                size_t l = strlen(d);
                snprintf(d + l, sizeof d - l, "%s%s %ld->%ld", l ? "; " : "", CONTROLS[c].name, last[c], cur[c]);
            }
            if (d[0]) {
                guard_append("setting-changed", d);
                char msg[300];
                snprintf(msg, sizeof msg, "%s settings changed (%.150s). To put yours back: kiyoctl load", k->name, d);
                guard_alert(msg);
            }
            memcpy(last, cur, sizeof last);
            memcpy(had, ok, sizeof had);
            have = 1;
        } else have = 0;
        release_cams(cams, n);
        Sleep(3000);
    }
}

static BOOL WINAPI guard_stop(DWORD sig) {
    (void)sig;
    guard_append("guard-stop", "");
    ExitProcess(0);
}

static int cmd_guard(int notify) {
    char path[1024], d[1400];
    guard_notify = notify;
    guard_path(path, sizeof path);
    snprintf(d, sizeof d, "log=%s; notify=%s", path, notify ? "yes" : "no");
    if (!guard_append("guard-start", d)) return 1;
    SetConsoleCtrlHandler(guard_stop, TRUE);
    static char cams[64][128], seen[64][128];
    static AppUse apps[128], was[128];
    int nseen = camera_names(seen, 64), nwas = read_apps(was, 128), on = 0;
    for (int i = 0; i < nseen; i++) { snprintf(d, sizeof d, "camera=%s", seen[i]); guard_append("camera-present", d); }
    for (int i = 0; i < nwas; i++) if (was[i].on) {
        on++;
        snprintf(d, sizeof d, "app=%s", was[i].name);
        guard_append("app-on", d);
    }
    if (on) guard_append("camera-on", "apps already using a camera when guard started");
    HANDLE t = CreateThread(NULL, 0, watch_settings, NULL, 0, NULL);
    if (t) CloseHandle(t);
    printf("guarding: %d camera(s); log %s (Ctrl-C to stop)\n", nseen, path);
    fflush(stdout);
    for (;;) {
        Sleep(1000);
        int nc = camera_names(cams, 64);
        for (int i = 0; i < nc; i++) {
            int old = 0;
            for (int j = 0; j < nseen && !old; j++) old = !strcmp(cams[i], seen[j]);
            if (!old) { snprintf(d, sizeof d, "camera=%s", cams[i]); guard_append("camera-added", d); }
        }
        for (int j = 0; j < nseen; j++) {
            int still = 0;
            for (int i = 0; i < nc && !still; i++) still = !strcmp(cams[i], seen[j]);
            if (!still) { snprintf(d, sizeof d, "camera=%s", seen[j]); guard_append("camera-removed", d); }
        }
        memcpy(seen, cams, sizeof seen);
        nseen = nc;
        int na = read_apps(apps, 128), now_on = 0;
        char list[1024] = "";
        for (int i = 0; i < na; i++) {
            int before = 0;
            for (int j = 0; j < nwas; j++) if (!strcmp(apps[i].key, was[j].key)) before = was[j].on;
            if (apps[i].on) {
                now_on++;
                size_t l = strlen(list);
                snprintf(list + l, sizeof list - l, "%s%s", l ? "," : "", apps[i].name);
            }
            if (apps[i].on == before) continue;
            snprintf(d, sizeof d, "app=%s", apps[i].name);
            guard_append(apps[i].on ? "app-on" : "app-off", d);
            if (apps[i].on) {
                char msg[300];
                snprintf(msg, sizeof msg, "%s started using a camera", apps[i].name);
                guard_alert(msg);
                profile_hook(apps[i].name);
            }
        }
        if (!!now_on != !!on) {
            snprintf(d, sizeof d, "apps=%s", now_on ? list : "-");
            guard_append(now_on ? "camera-on" : "camera-off", d);
        }
        on = now_on;
        memcpy(was, apps, sizeof was);
        nwas = na;
    }
}

/* --- selftest and verify: is the installed Kiyo Studio the one that was released? --- */
static void exe_dir(char *out, size_t n) {
    char p[MAX_PATH];
    DWORD l = GetModuleFileNameA(NULL, p, MAX_PATH);
    p[l < MAX_PATH ? l : MAX_PATH - 1] = 0;
    char *s = strrchr(p, '\\');
    if (s) *s = 0;
    snprintf(out, n, "%s", p);
}

/* Authenticode: "signed", "not signed" or "BAD" (signed, but the signature does not check out). */
static const char *signature(const char *path) {
    wchar_t w[MAX_PATH];
    MultiByteToWideChar(CP_UTF8, 0, path, -1, w, MAX_PATH);
    WINTRUST_FILE_INFO fi;
    memset(&fi, 0, sizeof fi);
    fi.cbStruct = sizeof fi;
    fi.pcwszFilePath = w;
    WINTRUST_DATA wd;
    memset(&wd, 0, sizeof wd);
    wd.cbStruct = sizeof wd;
    wd.dwUIChoice = WTD_UI_NONE;
    wd.fdwRevocationChecks = WTD_REVOKE_NONE;
    wd.dwUnionChoice = WTD_CHOICE_FILE;
    wd.pFile = &fi;
    wd.dwStateAction = WTD_STATEACTION_VERIFY;
    wd.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL; /* no network */
    GUID act = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    LONG r = WinVerifyTrust(NULL, &act, &wd);
    wd.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(NULL, &act, &wd);
    return r == 0 ? "signed" : r == TRUST_E_NOSIGNATURE ? "not signed" : "BAD";
}

static int cmd_guard_selftest(const char *dir_in) {
    char dir[MAX_PATH], path[MAX_PATH + 64], a[65], b[65], pf[MAX_PATH], d[MAX_PATH + 128];
    if (dir_in) snprintf(dir, sizeof dir, "%s", dir_in); else exe_dir(dir, sizeof dir);
    const char *files[] = {"kiyoctl.exe", "kiyo-studio.exe", "kiyo-sharp.exe", "kiyo-vcam.dll"};
    int bad = 0;
    for (int i = 0; i < 4; i++) {
        snprintf(path, sizeof path, "%s\\%s", dir, files[i]);
        if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) { printf("%-16s missing\n", files[i]); if (i < 2) bad++; continue; }
        const char *sig = signature(path);
        printf("%-16s signature: %s\n", files[i], sig);
        if (!strcmp(sig, "BAD")) bad++;
    }
    /* The installed virtual camera (loaded by a Windows service) must be the copy that shipped with this one. */
    GetEnvironmentVariableA("ProgramFiles", pf, MAX_PATH);
    snprintf(path, sizeof path, "%s\\Kiyo Studio\\kiyo-vcam.dll", pf);
    if (file_sha256_hex(path, a)) {
        char mine[MAX_PATH + 32];
        snprintf(mine, sizeof mine, "%s\\kiyo-vcam.dll", dir);
        int same = file_sha256_hex(mine, b) && !strcmp(a, b);
        printf("virtual camera   installed; same file as %s: %s\n", mine, same ? "yes" : "NO");
        if (!same) bad++;
    } else printf("virtual camera   not installed\n");
    int ok = !bad;
    printf("selftest: %s\n", ok ? "ok" : "FAILED");
    snprintf(d, sizeof d, "result=%s; dir=%s", ok ? "ok" : "failed", dir);
    guard_append("selftest", d);
    return ok ? 0 : 1;
}

/* Check the files of an installed Kiyo Studio against a release's SHA256SUMS ("<sha256>  <file>" per line). The
   zip's and the setup exe's own lines are skipped (they are downloads, not files here). */
static int cmd_verify(int argc, char **argv) {
    if (argc < 1) { fprintf(stderr, "kiyoctl: verify takes: <SHA256SUMS> [folder]\n"); return 2; }
    char dir[MAX_PATH];
    if (argc > 1) snprintf(dir, sizeof dir, "%s", argv[1]); else exe_dir(dir, sizeof dir);
    FILE *f = fopen(argv[0], "rb");
    if (!f) { fprintf(stderr, "kiyoctl: cannot read %s\n", argv[0]); return 2; }
    char line[MAX_PATH + 128];
    int checked = 0, bad = 0, ln = 0;
    while (fgets(line, sizeof line, f)) {
        ln++;
        line[strcspn(line, "\r\n")] = 0;
        if (!line[0]) continue;
        char *name = line + 64;
        int hex = strlen(line) > 66 && name[0] == ' ' && (name[1] == ' ' || name[1] == '*');
        for (int i = 0; hex && i < 64; i++) if (!isxdigit((unsigned char)line[i])) hex = 0;
        if (!hex) { fprintf(stderr, "kiyoctl: %s line %d is not \"<sha256>  <file>\"\n", argv[0], ln); fclose(f); return 2; }
        *name = 0;
        name += 2;
        size_t nl = strlen(name);
        if (nl > 4 && !_stricmp(name + nl - 4, ".zip")) continue;
        if (nl > 10 && !_stricmp(name + nl - 10, "-setup.exe")) continue; /* the setup exe is a download too */
        if (strstr(name, "..") || strpbrk(name, ":\\/")) continue; /* only plain names in this folder */
        char path[MAX_PATH * 2], got[65];
        snprintf(path, sizeof path, "%s\\%s", dir, name);
        checked++;
        if (!file_sha256_hex(path, got)) { printf("MISSING  %s\n", name); bad++; }
        else if (_stricmp(got, line)) { printf("CHANGED  %s\n", name); bad++; }
    }
    fclose(f);
    if (!checked) { fprintf(stderr, "kiyoctl: %s lists no Kiyo Studio files\n", argv[0]); return 2; }
    int ok = !bad;
    printf("verify: %d files, %d changed or missing: %s\n", checked, bad, ok ? "ok" : "FAILED");
    char d[MAX_PATH + 64];
    snprintf(d, sizeof d, "result=%s; files=%d; bad=%d; dir=%s", ok ? "ok" : "failed", checked, bad, dir);
    guard_append("verify", d);
    return ok ? 0 : 1;
}

/* --- privacy: Kiyo Studio's kill switch. On: Studio closes the real camera, and the "Kiyo Studio" virtual camera
   shows a black "Camera off" picture. Studio reads [studio] privacy in %USERPROFILE%\.kiyo-studio and answers
   with privacy-seen, so we know it took effect (not just that we asked). --- */
static void studio_ini(char *out, size_t n) { snprintf(out, n, "%s\\.kiyo-studio", getenv("USERPROFILE") ? getenv("USERPROFILE") : "."); }
static int studio_running(void) {
    HANDLE m = OpenMutexA(SYNCHRONIZE, FALSE, "Local\\KiyoStudioOneInstance");
    if (m) CloseHandle(m);
    return m != NULL;
}
static int cmd_privacy(int argc, char **argv) {
    const char *arg = argc > 0 ? argv[0] : "status", *via = "cli";
    for (int i = 1; i + 1 < argc; i++) if (!strcmp(argv[i], "--via")) via = argv[i + 1];
    char ini[MAX_PATH];
    studio_ini(ini, sizeof ini);
    int cur = (int)GetPrivateProfileIntA("studio", "privacy", 0, ini), on;
    if (!strcmp(arg, "on")) on = 1;
    else if (!strcmp(arg, "off")) on = 0;
    else if (!strcmp(arg, "toggle")) on = !cur;
    else if (!strcmp(arg, "status")) { printf("%s\n", cur ? "on" : "off"); return 0; }
    else { fprintf(stderr, "kiyoctl: privacy takes on, off, toggle or status\n"); return 2; }
    WritePrivateProfileStringA("studio", "privacy", on ? "1" : "0", ini);
    const char *took = "studio-closed";
    if (studio_running()) {
        took = "no-answer";
        for (int i = 0; i < 40; i++) {
            if ((int)GetPrivateProfileIntA("studio", "privacy-seen", -1, ini) == on) { took = on ? "on" : "off"; break; }
            Sleep(50);
        }
    }
    char d[200];
    snprintf(d, sizeof d, "studio=%s; via=%s", took, via);
    guard_append(on ? "privacy-on" : "privacy-off", d);
    if (!strcmp(took, "no-answer")) { fprintf(stderr, "kiyoctl: Kiyo Studio did not switch (no answer in 2 s)\n"); return 1; }
    if (!strcmp(took, "studio-closed"))
        printf("Kiyo Studio camera is %s (Studio is closed, so no app gets a picture now; it starts %s)\n", on ? "OFF" : "ON", on ? "off" : "on");
    else printf("Kiyo Studio camera is %s\n", on ? "OFF: apps get a black \"Camera off\" picture; the real camera is closed" : "ON");
    return 0;
}

/* --- gamer: Kiyo Studio's GAMER setting. While a game is in front, Studio lowers other apps of this user to
   BELOW_NORMAL + EcoQoS and puts them back when the game ends (gamer.h). kiyoctl switches it through the same ini
   as privacy, reads Studio's status file, and can put every app back from the journal itself. --- */
static int cmd_gamer(int argc, char **argv) {
    const char *arg = argc > 0 ? argv[0] : "status";
    char ini[MAX_PATH];
    studio_ini(ini, sizeof ini);
    wchar_t journal[MAX_PATH], status[MAX_PATH];
    gamer_home_path(journal, MAX_PATH, L".kiyo-gamer-journal");
    gamer_home_path(status, MAX_PATH, L".kiyo-gamer-status");
    int on = (int)GetPrivateProfileIntA("studio", "Gamer", 0, ini);
    if (!strcmp(arg, "on") || !strcmp(arg, "off")) {
        on = !strcmp(arg, "on");
        WritePrivateProfileStringA("studio", "Gamer", on ? "1" : "0", ini);
        int back = 0;
        if (!on && !gamer_owner_alive(journal)) back = gamer_replay(journal);
        printf("GAMER is %s%s", on ? "ON" : "OFF", studio_running() ? "" : " (Kiyo Studio is closed; it applies at the next start)");
        if (back) printf("; put %d app(s) back to normal", back);
        printf("\n");
        return 0;
    }
    if (!strcmp(arg, "restore")) {
        if (gamer_owner_alive(journal)) {
            WritePrivateProfileStringA("studio", "Gamer", "0", ini);
            printf("GAMER: asked Kiyo Studio to put every app back (GAMER is now OFF)\n");
            return 0;
        }
        printf("GAMER: put %d app(s) back to normal priority\n", gamer_replay(journal));
        return 0;
    }
    if (strcmp(arg, "status") && strcmp(arg, "stats")) { fprintf(stderr, "kiyoctl: gamer takes on, off, status, stats or restore\n"); return 2; }
    FILE *f = studio_running() ? _wfopen(status, L"r") : NULL;
    if (!f) {
        printf("GAMER: %s%s\n", on ? "ON" : "OFF", studio_running() ? "" : " (Kiyo Studio is closed)");
        if (GetFileAttributesW(journal) != INVALID_FILE_ATTRIBUTES) printf("journal: apps still lowered; run: kiyoctl gamer restore\n");
        return 0;
    }
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        if (!strcmp(arg, "status") && strncmp(line, "state ", 6) && strncmp(line, "game ", 5) && strncmp(line, "lowered ", 8)) continue;
        fputs(line, stdout);
    }
    fclose(f);
    return 0;
}

/* --- allow: which apps may use a camera. Windows keeps this list itself (Settings > Privacy & security > Camera);
   kiyoctl shows it with each app's last use, and opens that page to change it. --- */
static int cmd_allow(int argc, char **argv) {
    const char *sub = argc > 0 ? argv[0] : "list";
    if (strcmp(sub, "list")) {
        printf("Windows decides which apps may use the camera: opening Settings > Privacy & security > Camera.\n");
        ShellExecuteA(NULL, "open", "ms-settings:privacy-webcam", NULL, NULL, SW_SHOWNORMAL);
        return 0;
    }
    static AppUse apps[256];
    int n = read_apps(apps, 256);
    HKEY k;
    wchar_t v[32] = L"";
    DWORD sz = sizeof v;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, CONSENT, 0, KEY_READ, &k) == ERROR_SUCCESS) { RegQueryValueExW(k, L"Value", NULL, NULL, (BYTE *)v, &sz); RegCloseKey(k); }
    printf("camera for apps: %ls (Windows setting)\n", v[0] ? v : L"Allow");
    printf("%-6s %-8s %-20s %s\n", "now", "allowed", "last used", "app");
    for (int i = 0; i < n; i++) {
        char when[32] = "-";
        if (apps[i].last) {
            FILETIME ft, lt;
            SYSTEMTIME st;
            ft.dwLowDateTime = (DWORD)apps[i].last;
            ft.dwHighDateTime = (DWORD)(apps[i].last >> 32);
            FileTimeToLocalFileTime(&ft, &lt);
            FileTimeToSystemTime(&lt, &st);
            snprintf(when, sizeof when, "%04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
        }
        printf("%-6s %-8s %-20s %s\n", apps[i].on ? "IN USE" : "", apps[i].allow[0] ? apps[i].allow : "-", when, apps[i].name);
    }
    return 0;
}

static int cmd_guard_main(int argc, char **argv) {
    const char *sub = argc > 0 ? argv[0] : NULL;
    if (!sub || !strcmp(sub, "--notify")) return cmd_guard(sub != NULL);
    if (!strcmp(sub, "verify")) return cmd_guard_verify();
    if (!strcmp(sub, "log")) return cmd_guard_log(argc > 1 ? argv[1] : NULL);
    if (!strcmp(sub, "selftest")) return cmd_guard_selftest(argc > 1 ? argv[1] : NULL);
    if (!strcmp(sub, "note") && argc > 1) return guard_append("note", argv[1]) ? 0 : 1; /* used by tests */
    fprintf(stderr, "kiyoctl: guard takes: (nothing), --notify, verify, log [n], selftest [folder]\n");
    return 2;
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
        "  kiyoctl preset screen [save|fresh]  filming a monitor: short manual exposure, no glow;\n"
        "                               save keeps the focus autofocus found, later runs put it back\n"
        "  kiyoctl preset default       everything back to the camera's defaults\n"
        "  kiyoctl save [file]          write the current settings (default %%USERPROFILE%%\\.kiyoctl)\n"
        "  kiyoctl load [file]          put saved settings back, e.g. after a replug\n"
        "  kiyoctl watch [file]         stay running and load them every time the camera is plugged in\n"
        "                               (also puts GAMER apps back within 2 s if Kiyo Studio dies)\n"
        "  kiyoctl info                 model, zoom range (degrees wide), pan/tilt\n"
        "  kiyoctl models               the Razer Kiyo models kiyoctl knows\n"
        "  kiyoctl fov [wide|medium|narrow]  field of view through zoom\n"
        "  kiyoctl pantilt [<pan> <tilt> | center]  move the digital pan/tilt (degrees)\n"
        "  kiyoctl zoom-preset <1-5> [save] | list  keep and recall zoom + pan/tilt\n"
        "  kiyoctl razer <setting> <v>  Kiyo Pro: fov wide|medium|narrow, hdr on|off, hdr-mode dark|bright,\n"
        "                               af responsive|passive. Kiyo Pro Ultra: mirror, denoise-3d|2d,\n"
        "                               lens-correction, face-focus on|off, metering, tracking, ev, iso,\n"
        "                               shutter. save-to-camera --yes keeps them across a replug\n"
        "  kiyoctl razer --bytes [--pro] <setting> <v>  print the command bytes, send nothing\n"
        "  kiyoctl guard [--notify]     log every camera plug, app start/stop and setting change\n"
        "  kiyoctl guard verify | log [n] | selftest [folder]  check the log chain, show it, check the install\n"
        "  kiyoctl privacy on|off|toggle|status  Kiyo Studio kill switch: apps get \"Camera off\"\n"
        "  kiyoctl gamer on|off         Kiyo Studio GAMER: while a game runs, other apps get lower priority\n"
        "  kiyoctl gamer status|stats   state, game, apps lowered (stats: sweep times too)\n"
        "  kiyoctl gamer restore        put every lowered app back now (also after a crash)\n"
        "  kiyoctl allow [list]         apps and their camera permission (Windows' own list)\n"
        "  kiyoctl verify <SHA256SUMS> [folder]  check the installed files against a release\n\n"
        "  -d <n | vid:pid>             pick a camera (default: a Razer Kiyo, else the first)\n\n"
        "Works while another app is using the camera. Changes no firmware.\n", VERSION);
}

int main(int argc, char **argv) {
    const char *pick = NULL;
    int a = 1;
    if (a + 1 < argc && !strcmp(argv[a], "-d")) { pick = argv[a + 1]; a += 2; }
    const char *cmd = a < argc ? argv[a++] : "help";
    if (!strcmp(cmd, "help") || !strcmp(cmd, "-h") || !strcmp(cmd, "--help")) { usage(); return 0; }
    if (!strcmp(cmd, "version") || !strcmp(cmd, "--version")) { printf("%s\n", VERSION); return 0; }
    if (!strcmp(cmd, "razer") && a < argc && !strcmp(argv[a], "--bytes")) {
        int pro = a + 1 < argc && !strcmp(argv[a + 1], "--pro"), b = a + 1 + pro;
        return cmd_razer_bytes(pro, b < argc ? argv[b] : NULL, b + 1 < argc ? argv[b + 1] : NULL);
    }
    if (!strcmp(cmd, "verify")) return cmd_verify(argc - a, argv + a);
    if (!strcmp(cmd, "privacy")) return cmd_privacy(argc - a, argv + a);
    if (!strcmp(cmd, "gamer")) return cmd_gamer(argc - a, argv + a);
    if (!strcmp(cmd, "allow")) return cmd_allow(argc - a, argv + a);
    if (!strcmp(cmd, "guard")) {
        if (FAILED(CoInitializeEx(NULL, COINIT_MULTITHREADED))) { fprintf(stderr, "kiyoctl: cannot start COM\n"); return 1; }
        return cmd_guard_main(argc - a, argv + a);
    }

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
    if (!strcmp(cmd, "preset") && x) return cmd_preset(cam, x, y);
    if (!strcmp(cmd, "info")) return cmd_info(cam);
    if (!strcmp(cmd, "pantilt")) return cmd_pantilt(cam, x, y);
    if (!strcmp(cmd, "fov")) return cmd_fov(cam, x);
    if (!strcmp(cmd, "zoom-preset")) return cmd_zoom_preset(cam, argc - a, argv + a);
    if (!strcmp(cmd, "razer")) return cmd_razer(cam, x, y);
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
