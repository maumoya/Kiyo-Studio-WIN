/* Kiyo Studio 0.6.3: GAMER (included in kiyo-studio.cpp after studio-x.inc). While a game is in front, other apps of
   this user get BELOW_NORMAL priority plus EcoQoS, and go back exactly as they were when the game ends, GAMER goes off,
   Studio quits, Windows signs out, or Studio crashes (journal, gamer.h). Plan: docs/GAMER-PLAN.md.
   Settings ([studio] in %USERPROFILE%\.kiyo-studio): Gamer, GamerAuto, GamerGames, GamerNotGames, GamerKeep.
   Status for kiyoctl gamer status|stats: %USERPROFILE%\.kiyo-gamer-status. In-box Windows only. */
#include "gamer.h"
#pragma comment(lib, "shell32.lib")

#define WM_APP_GAMER (WM_APP + 21) /* wp: pid of a game that ended */
#define TIMER_GAMER 7              /* rescan every 10 s while a game runs (new apps get lowered too) */
#define TIMER_GAMER_RECHECK 8      /* one recheck 3 s after a switch: full screen can come a moment late */

static bool g_gm_on, g_gm_auto = true;
static DWORD g_gm_game;
static std::wstring g_gm_game_name;
static HANDLE g_gm_game_h, g_gm_wait;
static HWINEVENTHOOK g_gm_hook;
static wchar_t g_gm_journal[MAX_PATH], g_gm_status[MAX_PATH];
static ULONGLONG g_gm_ini_at;
static RECT g_gm_chip;

static std::wstring gm_stem(const std::wstring &name) {
    wchar_t s[64];
    gamer_stem(name.c_str(), s, 64);
    return s;
}
/* exact name in a comma list (any case) */
static bool gm_listed(const std::wstring &csv, const std::wstring &stem) {
    size_t i = 0;
    while (i <= csv.size()) {
        size_t c = csv.find(L',', i);
        if (c == std::wstring::npos) c = csv.size();
        std::wstring item = csv.substr(i, c - i);
        while (!item.empty() && item.front() == L' ') item.erase(item.begin());
        while (!item.empty() && item.back() == L' ') item.pop_back();
        if (!item.empty() && gm_stem(item) == stem) return true;
        i = c + 1;
    }
    return false;
}
static void gm_list_edit(const wchar_t *key, const std::wstring &stem, bool add) {
    std::wstring csv = ini_get(key, L""), out;
    size_t i = 0;
    while (i <= csv.size()) {
        size_t c = csv.find(L',', i);
        if (c == std::wstring::npos) c = csv.size();
        std::wstring item = csv.substr(i, c - i);
        if (!item.empty() && gm_stem(item) != stem) out += (out.empty() ? L"" : L",") + item;
        i = c + 1;
    }
    if (add) out += (out.empty() ? L"" : L",") + stem;
    ini_put(key, out);
}
static std::vector<std::wstring> gm_split(const std::wstring &csv) {
    std::vector<std::wstring> v;
    size_t i = 0;
    while (i <= csv.size()) {
        size_t c = csv.find(L',', i);
        if (c == std::wstring::npos) c = csv.size();
        std::wstring item = csv.substr(i, c - i);
        if (!item.empty()) v.push_back(item);
        i = c + 1;
    }
    return v;
}
static std::wstring gm_exe_of(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return L"";
    wchar_t p[MAX_PATH * 2] = L"";
    DWORD n = MAX_PATH * 2;
    if (!QueryFullProcessImageNameW(h, 0, p, &n)) p[0] = 0;
    CloseHandle(h);
    return p;
}
static std::wstring gm_leaf(const std::wstring &path) {
    size_t b = path.find_last_of(L'\\');
    return b == std::wstring::npos ? path : path.substr(b + 1);
}

/* Is the app in this window a game? My games and Never a game first, then (auto) full screen. */
static bool gm_is_game(HWND w, DWORD pid) {
    if (!w || !pid || pid == GetCurrentProcessId()) return false;
    std::wstring path = gm_exe_of(pid), stem = gm_stem(gm_leaf(path));
    if (path.empty() || gm_listed(ini_get(L"GamerNotGames", L""), stem)) return false;
    if (gm_listed(ini_get(L"GamerGames", L""), stem)) return true;
    if (!g_gm_auto || gamer_never(pid, gm_leaf(path).c_str(), path.c_str())) return false;
    static const wchar_t *not_games[] = {L"chrome", L"msedge", L"firefox", L"brave", L"opera", L"vivaldi", L"vlc", L"mpc-hc64",
                                         L"mpc-hc", L"powerpnt", L"applicationframehost", L"wmplayer", L"zoom", L"teams", L"ms-teams"};
    for (auto n : not_games) if (stem == n) return false;
    QUERY_USER_NOTIFICATION_STATE q;
    if (SUCCEEDED(SHQueryUserNotificationState(&q)) && q == QUNS_RUNNING_D3D_FULL_SCREEN) return true;
    /* borderless full screen: the window covers its whole monitor */
    wchar_t cls[64] = L"";
    GetClassNameW(w, cls, 64);
    if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") || !wcscmp(cls, L"Shell_TrayWnd")) return false;
    RECT wr;
    MONITORINFO mi = {sizeof mi};
    if (!GetWindowRect(w, &wr) || !GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mi)) return false;
    return wr.left <= mi.rcMonitor.left && wr.top <= mi.rcMonitor.top && wr.right >= mi.rcMonitor.right && wr.bottom >= mi.rcMonitor.bottom;
}

static void gm_status_write() {
    FILE *f = _wfopen(g_gm_status, L"w");
    if (!f) return;
    fprintf(f, "state %s\n", !g_gm_on ? "off" : g_gm_game ? "active" : "on");
    fprintf(f, "game %ls\n", g_gm_game ? g_gm_game_name.c_str() : L"-");
    fprintf(f, "lowered %d\n", gamer_count());
    fprintf(f, "apps ");
    for (int i = 0; i < gamer_count(); i++) fprintf(f, "%s%ls", i ? "," : "", gamer_name(i));
    fprintf(f, "\nauto %d\nsweeps %u\nlast_ms %.1f\nmax_ms %.1f\n", g_gm_auto ? 1 : 0, gamer_sweeps(), gamer_last_ms(), gamer_max_ms());
    fclose(f);
}

static void gm_sweep() {
    if (!g_gm_game) return;
    DWORD front = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &front);
    gamer_sweep(g_gm_game, front, ini_get(L"GamerKeep", GAMER_DEFAULT_KEEP).c_str(), g_gm_journal, 0);
    gm_status_write();
    InvalidateRect(g_wnd, NULL, FALSE);
}

static VOID CALLBACK gm_game_ended(PVOID p, BOOLEAN) { PostMessageW(g_wnd, WM_APP_GAMER, (WPARAM)(ULONG_PTR)p, 0); }

static void gm_end(const wchar_t *why) {
    if (!g_gm_game) return;
    if (g_gm_wait) { UnregisterWait(g_gm_wait); g_gm_wait = NULL; }
    if (g_gm_game_h) { CloseHandle(g_gm_game_h); g_gm_game_h = NULL; }
    KillTimer(g_wnd, TIMER_GAMER);
    int n = gamer_restore_all(g_gm_journal);
    g_gm_game = 0;
    gm_status_write();
    if (why) set_msg(std::wstring(L"GAMER: ") + why + L", " + std::to_wstring(n) + L" app(s) back to normal.");
}

static void gm_begin(DWORD pid) {
    if (pid == g_gm_game) return;
    gm_end(nullptr);
    g_gm_game_h = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!g_gm_game_h) return;
    g_gm_game = pid;
    g_gm_game_name = gm_leaf(gm_exe_of(pid));
    if (!RegisterWaitForSingleObject(&g_gm_wait, g_gm_game_h, gm_game_ended, (PVOID)(ULONG_PTR)pid, INFINITE, WT_EXECUTEONLYONCE)) g_gm_wait = NULL;
    SetTimer(g_wnd, TIMER_GAMER, 10000, NULL);
    gm_sweep();
    set_msg(L"GAMER: " + g_gm_game_name + L" in front, " + std::to_wstring(gamer_count()) + L" app(s) lowered.");
}

/* The window in front changed (hook) or a recheck is due. */
static void gm_front(HWND w) {
    if (!g_gm_on) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (!pid || pid == g_gm_game) return;
    if (gm_is_game(w, pid)) { gm_begin(pid); return; }
    if (g_gm_game) gamer_restore_pid(pid, g_gm_journal); /* alt-tab out of the game: the app you switch to runs at full speed */
    else SetTimer(g_wnd, TIMER_GAMER_RECHECK, 3000, NULL);
    gm_status_write();
}
static void CALLBACK gm_hook(HWINEVENTHOOK, DWORD ev, HWND w, LONG obj, LONG, DWORD, DWORD) {
    if (ev == EVENT_SYSTEM_FOREGROUND && obj == OBJID_WINDOW) gm_front(w);
}

static void gm_apply(bool on) {
    g_gm_on = on;
    if (on && !g_gm_hook) g_gm_hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL, gm_hook, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    if (!on && g_gm_hook) { UnhookWinEvent(g_gm_hook); g_gm_hook = NULL; }
    if (on) gm_front(GetForegroundWindow());
    else gm_end(L"off");
    gm_status_write();
    InvalidateRect(g_wnd, NULL, FALSE);
}
static void gm_set(bool on) {
    reg_put(L"Gamer", on ? 1 : 0);
    gm_apply(on);
    if (on && !g_gm_game) set_msg(L"GAMER on: when a game is in front, other apps get lower priority. Ctrl+Alt+G.");
}

/* Last app in front before Studio: the next visible window with a title below ours in z-order. */
static DWORD gm_last_app(std::wstring *name) {
    for (HWND w = GetWindow(g_wnd, GW_HWNDNEXT); w; w = GetWindow(w, GW_HWNDNEXT)) {
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        if (!IsWindowVisible(w) || GetWindowTextLengthW(w) == 0 || pid == GetCurrentProcessId()) continue;
        if (GetWindowLongW(w, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) continue;
        std::wstring p = gm_exe_of(pid);
        if (p.empty() || gamer_never(pid, gm_leaf(p).c_str(), p.c_str())) continue;
        if (name) *name = gm_leaf(p);
        return pid;
    }
    return 0;
}

static LONG WINAPI gm_crash(EXCEPTION_POINTERS *) {
    gamer_restore_all(g_gm_journal);
    return EXCEPTION_CONTINUE_SEARCH;
}

/* ---------- hooks called from studio-x.inc and kiyo-studio.cpp ---------- */
static void gamer_start() {
    gamer_home_path(g_gm_journal, MAX_PATH, L".kiyo-gamer-journal");
    gamer_home_path(g_gm_status, MAX_PATH, L".kiyo-gamer-status");
    if (!gamer_owner_alive(g_gm_journal)) {
        int n = gamer_replay(g_gm_journal); /* the last run ended without putting its apps back (crash, power cut) */
        if (n) post_line("GAMER: put " + std::to_string(n) + " app(s) back to normal from the last run.", false);
    }
    SetUnhandledExceptionFilter(gm_crash);
    if (!RegisterHotKey(g_wnd, 2, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'G')) post_line("Ctrl+Alt+G is taken by another app; use APP > Gamer or the GAMER chip.", true);
    g_gm_auto = reg_get(L"GamerAuto", 1) != 0;
    gm_apply(reg_get(L"Gamer", 0) != 0);
}
static void gamer_quit() {
    UnregisterHotKey(g_wnd, 2);
    if (g_gm_hook) { UnhookWinEvent(g_gm_hook); g_gm_hook = NULL; }
    KillTimer(g_wnd, TIMER_GAMER_RECHECK);
    gm_end(nullptr);
    gamer_restore_all(g_gm_journal);
    DeleteFileW(g_gm_status);
}
/* from x_tick (250 ms): kiyoctl gamer on|off writes the ini; read it once a second */
static void gamer_tick() {
    if (GetTickCount64() - g_gm_ini_at < 1000) return;
    g_gm_ini_at = GetTickCount64();
    bool want = reg_get(L"Gamer", 0) != 0;
    if (want != g_gm_on) gm_apply(want);
}
static bool gamer_timer(WPARAM id) {
    if (id == TIMER_GAMER) {
        if (g_gm_game && WaitForSingleObject(g_gm_game_h, 0) == WAIT_OBJECT_0) gm_end(L"game closed");
        else gm_sweep();
        return true;
    }
    if (id == TIMER_GAMER_RECHECK) { KillTimer(g_wnd, TIMER_GAMER_RECHECK); gm_front(GetForegroundWindow()); return true; }
    return false;
}
static void gamer_ended(WPARAM pid) { if ((DWORD)pid == g_gm_game) gm_end(L"game closed"); }

static bool gamer_switch(const std::wstring &id) {
    if (id == L"gamer") { gm_set(!g_gm_on); return true; }
    if (id == L"gamer:auto") { g_gm_auto = !g_gm_auto; reg_put(L"GamerAuto", g_gm_auto ? 1 : 0); if (g_gm_on) gm_front(GetForegroundWindow()); return true; }
    return false;
}
static bool gamer_button(const std::wstring &id) {
    auto starts = [&id](const wchar_t *p) { return id.rfind(p, 0) == 0; };
    if (id == L"gamer:addgame" || id == L"gamer:notgame") {
        std::wstring name;
        if (!gm_last_app(&name)) { set_msg(L"Open the game (or app) first, then come back here.", true); return true; }
        bool game = id == L"gamer:addgame";
        std::wstring stem = gm_stem(name);
        gm_list_edit(game ? L"GamerGames" : L"GamerNotGames", stem, true);
        gm_list_edit(game ? L"GamerNotGames" : L"GamerGames", stem, false);
        set_msg(game ? L"GAMER: " + name + L" is in My games." : L"GAMER: " + name + L" is never a game.");
        return true;
    }
    if (starts(L"gamer:rmgame:")) { gm_list_edit(L"GamerGames", id.substr(13), false); return true; }
    if (starts(L"gamer:rmnot:")) { gm_list_edit(L"GamerNotGames", id.substr(12), false); return true; }
    if (id == L"gamer:keepedit") {
        if (ini_get(L"GamerKeep", L"").empty()) ini_put(L"GamerKeep", GAMER_DEFAULT_KEEP);
        ShellExecuteW(g_wnd, L"open", L"notepad.exe", (L"\"" + settings_path() + L"\"").c_str(), NULL, SW_SHOWNORMAL);
        set_msg(L"Edit the GamerKeep= line (a comma list of app names), save, done.");
        return true;
    }
    if (id == L"gamer:keepreset") { ini_put(L"GamerKeep", GAMER_DEFAULT_KEEP); set_msg(L"GAMER keep list reset."); return true; }
    if (id == L"gamer:restore") { int n = gamer_restore_all(g_gm_journal); gm_status_write(); set_msg(L"GAMER: " + std::to_wstring(n) + L" app(s) back to normal now."); return true; }
    return false;
}

static std::wstring gm_chip_text() {
    if (!g_gm_on) return L"GAMER: OFF";
    if (!g_gm_game) return L"GAMER: ON";
    return L"GAMER: ACTIVE \x00B7 " + std::to_wstring(gamer_count()) + L" APPS LOWERED";
}
/* header chip, right of the Kiyo Pro camera chip; click = on/off */
static void gamer_chip(HDC d, int x, int top) {
    std::wstring t = gm_chip_text();
    int w = text_w(d, t, f_monob) + S(26);
    g_gm_chip = {x, top / 2 - S(12), x + w, top / 2 + S(12)};
    COLORREF c = g_gm_on ? C_NEON : C_SECOND;
    angular(d, g_gm_chip, g_gm_game ? hex(0x10220C) : hover(g_gm_chip) ? hex(0x18251A) : CLR_INVALID, c, 1, 5);
    text(d, t, g_gm_chip, f_monob, c, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    g_hits.push_back({g_gm_chip, H_SWITCH, L"gamer", "", 0, 0, {}});
}
/* hover list under the chip, painted last so it sits on top */
static void gamer_tip(HDC d) {
    if (!hover(g_gm_chip)) return;
    std::vector<std::wstring> lines;
    if (!g_gm_on) lines.push_back(L"Click or Ctrl+Alt+G: turn GAMER on.");
    else if (!g_gm_game) lines.push_back(L"Waiting for a game in front. Click: off.");
    else {
        lines.push_back(L"Game: " + g_gm_game_name);
        for (int i = 0; i < gamer_count() && i < 12; i++) lines.push_back(std::wstring(L"  lower: ") + gamer_name(i));
        if (gamer_count() > 12) lines.push_back(L"  +" + std::to_wstring(gamer_count() - 12) + L" more");
    }
    int w = 0, lh = S(18);
    for (auto &l : lines) w = (std::max)(w, text_w(d, l, f_monos));
    RECT r = {g_gm_chip.left, g_gm_chip.bottom + S(6), g_gm_chip.left + w + S(20), g_gm_chip.bottom + S(6) + lh * (int)lines.size() + S(12)};
    angular(d, r, C_SURFACE, C_BORDER, 1, 5);
    for (size_t i = 0; i < lines.size(); i++)
        text(d, lines[i], {r.left + S(10), r.top + S(6) + lh * (int)i, r.right - S(6), r.top + S(6) + lh * (int)(i + 1)}, f_monos, i ? C_SECOND : C_TEXT);
}

/* APP > Gamer card */
static void gamer_card(Flow &f) {
    section(f, L"Gamer", !g_gm_on ? L"off" : g_gm_game ? L"active" : L"waiting for a game");
    card(f, [](Flow &in) {
        switch_row(in, L"GAMER", L"While a game is in front, other apps get lower priority. Ctrl+Alt+G.", g_gm_on, L"gamer");
        switch_row(in, L"Find games myself", L"Full screen apps count as games (not browsers or video).", g_gm_auto, L"gamer:auto");
        std::wstring st;
        if (g_gm_game) {
            st = L"Game: " + g_gm_game_name + L". Lowered: " + std::to_wstring(gamer_count());
            for (int i = 0; i < gamer_count() && i < 8; i++) st += (i ? L", " : L" (") + std::wstring(gamer_name(i));
            st += gamer_count() > 8 ? L", \x2026)" : gamer_count() ? L")" : L"";
            wchar_t b[96];
            swprintf(b, 96, L". Last sweep %.0f ms.", gamer_last_ms());
            st += b;
        } else st = L"Never lowered: Windows itself, security tools, VISION Guardian, Kiyo, the game and the app in front. Everything goes back when the game ends.";
        para(in, st, g_gm_game ? C_NEON : C_SECOND, f_small);
        auto list = [&in](const wchar_t *title, const std::wstring &csv, const wchar_t *rm) {
            text(in.d, title, {in.x, in.y, in.x + in.w, in.y + S(18)}, f_monob, C_TEXT);
            in.y += S(22);
            auto v = gm_split(csv);
            if (v.empty()) { para(in, L"none yet", C_SECOND, f_small); return; }
            for (auto &n : v) {
                int w = button_w(in.d, L"REMOVE");
                text(in.d, n, {in.x, in.y, in.x + in.w - w - S(8), in.y + S(24)}, f_mono, C_SECOND);
                outline_button(in.d, {in.x + in.w - w, in.y, in.x + in.w, in.y + S(24)}, L"REMOVE", C_SECOND, true, std::wstring(rm) + gm_stem(n));
                in.y += S(30);
            }
        };
        list(L"MY GAMES", ini_get(L"GamerGames", L""), L"gamer:rmgame:");
        list(L"NEVER A GAME", ini_get(L"GamerNotGames", L""), L"gamer:rmnot:");
        {
            int w1 = button_w(in.d, L"ADD LAST APP AS GAME"), w2 = button_w(in.d, L"NOT A GAME");
            outline_button(in.d, {in.x, in.y, in.x + w1, in.y + S(26)}, L"ADD LAST APP AS GAME", C_NEON, true, L"gamer:addgame");
            outline_button(in.d, {in.x + w1 + S(8), in.y, in.x + w1 + S(8) + w2, in.y + S(26)}, L"NOT A GAME", C_SECOND, true, L"gamer:notgame");
            in.y += S(34);
        }
        text(in.d, L"KEEP AT FULL SPEED", {in.x, in.y, in.x + in.w, in.y + S(18)}, f_monob, C_TEXT);
        in.y += S(22);
        para(in, ini_get(L"GamerKeep", GAMER_DEFAULT_KEEP), C_SECOND, f_small);
        {
            int w1 = button_w(in.d, L"EDIT"), w2 = button_w(in.d, L"RESET"), w3 = button_w(in.d, L"PUT ALL BACK NOW");
            outline_button(in.d, {in.x, in.y, in.x + w1, in.y + S(26)}, L"EDIT", C_NEON, true, L"gamer:keepedit");
            outline_button(in.d, {in.x + w1 + S(8), in.y, in.x + w1 + S(8) + w2, in.y + S(26)}, L"RESET", C_SECOND, true, L"gamer:keepreset");
            outline_button(in.d, {in.x + in.w - w3, in.y, in.x + in.w, in.y + S(26)}, L"PUT ALL BACK NOW", C_DANGER, gamer_count() > 0, L"gamer:restore");
            in.y += S(34);
        }
    }, g_gm_game != 0);
}
