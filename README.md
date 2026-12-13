<p align="center">
  <img src="assets/header.png" alt="Kiyo Studio for Windows, finally in focus: focus, exposure, white balance and zoom for a Razer Kiyo on Windows 11, no driver and no admin rights. By Mauricio Alonso Moya Tapia" width="100%">
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Windows-11%20x64-0078D4?logo=windows&logoColor=white" alt="Windows 11 x64">
  <a href="#results-measured-2026-12-02-to-2026-12-05"><img src="https://img.shields.io/badge/live%20checks%20on%20a%20Kiyo-9%20%2F%209-2da44e" alt="9 of 9 live checks pass on a Razer Kiyo"></a>
  <a href="https://github.com/maumoya/Kiyo-Studio-WIN/actions/workflows/ci.yml"><img src="https://github.com/maumoya/Kiyo-Studio-WIN/actions/workflows/ci.yml/badge.svg" alt="CI build"></a>
  <img src="https://img.shields.io/badge/license-MIT-blue" alt="MIT license">
  <a href="https://opensource.org/license/mit"><img src="https://img.shields.io/badge/Open%20Source-OSI%20approved%20license-3DA639?logo=opensourceinitiative&logoColor=white" alt="Open Source: OSI-approved MIT license"></a>
  <img src="https://img.shields.io/badge/privacy-no%20tracking%20%C2%B7%20no%20data%20collected-7c5cfc" alt="Privacy: no tracking, no data collected">
  <a href="https://scorecard.dev/viewer/?uri=github.com/maumoya/Kiyo-Studio-WIN"><img src="https://api.scorecard.dev/projects/github.com/maumoya/Kiyo-Studio-WIN/badge" alt="OpenSSF Scorecard"></a>
</p>

<p align="center">
  <img src="assets/demo.gif" width="720" alt="Demo: a Kiyo filming a computer screen is soft on one side; after build.cmd, kiyoctl straight kicks the lens to 232, sets focus 197, and the 3x3 sharpness grid turns even (min 78, pass on try 1). Drawn animation (made by assets/make-demo.py, no real camera frames) using numbers from a real Windows run.">
</p>

<p align="center">
  <a href="#results-measured-2026-12-02-to-2026-12-05"><img src="assets/result-card.svg" alt="9 of 9 live checks pass on a Razer Kiyo on Windows 11; the focus move landed on target 3 of 3 times in 13.0 seconds; settings back 24.6 seconds after a replug; 0 drivers or admin rights needed (measured 2026-12-02 to 2026-12-05)" width="760"></a>
</p>

# kiyoctl for Windows: Razer Kiyo camera settings on Windows

**Versions available:** [Mac](https://github.com/maumoya/Kiyo-Studio-MAC) · **Windows** (this repo, in development) · iOS (coming soon) · [Website](https://maumoya.github.io/Kiyo-Studio-WIN/) · [All features (Mac + Windows)](https://claude.ai/artifact/CbgLqDQTNU7mcRVJZ5XCSH)

The Windows version of [Kiyo Studio for Mac](https://github.com/maumoya/Kiyo-Studio-MAC), the original. Every
feature and change ships in both versions ([parity table](docs/PARITY.md)).

- **kiyoctl**: the Razer Kiyo's own settings from the command line: focus, exposure, white balance, zoom,
  brightness, contrast, gain, saturation, sharpness, gamma, hue, backlight compensation and flicker (50/60 Hz).
- Same commands, output, exit codes and saved-settings file as the Mac version: a profile saved on one loads on the other.
- **In-box Windows APIs only**: no driver, no admin rights, no Razer Synapse.
- Works **while another app is using the camera** (Zoom, Teams, OBS, the Camera app).
- A focus move that copes with the Kiyo's focus motor, a straight-lens check, an autofocus that locks, and a
  watcher that puts your settings back when the camera is plugged in.
- Works with most other USB (UVC) webcams too.

Status: Phase 1 (kiyoctl) plus an opt-in virtual camera with effects ([Virtual camera](#virtual-camera-opt-in)). No installer yet.

Not affiliated with or endorsed by Razer Inc. It never touches the camera's firmware.

## What kiyoctl looks like

Real output, not a mockup: `kiyoctl.exe` on a Razer Kiyo on Windows 11 (the MSI test PC), 2026-12-05. The pictures are
drawn from the saved text by `assets/make-term.py`; the text is as kiyoctl printed it (the help notes at the end
of the `show` lines are left out to fit). The Kiyo Studio window app is shown in the next section; the virtual camera is Phase 2.

| `kiyoctl list`: the Kiyo and a second webcam | `kiyoctl straight --check`: lens sits crooked |
|---|---|
| <img src="assets/term-list.svg" alt="kiyoctl list on Windows: 0 1532:0e03 USB Video Device (the Razer Kiyo), 1 5986:2127 HD Camera" width="100%"> | <img src="assets/term-straight-check.svg" alt="kiyoctl straight --check on Windows: 3x3 sharpness grid 41 69 8, 82 88 83, 196 187 194, min 8 max 196, uneven, top side soft; lens crooked at focus 187, in the tilt zone" width="100%"> |

<p align="center">
  <img src="assets/term-show.svg" alt="kiyoctl show on Windows for the Razer Kiyo (1532:0e03): 15 controls with value, min, max and default, including focus-abs 187 of 0 to 255, zoom-abs 100 of 100 to 140, white-balance-temp 4000 of 2000 to 7500 and power-line-frequency 2 (60 Hz)" width="100%">
  <br><sub>Real output: <code>kiyoctl show</code>, every control the Kiyo has on Windows, with its range and default.</sub>
</p>

## Kiyo Studio: the window app

`kiyo-studio.exe` is the same Studio window as the Mac app, built on Windows' own APIs (Win32, GDI, Media Foundation)
with no extra libraries: a live preview, the RAZER KIYO controls, PRESETS (zoom, STRAIGHT LENS, AUTOFOCUS, SCREEN,
CAMERA DEFAULTS), CAMERAS, CAPABILITIES, profiles (SAVE, REVERT, RESET) and the APP tab. Every change runs `kiyoctl.exe`
from the same folder, so the window and the command line always agree. Real screenshots from the MSI test PC with
a Razer Kiyo, 2026-12-05 (the camera picture is blurred for privacy):

| EFFECTS > RAZER KIYO, live 1920x1080 at 30 fps | PRESETS after a real STRAIGHT LENS run |
|---|---|
| <img src="assets/studio-win.png" alt="Kiyo Studio on Windows: live preview of the Razer Kiyo, RAZER KIYO tab with auto switches and sliders, profile bar with SAVE, REVERT, RESET" width="100%"> | <img src="assets/studio-win-straight.png" alt="Kiyo Studio on Windows: PRESETS tab with zoom presets, STRAIGHT LENS, AUTOFOCUS, SCREEN and CAMERA DEFAULTS; status line shows kiyoctl's straight result" width="100%"> |

In real life: the author live in Kiyo Studio on the MSI, Razer Kiyo at 1920x1080 and 30 fps,
2026-12-08, every Mac feature merged (a real, unedited screenshot; only the Windows taskbar is cropped off):

<img src="assets/studio-win-live.jpg" alt="Real screenshot: Mauricio Alonso Moya Tapia smiling with a peace sign at the Razer Kiyo, live in Kiyo Studio on Windows 11 at 1920x1080 and 30 fps, RAZER KIYO tab with auto switches and sliders" width="100%">

| STYLE effects live: crown skin, peace gesture with stars, auto focus on (2026-12-06, daylight) |
|---|
| <img src="assets/studio-win-fx.jpg" alt="Kiyo Studio on Windows: live Razer Kiyo picture with the crown skin on the owner's head, a peace gesture firing stars, and the chips FOCUS AUTO, FOLLOW ME, SKIN CROWN and DETECTION" width="100%"> |

Tested live on the MSI: moving the Brightness slider set the camera from 128 to 60 (read back with
`kiyoctl show --json`), REVERT put it back to 128, and STRAIGHT LENS paused the preview, ran `kiyoctl straight`
(6 tries; the lens landed crooked on a plain wall, which the status line says) and brought the preview back.
Windows lets one app read the picture at a time, so the preview pauses while `straight` and `autofocus` run.
Not on Windows yet: LOCK EXPOSURE and LOCK WHITE BALANCE (they need `kiyoctl autoexpose` and `autowb`) and the
virtual camera with effects.

## What is new in Kiyo Studio

| Version | What you get |
|---|---|
| Unreleased | **Eye contact test fixed (test only)**: `test_fx` failed its "eyes" check on `studio-win-live.jpg` even though eye contact worked: it lifts the irises by about 2 px and changes 361 pixels, but the test wanted 0.05% of the whole frame (about 419 pixels at 1280 px wide), and on a small, smiling face both eye ellipses only reach 0.043%. The check now scales with the face (at least 2% of one eye distance squared, 84 pixels here) and still fails when eye contact is off. App behavior changed: 0. `test_fx`: 26 of 27 → 27 of 27 |
| Unreleased | **Header says what it does**: INSTALL / REMOVE in the header read like "install the app"; they add or remove the virtual camera, so they now say **INSTALL CAMERA** / **REMOVE CAMERA**. New **CHECK FOR UPDATES** button at the top (same check as APP > CHECK FOR UPDATES, which stays). All five header buttons fit at the 1000 px minimum width; on a narrower fit, CHECK FOR UPDATES leaves the header first. Header buttons: 4 → 5 |
| Unreleased | **LOOK AGE on Windows**: turn on Skin metrics in STYLE > ANALYSIS and it adds "look age N", a rough guess for fun, not a measurement and not a diagnosis. No new model file: it reads the face mesh Kiyo already runs plus the skin texture of the face crop. Error on FairFace's held-out photos: 9.75 years on Windows, 7.5 on the Mac, 12.77 for a constant guess. Video effects on Windows: 10 of 11 → 11 of 11 |
| Studio 0.6.3 | **A real installer**: the release now has `kiyo-studio-<tag>-windows-setup.exe` next to the zip. Double-click it: no admin prompt (per user, in `%LOCALAPPDATA%\Programs\Kiyo Studio`), a Start menu shortcut and one Installed apps row whose Uninstall removes the files, the virtual camera (if you installed it; Windows asks for an administrator), Start with Windows and the `kiyostudio://` links. Built in CI with Inno Setup 6.7.4 (pinned by SHA-256), version from `version.h`, its own signed provenance (`gh attestation verify`) and a line in `SHA256SUMS`. CI installs it silently, checks every file, then uninstalls and checks all of it is gone. Installers in a release: 0 → 1 (2.85 MB) |
| Studio 0.6.3 | **Listed in Installed apps and Start, like KiyoDriver in /Applications on the Mac**: each start writes one per-user uninstall entry (`HKCU\...\Uninstall\KiyoStudio`: Kiyo Studio, version, publisher, icon, folder, size; no admin) and a Start menu shortcut, so Kiyo Studio shows in Settings > Apps > Installed apps and in Start search. Uninstall there runs UNINSTALL ALL (asks first), which removes both. Running it again updates the same row, never a second one. Listed in Installed apps: no → yes. Start menu entry: no → yes. New `test.ps1` checks (entry, version, one row, shortcut): 5 |
| Studio 0.6.3 (fix) | **Right version in Explorer**: Properties > Details on `kiyo-studio.exe` now says 0.6.3 (was 0.5.0); `kiyoctl.exe` says 0.6.0 (was 0.5.0), matching `kiyoctl --version`. All numbers now come from one file, `version.h`, and CI (`tools\check-version.ps1`) fails if any exe's version resource or `--version` output differs from it (files checked: 0 to 4). App behavior changed: 0 |
| Studio 0.6.3 | **GAMER**: one switch (header chip **GAMER: OFF / ON / ACTIVE · N APPS LOWERED**, APP > Gamer, a pin, or **Ctrl+Alt+G**). While a game is in front (full screen, or in **My games**), your other apps get lower priority (BELOW_NORMAL + EcoQoS); alt-tab to one and it runs at full speed again; everything goes back when the game ends, GAMER goes off, Studio quits, Windows signs out or Studio crashes (a journal that `kiyoctl watch` replays within 2 s). Never lowered: Windows itself, security tools, VISION Guardian, Kiyo, the game and the app in front; a keep list (OBS, Discord, Steam, ...) you can edit. `kiyoctl gamer on\|off\|status\|stats\|restore`. Tests: 0 to 43 (`test_gamer`, real child processes). Sweep: about 40 to 70 ms every 10 s while a game runs; 0 when off (no hook, no timer) |
| Web page | **Real pictures, same score card**: the "What the app does" section on the Mac and Windows pages now shows the same two real, unedited screenshots (effects and controls on Windows; skin view on a Mac) in place of drawn demo and blurred shots (demo or blurred pictures: Mac page 3 → 0, Windows page 2 → 0). The score cards use the same three rows on both pages and say which suite they count: Mac suite (`make test`) 10 checks, Windows suite (`test.ps1`) 9 checks. Measured numbers changed: 0. Page only: app code changed: 0 lines |
| Web page | **Website refresh**: HD logo and an **All features** link in the top menu, a green *Want your own driver? Reach out* line, the same sections on the Mac and Windows pages (in real life, app, kiyoctl, FAQ), a plain versions line (Mac · Windows · iOS coming soon) and a small easter egg for Razer. Page only: app code changed: 0 lines |
| Plan | **GAMER setting (plan, now built in 0.6.3)**: one switch that lowers your other background apps while a game runs and restores them when it ends; never touches system or security apps (VISION Guardian, Defender) or Kiyo itself (KiyoctlWatch included); budget under 0.3% of one core and 2 MB; ships only if a measured run gains 3% or more FPS. See [GAMER-PLAN](docs/GAMER-PLAN.md). The full Gamer and Dev profiles belong to the FrostPRO 6000 cooler driver |
| Studio 0.6.2 | **Same look as the Mac (Mac PR #54)**: a red LIVE pill and resolution, FPS, faces and GESTURE badges on the video; pins across the top of the video and effect chips along its bottom edge; a KIYO PRO CAMERA: ON/OFF chip with ARRANGE, INSTALL, REMOVE and UNINSTALL ALL in the header; COACH lists every step (done, current, to do) and the voice switch is now **Talk**. Video box at 2560x1334: 1830x1028 to 1935x1086 (+11.7% area); the 84 px strip under the video is gone; UNINSTALL ALL: 2 clicks to 1 |
| Studio 0.6.1 | **Pin any feature (Mac parity)**: right-click any switch (Mirror, Follow me, Eye contact, Detection, Skin metrics, the 8 gestures, Screen coach, Talk) or background tile > **Pin to screen**. Pinnable: 5 switches to 17 switches + 4 backgrounds. The quick-switch chips and the pins row are now one row that starts with a pin badge; hover it for how to pin, turn on, turn off and unpin. Turn on a gesture or Eye contact from the preview: 3 clicks (tab, sub-tab, switch) to 1 (its chip). Pin a gesture or background: not possible to 2 clicks (right-click, Pin to screen). Rows under the picture with no effect on: 2 to 1. The old quick switches (Mirror, Eye contact, Follow me, Blur, Screen coach) are default pins, added once (`PinsSeeded=1`), your pins kept, up to 10 |
| Studio 0.6.0 | **Tray clicks and favorites**: one click on the tray icon opens a mini popup (live preview, your favorites, OPEN STUDIO); a double-click opens Studio; a right-click shows only your favorites; Shift+right-click shows every option. Right-click a switch or tab in Studio to pin it; ARRANGE reorders the chips, X removes one. Pins live in the settings file (`%USERPROFILE%\.kiyo-studio`, key `Pins`). Flipping a favorite from the tray takes 2 clicks (was about 4: open Studio, find the tab, click, close). The APP tab lists each installed part with UPDATE / REMOVE / UNINSTALL, plus UNINSTALL ALL (asks first) |
| Studio 0.5.0 | **The Mac's video effects on Windows**: background blur, picture and scenes (studio, grid, sunset, office; aurora, flow, bokeh, pulse), eye contact, skins (dog, cat, bunny, shades, crown, with ears, cute eyes, tears on a pout), gestures (hearts, thumbs, peace, rock, wave, clap, confetti, with particles and shake), try-on looks, skin metrics and the CHECK tab. They run on five MediaPipe models (Apache-2.0) that `tools\fetch-models.ps1` downloads and hash-checks on your PC; Windows ML runs them. The effects take 6-8 ms a frame at 1080p on the MSI. LOOK AGE came later (see Unreleased) |
| Unreleased | **Anti-glare from the Mac**: blob glare mask (bright text still counts), median-of-6 sharpness, autofocus that lands step by step and refuses a flat picture, `preset screen` at 1.5 ms with `save` / `fresh`, and Studio's Screen Focus Memory buttons |
| 0.6.0 / Studio 0.4.0 | **Every portable Mac feature (48 of 48)**: `razer`, `guard`, `privacy`, `allow`, `verify`; Studio gets TEST, COMPARE, DEVICE, a USB 2 warning, zoom spots, .cube LUTs, follow me and a face-aimed studio light, COACH, camera off (Ctrl+Alt+K), Guard, camera access and a tab layout editor. All effects on now run at 29 fps at 1080p (was 8-9). The ML effects that need a model are listed in [PARITY](docs/PARITY.md#video-effects) |
| 0.5.0 / Studio 0.2.0 | **Closer to the Mac**: `kiyoctl info`, `models`, `fov`, `pantilt`, `zoom-preset`, `autoexpose`, `autowb`; Studio gets sharpen, lighting looks, frames, nudge, Fast/Best quality, a tray icon and menu, backups with RESTORE, a real update check and `kiyostudio://` links. Tested live on the MSI with a Razer Kiyo |
| Studio 0.1.0 | **Kiyo Studio window** (`kiyo-studio.exe`): the Mac Studio window on Windows, with live preview, controls, presets, straight, autofocus, profiles and the terms screen. Terms version 2 covers it |
| 0.4.1 | **Glare-aware autofocus**: `kiyo-sharp` leaves out blown-out spots (lamps, windows, a ring light's reflection) and the 2 pixels around them, so autofocus and `straight` lock on your subject, not the glare. On a drawn scene with glare, the old score peaked on the glare; the new one peaks on the subject, 55x above the glare stop (`test_sharp.exe`, in CI). Live on the MSI with the ring light on: 2 of 3 landings, the same as before (no regression) |
| 0.4.0 | First Windows version: `list`, `show`, `get`, `set`, `focus`, `straight`, `autofocus`, `preset`, `save`, `load`, `watch`; signed release zip with SLSA provenance; parsers fuzzed |

Full details: [CHANGELOG.md](CHANGELOG.md).

## FAQ: Razer Kiyo on Windows

**Do I need Razer Synapse?**
No. kiyoctl talks to the camera through Windows' own camera APIs (DirectShow). Synapse is not needed.

**Does the Razer Kiyo need a driver on Windows?**
No. The Kiyo is a standard USB (UVC) webcam and Windows' own camera driver runs it. kiyoctl adds the settings, not a driver.

**Why is my Razer Kiyo blurry?**
Auto focus hunts, and the Kiyo's floating lens can sit crooked so one side is soft. Run `kiyoctl straight`
(seats the lens straight at focus 197 and checks a 3x3 sharpness grid) or `kiyoctl autofocus` (finds the
sharpest focus and locks it). See [Straight focus](#straight-focus-kiyo).

**How do I turn off auto focus or auto exposure?**
`kiyoctl focus 197` turns auto focus off and sets the focus. `kiyoctl set auto-exposure-mode 1` turns auto
exposure off. `kiyoctl save` keeps your settings, and `kiyoctl watch` puts them back after a replug.

**Razer Kiyo not detected?**
Run `kiyoctl list`. See [Troubleshooting](#troubleshooting).

**Does it work with other webcams?**
Most USB (UVC) webcams, yes. Measured: the Razer Kiyo (`1532:0e03`) and a laptop's built-in HD Camera (`5986:2127`). See [Tested](#tested).

**Can I get the effects and the virtual camera on Windows?**
Yes, opt-in, on Windows 11: install the "Kiyo Studio" camera once as an administrator (see [Virtual camera](#virtual-camera-opt-in)).
On a Mac it is Kiyo Studio's Kiyo Pro camera.

**Is it safe?**
Open source (MIT), no admin rights, no network, no data collected, never touches firmware. The one exception is the
opt-in virtual camera: you install it yourself, once, as an administrator.

## Install

Read [TERMS.md](TERMS.md) first: it says what kiyoctl does and does not do (no selling, no data
collected, never goes online), that it comes with no warranty, and how to remove everything.

You need the Visual Studio C++ build tools (the free Build Tools for Visual Studio, "Desktop development with C++").

```bat
git clone https://github.com/maumoya/Kiyo-Studio-WIN
cd Kiyo-Studio-WIN
build.cmd          :: makes kiyoctl.exe, kiyo-sharp.exe, kiyo-studio.exe and kiyo-vcam.dll (warnings are errors)
powershell -ExecutionPolicy Bypass -File tools\fetch-models.ps1   :: optional: the models for the video effects
```

The video effects (blur, scenes, eye contact, skins, gestures, looks, CHECK) need five MediaPipe models. They are not
in this repository: `tools\fetch-models.ps1` downloads them once into a `models` folder next to `kiyo-studio.exe`,
checks each file against a fixed SHA-256 and converts it with `tools\onnxfix.exe`. This is the only step that goes
online, and only when you run it. Without the models, everything else works and the effects say they need them.
Credits and license: [NOTICE](NOTICE).

`build.cmd` finds the build tools itself (vswhere), so a normal Command Prompt works. Put the folder on your
`PATH`, or run `.\kiyoctl.exe` from it. Double-click `kiyo-studio.exe` for the window app; it shows the terms
first. No installer and no admin rights.

Release zips (`kiyoctl-vX.Y.Z-windows.zip`) are built in CI from a version tag and come with a signed SLSA
provenance file (`.intoto.jsonl`); check a zip before you use it with
`gh attestation verify kiyoctl-vX.Y.Z-windows.zip -R maumoya/Kiyo-Studio-WIN`.

### Uninstall everything

- Delete the folder with `kiyoctl.exe`, `kiyo-sharp.exe` and `kiyo-studio.exe` (and take it off your `PATH` if you added it).
- Delete `%USERPROFILE%\.kiyoctl` (your saved settings). That is the only file kiyoctl writes.
- Delete any `%USERPROFILE%\.kiyoctl-<name>` profiles made in Kiyo Studio and `%USERPROFILE%\.kiyo-studio` (its window settings: terms accepted, mirror, camera, profile).
- Delete the `models` folder next to `kiyo-studio.exe`, if you fetched the models.
- Stop a running `kiyoctl watch` with Ctrl-C first.
- Installed the virtual camera? Run `uninstall-vcam.ps1` (or UNINSTALL VIRTUAL CAMERA in Kiyo Studio's APP tab) first.
- Or use UNINSTALL ALL in Kiyo Studio's APP tab: it asks first, then turns off start with Windows, removes the `kiyostudio://` link and the virtual camera, and opens the folder for you to delete.

kiyoctl and Kiyo Studio write no registry keys, no services and no scheduled tasks. Only the opt-in virtual camera
writes to the registry, and only when you install it (below).

## Virtual camera (opt-in)

Lets Teams, Zoom, the Camera app or a browser use Kiyo Studio's preview, with its picture effects (exposure, warmth,
tint, vibrance, sharpen, lighting), as a camera called **Kiyo Studio**. It is off until you install it, and it needs
Windows 11 (build 22000 or newer), because it uses the Windows virtual camera API (`MFCreateVirtualCamera`).

**Install** (you run it; Windows shows its own administrator prompt, nothing elevates silently):

- In Kiyo Studio: APP tab > Virtual camera > INSTALL VIRTUAL CAMERA, then OK, then yes on the Windows prompt. Or
- In PowerShell, in the folder with the files: `powershell -ExecutionPolicy Bypass -File .\install-vcam.ps1`

**What it registers**, and nothing else:

| What | Where |
|---|---|
| The DLL | `C:\Program Files\Kiyo Studio\kiyo-vcam.dll` (copied there, so only an administrator can replace the code the Windows camera service loads) |
| One COM class | `HKLM\Software\Classes\CLSID\{2741267A-11E1-4FA7-B31F-B5333B6AB84D}` with `InprocServer32` = that path, `ThreadingModel` = `Both` |
| One camera for all users | "Kiyo Studio" through `MFCreateVirtualCamera` (Windows lists it as "Kiyo Studio Windows Virtual Camera") |

`install-vcam.ps1` copies the DLL and runs `regsvr32 /s` on it; the DLL's `DllRegisterServer` writes the key and
adds the camera. No service, no scheduled task, no driver, nothing that starts with Windows.

**Use:** keep Kiyo Studio open (the window or the tray) and pick "Kiyo Studio" as the camera in your app. Studio only
sends frames while an app is using the camera (the APP tab then says "in use"). With Studio closed, the camera
shows a card that says "Open Kiyo Studio to send your camera here". The camera picture is 1280x720 at 30 fps, not
mirrored (the person on the other side sees you the right way round), with the picture effects but without frames
or nudge.

**Uninstall:** APP tab > UNINSTALL VIRTUAL CAMERA, or `powershell -ExecutionPolicy Bypass -File .\uninstall-vcam.ps1`.
It runs `regsvr32 /u` (removes the camera and the key) and deletes the DLL and its folder. If an app still has the
camera open, the DLL can stay in use: restart Windows, then delete `C:\Program Files\Kiyo Studio`.

Tested without admin with `test_vcam.exe kiyo-vcam.dll`: it loads the DLL in its own process (no install) and checks
the camera source (start, 1280x720 NV12 frames, 29.5 fps measured on the MSI, the card, a fed frame, stop). With
`--studio` it also checks that a running Kiyo Studio feeds it.

## Use

```bat
kiyoctl list                       :: cameras that are plugged in
kiyoctl show                       :: every control: value, range, default
kiyoctl set brightness 140
kiyoctl get zoom-abs
kiyoctl focus 196                  :: manual focus that lands exactly
kiyoctl straight                   :: seat the Kiyo lens straight (kick to 232, set 197, check, retry)
kiyoctl straight --check           :: only say whether the lens sits straight
kiyoctl focus auto                 :: hand focus back to the camera
kiyoctl autofocus                  :: find the sharpest focus and lock it
kiyoctl preset screen              :: steady picture for filming a monitor
kiyoctl preset default             :: factory values
kiyoctl save                       :: write the current settings to %USERPROFILE%\.kiyoctl
kiyoctl load                       :: put them back
kiyoctl watch                      :: stay running; reload them whenever the camera is plugged in
kiyoctl -d 046d:085c show          :: pick another camera by vendor:product
```

`kiyoctl show --json` prints the same data for scripts. Every Mac command runs on Windows too; see
[docs/PARITY.md](docs/PARITY.md). `privacy` and `allow` need the opt-in virtual camera, and `razer` needs a Kiyo Pro
or Pro Ultra.

### Keep settings after a replug

The camera forgets everything when it loses power. Save once, then leave the watcher running:

```bat
kiyoctl save
kiyoctl watch
```

The watcher applies your settings when it starts and again every time the camera is plugged in (measured:
24.6 s after a replug). Starting it at login is not built in yet; it does not need admin rights.

## Guard: who used your camera

Not on Windows yet. `kiyoctl guard`, the kill switch (`privacy`) and the app allow-list (`allow`) are Mac
features today. Windows' own record is Settings > Privacy & security > Camera, which lists the apps that used the camera recently.

## The Kiyo focus motor

Measured on a Kiyo (USB `1532:0e03`), on a Mac first and the same on Windows:

1. **The motor keeps no absolute position.** The number you set is a drive level, not a place.
2. **There is a cliff just below the sharp point.** Two steps under the sharpest value the picture goes soft,
   and stepping back up does not bring it back.
3. **Auto focus can leave it stuck soft** for the same reason.

What works every time: drive the lens to the bottom of its range, then to the top, then walk **down** to the
value you want. `kiyoctl focus N`, `kiyoctl load` and `kiyoctl autofocus` all do this. On Windows it takes
about 13 s (Mac: 7.8 s); that is the move, not a failure.

## Straight focus (Kiyo)

Between focus values of about 178 and 195 the Kiyo lens is half lifted and can tilt, so one side of the
picture goes soft. From 196 up it floats straight.

`kiyoctl straight` kicks the focus to 232, sets 197 and measures sharpness in a 3x3 grid. If the grid is even,
197 goes into `%USERPROFILE%\.kiyoctl`; if not, it tries again, up to 6 times.

```bat
kiyoctl straight                                  :: seat and check, up to 6 tries
kiyoctl straight --check                          :: report only: exit 0 straight, 1 crooked, 3 unknown
kiyoctl straight --roi 0.20,0.17,0.79,0.78        :: judge only that part of the picture (fractions)
kiyoctl straight --hold 120                       :: then watch for 120 s without touching the lens
```

The grid needs edges to judge: aim the camera at something detailed, such as a screen full of text. A blank
ceiling or a bright window in a corner reads as soft and makes `straight` fail (measured, see Results).
`kiyoctl focus 178` to `195` is refused on the Kiyo unless you add `--force`.

## Autofocus that locks

`kiyoctl autofocus` sweeps the focus range in a coarse pass, then a fine pass around the best stop, then comes
down one motor step at a time and stays on the first stop within 10% of the fine peak (the lens has play, so a
homed jump to the best number often missed), and locks it (auto focus off). A flat picture (screen off, covered,
too dark) is refused instead of guessed. Live on the MSI: landed at 91% of the peak in 69 s. It measures sharpness with
`kiyo-sharp.exe`, which grabs a few frames through Media Foundation. Frames stay in memory; nothing is saved or sent.
Glare is left out of the score: blown-out blobs (a square that is 90% luma 235 or more) and a rim around them,
because their rim stays sharp at every focus and used to pull autofocus onto the glare. Thin bright text (a BIOS
screen) is not glare and still counts. Each reading is the median of 6 frames after 6 settle frames: 5 repeat
reads on the MSI spread 0.6% (was 915 to 1362, a 33% spread). If glare fills nearly the whole picture, every point counts again.
Or pass your own command that prints one number (bigger = sharper): `kiyoctl autofocus --score "my-sharpness.exe"`.

## Filming a screen

Auto exposure turns bright text on a screen into a glow. `kiyoctl preset screen` switches to a short manual
exposure (1.5 ms; 0.3 and 0.6 ms gave a black frame) and turns auto focus off. Then run `kiyoctl autofocus`
once and `kiyoctl preset screen save`: later, `kiyoctl preset screen` puts that focus and exposure back in about
2 s (`fresh` ignores the saved file). Studio has the same as SAVE / LOAD SCREEN FOCUS in EFFECTS > PRESETS. Turn the ring light off (a physical dial;
software cannot switch it): with its glare, autofocus passed 1 of 2; after `preset screen` without glare, 2 of 2.

## Troubleshooting

| Problem | Fix |
|---|---|
| `no camera found` | `kiyoctl list`. Plug the Kiyo straight into a USB port (no hub); pick a camera with `-d vid:pid`. |
| `test.ps1 cannot be loaded because running scripts is disabled` | Run it as `powershell -ExecutionPolicy Bypass -File test.ps1` (this run only; no system change). |
| `kiyo-sharp` cannot open the camera, error `0xC00D7167` (MF_E_REBOOT_REQUIRED) | Windows' camera service is stuck. Replug the Kiyo, or restart the Windows Camera Frame Server service (`Restart-Service FrameServer -Force` in an admin PowerShell). Controls still work meanwhile. |
| `kiyo-sharp` gets no picture | Settings > Privacy & security > Camera: allow desktop apps to use the camera. |
| `straight` fails with one zone at about 5 | That corner has no texture (ceiling, window). Aim at a detailed scene, or use `--roi`. |
| A value will not change | Its auto mode is on. `kiyoctl set auto-exposure-mode 1`, `kiyoctl set auto-white-balance-temp 0`. `kiyoctl focus N` turns auto focus off for you. |
| Settings gone after replug | `kiyoctl save`, then keep `kiyoctl watch` running. |
| Flicker under room lights | `kiyoctl set power-line-frequency 1` (50 Hz) or `2` (60 Hz). |

## What it cannot do

- **Virtual camera before Windows 11:** it needs build 22000 or newer. On Windows 10, pick the Kiyo itself in calls.
- **LOOK AGE:** a rough guess for fun, less exact than the Mac's (9.75 vs 7.5 years of error; [parity](docs/PARITY.md#video-effects)).
- **Video effects without the models:** blur, scenes, eye contact, skins, gestures, looks and CHECK need the models
  from `tools\fetch-models.ps1` (above).
- **The ring light:** brightness is the physical dial on the camera; there is no USB control for it.
- **Firmware:** kiyoctl never reads or writes firmware.

## How it works

`kiyoctl` finds the camera through DirectShow and reads and sets each control with `IAMCameraControl` and
`IAMVideoProcAmp` (the Windows view of the camera's UVC controls). It asks the camera for each range, so nothing
is hard-coded per model. Auto switches are shown the UVC way, as on the Mac ([mapping](docs/PARITY.md#how-the-controls-map)).
`kiyo-sharp.exe` reads frames with Media Foundation and measures edge strength (whole picture or a 3x3 grid).
`kiyoctl watch` uses Configuration Manager device notifications (`CM_Register_Notification`) to see a replug.
It does not claim the camera, which is why it works beside any video app.

### Tested

| Camera | USB id | Result |
|---|---|---|
| Razer Kiyo | `1532:0e03` | every control, focus move, straight, autofocus, save / load, watcher (replug) |
| Laptop built-in HD Camera | `5986:2127` | list, show, set, save / load: `test.ps1` 6 of 6 (it has no focus motor) |

Tested on Windows 11 Home (build 26300), x64, one laptop. Not run yet on Windows 10, on ARM or with other Kiyo models.

```bat
powershell -ExecutionPolicy Bypass -File test.ps1   :: live test on a plugged-in camera; saves your settings first and puts them back
```

## Results (measured 2026-12-02 to 2026-12-05)

One Razer Kiyo (`1532:0e03`) on Windows 11 Home x64, kiyoctl 0.4.0. Small sample: one camera, one PC.

| What | Result | How it was measured |
|---|---|---|
| Live checks on the Kiyo | 9 of 9 pass (8 of 8 three times with auto focus on) | `test.ps1` with the camera plugged in |
| Focus move lands on the target | 3 of 3, 13.0 s each (Mac: 7.8 s) | `kiyoctl focus 60` from 200, then `kiyoctl get focus-abs` |
| Settings back after a replug | 24.6 s after the replug (12 controls loaded) | `kiyoctl watch`, camera unplugged and plugged back by hand |
| Lens straight | 2 of 2 on a textured screen (6.9 s, 7.1 s); 0 of 4 on a scene with a blank ceiling corner | `kiyoctl straight` |
| Autofocus | 2 of 2 after `preset screen` (67.3 s each, focus 190, landed within 1% of the peak); 1 of 2 with ring-light glare | `kiyoctl autofocus` |
| Built-in HD Camera (`5986:2127`) | 6 of 6 in 18.6 s, 13 controls | `test.ps1`, 2026-12-05 |
| Drivers, kernel drivers or admin rights needed | 0 | in-box Windows libraries only (strmiids, ole32, oleaut32, cfgmgr32, Media Foundation) |

Not measured yet: CPU use, Windows 10, ARM and other Kiyo units. Autofocus gain depends on the scene.

## Security

Found a problem? Report it privately: see [SECURITY.md](SECURITY.md). Changes are in
[CHANGELOG.md](CHANGELOG.md); how to help is in [CONTRIBUTING.md](CONTRIBUTING.md).

## About the author

Hi, I'm **Mauricio Alonso Moya Tapia** ([@maumoya](https://github.com/maumoya)). I built kiyoctl because my
Razer Kiyo was stuck soft and nothing I found handled its focus motor. It started on the Mac; this is the same
tool for Windows.

More of my work: [Kiyo Studio for Mac](https://github.com/maumoya/Kiyo-Studio-MAC),
[skill-forger-e2e](https://github.com/maumoya/skill-forger-e2e) and
[adhd-status](https://github.com/maumoya/adhd-status). Say hi on [LinkedIn](https://www.linkedin.com/in/mba-mmoyat/).

## License

MIT. Copyright (c) 2026 Mauricio Alonso Moya Tapia. See [LICENSE](LICENSE). The video effects' models are Apache-2.0: see [NOTICE](NOTICE).
"Razer" and "Kiyo" are trademarks of Razer Inc., used here only to say which camera this works with.
