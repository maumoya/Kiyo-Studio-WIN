# Mac and Windows parity

Every feature ships on both. This page says where each feature stands on Windows.

**Score: 48 of 48 portable features (was 33), 5 of 5 virtual camera features, 1 of 9 ML features.** Tested live on
the MSI with a Razer Kiyo, 2026-12-06. Two rows are built but could not be fully tested live (marked below).

## kiyoctl commands

| Command | Mac | Windows | Windows API |
|---|---|---|---|
| list, show [--json], get, set | yes | yes (0.4.0) | DirectShow IAMCameraControl, IAMVideoProcAmp |
| focus n / auto | yes | yes (0.4.0) | same move: home low, top, step down by 8 |
| autofocus [--score cmd] | yes | yes (0.4.0) | kiyo-sharp.exe, Media Foundation |
| straight [--check --hold --roi --min --profile --force] | yes | yes (0.4.0) | kiyo-sharp.exe --grid |
| preset screen / default | yes | yes (0.4.0) | |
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
| EFFECTS > PRESETS: zoom 1.0-1.4x, zoom spots 1-5, STRAIGHT LENS, AUTOFOCUS, SCREEN, DEFAULTS | yes | yes (zoom spots: Studio 0.4.0) | |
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

## ML effects that are not on Windows, and why

The Mac app gets these from Apple's Vision framework (person segmentation, face landmarks, hand pose, body pose).
Windows has no matching built-in API. Windows has `FaceDetector`, which finds face boxes only, and Studio uses it
for follow me and the studio light. Windows Studio Effects does blur and eye contact on some Copilot+ PCs, but only
inside the camera driver: an app cannot call it. So each of these needs a model file (for example a segmentation
or face-mesh ONNX run through DirectML), and a new model goes through VISION's admission review first. None has
been admitted, so none is shipped. Nothing here is skipped silently.

| Feature | What it needs on Windows | Status |
|---|---|---|
| Background blur / replace | person segmentation model | not built: needs an admitted model |
| Scenes | person segmentation model | not built: needs an admitted model |
| Eye contact | face landmark model plus an eye warp | not built: needs an admitted model |
| Masks | face landmark model | not built: needs an admitted model |
| Gestures | hand pose model | not built: needs an admitted model |
| Try-on | face landmark model | not built: needs an admitted model |
| Analysis | face landmark and expression models | not built: needs an admitted model |
| CHECK tab | face landmark and pose models | not built: needs an admitted model |

## Speed with effects on

1080p, live on the MSI with the Kiyo. Rows of the picture now run in bands on up to 8 cores, and the LUT uses
tetrahedral interpolation (4 lookups instead of 8, in float).

| Setting | Before | After |
|---|---|---|
| No effects | 31 fps | 31 fps |
| LUT only | 24 fps | 31 fps |
| All on: follow me, LUT, studio light | 8-9 fps | 29 fps |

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
