/* Kiyo Studio 0.6.1 (included in kiyo-studio.cpp after studio-fx-ui.inc): favorites (pins), the tray mini popup
   and the installed-parts card. Pins live in the settings file (key "Pins", a comma list), like every other setting.
   0.6.1 (Mac parity): any switch or background tile can be pinned (right-click > Pin to screen), and the pins are the one
   row under the picture. The old quick switches are default pins, added once (key "PinsSeeded"), up to PIN_CAP. */

/* ---------- what can be pinned ---------- */
enum PinKind { PIN_SWITCH, PIN_ACTION, PIN_TAB };
struct PinDef { const wchar_t *id, *label; PinKind kind; };
static const PinDef PIN_DEFS[] = {
    {L"mirror", L"MIRROR", PIN_SWITCH},         {L"follow", L"FOLLOW ME", PIN_SWITCH}, {L"fx:eyes", L"EYE CONTACT", PIN_SWITCH},
    {L"privacy", L"CAMERA OFF", PIN_SWITCH},    {L"guard", L"GUARD", PIN_SWITCH},      {L"nudge", L"NUDGE", PIN_ACTION},
    {L"straight", L"STRAIGHT LENS", PIN_ACTION}, {L"fx:reset", L"NO EFFECTS", PIN_ACTION},
    {L"fx:detect", L"DETECTION", PIN_SWITCH},   {L"fx:metrics", L"SKIN METRICS", PIN_SWITCH},
    {L"coach", L"SCREEN COACH", PIN_SWITCH},    {L"coachvoice", L"TALK", PIN_SWITCH},
    {L"gamer", L"GAMER", PIN_SWITCH},
};
/* gestures (fxg:<key>) and background tiles (bg:<key>) are pinnable too; their names come from the effect tables */
static const size_t PIN_CAP = 10;
static const wchar_t *const PIN_DEFAULTS[] = {L"mirror", L"fx:eyes", L"follow", L"bg:blur", L"coach"}; /* the old quick switches, as on the Mac */
static std::wstring pin_upper(std::wstring s) {
    for (auto &c : s) c = (wchar_t)towupper(c);
    return s;
}
static std::vector<std::wstring> g_pins;
static bool g_pins_loaded, g_pins_arrange;

static bool pin_known(const std::wstring &id, std::wstring *label = nullptr, PinKind *kind = nullptr) {
    if (id.rfind(L"tab:", 0) == 0) {
        std::wstring t = id.substr(4);
        for (auto &o : g_order)
            if (o == t) { if (label) *label = t; if (kind) *kind = PIN_TAB; return true; }
        return false;
    }
    for (auto &p : PIN_DEFS)
        if (id == p.id) { if (label) *label = p.label; if (kind) *kind = p.kind; return true; }
    for (int i = 0; i < 8; i++)
        if (id == L"fxg:" + widen(GEST_K[i])) { if (label) *label = pin_upper(GEST_N[i]); if (kind) *kind = PIN_SWITCH; return true; }
    for (int i = 1; i < NK(BG_K); i++) /* 0 is "none": nothing to pin */
        if (id == L"bg:" + widen(BG_K[i])) {
            if (label) *label = i == 1 ? std::wstring(L"BLUR") : pin_upper(BG_N[i]) + L" BG";
            if (kind) *kind = PIN_SWITCH;
            return true;
        }
    return false;
}
/* the pin id for what a hit draws: a switch is its own id, a background tile "fxbg:<n>" is "bg:<key>", a tab "tab:<name>" */
static std::wstring pin_id_of(const Hit &h) {
    if (h.kind == H_TAB) return L"tab:" + h.id;
    if (h.kind != H_BUTTON) return h.id;
    if (h.id.rfind(L"fxbg:", 0) == 0) {
        int n = _wtoi(h.id.c_str() + 5);
        return n > 0 && n < NK(BG_K) ? L"bg:" + widen(BG_K[n]) : L"";
    }
    if (h.id.rfind(L"pin:", 0) == 0) return h.id.substr(h.id.find(L':', 4) + 1);
    return h.id;
}
static void pins_save();
static std::vector<std::wstring> &pins() {
    if (!g_pins_loaded) {
        g_pins_loaded = true;
        std::wstring s = ini_get(L"Pins", L"");
        size_t a = 0;
        while (a <= s.size()) {
            size_t b = s.find(L',', a);
            if (b == std::wstring::npos) b = s.size();
            std::wstring id = s.substr(a, b - a);
            if (!id.empty() && pin_known(id) && std::find(g_pins.begin(), g_pins.end(), id) == g_pins.end()) g_pins.push_back(id);
            a = b + 1;
        }
        if (ini_get(L"PinsSeeded", L"0") != L"1") { /* once: the defaults first, then what was pinned before, up to the cap */
            std::vector<std::wstring> v(std::begin(PIN_DEFAULTS), std::end(PIN_DEFAULTS));
            for (auto &p : g_pins)
                if (std::find(v.begin(), v.end(), p) == v.end()) v.push_back(p);
            if (v.size() > PIN_CAP) v.resize(PIN_CAP);
            g_pins = v;
            pins_save();
            ini_put(L"PinsSeeded", L"1");
        }
    }
    return g_pins;
}
static void pins_save() {
    std::wstring o;
    for (auto &p : pins()) o += (o.empty() ? L"" : L",") + p;
    ini_put(L"Pins", o);
}
static bool pinned(const std::wstring &id) { auto &v = pins(); return std::find(v.begin(), v.end(), id) != v.end(); }
static void pin_toggle(const std::wstring &id) {
    auto &v = pins();
    auto it = std::find(v.begin(), v.end(), id);
    std::wstring label;
    pin_known(id, &label);
    if (it != v.end()) { v.erase(it); set_msg(L"Unpinned " + label + L"."); }
    else if (v.size() >= PIN_CAP) { set_msg(L"Up to 10 pins: unpin one first (its X).", true); return; }
    else { v.push_back(id); set_msg(L"Pinned " + label + L": it is on the preview and the tray menu now."); }
    pins_save();
}
static bool pin_on(const std::wstring &id) {
    if (id == L"mirror") return g_mirror;
    if (id == L"follow") return g_follow;
    if (id == L"privacy") return g_privacy;
    if (id == L"guard") return g_guard_on;
    if (id == L"gamer") return g_gm_on;
    if (id == L"coach") return g_coach_on;
    if (id == L"coachvoice") return g_coach_voice;
    if (id == L"fx:detect") { std::lock_guard<std::mutex> l(g_fxsmx); return g_fx_detect; }
    FxSettings s = fxs_eff(); /* what the effect tabs show */
    if (id == L"fx:eyes") return s.eyes;
    if (id == L"fx:metrics") return s.skinMetrics;
    if (id.rfind(L"bg:", 0) == 0) return widen(s.bg) == id.substr(3);
    for (int i = 0; i < 8; i++)
        if (id == L"fxg:" + widen(GEST_K[i])) return *gest_flag(s, i);
    return false;
}
static void pin_run(const std::wstring &id) {
    PinKind k = PIN_ACTION;
    if (!pin_known(id, nullptr, &k)) return;
    if (id == L"coach") button(L"coach:go");
    else if (id.rfind(L"bg:", 0) == 0) { /* a background chip: on picks it, on again goes back to none */
        std::string b = narrow(id.substr(3));
        fx_edit([b](FxSettings &s) { s.bg = s.bg == b ? "none" : b; });
    } else if (k == PIN_SWITCH) flip_switch(id);
    else if (k == PIN_ACTION) button(id);
    else { g_tab = id.substr(4); g_scroll = 0; window_show(); }
    InvalidateRect(g_wnd, NULL, FALSE);
    if (g_mini) InvalidateRect(g_mini, NULL, FALSE);
}

/* ---------- the one pin row (preview and mini popup) ---------- */
/* The hover card on the pin badge: how pinning works, in four steps (as the Mac's PinHelp). Drawn above the row. */
static void pin_help(HDC d, RECT badge) {
    static const wchar_t *const R[][2] = {
        {L"PIN", L"Right-click any switch, background or tab > Pin to screen (up to 10)"},
        {L"TURN ON", L"Click a chip: it turns green"},
        {L"TURN OFF", L"Click a green chip again"},
        {L"UNPIN", L"Click its X, or right-click > Unpin from screen"},
    };
    int w = S(320), row = S(34), h = S(34) + 4 * row;
    RECT c = {badge.left, badge.top - S(8) - h, badge.left + w, badge.top - S(8)};
    angular(d, c, C_SURFACE, C_NEON, 1, 8);
    text(d, L"PINNED FEATURES", {c.left + S(12), c.top + S(8), c.right - S(12), c.top + S(26)}, f_monob, C_NEON);
    int y = c.top + S(32);
    for (auto &r : R) {
        text(d, r[0], {c.left + S(12), y, c.left + S(92), y + S(16)}, f_monob, C_TEXT);
        text(d, r[1], {c.left + S(92), y, c.right - S(12), y + row}, f_small, C_SECOND, DT_LEFT | DT_WORDBREAK);
        y += row;
    }
}
static int pins_row(HDC d, int x, int y, int right, bool arrange_button) {
    auto &v = pins();
    if (arrange_button && !v.empty()) {
        const wchar_t *l = g_pins_arrange ? L"DONE" : L"ARRANGE";
        int bw = button_w(d, l);
        outline_button(d, {right - bw, y, right, y + S(28)}, l, g_pins_arrange ? C_NEON : C_SECOND, true, L"pins:arrange");
        right -= bw + S(8);
    }
    /* the pin badge starts the row; hovering it shows the help card */
    RECT badge = {x, y, x + S(30), y + S(28)};
    bool help = hover(badge);
    angular(d, badge, C_RAISED, help ? C_NEON : C_BORDER, 1, 6);
    text(d, L"\xD83D\xDCCC", badge, f_monob, help ? C_NEON : C_SECOND, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    x = badge.right + S(8);
    if (v.empty()) text(d, L"Right-click a switch, background or tab > Pin to screen", {x, y, right, y + S(28)}, f_small, C_SECOND, DT_VCENTER | DT_SINGLELINE);
    for (size_t i = 0; i < v.size(); i++) {
        std::wstring label;
        PinKind k = PIN_ACTION;
        pin_known(v[i], &label, &k);
        bool on = k == PIN_SWITCH && pin_on(v[i]);
        std::wstring s = (g_pins_arrange && i ? L"\x25C2 " : L"") + label + (k == PIN_SWITCH ? (on ? L"  ON" : L"  OFF") : L"");
        int bw = text_w(d, s, f_monob) + S(22), xw = S(22);
        if (x + bw + xw > right) break;
        RECT r = {x, y, x + bw, y + S(28)}, xr = {r.right, y, r.right + xw, y + S(28)};
        COLORREF c = on ? C_NEON : C_TEXT;
        angular(d, {r.left, r.top, xr.right, r.bottom}, on ? hex(0x14240F) : C_RAISED, g_pins_arrange ? C_GLOW : on ? C_NEON : C_BORDER, 1, 6);
        text(d, s, r, f_monob, c, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        text(d, L"\x2715", xr, f_monob, hover(xr) ? C_DANGER : C_SECOND, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        g_hits.push_back({r, H_BUTTON, (g_pins_arrange ? L"pin:left:" : L"pin:go:") + v[i], "", 0, 0, {}});
        g_hits.push_back({xr, H_BUTTON, L"pin:x:" + v[i], "", 0, 0, {}});
        x = xr.right + S(8);
    }
    if (help) pin_help(d, badge);
    return y + S(28);
}
static void mini_close();
static bool pins_button(const std::wstring &id) {
    auto starts = [&id](const wchar_t *p) { return id.rfind(p, 0) == 0; };
    if (id == L"pins:arrange") { g_pins_arrange = !g_pins_arrange; return true; }
    if (starts(L"pin:go:")) { pin_run(id.substr(7)); return true; }
    if (starts(L"pin:x:")) { pin_toggle(id.substr(6)); return true; }
    if (starts(L"pin:left:")) {
        auto &v = pins();
        auto it = std::find(v.begin(), v.end(), id.substr(9));
        if (it != v.end() && it != v.begin()) { std::iter_swap(it, it - 1); pins_save(); }
        return true;
    }
    if (id == L"mini:open") { mini_close(); window_show(); return true; }
    return false;
}
/* right-click in the main window: Pin / Unpin what is under the mouse */
static void pin_menu_at(HWND w, POINT p) {
    for (size_t i = g_hits.size(); i-- > 0;) {
        Hit &h = g_hits[i];
        if (!PtInRect(&h.r, p)) continue;
        std::wstring id = pin_id_of(h);
        if (!pin_known(id)) return;
        HMENU mn = CreatePopupMenu();
        AppendMenuW(mn, MF_STRING, 1, pinned(id) ? L"Unpin from screen" : L"Pin to screen");
        POINT s = p;
        ClientToScreen(w, &s);
        int c = TrackPopupMenu(mn, TPM_RETURNCMD | TPM_RIGHTBUTTON, s.x, s.y, 0, w, NULL);
        DestroyMenu(mn);
        if (c == 1) pin_toggle(id);
        InvalidateRect(w, NULL, FALSE);
        return;
    }
}

/* ---------- tray menus ---------- */
static void tray_full_menu(HWND w); /* in kiyo-studio.cpp: every option, Shift+right-click */
static void tray_fav_menu(HWND w) {
    auto &v = pins();
    HMENU mn = CreatePopupMenu();
    for (size_t i = 0; i < v.size(); i++) {
        std::wstring label;
        PinKind k = PIN_ACTION;
        pin_known(v[i], &label, &k);
        if (k == PIN_TAB) label = L"Open " + label;
        AppendMenuW(mn, MF_STRING | (k == PIN_SWITCH && pin_on(v[i]) ? MF_CHECKED : 0), 100 + i, label.c_str());
    }
    if (v.empty()) AppendMenuW(mn, MF_STRING | MF_GRAYED, 0, L"No favorites: right-click a switch in Studio to pin it");
    AppendMenuW(mn, MF_SEPARATOR, 0, NULL);
    AppendMenuW(mn, MF_STRING, 1, L"Open Kiyo Studio");
    AppendMenuW(mn, MF_STRING, 3, L"All options\x2026 (Shift+right-click)");
    AppendMenuW(mn, MF_STRING, 2, L"Quit");
    POINT p;
    GetCursorPos(&p);
    SetForegroundWindow(w);
    int c = TrackPopupMenu(mn, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, p.x, p.y, 0, w, NULL);
    DestroyMenu(mn);
    PostMessageW(w, WM_NULL, 0, 0);
    if (c == 1) window_show();
    else if (c == 2) DestroyWindow(w);
    else if (c == 3) tray_full_menu(w);
    else if (c >= 100 && (size_t)(c - 100) < v.size()) pin_run(v[(size_t)(c - 100)]);
    InvalidateRect(w, NULL, FALSE);
}

/* ---------- the mini popup: one click on the tray icon ---------- */
static std::vector<Hit> g_mini_hits;
static std::vector<BYTE> g_mini_buf, g_mini_fx;
static void mini_paint(HDC d, RECT c) {
    std::swap(g_hits, g_mini_hits);
    g_hits.clear();
    fill(d, c, C_CANVAS);
    angular(d, {c.left, c.top, c.right - 1, c.bottom - 1}, CLR_INVALID, C_NEON);
    int pad = S(10);
    RECT pic = {c.left + pad, c.top + pad, c.right - pad, 0};
    pic.bottom = pic.top + (pic.right - pic.left) * 9 / 16;
    fill(d, pic, hex(0x050706));
    int fw, fh;
    bool have;
    {
        std::lock_guard<std::mutex> l(g_fmx);
        fw = g_fw;
        fh = g_fh;
        have = fw && fh && !g_paused && g_frame.size() >= (size_t)fw * fh * 4;
        if (have) g_mini_buf.assign(g_frame.begin(), g_frame.begin() + (size_t)fw * fh * 4);
    }
    if (have && !g_privacy) {
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth = fw;
        bi.bmiHeader.biHeight = -fh;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        const BYTE *px = g_mini_buf.data();
        if (fx_active()) { g_mini_fx.resize(g_mini_buf.size()); fx_apply(g_mini_buf.data(), g_mini_fx.data(), fw, fh); px = g_mini_fx.data(); }
        int w = pic.right - pic.left, h = pic.bottom - pic.top, dw = w, dh = w * fh / fw;
        if (dh > h) { dh = h; dw = h * fw / fh; }
        int dx = pic.left + (w - dw) / 2, dy = pic.top + (h - dh) / 2;
        SetStretchBltMode(d, HALFTONE);
        SetBrushOrgEx(d, 0, 0, NULL);
        if (g_mirror) StretchDIBits(d, dx + dw - 1, dy, -dw, dh, 0, 0, fw, fh, px, &bi, DIB_RGB_COLORS, SRCCOPY);
        else StretchDIBits(d, dx, dy, dw, dh, 0, 0, fw, fh, px, &bi, DIB_RGB_COLORS, SRCCOPY);
    } else
        text(d, g_privacy ? L"CAMERA OFF" : g_paused ? L"PREVIEW PAUSED" : L"STARTING\x2026", pic, f_monob, g_privacy ? C_GLOW : C_SECOND,
             DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    angular(d, pic, CLR_INVALID, C_BORDER);
    int y = pins_row(d, pic.left, pic.bottom + S(10), pic.right, false) + S(10);
    const wchar_t *l = L"OPEN STUDIO";
    int bw = button_w(d, l);
    outline_button(d, {pic.right - bw, y, pic.right, y + S(26)}, l, C_NEON, true, L"mini:open");
    text(d, L"Double-click the icon: Studio \x00B7 right-click: favorites", {pic.left, y, pic.right - bw - S(8), y + S(26)}, f_small, C_SECOND,
         DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    std::swap(g_hits, g_mini_hits);
}
static void mini_close() {
    if (!g_mini) return;
    HWND m = g_mini;
    g_mini = NULL;
    KillTimer(m, TIMER_MINI);
    DestroyWindow(m);
    if (!IsWindowVisible(g_wnd)) preview_stop(); /* the camera light goes off with the popup */
}
static LRESULT CALLBACK mini_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC d = BeginPaint(w, &ps);
        RECT c;
        GetClientRect(w, &c);
        HDC md = CreateCompatibleDC(d);
        HBITMAP bm = CreateCompatibleBitmap(d, c.right, c.bottom);
        HGDIOBJ ob = SelectObject(md, bm);
        mini_paint(md, c);
        BitBlt(d, 0, 0, c.right, c.bottom, md, 0, 0, SRCCOPY);
        SelectObject(md, ob);
        DeleteObject(bm);
        DeleteDC(md);
        EndPaint(w, &ps);
        if (!IsWindowVisible(g_wnd)) g_frame_posted = false; /* the hidden main window never paints, so the popup takes the next frame */
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_MINI) InvalidateRect(w, NULL, FALSE);
        return 0;
    case WM_MOUSEMOVE: g_mouse = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; return 0;
    case WM_LBUTTONDOWN: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        for (size_t i = g_mini_hits.size(); i-- > 0;)
            if (PtInRect(&g_mini_hits[i].r, p)) { std::wstring id = g_mini_hits[i].id; button(id); break; }
        if (g_mini) InvalidateRect(g_mini, NULL, FALSE);
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) mini_close();
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && g_mini == w) PostMessageW(g_wnd, WM_APP_MINICLOSE, 0, 0);
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}
static void mini_open() {
    if (g_mini) { SetForegroundWindow(g_mini); return; }
    static bool reg;
    if (!reg) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = mini_proc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.lpszClassName = L"KiyoMini";
        reg = RegisterClassW(&wc) != 0;
    }
    POINT p;
    GetCursorPos(&p);
    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), &mi);
    int w = S(360), h = S(300);
    int x = p.x - w / 2, y = p.y - h - S(12);
    RECT wa = mi.rcWork;
    if (x + w > wa.right) x = wa.right - w;
    if (x < wa.left) x = wa.left;
    if (y < wa.top) y = p.y + S(12);
    if (y + h > wa.bottom) y = wa.bottom - h;
    g_mini = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"KiyoMini", L"Kiyo Studio", WS_POPUP, x, y, w, h, NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!g_mini) return;
    ShowWindow(g_mini, SW_SHOW);
    SetForegroundWindow(g_mini);
    SetTimer(g_mini, TIMER_MINI, 66, NULL);
    if (!g_terms_open && !g_paused && !g_cap_run) preview_start();
}

/* ---------- APP tab: what is installed, with per-part UPDATE / REMOVE and UNINSTALL ALL ---------- */
static bool link_registered() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\kiyostudio", 0, KEY_READ, &k)) return false;
    RegCloseKey(k);
    return true;
}
static void link_remove() { RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\kiyostudio"); }

/* Settings > Apps > Installed apps and the Start menu, the way /Applications lists the Mac app: one per-user
   uninstall entry (HKCU, no admin) and one Start menu shortcut. Every start rewrites both, so a moved folder or a
   new version updates the same row instead of adding a second one. UNINSTALL ALL (or Uninstall in Settings, which
   runs "kiyo-studio.exe --uninstall") removes both. */
#define KIYO_UNINSTALL_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\KiyoStudio"
static ULONGLONG dir_bytes(const std::wstring &dir, int depth) {
    ULONGLONG n = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue; /* never follow a link out of the folder */
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (depth < 4) n += dir_bytes(dir + L"\\" + fd.cFileName, depth + 1); }
        else n += ((ULONGLONG)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}
static std::wstring start_menu_link() {
    PWSTR p = NULL;
    std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Programs, 0, NULL, &p))) r = std::wstring(p) + L"\\Kiyo Studio.lnk";
    CoTaskMemFree(p);
    return r;
}
static void app_register(const std::wstring &exe) {
    std::wstring dir = exe.substr(0, exe.find_last_of(L'\\'));
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, KIYO_UNINSTALL_KEY, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
        auto sz = [&](const wchar_t *name, const std::wstring &v) { RegSetValueExW(k, name, 0, REG_SZ, (const BYTE *)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t))); };
        auto dw = [&](const wchar_t *name, DWORD v) { RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE *)&v, sizeof v); };
        sz(L"DisplayName", L"Kiyo Studio");
        sz(L"DisplayVersion", APP_VERSION);
        sz(L"Publisher", L"Mauricio Alonso Moya Tapia");
        sz(L"DisplayIcon", exe + L",0");
        sz(L"InstallLocation", dir);
        /* installed by the setup exe (installer/kiyo-studio.iss): Uninstall runs its uninstaller, which removes the
           files too; a copy from the zip runs UNINSTALL ALL. Inno writes no row of its own, so there is one. */
        std::wstring unins = dir + L"\\unins000.exe";
        if (GetFileAttributesW(unins.c_str()) != INVALID_FILE_ATTRIBUTES) {
            sz(L"UninstallString", L"\"" + unins + L"\"");
            sz(L"QuietUninstallString", L"\"" + unins + L"\" /SILENT");
        } else {
            sz(L"UninstallString", L"\"" + exe + L"\" --uninstall");
            RegDeleteValueW(k, L"QuietUninstallString");
        }
        sz(L"URLInfoAbout", L"https://github.com/maumoya/Kiyo-Studio-WIN");
        dw(L"EstimatedSize", (DWORD)(dir_bytes(dir, 0) / 1024)); /* KB, as Windows reads it */
        dw(L"NoModify", 1);
        dw(L"NoRepair", 1);
        RegCloseKey(k);
    }
    std::wstring lnk = start_menu_link();
    if (lnk.empty()) return;
    HRESULT ci = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    IShellLinkW *sl = NULL;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl)))) {
        sl->SetPath(exe.c_str());
        sl->SetWorkingDirectory(dir.c_str());
        sl->SetIconLocation(exe.c_str(), 0);
        sl->SetDescription(L"Kiyo Studio: camera controls and picture effects");
        IPersistFile *pf = NULL;
        if (SUCCEEDED(sl->QueryInterface(IID_PPV_ARGS(&pf)))) { pf->Save(lnk.c_str(), TRUE); pf->Release(); } /* same name: overwrites, never a second one */
        sl->Release();
    }
    if (SUCCEEDED(ci)) CoUninitialize();
}
static bool app_registered() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, KIYO_UNINSTALL_KEY, 0, KEY_READ, &k)) return false;
    RegCloseKey(k);
    return true;
}
static void app_unregister() {
    RegDeleteTreeW(HKEY_CURRENT_USER, KIYO_UNINSTALL_KEY);
    std::wstring lnk = start_menu_link();
    if (!lnk.empty()) DeleteFileW(lnk.c_str());
}
static void installed_card(Flow &f) {
    static ULONGLONG at;
    static bool vc, ln, ar;
    if (GetTickCount64() - at > 2000) { at = GetTickCount64(); vc = vcam_installed(); ln = link_registered(); ar = app_registered(); }
    section(f, L"Installed parts");
    card(f, [](Flow &in) {
        struct Row { const wchar_t *name, *sub; bool on; const wchar_t *up, *rm; } rows[] = {
            {L"Kiyo Studio app", L"v" APP_VERSION L" \x00B7 this window, kiyoctl and the tray icon", true, L"updates", nullptr},
            {L"Virtual camera", vc ? L"installed for every user" : L"not installed", vc, vc ? L"inst:vcam:update" : nullptr, vc ? L"vcam:uninstall" : nullptr},
            {L"Start with Windows", g_startup ? L"on (HKCU Run key)" : L"off", g_startup, nullptr, g_startup ? L"inst:startup:remove" : nullptr},
            {L"kiyostudio:// links", ln ? L"registered for this user" : L"not registered", ln, nullptr, ln ? L"inst:link:remove" : nullptr},
            {L"Installed apps and Start", ar ? L"listed for this user (HKCU uninstall entry, Start menu shortcut)" : L"not listed", ar, nullptr, nullptr},
        };
        for (auto &r : rows) {
            int bx = in.x + in.w;
            if (r.rm) { int bw = button_w(in.d, L"REMOVE"); bx -= bw; outline_button(in.d, {bx, in.y + S(2), bx + bw, in.y + S(28)}, L"REMOVE", C_DANGER, true, r.rm); bx -= S(8); }
            if (r.up) { int bw = button_w(in.d, L"UPDATE"); bx -= bw; outline_button(in.d, {bx, in.y + S(2), bx + bw, in.y + S(28)}, L"UPDATE", C_NEON, true, r.up); bx -= S(8); }
            text(in.d, r.name, {in.x, in.y, bx, in.y + S(16)}, f_ui, r.on ? C_TEXT : C_SECOND);
            text(in.d, r.sub, {in.x, in.y + S(16), bx, in.y + S(30)}, f_small, C_SECOND);
            in.y += S(38);
        }
        int bw = button_w(in.d, L"UNINSTALL ALL");
        outline_button(in.d, {in.x, in.y, in.x + bw, in.y + S(26)}, L"UNINSTALL ALL", C_DANGER, true, L"inst:all");
        in.y += S(34);
        para(in, L"UNINSTALL ALL asks first. Your settings and profiles stay in your user folder.", C_SECOND, f_small);
    });
}
static bool inst_button(const std::wstring &id) {
    if (id == L"inst:vcam:update") { vcam_admin(true); return true; }
    if (id == L"inst:startup:remove") {
        if (startup_set(false)) { g_startup = startup_get(); set_msg(L"Kiyo Studio no longer starts with Windows."); }
        else set_msg(L"Could not change the startup setting.", true);
        return true;
    }
    if (id == L"inst:link:remove") { link_remove(); set_msg(L"kiyostudio:// links removed for this user (the next start adds them back)."); return true; }
    if (id == L"inst:all") {
        const wchar_t *ask = L"Uninstall Kiyo Studio?\n\n"
                             L"This turns off Start with Windows, removes the kiyostudio:// links, the tray icon, "
                             L"the Installed apps entry and the Start menu shortcut, "
                             L"uninstalls the virtual camera (Windows asks for an administrator) and quits. "
                             L"The app folder opens so you can delete it (installed with the setup exe: its uninstaller opens and removes it).\n\nYour settings and profiles stay.";
        if (MessageBoxW(g_wnd, ask, L"Kiyo Studio", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) { set_msg(L"Cancelled: nothing changed."); return true; }
        if (g_startup) { startup_set(false); g_startup = false; }
        link_remove();
        app_unregister();
        if (vcam_installed()) vcam_admin(false);
        tray_apply(false);
        std::wstring unins = exe_dir() + L"\\unins000.exe"; /* installed by the setup exe: its uninstaller removes the files */
        if (GetFileAttributesW(unins.c_str()) != INVALID_FILE_ATTRIBUTES) ShellExecuteW(NULL, L"open", unins.c_str(), NULL, NULL, SW_SHOWNORMAL);
        else ShellExecuteW(NULL, L"open", exe_dir().c_str(), NULL, NULL, SW_SHOWNORMAL);
        DestroyWindow(g_wnd);
        return true;
    }
    return false;
}
