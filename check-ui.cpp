/* Kiyo Studio for Windows CHECK window: pick a call window (Zoom, Meet, Teams, a browser) or a camera and read
 * a live score for how likely the face in it is generated or face-swapped. A heuristic, never proof.
 * Win32 + GDI in the app's dark look; windows are read with PrintWindow (else the screen under them), cameras with
 * Media Foundation. Frames stay in memory on this PC: nothing is saved or uploaded. The analyzer is
 * check-signals.cpp, the face points the MediaPipe mesh (mp.h). In-box Windows only. */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <wchar.h>
#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "check.h"
#include "check-signals.h"
#include "ml.h"

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "msimg32.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mf.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

namespace {

/* ---------- theme (the app's Theme.swift colours) ---------- */
COLORREF hex(unsigned v) { return RGB((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF); }
const COLORREF C_CANVAS = hex(0x090B0A), C_SURFACE = hex(0x0E1210), C_RAISED = hex(0x141A16), C_BORDER = hex(0x202922),
               C_NEON = hex(0x44D62C), C_TEXT = hex(0xF1F7F2), C_SECOND = hex(0x8E9B91), C_DANGER = hex(0xFF4655),
               C_YELLOW = hex(0xFFD60A);

/* Apps that carry video calls, by exe name; the picker shows these first ("Show all windows" lists the rest). */
const std::map<std::wstring, std::wstring> CALL_APPS = {
    {L"zoom.exe", L"Zoom"}, {L"ms-teams.exe", L"Teams"}, {L"teams.exe", L"Teams"}, {L"chrome.exe", L"Chrome"},
    {L"msedge.exe", L"Edge"}, {L"firefox.exe", L"Firefox"}, {L"brave.exe", L"Brave"}, {L"opera.exe", L"Opera"},
    {L"arc.exe", L"Arc"}, {L"discord.exe", L"Discord"}, {L"slack.exe", L"Slack"}, {L"whatsapp.exe", L"WhatsApp"},
    {L"whatsapp.root.exe", L"WhatsApp"}, {L"ciscocollabhost.exe", L"Webex"}, {L"webexmta.exe", L"Webex"},
    {L"atmgr.exe", L"Webex"}, {L"skype.exe", L"Skype"}, {L"signal.exe", L"Signal"}, {L"telegram.exe", L"Telegram"},
};

std::wstring fmt(const wchar_t *f, ...) {
    wchar_t b[512];
    va_list a;
    va_start(a, f);
    _vsnwprintf_s(b, 512, _TRUNCATE, f, a);
    va_end(a);
    return b;
}

double now_s() {
    static LARGE_INTEGER fq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)fq.QuadPart;
}

std::wstring exe_of(DWORD pid) {
    std::wstring r;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return r;
    wchar_t b[MAX_PATH];
    DWORD n = MAX_PATH;
    if (QueryFullProcessImageNameW(p, 0, b, &n)) {
        r = b;
        size_t s = r.find_last_of(L"\\/");
        if (s != std::wstring::npos) r = r.substr(s + 1);
        for (auto &c : r) c = (wchar_t)towlower(c);
    }
    CloseHandle(p);
    return r;
}

struct EnumCtx { bool all; DWORD me; std::vector<CheckWin> *out; };

BOOL CALLBACK child_pid(HWND c, LPARAM lp) {
    DWORD *pp = (DWORD *)lp, pid = 0;
    GetWindowThreadProcessId(c, &pid);
    if (pid && pid != pp[0]) { pp[1] = pid; return FALSE; }
    return TRUE;
}

BOOL CALLBACK enum_win(HWND h, LPARAM lp) {
    EnumCtx *e = (EnumCtx *)lp;
    if (!IsWindowVisible(h) || IsIconic(h) || GetWindow(h, GW_OWNER)) return TRUE;
    if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked) return TRUE;
    wchar_t cls[64] = L"";
    GetClassNameW(h, cls, 64);
    if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") || !wcscmp(cls, L"Shell_TrayWnd")) return TRUE;
    RECT r;
    GetWindowRect(h, &r);
    if (r.right - r.left < 240 || r.bottom - r.top < 180) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid == e->me) return TRUE;
    std::wstring exe = exe_of(pid);
    if (exe == L"applicationframehost.exe") {   // a Store app: its real process owns a child window
        DWORD pp[2] = {pid, 0};
        EnumChildWindows(h, child_pid, (LPARAM)pp);
        if (pp[1]) exe = exe_of(pp[1]);
    }
    auto it = CALL_APPS.find(exe);
    bool call = it != CALL_APPS.end();
    if (!call && !e->all) return TRUE;
    std::wstring app = call ? it->second : exe.empty() ? L"App" : exe.substr(0, exe.size() > 4 ? exe.size() - 4 : exe.size());
    if (!call && !app.empty()) app[0] = (wchar_t)towupper(app[0]);
    wchar_t t[256] = L"";
    GetWindowTextW(h, t, 256);
    std::wstring title = t[0] ? t : fmt(L"Window %u", (unsigned)(UINT_PTR)h);
    e->out->push_back({h, app, title, call});
    return TRUE;
}

/* ---------- window frames ---------- */
struct Dib {
    HDC dc = nullptr;
    HBITMAP bm = nullptr;
    HGDIOBJ old = nullptr;
    void *bits = nullptr;
    int w = 0, h = 0;
    bool make(int nw, int nh) {
        if (dc && nw == w && nh == h) return true;
        free_();
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth = nw;
        bi.bmiHeader.biHeight = -nh;   // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        HDC s = GetDC(nullptr);
        dc = CreateCompatibleDC(s);
        bm = CreateDIBSection(s, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        ReleaseDC(nullptr, s);
        if (!dc || !bm) { free_(); return false; }
        old = SelectObject(dc, bm);
        w = nw; h = nh;
        return true;
    }
    void free_() {
        if (dc && old) SelectObject(dc, old);
        if (bm) DeleteObject(bm);
        if (dc) DeleteDC(dc);
        dc = nullptr; bm = nullptr; old = nullptr; bits = nullptr; w = h = 0;
    }
    ~Dib() { free_(); }
};

bool all_dark(const unsigned char *p, int w, int h) {
    for (int y = 0; y < h; y += 17)
        for (int x = 0; x < w; x += 13) {
            const unsigned char *q = p + ((size_t)y * w + x) * 4;
            if (q[0] > 8 || q[1] > 8 || q[2] > 8) return false;
        }
    return true;
}

/* ---------- face mesh, loaded once ---------- */
std::mutex g_cfg;
std::wstring g_models;
std::atomic<bool> g_mp_tried{false};

std::wstring models_dir() {
    {
        std::lock_guard<std::mutex> l(g_cfg);
        if (!g_models.empty()) return g_models;
    }
    wchar_t b[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, b, MAX_PATH);
    std::wstring d(b, n);
    size_t s = d.find_last_of(L"\\/");
    return (s == std::wstring::npos ? std::wstring(L".") : d.substr(0, s)) + L"\\models";
}

} // namespace

void check_list_windows(bool all, std::vector<CheckWin> &out) {
    out.clear();
    EnumCtx e{all, GetCurrentProcessId(), &out};
    EnumWindows(enum_win, (LPARAM)&e);
    std::stable_sort(out.begin(), out.end(), [](const CheckWin &a, const CheckWin &b) {
        if (a.call != b.call) return a.call;
        return a.app < b.app;
    });
}

std::wstring check_grab_window(void *hwnd, std::vector<unsigned char> &bgra, int &w, int &h, int maxw) {
    static thread_local Dib full, reduced;
    HWND hw = (HWND)hwnd;
    if (!IsWindow(hw)) return L"The window closed";
    if (IsIconic(hw)) return L"The window is minimized: restore it to check it";
    RECT r, ext;
    GetWindowRect(hw, &r);
    if (FAILED(DwmGetWindowAttribute(hw, DWMWA_EXTENDED_FRAME_BOUNDS, &ext, sizeof ext))) ext = r;
    int fw = r.right - r.left, fh = r.bottom - r.top;
    if (fw < 16 || fh < 16 || fw > 16384 || fh > 16384) return L"The window has no picture";
    if (!full.make(fw, fh)) return L"Out of memory for the window picture";
    // PW_RENDERFULLCONTENT (2): also windows drawn with DirectComposition (Chrome, Teams, Zoom).
    bool ok = PrintWindow(hw, full.dc, 2) != 0;
    GdiFlush();
    if (!ok) {   // without DWM composition (a remote or service session): the classic WM_PRINT path
        ok = PrintWindow(hw, full.dc, 0) != 0;
        GdiFlush();
    }
    if (!ok || all_dark((const unsigned char *)full.bits, fw, fh)) {   // some apps draw nothing for PrintWindow
        HDC s = GetDC(nullptr);
        ok = BitBlt(full.dc, 0, 0, fw, fh, s, r.left, r.top, SRCCOPY | CAPTUREBLT) != 0;
        ReleaseDC(nullptr, s);
        GdiFlush();
        if (!ok) return L"Cannot read the window";
    }
    // Crop the invisible resize borders (the extended frame is what is on screen).
    int cx = std::max(0, (int)(ext.left - r.left)), cy = std::max(0, (int)(ext.top - r.top));
    int cw = std::min(fw - cx, (int)(ext.right - ext.left)), ch = std::min(fh - cy, (int)(ext.bottom - ext.top));
    if (cw < 16 || ch < 16) { cx = cy = 0; cw = fw; ch = fh; }
    double scale = std::min(1.0, (double)maxw / cw);   // analyse at most maxw px wide
    int ow = std::max(16, (int)(cw * scale)), oh = std::max(16, (int)(ch * scale));
    const unsigned char *src = (const unsigned char *)full.bits;
    int srow = fw * 4, sx = cx, sy = cy;
    if (ow != cw) {
        if (!reduced.make(ow, oh)) return L"Out of memory for the window picture";
        SetStretchBltMode(reduced.dc, HALFTONE);
        SetBrushOrgEx(reduced.dc, 0, 0, nullptr);
        StretchBlt(reduced.dc, 0, 0, ow, oh, full.dc, cx, cy, cw, ch, SRCCOPY);
        GdiFlush();
        src = (const unsigned char *)reduced.bits;
        srow = ow * 4; sx = sy = 0;
    }
    w = ow; h = oh;
    bgra.resize((size_t)w * h * 4);
    for (int y = 0; y < h; y++) memcpy(&bgra[(size_t)y * w * 4], src + (size_t)(sy + y) * srow + (size_t)sx * 4, (size_t)w * 4);
    return L"";
}

int check_face(const unsigned char *bgra, int w, int h, MpFace *face, std::wstring &why) {
    int n = mp_face(bgra, w, h, face);
    if (n < 0 && !g_mp_tried.exchange(true)) {   // nothing loaded the mesh yet: load it once
        mp_init(models_dir().c_str());
        n = mp_face(bgra, w, h, face);
    }
    if (n < 0) {
        const wchar_t *y = mp_why();
        why = std::wstring(L"Face mesh is off") + (y && *y ? std::wstring(L": ") + y : std::wstring(L": no models in ") + models_dir());
    } else why.clear();
    return n;
}

namespace {

/* ---------- cameras (Media Foundation) ---------- */
struct CamInfo { std::wstring name, link; };

void list_cameras(std::vector<CamInfo> &out) {
    out.clear();
    IMFAttributes *q = nullptr;
    IMFActivate **devs = nullptr;
    UINT32 n = 0;
    if (FAILED(MFCreateAttributes(&q, 1))) return;
    q->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    if (SUCCEEDED(MFEnumDeviceSources(q, &devs, &n))) {
        for (UINT32 i = 0; i < n; i++) {
            WCHAR *link = nullptr, *name = nullptr;
            UINT32 len = 0;
            devs[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &link, &len);
            devs[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &len);
            if (link && name) out.push_back({name, link});
            CoTaskMemFree(link);
            CoTaskMemFree(name);
            devs[i]->Release();
        }
        CoTaskMemFree(devs);
    }
    q->Release();
}

struct Camera {
    IMFMediaSource *src = nullptr;
    IMFSourceReader *rd = nullptr;
    UINT32 w = 0, h = 0;
    std::wstring open(const std::wstring &link) {
        IMFAttributes *a = nullptr;
        MFCreateAttributes(&a, 2);
        a->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
        a->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, link.c_str());
        HRESULT hr = MFCreateDeviceSource(a, &src);
        a->Release();
        if (FAILED(hr)) return L"Cannot open the camera (unplugged, or blocked in Windows camera privacy settings)";
        IMFAttributes *ra = nullptr;
        MFCreateAttributes(&ra, 1);
        ra->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        hr = MFCreateSourceReaderFromMediaSource(src, ra, &rd);
        ra->Release();
        if (FAILED(hr)) return L"Camera busy: another app holds it";
        // Up to 1280x720 at 15 fps or more (the Mac analyses 1280 px wide at most).
        DWORD best = (DWORD)-1;
        UINT64 bestpx = 0;
        IMFMediaType *t = nullptr;
        for (DWORD i = 0; SUCCEEDED(rd->GetNativeMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, i, &t)); i++) {
            UINT32 tw = 0, th = 0, num = 0, den = 1;
            MFGetAttributeSize(t, MF_MT_FRAME_SIZE, &tw, &th);
            MFGetAttributeRatio(t, MF_MT_FRAME_RATE, &num, &den);
            UINT64 px = (UINT64)tw * th;
            if (tw <= 1280 && th <= 720 && den && num / den >= 15 && px > bestpx) { bestpx = px; best = i; }
            t->Release();
        }
        if (best != (DWORD)-1 && SUCCEEDED(rd->GetNativeMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, best, &t))) {
            rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, t);
            t->Release();
        }
        IMFMediaType *o = nullptr;
        MFCreateMediaType(&o);
        o->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        o->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        hr = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, o);
        o->Release();
        if (FAILED(hr)) return L"The camera gives no picture Windows can convert";
        IMFMediaType *cur = nullptr;
        if (SUCCEEDED(rd->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur))) {
            MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &w, &h);
            cur->Release();
        }
        return w && h ? L"" : L"The camera gives no picture size";
    }
    std::wstring read(std::vector<unsigned char> &px) {
        DWORD flags = 0;
        IMFSample *s = nullptr;
        if (FAILED(rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, nullptr, &s)))
            return L"Camera stopped (another app may hold it: Kiyo Studio's own preview does; pick Kiyo Studio preview)";
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) { if (s) s->Release(); return L"Camera stopped"; }
        if (!s) return L"-";   // a gap, no frame
        IMFMediaBuffer *b = nullptr;
        std::wstring err = L"-";
        if (SUCCEEDED(s->ConvertToContiguousBuffer(&b))) {
            IMF2DBuffer *b2 = nullptr;
            BYTE *p = nullptr;
            LONG pitch = 0;
            DWORD len = 0;
            bool l2 = SUCCEEDED(b->QueryInterface(IID_PPV_ARGS(&b2))) && SUCCEEDED(b2->Lock2D(&p, &pitch));
            if (!l2 && SUCCEEDED(b->Lock(&p, nullptr, &len))) pitch = (LONG)w * 4;
            if (p) {
                px.resize((size_t)w * h * 4);
                for (UINT32 y = 0; y < h; y++) memcpy(&px[(size_t)y * w * 4], p + (LONG_PTR)y * pitch, (size_t)w * 4);
                err.clear();
            }
            if (l2) b2->Unlock2D(); else if (p) b->Unlock();
            if (b2) b2->Release();
            b->Release();
        }
        s->Release();
        return err;
    }
    ~Camera() {
        if (rd) rd->Release();
        if (src) { src->Shutdown(); src->Release(); }
    }
};

/* ---------- shared state (UI thread <-> worker) ---------- */
enum Src { S_WINDOW, S_CAMERA, S_FEED };

struct Shared {
    std::mutex mx;
    CheckResult res;
    std::vector<unsigned char> prev;   // small BGRA copy for the preview
    int pw = 0, ph = 0;
    MpFace face{};
    int nface = 0;
    std::wstring err;
    int frames = 0, analysed = 0;
};
Shared g_sh;

std::atomic<bool> g_run{false}, g_posted{false}, g_feed_want{false};
std::atomic<double> g_feed_seen{0};
std::thread g_worker;

std::mutex g_feed_mx;
std::vector<unsigned char> g_feed;
int g_feed_w = 0, g_feed_h = 0;
double g_feed_t = 0;

HWND g_wnd;

void set_err(const std::wstring &e) {
    std::lock_guard<std::mutex> l(g_sh.mx);
    g_sh.err = e;
}

void publish(const CheckResult &r, const std::vector<unsigned char> &px, int w, int h, const MpFace &f, int nf) {
    int pw = std::min(w, 480), ph = std::max(1, (int)((double)h * pw / w));
    std::lock_guard<std::mutex> l(g_sh.mx);
    g_sh.res = r;
    g_sh.prev.resize((size_t)pw * ph * 4);
    for (int y = 0; y < ph; y++) {
        const unsigned char *s = &px[(size_t)(y * h / ph) * w * 4];
        unsigned char *d = &g_sh.prev[(size_t)y * pw * 4];
        for (int x = 0; x < pw; x++) memcpy(d + x * 4, s + (size_t)(x * w / pw) * 4, 4);
    }
    g_sh.pw = pw; g_sh.ph = ph;
    g_sh.face = f;
    g_sh.nface = nf;
    g_sh.analysed++;
}

void worker(Src kind, HWND target, std::wstring link) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ml_thread_init();
    MFStartup(MF_VERSION);
    {
        Camera cam;   // closed before MFShutdown
        std::wstring e;
        if (kind == S_CAMERA) e = cam.open(link);
        if (!e.empty()) { set_err(e); g_run = false; }
        CheckAnalyzer an;
        std::vector<unsigned char> px;
        int w = 0, h = 0;
        double lastT = 0, lastFeed = 0;
        MpFace face{};
        std::wstring why;
        while (g_run) {
            double t0 = now_s();
            if (kind == S_WINDOW) {
                e = check_grab_window(target, px, w, h);
                if (!e.empty()) { set_err(e); if (!IsWindow(target)) break; Sleep(500); continue; }
            } else if (kind == S_CAMERA) {
                e = cam.read(px);
                if (e == L"-") continue;
                if (!e.empty()) { set_err(e); break; }
                w = (int)cam.w; h = (int)cam.h;
            } else {
                bool got = false;
                {
                    std::lock_guard<std::mutex> l(g_feed_mx);
                    if (g_feed_t > lastFeed && g_feed_w > 0) {
                        lastFeed = g_feed_t; px = g_feed; w = g_feed_w; h = g_feed_h; got = true;
                    }
                }
                if (!got) {
                    if (now_s() - g_feed_seen.load() > 3) set_err(L"No frames from Kiyo Studio's preview: is the camera on?");
                    Sleep(10);
                    continue;
                }
            }
            double t = now_s();
            { std::lock_guard<std::mutex> l(g_sh.mx); g_sh.frames++; }
            if (t - lastT >= 1 / 15.5) {   // 15 fps is enough for pulse and blinks
                lastT = t;
                int nf = check_face(px.data(), w, h, &face, why);
                const CheckResult &r = an.process(px.data(), w, h, w * 4, t, &face, std::max(0, nf));
                set_err(why);
                publish(r, px, w, h, face, std::max(0, nf));
                if (!g_posted.exchange(true)) PostMessageW(g_wnd, WM_APP + 1, 0, 0);
            }
            if (kind == S_WINDOW) {   // a window: grab at ~15 fps, no faster
                double left = 1 / 15.0 - (now_s() - t0);
                if (left > 0.002) Sleep((DWORD)(left * 1000));
            }
        }
    }
    MFShutdown();
    if (SUCCEEDED(co)) CoUninitialize();
    g_run = false;
    if (!g_posted.exchange(true) && IsWindow(g_wnd)) PostMessageW(g_wnd, WM_APP + 1, 0, 0);
}

/* ---------- UI state ---------- */
std::vector<CheckWin> g_wins;
std::vector<CamInfo> g_cams;
bool g_all = false;
int g_sel = -1, g_cam = 0, g_list_top = 0;
bool g_running = false;
std::wstring g_source;
double g_fps = 0, g_cpu = 0;
CheckResult g_res;
ULONGLONG g_cpu_last = 0;
double g_wall_last = 0;
double g_scale = 1;
HFONT f_title, f_ui, f_uib, f_small, f_tiny, f_mono, f_monob, f_monos, f_big;
POINT g_mouse = {-1, -1};
const UINT TIMER_TICK = 1;
const int LIST_ROWS = 7;

struct Hit { RECT r; std::wstring id; int arg; };
std::vector<Hit> g_hits;

int S(double v) { return (int)(v * g_scale + 0.5); }
HFONT mkfont(int px, int weight, const wchar_t *face) {
    return CreateFontW(-S(px), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
}
void make_fonts() {
    HFONT all[] = {f_title, f_ui, f_uib, f_small, f_tiny, f_mono, f_monob, f_monos, f_big};
    for (HFONT f : all) if (f) DeleteObject(f);
    f_title = mkfont(15, FW_BOLD, L"Segoe UI");
    f_ui = mkfont(12, FW_NORMAL, L"Segoe UI");
    f_uib = mkfont(11, FW_SEMIBOLD, L"Segoe UI");
    f_small = mkfont(11, FW_NORMAL, L"Segoe UI");
    f_tiny = mkfont(10, FW_NORMAL, L"Segoe UI");
    f_mono = mkfont(10, FW_NORMAL, L"Consolas");
    f_monob = mkfont(10, FW_BOLD, L"Consolas");
    f_monos = mkfont(9, FW_BOLD, L"Consolas");
    f_big = mkfont(30, FW_BLACK, L"Consolas");
}

void fill(HDC d, RECT r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    FillRect(d, &r, b);
    DeleteObject(b);
}
void angular(HDC d, RECT r, COLORREF bg, COLORREF ln, int cut = 8) {
    int c = S(cut);
    POINT pt[6] = {{r.left + c, r.top}, {r.right - 1, r.top}, {r.right - 1, r.bottom - 1 - c},
                   {r.right - 1 - c, r.bottom - 1}, {r.left, r.bottom - 1}, {r.left, r.top + c}};
    HBRUSH b = bg == CLR_INVALID ? (HBRUSH)GetStockObject(NULL_BRUSH) : CreateSolidBrush(bg);
    HPEN p = CreatePen(PS_SOLID, 1, ln);
    HGDIOBJ ob = SelectObject(d, b), op = SelectObject(d, p);
    Polygon(d, pt, 6);
    SelectObject(d, ob);
    SelectObject(d, op);
    if (bg != CLR_INVALID) DeleteObject(b);
    DeleteObject(p);
}
void text(HDC d, const std::wstring &s, RECT r, HFONT f, COLORREF c, UINT fm = DT_LEFT | DT_VCENTER | DT_SINGLELINE) {
    SelectObject(d, f);
    SetTextColor(d, c);
    SetBkMode(d, TRANSPARENT);
    DrawTextW(d, s.c_str(), (int)s.size(), &r, fm | DT_NOPREFIX);
}
int text_w(HDC d, const std::wstring &s, HFONT f) {
    SelectObject(d, f);
    SIZE sz;
    GetTextExtentPoint32W(d, s.c_str(), (int)s.size(), &sz);
    return sz.cx;
}
int text_h(HDC d, const std::wstring &s, int width, HFONT f) {
    RECT r = {0, 0, width, 0};
    SelectObject(d, f);
    DrawTextW(d, s.c_str(), (int)s.size(), &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    return r.bottom;
}
bool hover(RECT r) { return PtInRect(&r, g_mouse) != 0; }

struct Flow { HDC d; int x, w, y; };
void section(Flow &f, const std::wstring &title, const std::wstring &trailing = L"") {
    f.y += S(8);
    RECT r = {f.x, f.y, f.x + f.w, f.y + S(18)};
    std::wstring t = title;
    for (auto &ch : t) ch = (wchar_t)towupper(ch);
    text(f.d, t, r, f_monob, C_NEON);
    if (!trailing.empty()) text(f.d, trailing, r, f_mono, C_SECOND, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    f.y += S(22);
}
void para(Flow &f, const std::wstring &s, COLORREF c, HFONT font, int inset = 0) {
    int h = text_h(f.d, s, f.w - 2 * inset, font);
    RECT r = {f.x + inset, f.y, f.x + f.w - inset, f.y + h};
    text(f.d, s, r, font, c, DT_LEFT | DT_WORDBREAK);
    f.y += h + S(5);
}
int button(HDC d, int x, int y, const std::wstring &label, const std::wstring &id, bool enabled = true, int arg = 0) {
    int bw = text_w(d, label, f_monob) + S(22);
    RECT r = {x, y, x + bw, y + S(26)};
    COLORREF col = enabled ? C_NEON : C_BORDER;
    angular(d, r, enabled && hover(r) ? hex(0x18251A) : CLR_INVALID, col, 6);
    text(d, label, r, f_monob, enabled ? C_NEON : C_SECOND, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (enabled) g_hits.push_back({r, id, arg});
    return bw;
}
COLORREF mix(COLORREF a, COLORREF b, double t) {
    return RGB((int)(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * t), (int)(GetGValue(a) + (GetGValue(b) - GetGValue(a)) * t),
               (int)(GetBValue(a) + (GetBValue(b) - GetBValue(a)) * t));
}
COLORREF tint(bool has, double real) {
    if (!has) return C_SECOND;
    return real > 70 ? C_NEON : real > 40 ? C_YELLOW : C_DANGER;
}
void grad(HDC d, RECT r, COLORREF a, COLORREF b) {
    TRIVERTEX v[2] = {{r.left, r.top, (COLOR16)(GetRValue(a) << 8), (COLOR16)(GetGValue(a) << 8), (COLOR16)(GetBValue(a) << 8), 0},
                      {r.right, r.bottom, (COLOR16)(GetRValue(b) << 8), (COLOR16)(GetGValue(b) << 8), (COLOR16)(GetBValue(b) << 8), 0}};
    GRADIENT_RECT g = {0, 1};
    GradientFill(d, v, 2, &g, 1, GRADIENT_FILL_RECT_H);
}

/* The needle: where the whole check lands between AI / edited (left) and real (right). Not a probability. */
void gauge(Flow &f, const CheckResult &r) {
    double real = 100 - r.score;
    HDC d = f.d;
    std::wstring num = r.has_score ? fmt(L"%.0f", real) : L"\x2013";
    int nw = text_w(d, num, f_big);
    text(d, num, {f.x, f.y, f.x + nw, f.y + S(36)}, f_big, tint(r.has_score, real), DT_LEFT | DT_BOTTOM | DT_SINGLELINE);
    text(d, L"/ 100 toward REAL", {f.x + nw + S(6), f.y, f.x + f.w, f.y + S(32)}, f_tiny, C_SECOND, DT_LEFT | DT_BOTTOM | DT_SINGLELINE);
    f.y += S(40);
    int w = f.w, by = f.y + S(5);
    COLORREF yel = mix(C_CANVAS, C_YELLOW, 0.8);
    grad(d, {f.x, by, f.x + w / 2, by + S(8)}, C_DANGER, yel);
    grad(d, {f.x + w / 2, by, f.x + w, by + S(8)}, yel, C_NEON);
    for (double t : {0.3, 0.7}) fill(d, {f.x + (int)(w * t) - 1, by, f.x + (int)(w * t) + 1, by + S(8)}, C_CANVAS);
    if (r.has_score) {
        int nx = f.x + std::max(0, std::min(w - S(3), (int)(w * real / 100 - S(1.5))));
        fill(d, {nx - S(2), f.y - S(1), nx + S(5), f.y + S(19)}, mix(C_CANVAS, tint(true, real), 0.35));
        fill(d, {nx, f.y, nx + S(3), f.y + S(18)}, C_TEXT);
    }
    f.y += S(22);
    RECT lr = {f.x, f.y, f.x + f.w, f.y + S(12)};
    text(d, L"\x25C0 AI / EDITED", lr, f_monos, C_DANGER, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    text(d, L"UNCLEAR", lr, f_monos, C_SECOND, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    text(d, L"REAL \x25B6", lr, f_monos, C_NEON, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    f.y += S(18);
}

/* One diverging bar per sign: left (red) = looks edited or generated, right (green) = looks real.
 * Length = how strongly the sign leans x how much it counts in the score. */
void signal_bars(Flow &f, const std::vector<CheckSignal> &sig) {
    double maxW = 0;
    for (auto &s : sig) maxW = std::max(maxW, s.weight);
    if (sig.empty()) maxW = 1;
    HDC d = f.d;
    for (auto &s : sig) {
        double lean = s.ready ? (0.5 - s.suspicion) * 2 * (s.weight / std::max(maxW, 1e-6)) : 0;   // -1 AI ... +1 real
        int y = f.y, nameW = S(112), valW = S(34);
        text(d, s.name, {f.x, y, f.x + nameW, y + S(14)}, f_uib, C_TEXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        RECT tr = {f.x + nameW, y + S(2), f.x + f.w - valW - S(6), y + S(12)};
        fill(d, tr, C_RAISED);
        int half = (tr.right - tr.left) / 2, mid = tr.left + half;
        if (s.ready) {
            int len = std::max(S(2), (int)(fabs(lean) * half));
            fill(d, lean < 0 ? RECT{mid - len, tr.top, mid, tr.bottom} : RECT{mid, tr.top, mid + len, tr.bottom}, lean < 0 ? C_DANGER : C_NEON);
        } else text(d, L"collecting\x2026", tr, f_monos, C_SECOND, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        fill(d, {mid, tr.top - S(2), mid + 1, tr.bottom + S(2)}, mix(C_CANVAS, C_SECOND, 0.7));
        text(d, s.ready ? fmt(L"%+.0f", lean * 100) : L"\x2013", {f.x + f.w - valW, y, f.x + f.w, y + S(14)}, f_monob,
             !s.ready ? C_SECOND : lean < 0 ? C_DANGER : C_NEON, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        f.y += S(16);
        if (s.ready) {
            RECT dr = {f.x + nameW, f.y, f.x + f.w, f.y + S(26)};
            int h = std::min(S(26), text_h(d, s.detail, dr.right - dr.left, f_tiny));
            dr.bottom = dr.top + h;
            text(d, s.detail, dr, f_tiny, C_SECOND, DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS);
            f.y += h + S(2);
        }
        f.y += S(5);
    }
}

void refresh_lists() {
    HWND keep = g_sel >= 0 && g_sel < (int)g_wins.size() ? (HWND)g_wins[(size_t)g_sel].hwnd : nullptr;
    check_list_windows(g_all, g_wins);
    g_sel = -1;
    for (size_t i = 0; i < g_wins.size(); i++)
        if (g_wins[i].hwnd == keep) g_sel = (int)i;
    if (g_sel < 0 && !g_wins.empty()) g_sel = 0;
    g_list_top = std::max(0, std::min(g_list_top, (int)g_wins.size() - LIST_ROWS));
    std::wstring keepcam = g_cam >= 0 && g_cam < (int)g_cams.size() ? g_cams[(size_t)g_cam].link : L"";
    list_cameras(g_cams);
    if (g_feed_seen.load() > 0 && now_s() - g_feed_seen.load() < 5) g_cams.insert(g_cams.begin(), {L"Kiyo Studio preview", L"feed"});
    g_cam = 0;
    for (size_t i = 0; i < g_cams.size(); i++)
        if (g_cams[i].link == keepcam) g_cam = (int)i;
}

void stop() {
    g_run = false;
    g_feed_want = false;
    if (g_worker.joinable()) g_worker.join();
    g_running = false;
    KillTimer(g_wnd, TIMER_TICK);
}

ULONGLONG cpu_time() {
    FILETIME a, b, k, u;
    GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u);
    return (((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime) + (((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime);
}

void start(Src kind, HWND target, const std::wstring &link, const std::wstring &name) {
    stop();
    {
        std::lock_guard<std::mutex> l(g_sh.mx);
        g_sh.res = CheckResult(); g_sh.prev.clear(); g_sh.pw = g_sh.ph = 0; g_sh.nface = 0; g_sh.err.clear();
        g_sh.frames = g_sh.analysed = 0;
    }
    g_res = CheckResult(); g_fps = 0; g_cpu = 0;
    g_source = name;
    g_running = true;
    g_run = true;
    g_feed_want = kind == S_FEED;
    g_cpu_last = cpu_time(); g_wall_last = now_s();
    g_worker = std::thread(worker, kind, target, link);
    SetTimer(g_wnd, TIMER_TICK, 1000, nullptr);
}

void tick() {
    int n;
    {
        std::lock_guard<std::mutex> l(g_sh.mx);
        n = g_sh.analysed;
        g_sh.analysed = 0; g_sh.frames = 0;
    }
    g_fps = n;
    ULONGLONG c = cpu_time();
    double w = now_s();
    g_cpu = w > g_wall_last ? 100.0 * (double)(c - g_cpu_last) / 1e7 / (w - g_wall_last) : 0;
    g_cpu_last = c; g_wall_last = w;
}

void paint(HDC d, RECT c) {
    g_hits.clear();
    fill(d, c, C_CANVAS);
    CheckResult r;
    std::vector<unsigned char> prev;
    int pw = 0, ph = 0, nface = 0;
    MpFace face;
    std::wstring err;
    {
        std::lock_guard<std::mutex> l(g_sh.mx);
        r = g_sh.res; prev = g_sh.prev; pw = g_sh.pw; ph = g_sh.ph; face = g_sh.face; nface = g_sh.nface; err = g_sh.err;
    }
    if (!g_running && err.empty() && !r.has_score && r.signals.empty()) r = g_res;
    g_res = r;
    int pad = S(18), gap = S(22);
    int colw = (c.right - 2 * pad - gap) / 2;
    // ---- left column: what it is, the window picker, cameras
    Flow f{d, pad, colw, S(10)};
    text(d, L"KIYO STUDIO  \x00B7  CHECK", {f.x, f.y, f.x + f.w, f.y + S(22)}, f_title, C_TEXT);
    f.y += S(24);
    section(f, L"Call check", L"heuristic");
    {
        std::wstring a = L"Reads the other person's video in a call window and scores signs of a generated or swapped face: pulse in the skin, blinking, landmark jitter, blend seams at the face edge, noise mismatch and lighting.";
        std::wstring b = L"A heuristic, never proof. Call apps compress and filter video, so a real person can score high and a good fake can score low. Ask a question only they can answer before you trust or act.";
        std::wstring cpriv = L"Frames stay on this PC in memory. Nothing is saved or uploaded.";
        int in = S(12), tw = f.w - 2 * in;
        int h = text_h(d, a, tw, f_tiny) + text_h(d, b, tw, f_tiny) + text_h(d, cpriv, tw, f_tiny) + S(10) + 2 * in;
        angular(d, {f.x, f.y, f.x + f.w, f.y + h}, C_SURFACE, C_BORDER);
        Flow g{d, f.x + in, tw, f.y + in};
        para(g, a, C_TEXT, f_tiny);
        HFONT fb = mkfont(10, FW_SEMIBOLD, L"Segoe UI");
        para(g, b, C_YELLOW, fb);
        DeleteObject(fb);
        para(g, cpriv, C_SECOND, f_tiny);
        f.y += h;
    }
    section(f, L"Call window", fmt(L"%d found", (int)g_wins.size()));
    {
        int rowh = S(24), h = std::max(1, std::min(LIST_ROWS, (int)g_wins.size())) * rowh + S(16);
        if (g_wins.empty()) h = S(40);
        RECT box = {f.x, f.y, f.x + f.w, f.y + h + S(64)};
        angular(d, box, C_SURFACE, C_BORDER);
        int x = f.x + S(10), y = f.y + S(8), w = f.w - S(20);
        if (g_wins.empty()) {
            text(d, g_all ? L"No windows found." : L"No call window found. Open Zoom, Meet or Teams, or show all windows.",
                 {x, y, x + w, y + S(24)}, f_tiny, C_SECOND, DT_LEFT | DT_WORDBREAK);
            y += S(32);
        } else {
            for (int i = g_list_top; i < (int)g_wins.size() && i < g_list_top + LIST_ROWS; i++) {
                RECT rr = {x, y, x + w, y + rowh - S(2)};
                bool sel = i == g_sel;
                if (sel) angular(d, rr, hex(0x1A3A14), C_NEON, 4);
                else if (hover(rr)) fill(d, rr, C_RAISED);
                const CheckWin &cw = g_wins[(size_t)i];
                std::wstring label = cw.app + L": " + cw.title;
                text(d, label, {rr.left + S(8), rr.top, rr.right - S(6), rr.bottom}, f_small, sel ? C_TEXT : cw.call ? C_TEXT : C_SECOND,
                     DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                g_hits.push_back({rr, L"win", i});
                y += rowh;
            }
            if ((int)g_wins.size() > LIST_ROWS)
                text(d, fmt(L"%d\x2013%d of %d  (scroll)", g_list_top + 1, std::min((int)g_wins.size(), g_list_top + LIST_ROWS), (int)g_wins.size()),
                     {x, y, x + w, y + S(14)}, f_monos, C_SECOND, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            y += S(16);
        }
        // Show all windows (the Mac's ToggleRow)
        RECT tr = {x, y, x + w, y + S(24)};
        text(d, L"Show all windows", {tr.left, tr.top, tr.right - S(50), tr.bottom}, f_ui, C_TEXT);
        RECT sw = {tr.right - S(40), tr.top + S(4), tr.right, tr.top + S(20)};
        angular(d, sw, g_all ? hex(0x1A3A14) : C_SURFACE, g_all ? C_NEON : C_BORDER, 4);
        int k = S(12);
        RECT knob = g_all ? RECT{sw.right - k - S(3), sw.top + S(2), sw.right - S(3), sw.bottom - S(2)}
                          : RECT{sw.left + S(3), sw.top + S(2), sw.left + S(3) + k, sw.bottom - S(2)};
        fill(d, knob, g_all ? C_NEON : C_SECOND);
        g_hits.push_back({tr, L"all", 0});
        y += S(30);
        button(d, x, y, L"REFRESH", L"refresh");
        if (g_running) {
            int bw = text_w(d, L"STOP", f_monob) + S(22);
            button(d, x + w - bw, y, L"STOP", L"stop");
        } else {
            int bw = text_w(d, L"CHECK WINDOW", f_monob) + S(22);
            button(d, x + w - bw, y, L"CHECK WINDOW", L"check", g_sel >= 0);
        }
        f.y = box.bottom;
    }
    section(f, L"Select a camera");
    {
        int in = S(10);
        std::wstring t = L"Run the same check on a camera to see what a real face scores. Try the Kiyo Pro with a STYLE character on to see a generated face.";
        int th = text_h(d, t, f.w - 2 * in, f_tiny);
        // chips, wrapped
        int cx = f.x + in, cy = f.y + in + th + S(8), chiph = S(24), right = f.x + f.w - in;
        std::vector<RECT> chips;
        for (auto &cm : g_cams) {
            int cw = std::min(right - (f.x + in), text_w(d, cm.name, f_monob) + S(20));
            if (cx + cw > right && cx > f.x + in) { cx = f.x + in; cy += chiph + S(6); }
            chips.push_back({cx, cy, cx + cw, cy + chiph});
            cx += cw + S(6);
        }
        int bottom = (g_cams.empty() ? cy + S(18) : cy + chiph) + S(10) + S(26) + in;
        angular(d, {f.x, f.y, f.x + f.w, bottom}, C_SURFACE, C_BORDER);
        text(d, t, {f.x + in, f.y + in, f.x + f.w - in, f.y + in + th}, f_tiny, C_SECOND, DT_LEFT | DT_WORDBREAK);
        if (g_cams.empty()) text(d, L"No camera found.", {f.x + in, cy, right, cy + S(18)}, f_tiny, C_SECOND);
        for (size_t i = 0; i < chips.size(); i++) {
            bool on = (int)i == g_cam;
            angular(d, chips[i], on ? hex(0x1A3A14) : hover(chips[i]) ? C_RAISED : C_SURFACE, on ? C_NEON : C_BORDER, 5);
            text(d, g_cams[i].name, chips[i], f_monob, on ? C_NEON : C_SECOND, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            g_hits.push_back({chips[i], L"cam", (int)i});
        }
        button(d, f.x + in, bottom - in - S(26), L"RUN ANALYSIS", L"camrun", !g_cams.empty());
        f.y = bottom;
    }

    // ---- right column: preview, score, signals
    Flow g{d, pad + colw + gap, colw, S(10)};
    section(g, L"Preview", g_running ? L"live" : L"");
    {
        int bh = g.w * 9 / 16;
        RECT box = {g.x, g.y, g.x + g.w, g.y + bh};
        fill(d, box, hex(0x050706));
        if (pw > 0 && ph > 0) {
            double s = std::min((double)g.w / pw, (double)bh / ph);
            int dw = (int)(pw * s), dh = (int)(ph * s), dx = g.x + (g.w - dw) / 2, dy = g.y + (bh - dh) / 2;
            BITMAPINFO bi = {};
            bi.bmiHeader.biSize = sizeof bi.bmiHeader;
            bi.bmiHeader.biWidth = pw;
            bi.bmiHeader.biHeight = -ph;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            SetStretchBltMode(d, HALFTONE);
            SetBrushOrgEx(d, 0, 0, nullptr);
            StretchDIBits(d, dx, dy, dw, dh, 0, 0, pw, ph, prev.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
            if (nface > 0) {   // the points the check reads: eyes, brows, lips and the jaw line
                static const int pts[] = {33, 7, 163, 144, 145, 153, 154, 155, 133, 173, 157, 158, 159, 160, 161, 246,
                                          263, 249, 390, 373, 374, 380, 381, 382, 362, 398, 384, 385, 386, 387, 388, 466,
                                          70, 63, 105, 66, 107, 300, 293, 334, 296, 336, 61, 40, 37, 0, 267, 270, 291, 321, 314, 17, 84, 91,
                                          234, 93, 132, 58, 172, 136, 150, 149, 176, 148, 152, 377, 400, 378, 379, 365, 397, 288, 361, 323, 454};
                for (int i : pts) {
                    int px = dx + (int)(face.p[i].x * dw), py = dy + (int)(face.p[i].y * dh);
                    fill(d, {px - 1, py - 1, px + 2, py + 2}, C_NEON);
                }
            }
        } else
            text(d, g_running ? L"Waiting for the first frame\x2026" : L"Pick a window or a camera", box, f_mono, C_SECOND,
                 DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        g.y += bh + S(4);
    }
    if (g_running || r.has_score) {
        section(g, L"Score", fmt(L"%.0f fps \x00B7 CPU %.0f%%", g_fps, g_cpu));
        text(d, g_source, {g.x, g.y, g.x + g.w, g.y + S(14)}, f_mono, C_SECOND, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        g.y += S(16);
        gauge(g, r);
        text(d, r.verdict(), {g.x, g.y, g.x + g.w, g.y + S(18)}, f_uib, C_TEXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        g.y += S(22);
        signal_bars(g, r.signals);
        para(g, L"Bars point to what each sign says; longer bars count more. They add up to the needle. Not a probability.", C_SECOND, f_tiny);
    }
    if (!err.empty()) para(g, err, C_DANGER, f_tiny);
}

void click(POINT p) {
    for (auto &h : g_hits) {
        if (!PtInRect(&h.r, p)) continue;
        if (h.id == L"win") g_sel = h.arg;
        else if (h.id == L"cam") g_cam = h.arg;
        else if (h.id == L"all") { g_all = !g_all; refresh_lists(); }
        else if (h.id == L"refresh") refresh_lists();
        else if (h.id == L"stop") stop();
        else if (h.id == L"check" && g_sel >= 0 && g_sel < (int)g_wins.size()) {
            const CheckWin &w = g_wins[(size_t)g_sel];
            start(S_WINDOW, (HWND)w.hwnd, L"", w.app + L": " + w.title);
        } else if (h.id == L"camrun" && g_cam >= 0 && g_cam < (int)g_cams.size()) {
            const CamInfo &cm = g_cams[(size_t)g_cam];
            start(cm.link == L"feed" ? S_FEED : S_CAMERA, nullptr, cm.link, L"Camera: " + cm.name);
        }
        InvalidateRect(g_wnd, nullptr, FALSE);
        return;
    }
}

void set_scale(HWND h) {
    UINT dpi = GetDpiForWindow(h);
    g_scale = dpi ? dpi / 96.0 : 1.0;
    make_fonts();
}

LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_CREATE:
        g_wnd = h;
        set_scale(h);
        return 0;
    case WM_DPICHANGED: {
        g_scale = HIWORD(wp) / 96.0;
        make_fonts();
        RECT *r = (RECT *)lp;
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC d = BeginPaint(h, &ps);
        RECT c;
        GetClientRect(h, &c);
        HDC md = CreateCompatibleDC(d);
        HBITMAP bm = CreateCompatibleBitmap(d, std::max(1L, c.right), std::max(1L, c.bottom));
        HGDIOBJ ob = SelectObject(md, bm);
        paint(md, c);
        BitBlt(d, 0, 0, c.right, c.bottom, md, 0, 0, SRCCOPY);
        SelectObject(md, ob);
        DeleteObject(bm);
        DeleteDC(md);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_PRINTCLIENT: {   // PrintWindow and screenshots
        RECT c;
        GetClientRect(h, &c);
        paint((HDC)wp, c);
        return 0;
    }
    case WM_APP + 1:
        g_posted = false;
        if (!g_run && g_running) { stop(); }
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_TIMER:
        if (wp == TIMER_TICK) { tick(); InvalidateRect(h, nullptr, FALSE); }
        return 0;
    case WM_MOUSEMOVE: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        bool was = false, now = false;
        for (auto &x : g_hits) { if (PtInRect(&x.r, g_mouse)) was = true; if (PtInRect(&x.r, p)) now = true; }
        g_mouse = p;
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        if (was || now) InvalidateRect(h, nullptr, FALSE);
        SetCursor(LoadCursor(nullptr, now ? IDC_HAND : IDC_ARROW));
        return 0;
    }
    case WM_MOUSELEAVE:
        g_mouse = {-1, -1};
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) return TRUE;
        break;
    case WM_LBUTTONDOWN:
        click({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
        return 0;
    case WM_MOUSEWHEEL: {
        int dz = GET_WHEEL_DELTA_WPARAM(wp) > 0 ? -1 : 1;
        g_list_top = std::max(0, std::min(g_list_top + dz, (int)g_wins.size() - LIST_ROWS));
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        mm->ptMinTrackSize = {S(760), S(600)};
        return 0;
    }
    case WM_SIZE:
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        stop();
        g_wnd = nullptr;
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

} // namespace

/* ---------- the API (check.h) ---------- */
void check_set_models(const wchar_t *dir) {
    std::lock_guard<std::mutex> l(g_cfg);
    g_models = dir ? dir : L"";
}

bool check_open() { return g_wnd != nullptr; }

void check_feed(const unsigned char *bgra, int w, int h) {
    g_feed_seen = now_s();
    if (!g_feed_want.load() || !bgra || w < 16 || h < 16) return;
    std::lock_guard<std::mutex> l(g_feed_mx);
    double t = now_s();
    if (t - g_feed_t < 1 / 16.0) return;   // the check reads ~15 fps; skip the copy for the rest
    g_feed.assign(bgra, bgra + (size_t)w * h * 4);
    g_feed_w = w; g_feed_h = h; g_feed_t = t;
}

void check_show(HWND owner) {
    if (g_wnd) {
        if (IsIconic(g_wnd)) ShowWindow(g_wnd, SW_RESTORE);
        SetForegroundWindow(g_wnd);
        return;
    }
    static bool reg = false;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!reg) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = wndproc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hIcon = owner ? (HICON)GetClassLongPtrW(owner, GCLP_HICON) : nullptr;
        wc.hbrBackground = CreateSolidBrush(C_CANVAS);
        wc.lpszClassName = L"KiyoCheck";
        RegisterClassW(&wc);
        reg = true;
    }
    UINT dpi = owner ? GetDpiForWindow(owner) : 96;
    double s = (dpi ? dpi : 96) / 96.0;
    HWND h = CreateWindowExW(0, L"KiyoCheck", L"Kiyo Studio \x00B7 CHECK", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                             (int)(900 * s), (int)(760 * s), owner, nullptr, inst, nullptr);
    if (!h) return;
    BOOL dark = TRUE;
    DwmSetWindowAttribute(h, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    MFStartup(MF_VERSION);   // the camera list; balanced by nothing: MF stays up for the app's own preview anyway
    refresh_lists();
    ShowWindow(h, SW_SHOW);
    UpdateWindow(h);
}
