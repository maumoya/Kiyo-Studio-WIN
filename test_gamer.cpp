/*
 * test_gamer - the GAMER core (gamer.h) on child processes this test starts itself (no game, no other app touched).
 * Checks: the never list holds, the keep list matches, lower + journal + a stand-in crash + replay puts an app back,
 * a reused PID is skipped, IDLE / HIGH / already lowered apps are left alone, EcoQoS is set and cleared,
 * the journal owner check works, and a dry sweep of this machine is timed. CI runs it.
 *
 * Copyright (c) 2026 Mauricio Alonso Moya Tapia. MIT License, see LICENSE.
 */
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#include "gamer.h"
#include <stdlib.h>

static int fails, passes;
#define CHECK(c, what) do { if (c) { printf("ok   %s\n", what); passes++; } else { printf("FAIL %s\n", what); fails++; } } while (0)

static PROCESS_INFORMATION kids[8];
static int nkids;

/* A child that only sleeps, at the given priority class. */
static DWORD child(DWORD cls) {
    wchar_t exe[MAX_PATH], cmd[MAX_PATH + 16];
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    swprintf(cmd, MAX_PATH + 16, L"\"%s\" --child", exe);
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, cls | CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) return 0;
    kids[nkids++] = pi;
    Sleep(50);
    return pi.dwProcessId;
}

static DWORD cls_of(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    DWORD c = h ? GetPriorityClass(h) : 0;
    if (h) CloseHandle(h);
    return c;
}

/* 1 = EcoQoS on (execution speed throttled), 0 = off, -1 = cannot read on this Windows. */
static int eco_of(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return -1;
    PROCESS_POWER_THROTTLING_STATE pt = {};
    pt.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    int r = GetProcessInformation(h, ProcessPowerThrottling, &pt, sizeof pt) ? ((pt.StateMask & PROCESS_POWER_THROTTLING_EXECUTION_SPEED) ? 1 : 0) : -1;
    CloseHandle(h);
    return r;
}

static int journal_lines(const wchar_t *j) {
    FILE *f = _wfopen(j, L"r");
    if (!f) return -1;
    char line[512];
    int n = 0;
    while (fgets(line, sizeof line, f)) n++;
    fclose(f);
    return n;
}

int wmain(int argc, wchar_t **argv) {
    if (argc > 1 && !wcscmp(argv[1], L"--child")) { Sleep(60000); return 0; }
    wchar_t tmp[MAX_PATH], journal[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    swprintf(journal, MAX_PATH, L"%skiyo-gamer-test-%lu", tmp, GetCurrentProcessId());
    DeleteFileW(journal);

    /* Never list: system, security, VISION Guardian, Kiyo. */
    CHECK(gamer_never(0, L"Idle", L""), "never: pid 0");
    CHECK(gamer_never(4, L"System", L""), "never: System (pid 4)");
    CHECK(gamer_never(900, L"foo.exe", L""), "never: unreadable path");
    CHECK(gamer_never(900, L"notepad.exe", L"C:\\Windows\\System32\\notepad.exe"), "never: under C:\\Windows");
    CHECK(gamer_never(900, L"dwm.exe", L"D:\\x\\dwm.exe"), "never: dwm by name");
    CHECK(gamer_never(900, L"explorer.exe", L"D:\\x\\explorer.exe"), "never: explorer");
    CHECK(gamer_never(900, L"MsMpEng.exe", L"C:\\ProgramData\\Microsoft\\Windows Defender\\Platform\\MsMpEng.exe"), "never: Defender");
    CHECK(gamer_never(900, L"FooAntivirus.exe", L"C:\\Program Files\\Foo\\FooAntivirus.exe"), "never: an antivirus");
    CHECK(gamer_never(900, L"CSFalconService.exe", L"C:\\Program Files\\CrowdStrike\\CSFalconService.exe"), "never: an EDR folder");
    CHECK(gamer_never(900, L"vision-guardian.exe", L"C:\\Users\\x\\.vision\\bin\\vision-guardian.exe"), "never: VISION Guardian");
    CHECK(gamer_never(900, L"kiyo-studio.exe", L"C:\\kiyo-studio\\kiyo-studio.exe"), "never: Kiyo Studio");
    CHECK(gamer_never(900, L"kiyoctl.exe", L"C:\\tools\\kiyoctl.exe"), "never: kiyoctl");
    CHECK(!gamer_never(900, L"Dropbox.exe", L"C:\\Program Files\\Dropbox\\Client\\Dropbox.exe"), "lowerable: Dropbox");
    CHECK(!gamer_never(900, L"Code.exe", L"C:\\Users\\pedro\\AppData\\Local\\Programs\\Microsoft VS Code\\Code.exe"), "lowerable: a user name with 'edr' in it");

    /* Keep list. */
    CHECK(gamer_keep(L"obs64.exe", GAMER_DEFAULT_KEEP), "keep: OBS");
    CHECK(gamer_keep(L"Discord.exe", GAMER_DEFAULT_KEEP), "keep: Discord");
    CHECK(gamer_keep(L"steamwebhelper.exe", GAMER_DEFAULT_KEEP), "keep: Steam helper");
    CHECK(!gamer_keep(L"Dropbox.exe", GAMER_DEFAULT_KEEP), "not kept: Dropbox");
    CHECK(gamer_keep(L"Spotify.exe", L" Slack , spotify "), "keep: edited list, spaces, any case");
    CHECK(!gamer_keep(L"Spotify.exe", L""), "keep: empty list keeps none");

    /* Lower, journal, twice is a no-op. */
    DWORD a = child(NORMAL_PRIORITY_CLASS), b = child(NORMAL_PRIORITY_CLASS);
    CHECK(a && b && cls_of(a) == NORMAL_PRIORITY_CLASS, "children start at NORMAL");
    CHECK(gamer_lower_one(a, L"child-a.exe", journal) == 1, "lower: child a");
    CHECK(cls_of(a) == BELOW_NORMAL_PRIORITY_CLASS, "child a is BELOW_NORMAL");
    int eco = eco_of(a);
    if (eco < 0) printf("skip EcoQoS read: not supported on this Windows\n");
    else CHECK(eco == 1, "child a has EcoQoS on");
    CHECK(gamer_lower_one(a, L"child-a.exe", journal) == 0, "lower twice: no-op");
    CHECK(gamer_lower_one(b, L"child-b.exe", journal) == 1, "lower: child b");
    CHECK(gamer_count() == 2 && journal_lines(journal) == 3, "journal: owner + 2 apps");
    CHECK(gamer_owner_alive(journal), "journal owner (this test) is alive");

    /* Restore one. */
    CHECK(gamer_restore_pid(a, journal) == 1 && cls_of(a) == NORMAL_PRIORITY_CLASS, "restore one: a back to NORMAL");
    if (eco >= 0) CHECK(eco_of(a) == 0, "restore one: a EcoQoS off");
    CHECK(gamer_count() == 1 && journal_lines(journal) == 2, "journal: owner + 1 app");

    /* Stand-in crash: forget the table, then replay the journal like the next start would. */
    gamer_forget();
    CHECK(cls_of(b) == BELOW_NORMAL_PRIORITY_CLASS, "crash: b still lowered");
    CHECK(gamer_replay(journal) == 1 && cls_of(b) == NORMAL_PRIORITY_CLASS, "replay: b back to NORMAL");
    CHECK(GetFileAttributesW(journal) == INVALID_FILE_ATTRIBUTES, "replay: journal deleted");

    /* Reused PID: a journal line with the wrong start time is skipped. */
    {
        FILE *f = _wfopen(journal, L"w");
        fprintf(f, "owner 1 1\n%lu %llu %lu 0 0 0 fake.exe\n", b, gamer_start_time(b) + 1, (unsigned long)NORMAL_PRIORITY_CLASS);
        fclose(f);
        SetPriorityClass(kids[1].hProcess, BELOW_NORMAL_PRIORITY_CLASS);
        CHECK(!gamer_owner_alive(journal), "journal owner gone: replay is due");
        CHECK(gamer_replay(journal) == 0 && cls_of(b) == BELOW_NORMAL_PRIORITY_CLASS, "reused PID: left as it is");
        SetPriorityClass(kids[1].hProcess, NORMAL_PRIORITY_CLASS);
    }

    /* Left alone: IDLE, HIGH, and an app the user already lowered. */
    DWORD idle = child(IDLE_PRIORITY_CLASS), high = child(HIGH_PRIORITY_CLASS), low = child(BELOW_NORMAL_PRIORITY_CLASS);
    CHECK(gamer_lower_one(idle, L"idle.exe", journal) == 0 && cls_of(idle) == IDLE_PRIORITY_CLASS, "IDLE app untouched");
    CHECK(gamer_lower_one(high, L"high.exe", journal) == 0 && cls_of(high) == HIGH_PRIORITY_CLASS, "HIGH app untouched");
    CHECK(gamer_lower_one(low, L"low.exe", journal) == 0 && cls_of(low) == BELOW_NORMAL_PRIORITY_CLASS, "already-low app untouched");

    /* The user changes a lowered app meanwhile: restore leaves their choice. */
    gamer_lower_one(a, L"child-a.exe", journal);
    SetPriorityClass(kids[0].hProcess, HIGH_PRIORITY_CLASS);
    CHECK(gamer_restore_all(journal) == 0 && cls_of(a) == HIGH_PRIORITY_CLASS, "restore keeps a change the user made");
    SetPriorityClass(kids[0].hProcess, NORMAL_PRIORITY_CLASS);

    /* Restore all, and the journal goes away. */
    gamer_lower_one(a, L"child-a.exe", journal);
    gamer_lower_one(b, L"child-b.exe", journal);
    CHECK(gamer_restore_all(journal) == 2 && cls_of(a) == NORMAL_PRIORITY_CLASS && cls_of(b) == NORMAL_PRIORITY_CLASS, "restore all: 2 back");
    CHECK(GetFileAttributesW(journal) == INVALID_FILE_ATTRIBUTES, "restore all: journal deleted");

    /* Dry sweep of this machine: never lowers anything, children of this test are skipped, timed. */
    int would = gamer_sweep(0, 0, GAMER_DEFAULT_KEEP, journal, 1);
    CHECK(gamer_count() == 0 && cls_of(a) == NORMAL_PRIORITY_CLASS, "dry sweep changes nothing (own children skipped)");
    for (int i = 0; i < 4; i++) gamer_sweep(0, 0, GAMER_DEFAULT_KEEP, journal, 1);
    printf("dry sweep: %d apps would be lowered; last %.2f ms, max %.2f ms over %u sweeps\n", would, gamer_last_ms(), gamer_max_ms(), gamer_sweeps());

    for (int i = 0; i < nkids; i++) { TerminateProcess(kids[i].hProcess, 0); CloseHandle(kids[i].hProcess); CloseHandle(kids[i].hThread); }
    DeleteFileW(journal);
    printf(fails ? "test_gamer: %d failed, %d passed\n" : "test_gamer: all %d passed\n", fails ? fails : passes, passes);
    return fails ? 1 : 0;
}
