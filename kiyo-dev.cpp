/* Kiyo Studio for Windows: the DEVICE tab (which camera, which firmware revision and driver, how fast its USB link
 * runs) through SetupAPI and the USB hub's read-only connection query, and speech through SAPI. Read only: nothing
 * here changes a device or a setting. */
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <initguid.h>
#include <devpkey.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <winioctl.h>
#pragma warning(push)
#pragma warning(disable : 4201)
#include <usbioctl.h>
#include <usbiodef.h>
#pragma warning(pop)
#include <sapi.h>
#include <wchar.h>
#include <algorithm>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>
#include "ml.h"

#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "cfgmgr32.lib")
#pragma comment(lib, "sapi.lib")
#pragma comment(lib, "ole32.lib")

static std::wstring dev_prop(HDEVINFO s, SP_DEVINFO_DATA *d, DWORD what) {
    wchar_t b[1024] = {};
    if (!SetupDiGetDeviceRegistryPropertyW(s, d, what, NULL, (BYTE *)b, sizeof b - sizeof(wchar_t), NULL)) return L"";
    return b; /* a multi-string stops at its first entry */
}

/* -1 unknown, else UsbLowSpeed 0 / UsbFullSpeed 1 / UsbHighSpeed 2 / UsbSuperSpeed 3, 4 = SuperSpeed+ */
static int usb_speed(DEVINST inst, DWORD port) {
    DEVINST hub = 0;
    if (CM_Get_Parent(&hub, inst, 0) != CR_SUCCESS) return -1;
    wchar_t hid[MAX_DEVICE_ID_LEN] = {};
    if (CM_Get_Device_IDW(hub, hid, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS) return -1;
    ULONG len = 0;
    if (CM_Get_Device_Interface_List_SizeW(&len, (LPGUID)&GUID_DEVINTERFACE_USB_HUB, hid, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS || len < 2) return -1;
    std::wstring list(len, L'\0');
    if (CM_Get_Device_Interface_ListW((LPGUID)&GUID_DEVINTERFACE_USB_HUB, hid, &list[0], len, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS) return -1;
    HANDLE h = CreateFileW(list.c_str(), GENERIC_WRITE, FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return -1;
    int sp = -1;
    BYTE raw[sizeof(USB_NODE_CONNECTION_INFORMATION_EX) + 32 * sizeof(USB_PIPE_INFO)] = {};
    auto *ci = (USB_NODE_CONNECTION_INFORMATION_EX *)raw;
    ci->ConnectionIndex = port;
    DWORD got = 0;
    if (DeviceIoControl(h, IOCTL_USB_GET_NODE_CONNECTION_INFORMATION_EX, raw, sizeof raw, raw, sizeof raw, &got, NULL)) sp = (int)ci->Speed;
    USB_NODE_CONNECTION_INFORMATION_EX_V2 v2 = {};
    v2.ConnectionIndex = port;
    v2.Length = sizeof v2;
    v2.SupportedUsbProtocols.Usb300 = 1;
    if (DeviceIoControl(h, IOCTL_USB_GET_NODE_CONNECTION_INFORMATION_EX_V2, &v2, sizeof v2, &v2, sizeof v2, &got, NULL)) {
        if (v2.Flags.DeviceIsOperatingAtSuperSpeedPlusOrHigher) sp = 4;
        else if (v2.Flags.DeviceIsOperatingAtSuperSpeedOrHigher) sp = 3;
    }
    CloseHandle(h);
    return sp;
}

static const wchar_t *speed_name(int c) {
    switch (c) {
    case 0: return L"USB 1 low speed (1.5 Mbps)";
    case 1: return L"USB 1 full speed (12 Mbps)";
    case 2: return L"USB 2 (480 Mbps)";
    case 3: return L"USB 3 (5 Gbps)";
    case 4: return L"USB 3 SuperSpeed+ (10 Gbps or more)";
    default: return L"n/a";
    }
}

int dev_list(std::vector<DevInfo> &out) {
    out.clear();
    std::map<std::wstring, DevInfo> by; /* key "vid:pid" */
    HDEVINFO s = SetupDiGetClassDevsW(NULL, L"USB", NULL, DIGCF_PRESENT | DIGCF_ALLCLASSES);
    if (s == INVALID_HANDLE_VALUE) return 0;
    SP_DEVINFO_DATA d = {sizeof d};
    for (DWORD i = 0; SetupDiEnumDeviceInfo(s, i, &d); i++) {
        std::wstring hw = dev_prop(s, &d, SPDRP_HARDWAREID); /* USB\VID_1532&PID_0E05&REV_0002[&MI_00] */
        for (auto &c : hw) c = (wchar_t)towupper(c);
        size_t v = hw.find(L"VID_"), p = hw.find(L"PID_");
        if (v == std::wstring::npos || p == std::wstring::npos) continue;
        std::wstring vid = hw.substr(v + 4, 4), pid = hw.substr(p + 4, 4);
        for (auto &c : vid) c = (wchar_t)towlower(c);
        for (auto &c : pid) c = (wchar_t)towlower(c);
        std::wstring key = vid + L":" + pid;
        bool iface = hw.find(L"&MI_") != std::wstring::npos;
        std::wstring cls = dev_prop(s, &d, SPDRP_CLASS);
        bool cam = cls == L"Camera" || cls == L"Image";
        DevInfo &e = by[key];
        e.vidpid = key;
        size_t r = hw.find(L"REV_");
        if (r != std::wstring::npos && e.rev.empty()) e.rev = hw.substr(r + 4, 4);
        if (!iface) { /* the device itself sits on the hub port */
            DWORD port = 0;
            if (SetupDiGetDeviceRegistryPropertyW(s, &d, SPDRP_ADDRESS, NULL, (BYTE *)&port, sizeof port, NULL)) e.speed_code = usb_speed(d.DevInst, port);
            else e.speed_code = -1;
            e.speed = speed_name(e.speed_code);
        }
        if (cam) {
            std::wstring fn = dev_prop(s, &d, SPDRP_FRIENDLYNAME);
            if (fn.empty()) fn = dev_prop(s, &d, SPDRP_DEVICEDESC);
            e.name = fn;
            wchar_t ver[128] = {};
            DEVPROPTYPE t = 0;
            if (SetupDiGetDevicePropertyW(s, &d, &DEVPKEY_Device_DriverVersion, &t, (BYTE *)ver, sizeof ver - sizeof(wchar_t), NULL, 0)) e.driver = ver;
        }
    }
    SetupDiDestroyDeviceInfoList(s);
    for (auto &kv : by) {
        if (kv.second.name.empty()) continue; /* not a camera */
        if (kv.second.speed.empty()) { kv.second.speed_code = -1; kv.second.speed = speed_name(-1); }
        out.push_back(kv.second);
    }
    std::stable_sort(out.begin(), out.end(), [](const DevInfo &a, const DevInfo &b) {
        return (a.vidpid.rfind(L"1532:", 0) == 0) > (b.vidpid.rfind(L"1532:", 0) == 0);
    });
    return (int)out.size();
}

/* Speech: one thread owns the SAPI voice; ml_say hands it the newest line and cuts off the one being spoken. */
static std::mutex g_smx;
static std::condition_variable g_scv;
static std::wstring g_next;
static bool g_has = false, g_started = false;

static void say_loop() {
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    ISpVoice *v = NULL;
    if (FAILED(CoCreateInstance(CLSID_SpVoice, NULL, CLSCTX_ALL, IID_ISpVoice, (void **)&v))) v = NULL;
    for (;;) {
        std::wstring s;
        {
            std::unique_lock<std::mutex> lk(g_smx);
            g_scv.wait(lk, [] { return g_has; });
            s = g_next;
            g_has = false;
        }
        if (v) v->Speak(s.c_str(), SPF_ASYNC | SPF_PURGEBEFORESPEAK | SPF_IS_NOT_XML, NULL);
    }
}

void ml_say(const std::wstring &s) {
    std::lock_guard<std::mutex> lk(g_smx);
    if (!g_started) { g_started = true; std::thread(say_loop).detach(); }
    g_next = s;
    g_has = true;
    g_scv.notify_one();
}
