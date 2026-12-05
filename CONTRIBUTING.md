# Contributing

Thanks for helping. Kiyo Studio for Windows mirrors [Kiyo Studio for Mac](https://github.com/maumoya/Kiyo-Studio-MAC):
a change to a command should keep the same name, output and exit codes on both ([docs/PARITY.md](docs/PARITY.md)).

## Build and test

```bat
build.cmd                                            :: cl /W4 /WX: warnings are errors
powershell -ExecutionPolicy Bypass -File test.ps1    :: live test on a plugged-in camera; restores your settings after
```

`-ExecutionPolicy Bypass` applies to that one run; Windows blocks unsigned scripts by default.

## Pull requests

- One change per pull request, with a line in [CHANGELOG.md](CHANGELOG.md) under Unreleased.
- Say how you tested it: the camera (USB vendor:product), Windows version, and the `test.ps1` result.
- Give a number for any speed or quality claim (before and after).
- CI (build) and CodeQL must pass.

Security problems: please do not open an issue; see [SECURITY.md](SECURITY.md).
