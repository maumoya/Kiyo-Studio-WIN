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
| pantilt, fov, zoom-preset, razer, info, models | yes | not yet | |
| autoexpose, autowb, guard, privacy, allow, verify | yes | not yet | |
| virtual camera for calls | yes | Phase 2 | Media Foundation virtual camera |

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
| APP: use in calls, updates, profiles folder, terms, versions | yes | yes | CHECK FOR UPDATES only opens the releases page |
| Video effects and the virtual camera | yes | Phase 2 | |

8 of 9 Studio screens match on Windows; the 9th (effects and virtual camera) is Phase 2.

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
