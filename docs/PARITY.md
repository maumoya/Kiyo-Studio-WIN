# Mac and Windows parity

Every feature ships on both. This page says where each feature stands on Windows.

**Score: 48 of 48 portable features, 5 of 5 virtual camera features, 11 of 11 video effects (was 10 of 11; LOOK AGE added with no new model file), 6 of 6 anti-glare features from Mac 874b994 (was 0 of 6).** Tested live on
the MSI with a Razer Kiyo, 2026-12-06. Two rows are built but could not be fully tested live (marked below).

## kiyoctl commands

| Command | Mac | Windows | Windows API |
|---|---|---|---|
| list, show [--json], get, set | yes | yes (0.4.0) | DirectShow IAMCameraControl, IAMVideoProcAmp |
| focus n / auto | yes | yes (0.4.0) | same move: home low, top, step down by 8 |
| autofocus [--score cmd]: step-by-step landing, flat-picture refusal | yes | yes (0.4.0; landing: Unreleased) | kiyo-sharp.exe, Media Foundation |
| straight [--check --hold --roi --min --profile --force] | yes | yes (0.4.0) | kiyo-sharp.exe --grid |
| preset screen / default | yes | yes (0.4.0) | |
| preset screen at 1.5 ms, save / fresh (Screen Focus Memory) | yes | yes (Unreleased) | %USERPROFILE%\\.kiyoctl-screen |
| glare blob mask, median-of-6 sharpness | yes | yes (Unreleased) | sharp.h, test_sharp.exe in CI |
| save, load | yes | yes (0.4.0) | %USERPROFILE%\.kiyoctl, same format |
| watch | yes (IOKit) | yes (0.4.0) | CM_Register_Notification |
| info, models | yes | yes (0.5.0) | USB id from the device path |
| pantilt, fov, zoom-preset 1-5 | yes | yes (0.5.0) | CameraControl Pan, Tilt, Zoom; same profile keys |
| autoexpose, autowb | yes | yes (0.5.0) | one-shot: auto, settle, lock |
| razer (Pro / Pro Ultra extras, save-to-camera, --bytes) | yes | yes (0.6.0), built, not tested live | Razer extension unit through IKsControl. Needs a Kiyo Pro or Pro Ultra; the plain Kiyo on the MSI has no such unit, so the command says so and stops |
| guard on/off, log, --notify | yes | yes (0.6.0) | reads the CapabilityAccessManager consent store once a second (which app has the camera) |
| guard verify, log, selftest, per-app profile | yes | yes (0.6.0) | profile hook `%USERPROFILE%\.kiyoctl.d\<app>` |
| privacy on/off/toggle/status, allow | yes | yes (0.6.0) | through the virtual camera: sends the "Camera off" picture |
| verify (SHA256SUMS) | yes | yes (0.6.0) | BCrypt SHA-256; release.yml now publishes SHA256SUMS |
| virtual camera for calls | yes | yes, opt-in | Media Foundation virtual camera, Windows 11; the owner installs it as admin |

## Kiyo Studio window

The Mac app's Studio window, screen by screen, on Windows (`kiyo-studio.exe`, Studio 0.4.0).

| Screen | Mac | Windows | Notes |
|---|---|---|---|
| Main layout: top bar, preview with HUD, MIRROR, 380 px sidebar, status line | yes | yes | same colours, cut corners and grid |
| Terms screen (OK, ACCEPT / QUIT) | yes | yes | TERMS.md built into the exe |
| EFFECTS > RAZER KIYO: ring light card, auto switches, sliders, LOCK EXPOSURE / WHITE BALANCE | yes | yes | |
| EFFECTS > PRESETS: zoom 1.0-1.4x, zoom spots 1-5, STRAIGHT LENS, AUTOFOCUS, SCREEN, DEFAULTS, SAVE / LOAD SCREEN FOCUS | yes | yes (zoom spots: Studio 0.4.0) | |
| EFFECTS: exposure, warmth, tint, vibrance, sharpen, lighting, frames, nudge, Fast/Best | yes | yes (Studio 0.2.0) | in the virtual camera too (not frames or nudge) |
| EFFECTS: .cube LUT | yes | yes (Studio 0.4.0) | any 3D .cube, size 2 to 65, tetrahedral interpolation |
| EFFECTS: studio light aimed at the face | yes | yes (Studio 0.4.0) | Windows FaceDetector |
| CAMERA > CAMERAS, CAPABILITIES | yes | yes | |
| CAMERA > TEST: fps, dropped, format, bitrate, noise, score | yes | yes (Studio 0.4.0) | live: 69/100, 20 fps in a dark room |
| CAMERA > COMPARE: 5 s on each camera | yes | yes (Studio 0.4.0) | live: found 2 cameras |
| CAMERA > DEVICE: firmware, USB, driver | yes | yes (Studio 0.4.0) | SetupAPI, cfgmgr32, USB hub IOCTL |
| USB 2 warning | yes | yes (Studio 0.4.0) | USB hub IOCTL connection speed |
| YUY2 retry for broken MJPEG | yes | yes (Studio 0.4.0), built, broken path not tested live | if the RGB output or the first frame fails on MJPEG, Studio reopens on the largest YUY2 mode. The MSI's Kiyo sends good MJPEG, so only the normal path (1080p, 31 fps) ran live |
| COACH tab: BIOS, MAC, WINDOWS, INSTALLER steps | yes | yes (Studio 0.4.0) | Windows OcrEngine reads the filmed screen; SAPI says each step |
| Profile bar: PROFILE menu, UNSAVED, SAVE, REVERT, RESET | yes | yes | profiles are `%USERPROFILE%\.kiyoctl-<name>` |
| APP: use in calls, updates, profiles folder, terms, versions | yes | yes | |
| APP: last 3 backups with RESTORE, TEST IN BROWSER | yes | yes (Studio 0.2.0) | 20 backups kept |
| APP: camera scan / camera access list | yes | yes (Studio 0.4.0) | runs `kiyoctl allow list`: which apps used the camera, and when |
| APP: Guard (Stealth) switch, VERIFY FILES | yes | yes (Studio 0.4.0) | runs `kiyoctl guard` and `kiyoctl verify` |
| Camera off quick switch and hotkey | yes | yes (Studio 0.4.0) | tray, Ctrl+Alt+K and `kiyoctl privacy` |
| Layout editor: tab order, hide, start tab | yes | yes (Studio 0.4.0) | UP, DOWN, HIDE, START |
| Tray icon and menu, show-in-tray setting, kiyostudio:// links | yes | yes (Studio 0.2.0) | |
| Video effects and the virtual camera | yes | yes, opt-in | install-vcam.ps1 / uninstall-vcam.ps1; shows Studio's last good frame, then a card, when Studio stops |
| Follow me | yes | yes (Studio 0.4.0) | Windows FaceDetector; crops and pans to the face |

## Video effects

The Mac app gets these from Apple's Vision framework. Windows has no matching built-in API, so Kiyo Studio 0.5.0
runs five MediaPipe models (face detector, face mesh, hand detector, hand landmarks, selfie segmentation; Apache-2.0,
see [NOTICE](../NOTICE)) on the in-box Windows ML runtime. They passed VISION's admission review, are not in the repo
and are fetched and hash-checked by `tools\fetch-models.ps1`; Studio loads a model only when its hash matches. The
effects engine is ported from the Mac's Effects.swift and Looks.swift and draws into the frame, so the preview and
the virtual camera both get it. Tested live on the MSI with the Kiyo, 2026-12-06.

| Feature | Mac | Windows | Notes |
|---|---|---|---|
| Background blur, replace with a picture | yes | yes (Studio 0.5.0) | selfie segmentation; blur strength 4-40 |
| Scenes, fixed: studio, grid, sunset, office | yes | yes (Studio 0.5.0) | |
| Scenes, dynamic: aurora, flow, bokeh, pulse | yes | yes (Studio 0.5.0) | animated |
| Eye contact (beta) | yes | yes (Studio 0.5.0) | face mesh plus an eye warp, strength 0-1 |
| Skins: dog, cat, bunny, shades, crown; ears, cute eyes | yes | yes (Studio 0.5.0) | face mesh |
| Tears on a pout | yes | yes (Studio 0.5.0) | face mesh |
| Gestures: hearts, thumbs, peace, rock; motions wave, clap, confetti; particles and shake | yes | yes (Studio 0.5.0) | hand landmarks |
| Try-on looks: characters, tones, hair and colour, outfits, skin views | yes | yes (Studio 0.5.0) | face mesh and person mask |
| Skin metrics (texture, lines, redness; cosmetic, never a diagnosis) | yes | yes (Studio 0.5.0) | |
| CHECK tab | yes | yes (Studio 0.5.0) | self-test: pulse and texture math pass; window grab 13.7 ms a frame |
| LOOK AGE | yes | yes | no new model: a ridge read-out on the face mesh points plus face-crop texture, fitted on FairFace train (78,392 faces). FairFace val error: Win 9.75 years (adults 20+: 9.10), Mac 7.5 years (7.20); a constant guess is 12.77. Built and checked in `test_fx`; numbers from `extras/age-bench` |

## Speed with effects on

1080p, live on the MSI with the Kiyo. Rows of the picture run in bands on up to 8 cores, and the LUT uses
tetrahedral interpolation (4 lookups instead of 8, in float).

| Setting | Before | After |
|---|---|---|
| No effects | 31 fps | 31 fps |
| LUT only | 24 fps | 31 fps |
| All on: follow me, LUT, studio light | 8-9 fps | 29 fps |

The video effects run the models on their own thread, so a slow model pass never holds a frame back; the engine's
drawing runs on a pool of worker threads that start once (Studio 0.5.0; it was 9 thread starts a frame). Engine time
a frame at 1080p, from Studio's opt-in perf log (`KIYO_PERF=1`), 2026-12-06:

| Setting | Engine ms a frame, before the pool | After | Camera fps in daylight, before and after |
|---|---|---|---|
| Effects off | 0 | 0 | 30 and 30 |
| Background blur | 12 | 7-8 | about 22 and about 21 |
| All on: aurora, eye contact, crown, every gesture, skin metrics | 4-20 | 9-11 (a person in view) | about 18 and about 18 |
| Crown, follow me, every gesture (the README shot) | n/a | 0-11 | 20-31 |

The pool made the engine faster, but the camera fps did not go up. A timing log on the capture thread found the cause:
it waited about 27 ms a frame for the frame lock, because the preview paint scaled the 1080p frame while holding it.
The paint now copies the frame (about 1 ms) and draws outside the lock, and the wait went to 0 ms:

| Setting | Camera fps in daylight, before | After the lock fix | Blur mask updates a second, before / after |
|---|---|---|---|
| Effects off | 30 | 30 | n/a |
| Background blur | about 22 | 30 | 11 / 28 |
| All on | about 18 | 28-30 | n/a |

The blur edge lagged behind movement because the mask came only 11 times a second (a 50 ms sleep plus a 66 ms gate).
The model thread now wakes on each new frame, so the mask comes 28 times a second.
The earlier 15 fps numbers were a dark room at dawn, where the camera itself sends 15 fps.

Model pass: 12 ms for the mask alone, 40-65 ms for face, hands and mask together (about 20 updates a second before the fix; 25-33 ms with all on after, so every frame).

## How the controls map

UVC keeps auto switches as separate controls; DirectShow keeps them as a flag on the value. kiyoctl shows them
the UVC way on both, so a profile saved on a Mac loads on Windows and back.

| kiyoctl control | DirectShow |
|---|---|
| auto-exposure-mode | Exposure, Auto flag: 8 auto, 1 manual |
| exposure-time-abs | Exposure value, log2 seconds, shown in 0.1 ms like UVC |
| auto-focus, focus-abs | Focus, Auto flag and value |
| auto-white-balance-temp, white-balance-temp | WhiteBalance, Auto flag and value |
| zoom-abs | Zoom |
| brightness, contrast, hue, saturation, sharpness, gamma, gain, backlight-compensation | VideoProcAmp of the same name |
| power-line-frequency, auto-exposure-priority | KS property ids 13 and 19 |

Setting a value while its auto switch is on is refused, as a UVC camera does (DirectShow would turn auto off).
