# Silent install, check, silent uninstall, check: the CI test of the setup exe (tools\build-installer.ps1).
# Per user, so no administrator is needed, except for the virtual camera step, which runs only when this shell is
# an administrator (the CI runner is): it adds the camera's COM key and checks the uninstaller removes it.
# Exit 0 = all ok. Leaves nothing behind when it passes.
param([Parameter(Mandatory = $true)][string]$Setup)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$h = Get-Content (Join-Path $root 'version.h') -Raw
if ($h -notmatch '#define STUDIO_VER_STR "([0-9.]+)"') { throw 'version.h: STUDIO_VER_STR missing' }
$ver = $Matches[1]
$script:fail = 0
function ok($what, $got, $want) {
  if ("$got" -eq "$want") { Write-Output "ok   $what" } else { Write-Output "FAIL ${what}: got '$got', want '$want'"; $script:fail++ }
}
$dir = Join-Path $env:LOCALAPPDATA 'Programs\Kiyo Studio'
$u = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall'
$lnk = Join-Path ([Environment]::GetFolderPath('Programs')) 'Kiyo Studio.lnk'
$files = 'kiyo-studio.exe', 'kiyoctl.exe', 'kiyo-sharp.exe', 'kiyo-vcam.dll', 'install-vcam.ps1', 'uninstall-vcam.ps1',
         'tools\fetch-models.ps1', 'tools\onnxfix.exe', 'README.md', 'LICENSE', 'NOTICE', 'SECURITY.md', 'unins000.exe'
function rows { @(Get-ChildItem $u | Where-Object { (Get-ItemProperty $_.PSPath).DisplayName -eq 'Kiyo Studio' }).Count }

$t = [Diagnostics.Stopwatch]::StartNew()
$p = Start-Process $Setup -ArgumentList @('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/SP-') -Wait -PassThru
ok 'setup exit code' $p.ExitCode 0
Write-Output ("install took {0:N1} s" -f $t.Elapsed.TotalSeconds)
foreach ($f in $files) { ok "installed $f" (Test-Path (Join-Path $dir $f)) $true }
foreach ($f in $files | Where-Object { $_ -match '\.(exe|dll|ps1)$' -and $_ -ne 'unins000.exe' }) {
  ok "same bytes as the build: $f" (Get-FileHash (Join-Path $dir $f)).Hash (Get-FileHash (Join-Path $root $f)).Hash
}
$e = Get-ItemProperty "$u\KiyoStudio" -ErrorAction SilentlyContinue
ok 'Installed apps entry' ($null -ne $e) $true
ok 'Installed apps version' $e.DisplayVersion $ver
ok 'Installed apps uninstaller' $e.UninstallString "`"$dir\unins000.exe`""
ok 'Installed apps: one row (no KiyoStudio_is1)' (rows) 1
ok 'Start menu shortcut' (Test-Path $lnk) $true
$sv = Start-Process (Join-Path $dir 'kiyo-studio.exe') -ArgumentList '--version' -Wait -PassThru
ok 'installed kiyo-studio --version exit' $sv.ExitCode 0
ok 'installed kiyo-studio version' ((Get-Content (Join-Path $dir 'kiyo-studio.version') -Raw) -split ' ')[0] $ver
# kiyoctl verify against a sums file like the release's: the setup exe's own line is skipped, as the zip's is
$sums = Join-Path ([IO.Path]::GetTempPath()) 'kiyo-test-sums.txt'
@('kiyoctl.exe', 'kiyo-sharp.exe', 'kiyo-studio.exe', 'kiyo-vcam.dll', 'install-vcam.ps1', 'uninstall-vcam.ps1', 'README.md', 'LICENSE', 'NOTICE', 'SECURITY.md') |
  ForEach-Object { "$((Get-FileHash -Algorithm SHA256 (Join-Path $root $_)).Hash.ToLower())  $_" } | Set-Content -Encoding ascii $sums
"$((Get-FileHash -Algorithm SHA256 $Setup).Hash.ToLower())  $(Split-Path $Setup -Leaf)" | Add-Content -Encoding ascii $sums
& (Join-Path $dir 'kiyoctl.exe') verify $sums $dir
ok 'kiyoctl verify on the installed folder' $LASTEXITCODE 0
Remove-Item $sums

# the uninstaller removes the virtual camera too: stand in a COM key for it (needs an administrator)
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
$vk = 'HKLM:\Software\Classes\CLSID\{2741267A-11E1-4FA7-B31F-B5333B6AB84D}'
if ($admin -and -not (Test-Path $vk)) { New-Item -Force $vk | Out-Null } else { $admin = $false; Write-Output 'skip virtual camera step (not an administrator, or a real camera is installed)' }

$t.Restart()
$p = Start-Process (Join-Path $dir 'unins000.exe') -ArgumentList @('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART') -Wait -PassThru
ok 'uninstall exit code' $p.ExitCode 0
# the uninstaller finishes from a copy in TEMP: wait for the folder to go
for ($i = 0; $i -lt 60 -and (Test-Path $dir); $i++) { Start-Sleep -Milliseconds 500 }
Write-Output ("uninstall took {0:N1} s" -f $t.Elapsed.TotalSeconds)
ok 'install folder removed' (Test-Path $dir) $false
ok 'Installed apps entry removed' (rows) 0
ok 'Start menu shortcut removed' (Test-Path $lnk) $false
ok 'kiyostudio:// links removed' (Test-Path 'HKCU:\Software\Classes\kiyostudio') $false
if ($admin) { ok 'virtual camera removed by uninstall-vcam.ps1' (Test-Path $vk) $false }
if ($script:fail) { Write-Output "$script:fail failed"; exit 1 }
Write-Output 'installer test: all ok'
exit 0
