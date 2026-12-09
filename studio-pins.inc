/* Kiyo Studio 0.6.0 (included in kiyo-studio.cpp after studio-fx-ui.inc): favorites (pins), the tray mini popup
   and the installed-parts card. Pins live in the settings file (key "Pins", a comma list), like every other setting. */

/* ---------- what can be pinned ---------- */
enum PinKind { PIN_SWITCH, PIN_ACTION, PIN_TAB };
struct PinDef { const wchar_t *id, *label; PinKind kind; };
static const PinDef PIN_DEFS[] = {
    {L"mirror", L"MIRROR", PIN_SWITCH},         {L"follow", L"FOLLOW ME", PIN_SWITCH}, {L"fx:eyes", L"EYE CONTACT", PIN_SWITCH},
    {L"privacy", L"CAMERA OFF", PIN_SWITCH},    {L"guard", L"GUARD", PIN_SWITCH},      {L"nudge", L"NUDGE", PIN_ACTION},
    {L"straight", L"STRAIGHT LENS", PIN_ACTION}, {L"fx:reset", L"NO EFFECTS", PIN_ACTION},
};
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
    return false;
}
static std::vector<std::wstring> &pins() {
    if (!g_pins_loaded) {
        g_pins_loaded = true;
        std::wstring s = ini_get(L"Pins", L"mirror,nudge");
        size_t a = 0;
        while (a <= s.size()) {
            size_t b = s.find(L',', a);
            if (b == std::wstring::npos) b = s.size();
            std::wstring id = s.substr(a, b - a);
            if (!id.empty() && pin_known(id) && std::find(g_pins.begin(), g_pins.end(), id) == g_pins.end()) g_pins.push_back(id);
            a = b + 1;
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
    else { v.push_back(id); set_msg(L"Pinned " + label + L": it is on the preview and the tray menu now."); }
    pins_save();
}
static bool pin_on(const std::wstring &id) {
    if (id == L"mirror") return g_mirror;
    if (id == L"follow") return g_follow;
    if (id == L"privacy") return g_privacy;
    if (id == L"guard") return g_guard_on;
    if (id == L"fx:eyes") { std::lock_guard<std::mutex> l(g_fxsmx); return g_fxs.eyes; }
    return false;
}
static void pin_run(const std::wstring &id) {
    PinKind k = PIN_ACTION;
    if (!pin_known(id, nullptr, &k)) return;
    if (k == PIN_SWITCH) flip_switch(id);
    else if (k == PIN_ACTION) button(id);
    else { g_tab = id.substr(4); g_scroll = 0; window_show(); }
    InvalidateRect(g_wnd, NULL, FALSE);
    if (g_mini) InvalidateRect(g_mini, NULL, FALSE);
}

/* ---------- the pin chips (preview and mini popup) ---------- */
static int pins_row(HDC d, int x, int y, int right, bool arrange_button) {
    auto &v = pins();
    if (arrange_button && !v.empty()) {
        const wchar_t *l = g_pins_arrange ? L"DONE" : L"ARRANGE";
        int bw = button_w(d, l);
        outline_button(d, {right - bw, y, right, y + S(28)}, l, g_pins_arrange ? C_NEON : C_SECOND, true, L"pins:arrange");
        right -= bw + S(8);
    }
    if (v.empty()) { text(d, L"Right-click a switch or tab to pin it", {x + S(6), y, right, y + S(28)}, f_small, C_SECOND); return y + S(28); }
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
        std::wstring id = h.kind == H_TAB ? L"tab:" + h.id : h.id;
        if (h.kind == H_BUTTON && id.rfind(L"pin:", 0) == 0) id = id.substr(id.find(L':', 4) + 1);
        std::wstring label;
        if (!pin_known(id, &label)) return;
        HMENU mn = CreatePopupMenu();
        AppendMenuW(mn, MF_STRING, 1, ((pinned(id) ? L"Unpin " : L"Pin ") + label).c_str());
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
static void installed_card(Flow &f) {
    static ULONGLONG at;
    static bool vc, ln;
    if (GetTickCount64() - at > 2000) { at = GetTickCount64(); vc = vcam_installed(); ln = link_registered(); }
    section(f, L"Installed parts");
    card(f, [](Flow &in) {
        struct Row { const wchar_t *name, *sub; bool on; const wchar_t *up, *rm; } rows[] = {
            {L"Kiyo Studio app", L"v" APP_VERSION L" \x00B7 this window, kiyoctl and the tray icon", true, L"updates", nullptr},
            {L"Virtual camera", vc ? L"installed for every user" : L"not installed", vc, vc ? L"inst:vcam:update" : nullptr, vc ? L"vcam:uninstall" : nullptr},
            {L"Start with Windows", g_startup ? L"on (HKCU Run key)" : L"off", g_startup, nullptr, g_startup ? L"inst:startup:remove" : nullptr},
            {L"kiyostudio:// links", ln ? L"registered for this user" : L"not registered", ln, nullptr, ln ? L"inst:link:remove" : nullptr},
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
                             L"This turns off Start with Windows, removes the kiyostudio:// links and the tray icon, "
                             L"uninstalls the virtual camera (Windows asks for an administrator) and quits. "
                             L"The app folder opens so you can delete it.\n\nYour settings and profiles stay.";
        if (MessageBoxW(g_wnd, ask, L"Kiyo Studio", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) { set_msg(L"Cancelled: nothing changed."); return true; }
        if (g_startup) { startup_set(false); g_startup = false; }
        link_remove();
        if (vcam_installed()) vcam_admin(false);
        tray_apply(false);
        ShellExecuteW(NULL, L"open", exe_dir().c_str(), NULL, NULL, SW_SHOWNORMAL);
        DestroyWindow(g_wnd);
        return true;
    }
    return false;
}
