# Checks that every built file's Windows version resource (Explorer > Properties > Details) matches version.h,
# and that kiyo-studio --version and kiyoctl --version print the same numbers. Run after build.cmd. Exit 0 = all match.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$h = Get-Content (Join-Path $root 'version.h') -Raw
function num($n) { if ($h -notmatch "#define $n (\d+)") { throw "version.h: $n missing" }; [int]$Matches[1] }
function str($n) { if ($h -notmatch "#define $n `"([0-9.]+)`"") { throw "version.h: $n missing" }; $Matches[1] }
$fail = 0
function check($what, $got, $want) {
  if ("$got" -eq "$want") { Write-Output "ok   $what = $got" } else { Write-Output "FAIL $what = $got, want $want"; $script:fail++ }
}
$studio = str 'STUDIO_VER_STR'; $ctl = str 'KIYOCTL_VER_STR'
check 'version.h STUDIO numbers' ("{0}.{1}.{2}" -f (num 'STUDIO_VER_MAJOR'), (num 'STUDIO_VER_MINOR'), (num 'STUDIO_VER_PATCH')) $studio
check 'version.h KIYOCTL numbers' ("{0}.{1}.{2}" -f (num 'KIYOCTL_VER_MAJOR'), (num 'KIYOCTL_VER_MINOR'), (num 'KIYOCTL_VER_PATCH')) $ctl
# file, its own (file) version; the product version is the Studio version for every file in the bundle
$files = @(@('kiyo-studio.exe', $studio), @('kiyo-sharp.exe', $studio), @('kiyoctl.exe', $ctl), @('kiyo-vcam.dll', $null))
foreach ($f in $files) {
  $p = Join-Path $root $f[0]
  if (-not (Test-Path $p)) { Write-Output "FAIL $($f[0]) not built"; $fail++; continue }
  $vi = (Get-Item $p).VersionInfo
  check "$($f[0]) ProductVersion" $vi.ProductVersion $studio
  check "$($f[0]) ProductVersion (numbers)" ("{0}.{1}.{2}" -f $vi.ProductMajorPart, $vi.ProductMinorPart, $vi.ProductBuildPart) $studio
  if ($f[1]) {
    check "$($f[0]) FileVersion" $vi.FileVersion $f[1]
    check "$($f[0]) FileVersion (numbers)" ("{0}.{1}.{2}" -f $vi.FileMajorPart, $vi.FileMinorPart, $vi.FileBuildPart) $f[1]
  }
}
$c = (& (Join-Path $root 'kiyoctl.exe') --version | Out-String).Trim()
check 'kiyoctl --version' $c $ctl
$s = Start-Process (Join-Path $root 'kiyo-studio.exe') -ArgumentList '--version' -WorkingDirectory $root -PassThru -Wait
$line = Get-Content (Join-Path $root 'kiyo-studio.version') -Raw
check 'kiyo-studio --version' ($line -split ' ')[0] $studio
if ($s.ExitCode -ne 0) { Write-Output "FAIL kiyo-studio --version exit $($s.ExitCode)"; $fail++ }
if ($fail) { Write-Output "version check: $fail mismatch(es)"; exit 1 }
Write-Output 'version check: all match'
exit 0
