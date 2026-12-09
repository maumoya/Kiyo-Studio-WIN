# Gamer setting: plan (Mac and Windows)

Status: plan only, no app code yet. The same file is in `Kiyo-Studio-MAC` and `Kiyo-Studio-WIN`.

**One switch, GAMER.** When a game is running, Kiyo Studio gives lower priority to your other background apps, so
the game gets more of the CPU and disk. When the game closes or you switch GAMER off, every app goes back to how
it was.

> **Out of scope:** the full Gamer profile and the Dev profile belong to the Moooya FrostPRO 6000 cooler
> driver. These cover fan curves, power plans, GPU clocks and per-game profiles. Kiyo gets only this light setting.

## 1. How Kiyo knows a game is running

Kiyo checks only when the front app changes, so it never polls on a timer.

| | Mac | Windows |
|---|---|---|
| Event | `NSWorkspaceDidActivateApplicationNotification` | `SetWinEventHook(EVENT_SYSTEM_FOREGROUND)` (out of context, no DLL) |
| Is it a game? (any one is enough) | 1. App is on **My games** list. 2. The app's `Info.plist` `LSApplicationCategoryType` is `public.app-category.games` or a `*-games` sub-category. 3. The front window is full screen on its display. | 1. Exe is on **My games** list. 2. `SHQueryUserNotificationState` returns `QUNS_RUNNING_D3D_FULL_SCREEN`. 3. The front window covers the whole monitor and is not `explorer.exe` or a browser. |
| Game over | That app quits (`NSWorkspaceDidTerminateApplicationNotification`), or GAMER goes off | That process handle signals (`RegisterWaitForSingleObject` on the game PID), or GAMER goes off |

- Alt-tab or Cmd-tab away from the game does **not** restore the other apps. Only game exit or GAMER off does.
  This avoids switching back and forth.
- Rule 3 (full screen) can match video players, so **auto-detect** is a sub-switch (default on). **Never
  lower for** lists any app you mark as not a game.

## 2. What gets lowered

Kiyo only lowers apps that **you own**, that are running in **your login session**, and that are **not on the never
list**. Kiyo never asks for admin or root rights. As a normal user, the OS refuses changes to system services and
to other users' processes.

| | Mac | Windows |
|---|---|---|
| Call | `setpriority(PRIO_DARWIN_PROCESS, pid, PRIO_DARWIN_BG)` (the same as `taskpolicy -b -p`, without starting a process). This lowers CPU, disk and network priority. | `SetPriorityClass(h, BELOW_NORMAL_PRIORITY_CLASS)` and EcoQoS: `SetProcessInformation(h, ProcessPowerThrottling, {EXECUTION_SPEED on})` |
| Only if | `uid == getuid()` and the app is not already background | the current class is `NORMAL`. Kiyo never raises a process and never touches `IDLE`, `HIGH` or `REALTIME` processes. |
| Restore | `setpriority(..., 0)` (same as `taskpolicy -B -p`) | the saved priority class and the saved throttling state |
| Fallback | `renice +5` only if `PRIO_DARWIN_BG` is refused, and the original nice value is saved | none |

**Never list (hard-coded, cannot be edited).** Kiyo skips these apps every time:

- **System:** PID 0, PID 1 or PID 4, session 0 or root-owned processes, and anything under `/System`, `/usr/libexec`
  or `C:\Windows`. Also skipped: Apple platform binaries, and `WindowServer`, `coreaudiod`, `csrss`, `wininit`,
  `services`, `lsass`, `winlogon`, `dwm`, `audiodg` and `explorer`.
- **Security:** VISION Guardian and all of its helpers. Also Kiyo Guard, the kill switch and the camera log. On
  Windows: Defender (`MsMpEng`, `SecurityHealth*`, `NisSrv`). On Mac: `XProtect`, `syspolicyd` and `endpointsecurityd`.
  Kiyo also skips any process with "guard", "defender", "antivirus" or "edr" in its name or signer. **GAMER never weakens
  Guardian or any security tool.**
- **Kiyo itself:** `kiyo-studio`, `kiyoctl`, `KiyoctlWatch`, the virtual camera and its host
  (`FrameServer`, the Mac camera extension).
- **The game:** the game process and its child processes.

**Keep list (editable).** By default these apps are kept, because gamers run them next to the game:

- **Streaming:** OBS (`obs64`, `obs`) and Streamlabs.
- **Voice:** Discord, TeamSpeak, Teams and Zoom.
- **Overlays:** Steam overlay, Xbox Game Bar, NVIDIA app/Broadcast and Medal.
- **Audio:** Voicemeeter.

Apps on the keep list are never lowered.

**Everything else** that you own and that is not in front is lowered. Examples are browser helpers, cloud sync,
launchers in the background and updaters. You can edit the keep list and **My games** in settings.

## 3. Safety rules

1. **Easy off.** Several ways turn GAMER off and restore every app at once:
   - one click on the header chip;
   - the tray or menu bar favorite;
   - a hotkey (`Ctrl+Alt+G` / `⌃⌥G`);
   - `kiyoctl gamer off`.
2. **Everything restored.** Kiyo restores every app on game exit, on GAMER off and on Kiyo quit, logout or shutdown.
   On Windows that is `WM_ENDSESSION`. On Mac it is `applicationWillTerminate` and `NSWorkspaceWillPowerOffNotification`.
3. **Nothing persists after a crash.**
   - Priority changes live only in the running process. A reboot or app restart clears them by itself.
   - Before each change, Kiyo writes a journal line: PID, process start time, and the original class, nice value or
     throttling state. The Mac journal is `~/.kiyo-gamer-journal`. The Windows journal is
     `%USERPROFILE%\.kiyo-gamer-journal`.
   - A crash handler restores apps on a best-effort basis: `SetUnhandledExceptionFilter` on Windows, and on Mac a
     `SIGTERM`/`SIGABRT` handler that sets a flag, followed by a restore on the main thread.
   - On the next start, Kiyo restores every journal line whose PID **and start time** still match, then deletes
     the journal. The start-time check means a reused PID is never touched.
   - **Windows:** `KiyoctlWatch` already watches `kiyo-studio.exe`. If Studio dies, it replays the journal within 2 s.
   - **Mac:** `kiyoctl gamer restore` replays the journal. The launch-at-login agent runs it once at login.
4. **The switch is off by default.** GAMER never turns on by itself. The switch state is saved, but the lowered state is not.
5. **No new rights.** No admin or root, no helper tool and no driver. No process is ever stopped, suspended or killed.
   Kiyo only lowers priority. When something new needs admission, it goes through `security/THREAT_MODEL.md`.
6. **Visible.** The chip shows `GAMER: ACTIVE · 23 apps lowered`. When you hover it, a list of the lowered apps appears.

## 4. Overhead budget and how to measure it

| State | CPU (Kiyo's added cost) | RAM (added) | Other |
|---|---|---|---|
| GAMER off | 0 (no hook) | 0 | — |
| On, no game | < 0.05% of one core | < 1 MB | Event hook only, no timer |
| On, game running | < 0.3% of one core on average | < 2 MB | One sweep at game start (< 20 ms), then a rescan for new apps every 10 s (< 5 ms each) |

**Measure: before = GAMER off, after = GAMER on.** Use the same machine, the same game scene and the same
background apps. Run 3 times for 60 s each and report the median.

- **Kiyo's own cost:**
  - Windows: `Get-Counter '\Process(kiyo-studio)\% Processor Time','\Process(kiyo-studio)\Private Bytes'`
    every 1 s.
  - Mac: `ps -o %cpu=,rss= -p <pid>` every 1 s.
  - Kiyo also logs the time of each sweep and rescan, which shows in `kiyoctl gamer stats`.
- **Game gain:**
  - Average FPS and 1% low FPS. Use the in-game counter or the Metal HUD on Mac (`MTL_HUD_ENABLED=1`), which is
    built in and needs no install.
  - On Windows, use the game's own counter or Xbox Game Bar's Performance widget. PresentMon is an external tool,
    so it would go through admission first.
- **Background load:** total CPU taken by the lowered apps during the run, before and after.
- **Keep-or-cut rule (IMPROVE DAILY):**
  - If GAMER does not raise the 1% low FPS or the average FPS by at least **3%** in at least one of the test
    games, it ships off and hidden, and the result goes in the CHANGELOG.
  - If it breaks the overhead budget, Kiyo fixes it or cuts it.
- **Test games and loads:**
  - Windows (MSI): one full-screen D3D game, with Discord, OBS recording, Chrome with 20 tabs and OneDrive syncing.
  - Mac: one native game (App Store `games` category) with the same kind of background load.

## 5. Where the switch lives

- **Header chip `GAMER: OFF / ON / ACTIVE`** sits next to the `KIYO PRO CAMERA: ON/OFF` chip (same look on Mac
  and Windows).
  - Click to turn it on or off.
  - Hover to see the lowered apps.
  - The chip is pinnable like any switch (Pin to screen), so it also shows in the tray or menu bar favorites.
- **APP tab, Gamer card** has four controls:
  - **Auto-detect games** on/off;
  - **My games**: add the front app, or remove one;
  - **Keep list**: edit it, or reset to the defaults;
  - **Never lower for** (not a game).
- **CLI:** `kiyoctl gamer on|off|status|restore|stats`.

## 6. Mac task list (`Kiyo-Studio-MAC`)

1. `gamer.m`/`gamer.h`:
   - activate and terminate observers;
   - game test with rules 1-3;
   - process walk (`proc_listallpids`, `proc_pidinfo` for uid and start time, `proc_pidpath`).
2. Never list and keep list, plus a platform-binary check (`SecCodeCopySigningInformation` → `kSecCodeInfoPlatformIdentifier`).
3. Lower and restore with `setpriority(PRIO_DARWIN_PROCESS)`, and the journal write and replay.
4. Clean exits: `applicationWillTerminate`, power-off and logout notifications, and a signal-flag restore.
5. `kiyoctl gamer on|off|status|restore|stats`, and a launch-at-login `restore`.
6. UI:
   - header chip, with hover list and pin support;
   - APP tab Gamer card;
   - `⌃⌥G` hotkey.
7. Tests:
   - `test-gamer` unit tests: never list holds, journal round trip, a reused PID is skipped, and a `HIGH`/background
     app is not touched;
   - a `make test` hook.
8. Measured run (section 4). Then add the README "What is new" row and a CHANGELOG entry with the before/after numbers.

## 7. Windows task list (`Kiyo-Studio-WIN`, `kiyo-studio.cpp`)

1. `studio-gamer.inc`:
   - `SetWinEventHook(EVENT_SYSTEM_FOREGROUND)`;
   - game test (rules 1-3, `SHQueryUserNotificationState`);
   - game-exit wait (`RegisterWaitForSingleObject`).
2. Process walk with `CreateToolhelp32Snapshot`:
   - same session (`ProcessIdToSessionId`) and same user (token SID);
   - `OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_INFORMATION)` only;
   - `GetProcessTimes` for the start time.
3. Never list (path, name and signer checks) and keep list.
4. Lower and restore: `SetPriorityClass`, plus EcoQoS through `SetProcessInformation(ProcessPowerThrottling)`. The
   original state is saved and the journal is written.
5. Clean exits: `WM_ENDSESSION`, `WM_CLOSE`, `SetUnhandledExceptionFilter`. `KiyoctlWatch` replays the journal when
   `kiyo-studio.exe` dies.
6. `kiyoctl gamer on|off|status|restore|stats`.
7. UI:
   - header chip next to KIYO PRO CAMERA, with hover list and pin support (tray favorite);
   - APP tab Gamer card;
   - `Ctrl+Alt+G` hotkey.
8. Tests:
   - `test_gamer.cpp` with the same cases as Mac, added to `test.ps1` and CI;
   - a live check on the MSI. Kill only `C:\kiyo-studio\kiyo-studio.exe` and keep `KiyoctlWatch` running, then
     confirm that KiyoctlWatch replays the journal.
9. Measured run (section 4). Then add the README "What is new" row and a CHANGELOG entry with the before/after numbers.

## 8. Order

Mac and Windows can be built in parallel; they share no code. The chip text, the list defaults and the hotkey must
match. Each platform's PR merges only after its measured run passes the keep-or-cut rule.
