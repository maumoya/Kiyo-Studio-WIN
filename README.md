# Kiyo Studio for Windows

**Versions available:** [Mac](https://github.com/maumoya/Kiyo-Studio-MAC) · **Windows** (this repo, in development) · iOS (coming soon) · [Website](https://maumoya.github.io/Kiyo-Studio-MAC/)

Camera controls (focus, exposure, white balance, zoom) and on-device effects for Razer Kiyo webcams on Windows,
the Windows version of the original, [Kiyo Studio for Mac](https://github.com/maumoya/Kiyo-Studio-MAC). Every feature and
change ships in both versions.

Status: in development. Phase 1 is here: **kiyoctl** for Windows, the camera's own settings from the command line,
with the same commands, output and saved-settings file as the Mac version. No installer yet: build it yourself.

```bat
build.cmd                 :: needs the Visual Studio C++ build tools; makes kiyoctl.exe and kiyo-sharp.exe
kiyoctl list              :: cameras that are plugged in
kiyoctl show              :: every control: value, range, default
kiyoctl set brightness 60
kiyoctl focus 120         :: manual focus that lands exactly (about 8 s on a Kiyo)
kiyoctl straight          :: Kiyo: seat the floating lens so the whole picture is sharp
kiyoctl autofocus         :: find the sharpest focus by measuring the picture
kiyoctl save              :: to %USERPROFILE%\.kiyoctl (same format as the Mac's ~/.kiyoctl)
kiyoctl watch             :: put the settings back every time the camera is plugged in
```

In-box Windows APIs only (DirectShow camera controls, Media Foundation frames, Configuration Manager
notifications): no driver, no admin rights, no Razer Synapse needed. Works while another app is using the camera.
Changes no firmware. `powershell -File test.ps1` runs the same live test as the Mac's `make test`.

| Version | What you get |
|---|---|
| 0.4.0 (Phase 1) | `kiyoctl` list, show, get, set, focus, autofocus, straight, preset, save, load, watch, matching Mac 0.4.0 ([parity](docs/PARITY.md)) |
| next | Phase 2: the virtual camera for Zoom, Teams and Meet |

Not affiliated with or endorsed by Razer Inc. Razer and Kiyo are trademarks of Razer Inc.

MIT license.
