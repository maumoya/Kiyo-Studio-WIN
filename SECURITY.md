# Security policy

## Reporting a vulnerability

If you find a problem, for example a way to make `kiyoctl` write outside `%USERPROFILE%\.kiyoctl`, run something
it should not, or send a request that could harm a camera, report it privately through GitHub's
[private vulnerability reporting](https://github.com/maumoya/Kiyo-Studio-WIN/security/advisories/new).
You will get an answer within 7 days.

## Supported versions

Only the latest version on `main` is supported.

## What this tool does and does not do

- It sets a camera's standard controls through DirectShow (`IAMCameraControl`, `IAMVideoProcAmp`). It never
  reads or writes firmware.
- It installs no driver, no service, no scheduled task and no registry key, and needs no admin rights to run.
- It makes no network connection. `kiyo-sharp.exe` reads camera frames through Media Foundation in memory
  only; nothing is saved or sent.
- It writes one file: `%USERPROFILE%\.kiyoctl` (your saved settings, plain `name=value` lines).
- `kiyoctl watch` only listens for camera plug-in events (`CM_Register_Notification`) and then loads that file.
- Guard, the kill switch and the app allow-list are not in the Windows version yet ([docs/PARITY.md](docs/PARITY.md)).

## How releases are made

Releases are built by GitHub Actions from a version tag (`.github/workflows/release.yml`) and come with a
signed SLSA provenance file. Every action is pinned to a full commit SHA; Dependabot keeps them current.
CodeQL scans the C++ source and the workflows on every pull request, ClusterFuzzLite fuzzes the text parsers
(`parse.h`: device ids, `--roi`, profile lines) with AddressSanitizer, and OpenSSF Scorecard runs weekly.
