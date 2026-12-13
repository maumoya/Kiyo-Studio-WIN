# Changelog

## Unreleased

- `test_fx` "eyes": the check measured eye contact against the whole frame (more than 0.05% of pixels changed), but
  the effect only warps two small ellipses around the eyes. On `assets/studio-win-live.jpg` (small, smiling face, eye
  distance 65 px) it worked, irises lifted about 2 px, 361 pixels changed, yet that is 0.043% of the frame, so it failed
  on `main` as well as after LOOK AGE. The check now scales with the face: changed pixels must be at least 2% of the eye
  distance squared (84 here). With eye strength 0 it still fails. Code changed: test only (`eyeContact` unchanged).
  Before / after: `test_fx` 26 of 27 → 27 of 27 on `studio-win-live.jpg`, 27 of 27 on `studio-win-fx.jpg`;
  `test.ps1` 56 ok / 0 failed (MSI).

- Header: `INSTALL` → `INSTALL CAMERA`, `REMOVE` → `REMOVE CAMERA` (ids `vcam:install` / `vcam:uninstall` unchanged),
  because the old labels read like installing the app. New header `CHECK FOR UPDATES` button runs the existing `updates`
  action; the APP tab button stays. If the row would cover the camera and GAMER chips, CHECK FOR UPDATES drops out of the
  header first, then the camera labels shorten. Before / after: header buttons 4 → 5; all fit at the 1000 px minimum width
  (150%, MSI); `test.ps1` 56 ok / 0 failed.

- LOOK AGE on Windows, with no new model file (`age.h`, `age-weights.h`): features from the face mesh
  (`face_landmark_detector.onnx`, already admitted) plus HOG and fine-detail texture of a level 64 px face crop
  (752 numbers), and a ridge read-out fitted on the FairFace train split (78,392 faces with a face found, lambda 10).
  It shows as "look age N" under Skin metrics, smoothed, with the line "a rough guess for fun, not a measurement and
  not a diagnosis". New `extras/age-bench` (extract / fit / eval, same bins and report as the Mac's). The FairFace data
  was checked against the 2026-12-02 admission hashes, used once on the MSI, and deleted. `test_fx` now requires a
  look age of 1..90 in the skin-metrics case. Before / after: video effects 10 of 11 → 11 of 11; FairFace val MAE
  12.77 y (constant guess) → 9.75 y (adults 20+: 9.84 → 9.10; Mac 7.45 / 7.20); face found on 90.3% of val.

- Setup exe: new `installer/kiyo-studio.iss` (Inno Setup 6.7.4, pinned by SHA-256 in `tools/build-installer.ps1`,
  version from `version.h`), per user with no admin, Start menu shortcut, uninstaller that also runs
  `uninstall-vcam.ps1` when the camera is installed and removes the Installed apps row, Run key and `kiyostudio://`
  links. `release.yml` publishes `kiyo-studio-<tag>-windows-setup.exe` with its own provenance and a `SHA256SUMS` line;
  `kiyoctl verify` skips that line as it skips the zip's. The app keeps the one Installed apps row and points
  Uninstall at `unins000.exe` when installed by setup (rows: still 1, no `KiyoStudio_is1`). New
  `tools/test-installer.ps1` in CI: silent install, files, row, shortcut, verify, silent uninstall, all gone.
  Before / after: installers in a release 0 → 1 (2.85 MB); installer checks in CI 0 → 36 (install 1.1 s, uninstall 1.7 s on the runner).

- Kiyo Studio 0.6.3: listed in Settings > Apps > Installed apps and in Start, the way KiyoDriver sits in /Applications
  on the Mac. Every start (or `kiyo-studio.exe --register`) writes `HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall\KiyoStudio`
  (DisplayName, DisplayVersion from `version.h` via `APP_VERSION`, Publisher, DisplayIcon, InstallLocation, EstimatedSize, NoModify=1,
  NoRepair=1, UninstallString = `kiyo-studio.exe --uninstall`, which opens UNINSTALL ALL) and
  `Start Menu\Programs\Kiyo Studio.lnk`; no admin. UNINSTALL ALL removes both; a rerun rewrites the same key and
  shortcut. APP > Installed parts gets an "Installed apps and Start" row. Before / after: listed in Installed apps
  no → yes; Start menu entry no → yes; `test.ps1` checks without a camera 1 → 6.
- Version resource fix: `kiyo-studio.exe` FileVersion / ProductVersion 0.5.0 → 0.6.3 (Explorer > Properties now matches
  the app); `kiyoctl.exe` FileVersion 0.5.0 → 0.6.0 (matches `kiyoctl --version`); `kiyo-sharp.exe` and `kiyo-vcam.dll`
  ProductVersion 0.5.0 → 0.6.3. New `version.h` is the single source for the four `.rc` files, `APP_VERSION` and
  kiyoctl's `VERSION` (places a version is typed: 16 in 6 files → 1 file). New `tools/check-version.ps1`, run in CI and `test.ps1`,
  compares each built file's resource and `--version` output with `version.h` (files checked: 0 → 4).
  `BUNDLE_VERSION` (the release tag the update check compares against) is unchanged.

- Kiyo Studio 0.6.3: GAMER, built from `docs/GAMER-PLAN.md`. New `gamer.h` (never list, keep list, journal,
  BELOW_NORMAL + EcoQoS, exact restore), `studio-gamer.inc` (header chip with hover list, APP > Gamer card, pin,
  Ctrl+Alt+G, foreground hook only while on, full screen or My games detection, restore on quit, sign-out and crash),
  `kiyoctl gamer on|off|status|stats|restore` and a `kiyoctl watch` safety net that replays the journal within 2 s
  if Studio dies. Before / after: GAMER tests 0 to 43 (`test_gamer`, real child processes, no admin); a full sweep
  of the process list 38 to 70 ms (MSI, 5 sweeps, max 70 ms), run once at game start and every 10 s while a game is
  in front; GAMER off: no hook, no timer, 0 sweeps. Restore only puts a process back if its start time still
  matches and its priority is still BELOW_NORMAL (a PID reused by Windows, or a change you made, is left alone).
  The FPS keep-or-cut run (+3%) is still to be measured on a real game.

- Web page (`docs/index.html`): "What the app does" shows the same two real screenshots on the Mac and Windows pages (`studio-win-fx.jpg`, `kiyo-studio-skin-metrics.jpg`); drawn or blurred pictures 3 → 0 on the Mac page, 2 → 0 on the Windows page; the old page copies left `docs/img` (the README copies in `assets/` stay). Score card rows are the same on both pages (focus move, 15 camera controls, 0 drivers or admin rights kiyoctl needs) with a note: Mac suite (`make test`) 10 checks, Windows suite (`test.ps1`) 9 checks. Measured numbers changed: 0. App code changed: 0 lines.
- Web page (`docs/index.html`): HD logo and an All features link in the top menu, a green "Want your own driver? Reach out" line, Mac and Windows pages now have the same sections (in real life, app, kiyoctl, FAQ; sections each page was missing: 2 → 0), one versions line format on both, search keywords and a Razer easter egg (Konami code). App code changed: 0 lines.
- Plan: GAMER setting (`docs/GAMER-PLAN.md`), plan only, no app code. Covers how a running game is detected, what gets
  lowered (`SetPriorityClass` BELOW_NORMAL + EcoQoS), the never list (system, security, Kiyo), safety (easy off,
  restore on exit, crash journal replayed by KiyoctlWatch), the overhead budget (off: 0; game running: < 0.3% of one
  core, < 2 MB) and the keep-or-cut rule (ship only at +3% FPS or better). App code changed: 0 lines.

- Kiyo Studio 0.6.2: same look as Mac PR #54. Red LIVE pill; resolution, FPS, faces and GESTURE badges on the video;
  pins across the top of the video, effect chips along its bottom edge; header KIYO PRO CAMERA: ON/OFF chip with
  ARRANGE, INSTALL, REMOVE and UNINSTALL ALL (asks first); COACH step checklist (done, current, to do); voice switch
  renamed Talk. At 2560x1334 the video box grows 1830x1028 to 1935x1086 (+11.7% area), the 84 px strip under the video
  is gone, UNINSTALL ALL takes 1 click (was 2).
- Kiyo Studio 0.6.1: pin any feature, as Mac PR #53. Right-click any switch (Mirror, Follow me, Eye contact,
  Detection, Skin metrics, the 8 gestures, Screen coach, Talk) or background tile > Pin to screen (Unpin from screen
  when pinned). Pinnable: 5 switches to 17 switches + 4 backgrounds (plus actions and tabs, as before). The
  quick-switch chips and the pins row are one row that starts with a pin badge; hover it for a help card (pin, turn
  on, turn off, unpin). Turn on a gesture from the preview: 3 clicks to 1. Rows under the picture with no effect on:
  2 to 1. The old quick switches are default pins (mirror, fx:eyes, follow, bg:blur, coach), added once
  (`PinsSeeded=1` in `%USERPROFILE%\.kiyo-studio`), ahead of your existing pins, cap 10.
- Kiyo Studio 0.6.0: tray click model and favorites. One click on the tray icon opens a mini popup after the
  double-click time (live preview, favorites, OPEN STUDIO; it closes when it loses focus); a double-click opens
  Studio; a right-click shows only your favorites; Shift+right-click shows the full 0.5 menu. Right-click any switch
  or tab in Studio to pin or unpin it; the pins row under the preview has ARRANGE (move left) and an X on each chip.
  Pins are stored in `%USERPROFILE%\.kiyo-studio` (`Pins=mirror,nudge` by default), not the registry. Flip a
  favorite: about 4 clicks (open Studio, find the tab, click, close) to 2 (right-click, item). Open Studio: 1
  double-click. The APP tab gets an INSTALLED PARTS card: UPDATE / REMOVE / UNINSTALL per part and UNINSTALL ALL with
  a confirmation (No is the default). Blur stays off on Windows. Tested live on the MSI: single, double, right and
  Shift+right tray clicks.
- Anti-glare, ported from the Mac (6 of 6): glare is now a blown-out blob (a square 90% at luma 235 or more) plus a
  rim, so thin bright text on a BIOS screen still counts (`test_sharp` bright-text scene: peaks at stop 2, the old
  mask at 6). `kiyo-sharp` gives the median of 6 frames after 6 settle frames: 5 repeat reads on the MSI spread 0.6%
  (was 33%). `autofocus` lands one step at a time on the first stop within 10% of the fine peak and refuses a flat
  picture (live: 91% of the peak in 69 s). `preset screen` uses 1.5 ms (0.3 and 0.6 ms gave a black frame) and
  takes `save` / `fresh`; a saved screen focus comes back in 1.8 s. Studio adds SAVE / LOAD SCREEN FOCUS.
- Kiyo Studio 0.5.0: the Mac's video effects on Windows. Background blur, picture and scenes (studio, grid, sunset,
  office; aurora, flow, bokeh, pulse), eye contact, skins (dog, cat, bunny, shades, crown, with ears, cute eyes and
  tears on a pout), gestures (hearts, thumbs, peace, rock, wave, clap, confetti, with particles and shake), try-on
  looks, skin metrics and the CHECK tab. Ported from Effects.swift and Looks.swift; runs five MediaPipe models
  (Apache-2.0, see NOTICE) on the in-box Windows ML runtime. `tools/fetch-models.ps1` fetches and hash-checks them;
  the release zip now carries it and `tools/onnxfix.exe`. LOOK AGE is a follow-up.
- Effects speed at 1080p, live on the MSI: a pool of worker threads replaces 9 thread starts a frame; engine time
  blur 12 to 7-8 ms, all on 4-20 to 6 ms. Opt-in perf log with `KIYO_PERF=1` (numbers only).
- Effects fps in daylight: blur about 22 to 30 fps, all on about 18 to 28-30. The preview paint no longer holds the
  frame lock while it scales 1080p (the capture thread waited 27 ms a frame). The blur mask follows movement: it now
  updates 28 times a second (was 11), because the model thread wakes on each new frame.
- Parity: 10 of 11 video effects (was 1 of 9 ML features). CI now runs `test_check --math` and builds `test_fx`.
- Kiyo Studio 0.4.0: CAMERA > TEST (fps, dropped, format, bitrate, noise, score), COMPARE (5 s per camera) and
  DEVICE (firmware, USB, driver), USB 2 warning, zoom spots 1-5, .cube LUTs, follow me and a face-aimed studio light
  (Windows FaceDetector), COACH tab (Windows OcrEngine and SAPI voice), APP camera off (Ctrl+Alt+K), Guard switch,
  VERIFY FILES, camera access list and a tab layout editor. Capture retries on YUY2 when MJPEG fails.
- Studio speed at 1080p, live on the MSI: all effects on 8-9 fps to 29 fps (rows run on up to 8 cores), LUT only
  24 to 31 fps (tetrahedral interpolation). No new libraries or models: in-box Windows APIs only.
- Parity: 48 of 48 portable Mac features (was 33). `docs/PARITY.md` lists the 8 ML effects that need a model and why
  none is shipped yet.
- Virtual camera, opt-in (Windows 11): `kiyo-vcam.dll` adds a camera called "Kiyo Studio" that sends Studio's preview
  with its picture effects (1280x720, 30 fps, not mirrored). You install it yourself with `install-vcam.ps1` or the
  APP tab's INSTALL VIRTUAL CAMERA (Windows' own administrator prompt); `uninstall-vcam.ps1` removes it. README says
  exactly what it registers. `test_vcam.exe` checks it without installing (28 checks).
- Docs: README now matches the Mac look, with 6 real-output pictures (was 3) rendered from captured `kiyoctl` output (`assets/make-term.py`), and a new TERMS.md.
- Website: new Windows page (`docs/index.html`) in the Mac look, with real-output pictures, linked from the README.

## 0.5.0 and Kiyo Studio 0.2.0 - 2026-12-05

- kiyoctl: new `info`, `models`, `fov wide|medium|narrow`, `pantilt`, `zoom-preset 1-5`, `autoexpose`, `autowb`.
- Studio: sharpen slider, studio and neon lighting, polaroid and hearts frames, nudge (sound and shake), effect chips
  on the preview, Fast 720p / Best 1080p quality.
- Studio: tray icon and menu (mirror, no effects, nudge, straight, zoom), with a setting to hide it.
- Studio: backups on SAVE (20 kept, newest 3 with RESTORE), TEST IN BROWSER, update check through GitHub with a daily
  switch, `kiyostudio://` links.
- Icons in the exe, window, taskbar and tray; Task Manager shows "Kiyo Studio".
- Parity audit against the Mac feature list: 32 of 48 portable features (was 13).

## Kiyo Studio 0.1.0 - 2026-12-05

- New `kiyo-studio.exe`: the Mac Studio window on Windows (Win32, GDI and Media Foundation; no extra libraries).
  Live preview (largest mode up to 1080p at 24 fps or more), EFFECTS > RAZER KIYO and PRESETS, CAMERA > CAMERAS
  and CAPABILITIES, the APP tab, profiles (SAVE, REVERT, RESET) and the terms screen. Every change runs `kiyoctl.exe`.
- Window settings go in `%USERPROFILE%\.kiyo-studio`; no registry keys. Terms version 2 names the new files.
- Live on the MSI with a Razer Kiyo: preview 1920x1080 at 30 fps, Brightness slider 128 to 60 and REVERT back to
  128 (read back with `kiyoctl show --json`), STRAIGHT LENS paused the preview, ran 6 tries and resumed it.
- CI runs `kiyo-studio.exe --version` and checks the built-in terms; release zips now include `kiyo-studio.exe`.

## 0.4.1 - 2026-12-05

- Glare-aware sharpness: `kiyo-sharp` (and so `kiyoctl autofocus` and `straight`) leaves out blown-out pixels
  (luma 235 or more) and the 2 pixels around them. Their rim stays sharp at every focus, so autofocus locked
  on the glare or hunted. A grid zone that is mostly glare reads 0 (blank) and `straight` skips it. If glare
  covers nearly all of the middle of the picture, every point counts, as before.
- Scores moved to `sharp.h`; new `test_sharp.exe` (built by `build.cmd`, run in CI) sweeps a drawn scene with
  a subject at stop 2 and glare at stop 6: the old score peaked at 6 (the glare), the new one at 2, 55x above stop 6.
- Live check on the MSI (Razer Kiyo, ring light on, 3 runs each): old and new both landed 2 of 3 (focus 187-194,
  about 60 s each); the run that missed was a moving scene on both sides. No live gain shown yet, no regression.

## 0.4.0 - 2026-12-05

- Fuzzing: the text parsers (device ids, `--roi`, profile lines) moved to `parse.h` and are fuzzed by
  ClusterFuzzLite with AddressSanitizer on every pull request and on main.
- Release provenance is signed with GitHub's pinned `attest-build-provenance` (was: the SLSA generator by tag);
  check a zip with `gh attestation verify`.

- README rebuilt to match the Mac version: FAQ, install, uninstall, use, focus motor, straight focus,
  autofocus, filming a screen, troubleshooting, what it cannot do, how it works, tested, results (measured
  2026-12-02 to 2026-12-05), security, about and license. Fixed: the focus move takes about 13 s on Windows (was: "about 8 s").
- New: header image, demo GIF (drawn, from real Windows numbers), result card, SECURITY.md, CONTRIBUTING.md, llms.txt.
- Supply chain: actions pinned to commit SHAs, read-only default token, CodeQL (C++ and workflows),
  OpenSSF Scorecard, Dependabot for actions, and a tag-built release zip with signed SLSA provenance.
- Tested on a laptop's built-in HD Camera (`5986:2127`): `test.ps1` 6 of 6 in 18.6 s.

## 0.4.0

- First Windows version of kiyoctl: `list`, `show [--json]`, `get`, `set`, `focus`, `straight`, `autofocus`,
  `preset screen|default`, `save`, `load`, `watch`; same commands, output, exit codes and settings format as the Mac.
- `kiyo-sharp.exe`: Media Foundation sharpness meter (whole picture or 3x3 grid, `--roi`).
- `test.ps1`: live test on a plugged-in camera. On a Razer Kiyo: 9 of 9.
