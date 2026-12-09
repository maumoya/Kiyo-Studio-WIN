# Mac and Windows parity

Every feature ships on both. This table says where each `kiyoctl` command stands on Windows.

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
| razer (Pro / Pro Ultra extras) | yes | not yet | |
| guard, privacy, allow, verify | yes | not yet | privacy and allow need the virtual camera |
| virtual camera for calls | yes | yes, opt-in (unreleased) | Media Foundation virtual camera, Windows 11; the owner installs it as admin |

## Kiyo Studio window

The Mac app's Studio window, screen by screen, on Windows (`kiyo-studio.exe`, Studio 0.1.0). Tested live on the
MSI with a Razer Kiyo, 2026-12-05.

| Screen | Mac | Windows | Notes |
|---|---|---|---|
| Main layout: top bar, preview with HUD, MIRROR, 380 px sidebar, status line | yes | yes | same colours, cut corners and grid |
| Terms screen (OK, ACCEPT / QUIT) | yes | yes | TERMS.md built into the exe |
| EFFECTS > RAZER KIYO: ring light card, auto switches, sliders | yes | yes | LOCK EXPOSURE and LOCK WHITE BALANCE shown off: need autoexpose and autowb |
| EFFECTS > PRESETS: zoom 1.0-1.4x, STRAIGHT LENS, AUTOFOCUS, SCREEN, CAMERA DEFAULTS | yes | yes | preview pauses while straight or autofocus runs |
| CAMERA > CAMERAS: pick the camera to control | yes | yes | |
| CAMERA > CAPABILITIES | yes | yes | from `kiyoctl show --json` |
| Profile bar: PROFILE menu, UNSAVED, SAVE, REVERT, RESET | yes | yes | profiles are `%USERPROFILE%\.kiyoctl-<name>` |
| APP: use in calls, updates, profiles folder, terms, versions | yes | yes | CHECK FOR UPDATES asks GitHub (WinHTTP); daily check can be turned off |
| APP: last 3 backups with RESTORE, TEST IN BROWSER | yes | yes (Studio 0.2.0) | 20 backups kept |
| EFFECTS: exposure, warmth, tint, vibrance, sharpen, lighting, frames, nudge, Fast/Best | yes | yes (Studio 0.2.0) | in the virtual camera too (not frames or nudge) |
| Tray icon and menu, show-in-tray setting, kiyostudio:// links | yes | yes (Studio 0.2.0) | |
| Blur, backgrounds, follow me, eye contact, masks, gestures, try-on, analysis | yes | not yet | need on-device ML |
| Video effects and the virtual camera | yes | yes, opt-in (unreleased) | install-vcam.ps1 / uninstall-vcam.ps1 |

Full feature audit against the Mac list: 33 of 48 portable features on Windows (was 32), with the opt-in virtual
camera. ML effects are Phase 2.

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
