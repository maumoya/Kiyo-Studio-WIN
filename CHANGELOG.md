# Changelog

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
