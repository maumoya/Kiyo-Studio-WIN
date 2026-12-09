/*
 * gamer.h - the GAMER core: while a game is in front, lower other apps of this user to BELOW_NORMAL priority
 * plus EcoQoS, and put each one back exactly as it was. Header only; kiyo-studio, kiyoctl and test_gamer use it.
 *
 * Safety rules (docs/GAMER-PLAN.md):
 *  - never touch: system processes (pid 0/4, no readable path, anything under %SystemRoot%), VISION Guardian
 *    and security tools (Defender, antivirus, EDR), and Kiyo itself;
 *  - only apps of this user in this session, only ones at NORMAL priority (IDLE, HIGH, REALTIME and apps the
 *    user already lowered are left alone), never the game, the app in front, or their child processes;
 *  - every change is written to a journal (%USERPROFILE%\.kiyo-gamer-journal) before the next one, so a crash
 *    or power cut is undone at the next start (Studio) or by `kiyoctl watch` / `kiyoctl gamer restore`;
 *  - restore only a process with the same start time (no reused PID) that is still at BELOW_NORMAL.
 *
 * Journal: line 1 "owner <pid> <start>", then one line per lowered app "<pid> <start> <class> <has> <ctl> <state> <name>".
 *
 * Copyright (c) 2026 Mauricio Alonso Moya Tapia. MIT License, see LICENSE.
 */
#pragma once
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#pragma comment(lib, "advapi32.lib")

#define GAMER_MAX 512
#define GAMER_DEFAULT_KEEP L"obs64,obs,Streamlabs,Discord,TeamSpeak,Teams,Zoom,Steam,GameBar,NVIDIA,Medal,Voicemeeter"

typedef struct {
    DWORD pid;
    ULONGLONG start;   /* creation time (FILETIME ticks): tells a reused PID apart */
    DWORD cls;         /* priority class before (always NORMAL today) */
    int has;           /* 1 = the throttling state below was read and is put back as it was */
    ULONG ctl, state;  /* PROCESS_POWER_THROTTLING_STATE before */
    wchar_t name[64];
} gamer_entry;

static gamer_entry g_gm[GAMER_MAX];
static int g_gm_n;
static unsigned g_gm_sweeps;
static double g_gm_last_ms, g_gm_max_ms;

/* %USERPROFILE%\<leaf>. */
static inline void gamer_home_path(wchar_t *out, size_t n, const wchar_t *leaf) {
    wchar_t home[MAX_PATH] = L"";
    if (!GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH)) wcscpy_s(home, L".");
    swprintf(out, n, L"%s\\%s", home, leaf);
}

static inline ULONGLONG gamer_start_of(HANDLE h) {
    FILETIME c, e, k, u;
    if (!h || !GetProcessTimes(h, &c, &e, &k, &u)) return 0;
    return ((ULONGLONG)c.dwHighDateTime << 32) | c.dwLowDateTime;
}

static inline ULONGLONG gamer_start_time(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    ULONGLONG s = gamer_start_of(h);
    if (h) CloseHandle(h);
    return s;
}

static inline void gamer_lower_ascii(wchar_t *s) { for (; *s; s++) if (*s >= L'A' && *s <= L'Z') *s = (wchar_t)(*s + 32); }

/* `name` without ".exe", lowercased. */
static inline void gamer_stem(const wchar_t *name, wchar_t *out, size_t n) {
    const wchar_t *b = wcsrchr(name, L'\\');
    wcsncpy_s(out, n, b ? b + 1 : name, _TRUNCATE);
    gamer_lower_ascii(out);
    size_t l = wcslen(out);
    if (l > 4 && !wcscmp(out + l - 4, L".exe")) out[l - 4] = 0;
}

/* 1 = never lower this one: system, security tools, VISION Guardian, Kiyo. */
static inline int gamer_never(DWORD pid, const wchar_t *name, const wchar_t *path) {
    if (pid == 0 || pid == 4 || !path || !*path || !name || !*name) return 1;
    wchar_t p[MAX_PATH * 2], sys[MAX_PATH] = L"", s[64];
    wcsncpy_s(p, path, _TRUNCATE);
    gamer_lower_ascii(p);
    if (!GetEnvironmentVariableW(L"SystemRoot", sys, MAX_PATH)) wcscpy_s(sys, L"C:\\Windows");
    gamer_lower_ascii(sys);
    size_t sl = wcslen(sys);
    if (!wcsncmp(p, sys, sl) && p[sl] == L'\\') return 1;
    if (!wcsncmp(p, L"c:\\windows\\", 11)) return 1;
    gamer_stem(name, s, 64);
    static const wchar_t *exact[] = {L"system", L"registry", L"smss", L"csrss", L"wininit", L"winlogon", L"services", L"lsass",
                                     L"lsaiso", L"svchost", L"dwm", L"audiodg", L"explorer", L"fontdrvhost", L"msmpeng",
                                     L"nissrv", L"mssense", L"securityhealthservice", L"securityhealthsystray", L"sgrmbroker"};
    for (size_t i = 0; i < sizeof exact / sizeof *exact; i++) if (!wcscmp(s, exact[i])) return 1;
    static const wchar_t *part[] = {L"guard", L"defender", L"antivirus", L"antimalware", L"security", L"edr", L"vision",
                                    L"kiyo", L"frameserver", L"crowdstrike", L"sentinel", L"malwarebytes"};
    for (size_t i = 0; i < sizeof part / sizeof *part; i++) if (wcsstr(s, part[i])) return 1;
    /* Folders (not the user name, which may contain any of these letters). */
    static const wchar_t *dir[] = {L"\\.vision\\", L"\\vision\\", L"\\kiyo-", L"\\kiyo\\", L"windows defender", L"antivirus",
                                   L"crowdstrike", L"sentinelone", L"malwarebytes"};
    for (size_t i = 0; i < sizeof dir / sizeof *dir; i++) if (wcsstr(p, dir[i])) return 1;
    return 0;
}

/* 1 = the user keeps this one at full speed: any comma list item found in the name (any case, spaces trimmed). */
static inline int gamer_keep(const wchar_t *name, const wchar_t *keep) {
    if (!name || !keep) return 0;
    wchar_t s[64], item[64];
    gamer_stem(name, s, 64);
    const wchar_t *k = keep;
    while (*k) {
        while (*k == L' ' || *k == L',') k++;
        size_t n = 0;
        while (k[n] && k[n] != L',') n++;
        size_t m = n;
        while (m && k[m - 1] == L' ') m--;
        if (m && m < 64) {
            wcsncpy_s(item, k, m);
            gamer_lower_ascii(item);
            if (wcsstr(s, item)) return 1;
        }
        k += n;
    }
    return 0;
}

static inline int gamer_find(DWORD pid, ULONGLONG start) {
    for (int i = 0; i < g_gm_n; i++) if (g_gm[i].pid == pid && g_gm[i].start == start) return i;
    return -1;
}

/* Write the whole journal (atomic enough: a short file, rewritten after each change). No entries = no file. */
static inline void gamer_journal_save(const wchar_t *journal) {
    if (!journal) return;
    if (!g_gm_n) { DeleteFileW(journal); return; }
    wchar_t tmp[MAX_PATH * 2];
    swprintf(tmp, MAX_PATH * 2, L"%s.tmp", journal);
    FILE *f = _wfopen(tmp, L"w");
    if (!f) return;
    fprintf(f, "owner %lu %llu\n", GetCurrentProcessId(), gamer_start_time(GetCurrentProcessId()));
    for (int i = 0; i < g_gm_n; i++)
        fprintf(f, "%lu %llu %lu %d %lu %lu %ls\n", g_gm[i].pid, g_gm[i].start, g_gm[i].cls, g_gm[i].has, g_gm[i].ctl, g_gm[i].state, g_gm[i].name);
    fclose(f);
    MoveFileExW(tmp, journal, MOVEFILE_REPLACE_EXISTING);
}

/* Lower one app. 1 = lowered now, 0 = skipped (gone, not NORMAL, already lowered, no access). */
static inline int gamer_lower_one(DWORD pid, const wchar_t *name, const wchar_t *journal) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_INFORMATION, FALSE, pid);
    if (!h) return 0;
    ULONGLONG start = gamer_start_of(h);
    DWORD cls = GetPriorityClass(h);
    if (!start || cls != NORMAL_PRIORITY_CLASS || gamer_find(pid, start) >= 0 || g_gm_n >= GAMER_MAX) { CloseHandle(h); return 0; }
    gamer_entry e = {};
    e.pid = pid; e.start = start; e.cls = cls;
    PROCESS_POWER_THROTTLING_STATE pt = {};
    pt.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    if (GetProcessInformation(h, ProcessPowerThrottling, &pt, sizeof pt)) { e.has = 1; e.ctl = pt.ControlMask; e.state = pt.StateMask; }
    wcsncpy_s(e.name, name ? name : L"?", _TRUNCATE);
    for (wchar_t *c = e.name; *c; c++) if (*c == L' ' || *c == L'\n' || *c == L'\r') *c = L'_';
    /* Journal first, then change: a crash between the two only restores an app that was never lowered (no-op). */
    g_gm[g_gm_n++] = e;
    gamer_journal_save(journal);
    if (!SetPriorityClass(h, BELOW_NORMAL_PRIORITY_CLASS)) {
        g_gm_n--;
        gamer_journal_save(journal);
        CloseHandle(h);
        return 0;
    }
    pt.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    pt.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    pt.StateMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    SetProcessInformation(h, ProcessPowerThrottling, &pt, sizeof pt);
    CloseHandle(h);
    return 1;
}

/* Put one back. 1 = restored; 0 = gone, reused PID, or the user changed it meanwhile (left as they set it). */
static inline int gamer_restore_entry(const gamer_entry *e) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_INFORMATION, FALSE, e->pid);
    if (!h) return 0;
    int ok = 0;
    if (gamer_start_of(h) == e->start && GetPriorityClass(h) == BELOW_NORMAL_PRIORITY_CLASS) {
        ok = SetPriorityClass(h, e->cls ? e->cls : NORMAL_PRIORITY_CLASS) ? 1 : 0;
        PROCESS_POWER_THROTTLING_STATE pt = {};
        pt.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
        if (e->has) { pt.ControlMask = e->ctl; pt.StateMask = e->state; }  /* else 0/0: the system decides, the default */
        SetProcessInformation(h, ProcessPowerThrottling, &pt, sizeof pt);
    }
    CloseHandle(h);
    return ok;
}

static inline int gamer_restore_pid(DWORD pid, const wchar_t *journal) {
    int n = 0;
    for (int i = 0; i < g_gm_n;) {
        if (g_gm[i].pid == pid) { n += gamer_restore_entry(&g_gm[i]); g_gm[i] = g_gm[--g_gm_n]; }
        else i++;
    }
    gamer_journal_save(journal);
    return n;
}

static inline int gamer_restore_all(const wchar_t *journal) {
    int n = 0;
    for (int i = 0; i < g_gm_n; i++) n += gamer_restore_entry(&g_gm[i]);
    g_gm_n = 0;
    gamer_journal_save(journal);
    return n;
}

/* Forget the table without restoring (a stand-in crash in tests). */
static inline void gamer_forget(void) { g_gm_n = 0; }

/* Owner of a journal: 1 = still running (same start time), so it restores its own apps. */
static inline int gamer_owner_alive(const wchar_t *journal) {
    FILE *f = _wfopen(journal, L"r");
    if (!f) return 0;
    unsigned long pid = 0;
    unsigned long long start = 0;
    int r = fscanf(f, "owner %lu %llu", &pid, &start);
    fclose(f);
    return r == 2 && pid && gamer_start_time((DWORD)pid) == start;
}

/* Restore every app in a journal left by an owner that is gone, then delete it. Returns apps restored. */
static inline int gamer_replay(const wchar_t *journal) {
    FILE *f = _wfopen(journal, L"r");
    if (!f) return 0;
    char line[512];
    int n = 0;
    while (fgets(line, sizeof line, f)) {
        gamer_entry e = {};
        unsigned long pid, cls, ctl, st;
        unsigned long long start;
        int has;
        if (sscanf(line, "%lu %llu %lu %d %lu %lu", &pid, &start, &cls, &has, &ctl, &st) != 6) continue;
        e.pid = (DWORD)pid; e.start = start; e.cls = (DWORD)cls; e.has = has; e.ctl = ctl; e.state = st;
        n += gamer_restore_entry(&e);
    }
    fclose(f);
    DeleteFileW(journal);
    return n;
}

static inline int gamer_count(void) { return g_gm_n; }
static inline const wchar_t *gamer_name(int i) { return i >= 0 && i < g_gm_n ? g_gm[i].name : L""; }
static inline DWORD gamer_pid(int i) { return i >= 0 && i < g_gm_n ? g_gm[i].pid : 0; }

/* Same user as us (token SID). */
static inline int gamer_same_user(HANDLE h, PSID me) {
    HANDLE t;
    if (!me || !OpenProcessToken(h, TOKEN_QUERY, &t)) return 0;
    BYTE buf[256];
    DWORD len = 0;
    int ok = GetTokenInformation(t, TokenUser, buf, sizeof buf, &len) && EqualSid(((TOKEN_USER *)buf)->User.Sid, me);
    CloseHandle(t);
    return ok;
}

/* One sweep: lower every other app of this user in this session that is safe to lower. `dry` = count only.
   Returns apps lowered (or that would be). Timing goes to gamer_last_ms / gamer_max_ms. */
static inline int gamer_sweep(DWORD game, DWORD front, const wchar_t *keep, const wchar_t *journal, int dry) {
    LARGE_INTEGER q0, q1, fq;
    QueryPerformanceCounter(&q0);
    DWORD self = GetCurrentProcessId(), sess = 0;
    ProcessIdToSessionId(self, &sess);
    BYTE mebuf[256];
    PSID me = NULL;
    HANDLE t;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) {
        DWORD len = 0;
        if (GetTokenInformation(t, TokenUser, mebuf, sizeof mebuf, &len)) me = ((TOKEN_USER *)mebuf)->User.Sid;
        CloseHandle(t);
    }
    static DWORD pids[4096], parents[4096];
    static wchar_t names[4096][64];
    int np = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe;
        pe.dwSize = sizeof pe;
        for (BOOL ok = Process32FirstW(snap, &pe); ok && np < 4096; ok = Process32NextW(snap, &pe)) {
            pids[np] = pe.th32ProcessID; parents[np] = pe.th32ParentProcessID;
            wcsncpy_s(names[np], pe.szExeFile, _TRUNCATE);
            np++;
        }
        CloseHandle(snap);
    }
    int n = 0;
    for (int i = 0; i < np; i++) {
        DWORD pid = pids[i], s = 0;
        if (pid == self || pid == game || pid == front) continue;
        /* A child of the game, of the app in front or of us stays as it is (launchers, helpers, renderers). */
        int tree = 0;
        DWORD p = parents[i];
        for (int depth = 0; depth < 16 && p && !tree; depth++) {
            if (p == game || p == front || p == self) { tree = 1; break; }
            DWORD next = 0;
            for (int j = 0; j < np; j++) if (pids[j] == p) { next = parents[j]; break; }
            if (next == p) break;
            p = next;
        }
        if (tree) continue;
        if (!ProcessIdToSessionId(pid, &s) || s != sess) continue;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!h) continue;
        wchar_t path[MAX_PATH * 2] = L"";
        DWORD pl = MAX_PATH * 2;
        if (!QueryFullProcessImageNameW(h, 0, path, &pl)) path[0] = 0;
        int mine = gamer_same_user(h, me), normal = GetPriorityClass(h) == NORMAL_PRIORITY_CLASS;
        CloseHandle(h);
        if (!mine || !normal || gamer_never(pid, names[i], path) || gamer_keep(names[i], keep)) continue;
        if (dry) n++;
        else n += gamer_lower_one(pid, names[i], journal);
    }
    QueryPerformanceCounter(&q1);
    QueryPerformanceFrequency(&fq);
    g_gm_last_ms = (double)(q1.QuadPart - q0.QuadPart) * 1000.0 / (double)fq.QuadPart;
    if (g_gm_last_ms > g_gm_max_ms) g_gm_max_ms = g_gm_last_ms;
    g_gm_sweeps++;
    return n;
}

static inline double gamer_last_ms(void) { return g_gm_last_ms; }
static inline double gamer_max_ms(void) { return g_gm_max_ms; }
static inline unsigned gamer_sweeps(void) { return g_gm_sweeps; }
