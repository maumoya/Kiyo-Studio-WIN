# Live test on a plugged-in camera: the same checks as test.sh on the Mac.
# Saves the settings first and puts them back at the end.
$K = Join-Path $PSScriptRoot 'kiyoctl.exe'
# PowerShell names ignore case: $T is the temp profile, never reuse $t.
$T = [IO.Path]::GetTempFileName()
$script:fail = 0
function ok($name, $got, $want) {
  if ("$got" -eq "$want") { "ok   $name" } else { "FAIL ${name}: got '$got', want '$want'"; $script:fail = 1 }
}
$G = Join-Path $PSScriptRoot 'test_gamer.exe'   # GAMER needs no camera: run it first
if (Test-Path $G) { & $G; ok 'test_gamer' $LASTEXITCODE 0 }
$S =Join-Path $PSScriptRoot 'kiyo-studio.exe'   # Installed apps entry: needs no camera either
if (Test-Path $S) {
  Start-Process $S -ArgumentList '--register' -Wait
  Start-Process $S -ArgumentList '--register' -Wait   # twice: the same row is updated, never a second one
  Start-Process $S -ArgumentList '--version' -Wait
  $ver = ((Get-Content (Join-Path $PSScriptRoot 'kiyo-studio.version')) -split ' ')[0]
  $u = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall'
  $e = Get-ItemProperty "$u\KiyoStudio" -ErrorAction SilentlyContinue
  ok 'Installed apps entry exists' ($null -ne $e) $true
  ok 'Installed apps version' $e.DisplayVersion $ver
  ok 'Installed apps name' $e.DisplayName 'Kiyo Studio'
  ok 'Installed apps: one row' @(Get-ChildItem $u | Where-Object { (Get-ItemProperty $_.PSPath).DisplayName -eq 'Kiyo Studio' }).Count 1
  ok 'Start menu shortcut' (Test-Path (Join-Path ([Environment]::GetFolderPath('Programs')) 'Kiyo Studio.lnk')) $true
}
& (Join-Path $PSScriptRoot 'tools\check-version.ps1') > $null; ok 'version resources match version.h' $LASTEXITCODE 0
& $K list *> $null
if ($LASTEXITCODE -ne 0) { 'no camera plugged in, nothing to test'; exit 1 }
& $K save $T > $null
try {
  $b = [int](& $K get brightness)
  $n = if ($b -gt 100) { $b - 7 } else { $b + 7 }
  & $K set brightness $n;                         ok 'set then get' (& $K get brightness) $n
  & $K set brightness 99999 2> $null;             ok 'out of range refused' $LASTEXITCODE 1
  & $K set no-such-thing 1 2> $null;              ok 'unknown control refused' $LASTEXITCODE 1
  & $K set auto-focus 256 2> $null;               ok 'one-byte value out of range refused' $LASTEXITCODE 1
  $json = & $K show --json
  $valid = try { $null = ($json -join "`n") | ConvertFrom-Json; 0 } catch { 1 }
  ok 'show --json is valid JSON' $valid 0
  $f = $null
  & $K get focus-abs *> $null
  if ($LASTEXITCODE -eq 0) {
    $f = & $K get focus-abs; $af = & $K get auto-focus
    $c = (($json -join "`n") | ConvertFrom-Json).controls.'focus-abs'
    $target = [math]::Floor(($c.min + $c.max) / 2)
    & $K focus $target > $null;                     ok 'focus lands on target' (& $K get focus-abs) $target
    ok 'focus turned auto focus off' (& $K get auto-focus) 0
    if ("$af" -eq '1') { & $K focus auto }
  }
  & $K load $T > $null
  ok 'settings restored' (& $K get brightness) $b
  if ($f -and "$af" -eq '0') { ok 'focus restored' (& $K get focus-abs) $f }
} finally {
  if (Test-Path $T) { & $K load $T *> $null; Remove-Item $T -Force }   # an interrupted run still puts the settings back
}
exit $script:fail
