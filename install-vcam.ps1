# Installs the opt-in Kiyo Studio virtual camera. Run it yourself; it needs an administrator once.
#
# What it does, and nothing else:
#   1. Copies kiyo-vcam.dll (next to this script) to "$env:ProgramFiles\Kiyo Studio\kiyo-vcam.dll".
#      Program Files, because the Windows Camera Frame Server (a service) loads it: a user-writable folder
#      would let any program swap the DLL that service runs.
#   2. Runs: regsvr32 /s "$env:ProgramFiles\Kiyo Studio\kiyo-vcam.dll". That writes one COM class,
#      HKLM\Software\Classes\CLSID\{2741267A-11E1-4FA7-B31F-B5333B6AB84D} (InprocServer32 = that path,
#      ThreadingModel = Both), and registers the camera "Kiyo Studio" for all users with MFCreateVirtualCamera
#      (Windows lists it as "Kiyo Studio Windows Virtual Camera"). Windows 11, build 22000 or newer.
# Undo all of it with uninstall-vcam.ps1.
#
# Not an administrator? It asks Windows to run it again as one: you see the UAC prompt and choose.
param([switch]$Pause)
$ErrorActionPreference = 'Stop'

function Done($code) {
    if ($Pause) { Read-Host 'Press Enter to close' | Out-Null }
    exit $code
}

$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) {
    Write-Host 'Installing the virtual camera needs an administrator; Windows will ask you.'
    $p = Start-Process powershell.exe -Verb RunAs -Wait -PassThru -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$PSCommandPath`"", '-Pause')
    exit $p.ExitCode
}

try {
    $build = [int](Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion').CurrentBuildNumber
    if ($build -lt 22000) { Write-Host "Windows build ${build}: the virtual camera needs Windows 11 (build 22000 or newer). Nothing changed."; Done 2 }
    $src = Join-Path $PSScriptRoot 'kiyo-vcam.dll'
    if (-not (Test-Path $src)) { Write-Host "kiyo-vcam.dll is not next to this script ($PSScriptRoot). Nothing changed."; Done 1 }
    $dir = Join-Path $env:ProgramFiles 'Kiyo Studio'
    $dst = Join-Path $dir 'kiyo-vcam.dll'
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    if (Test-Path $dst) { Start-Process regsvr32.exe -ArgumentList @('/s', '/u', "`"$dst`"") -Wait | Out-Null }  # an older copy: unregister before replacing it
    Copy-Item -Force $src $dst
    Write-Host "Copied to $dst"
    $r = Start-Process regsvr32.exe -ArgumentList @('/s', "`"$dst`"") -Wait -PassThru
    if ($r.ExitCode -ne 0) { Write-Host "regsvr32 failed (exit $($r.ExitCode)). Run uninstall-vcam.ps1 to clean up."; Done 1 }
    $key = 'HKLM:\Software\Classes\CLSID\{2741267A-11E1-4FA7-B31F-B5333B6AB84D}\InprocServer32'
    if (-not (Test-Path $key)) { Write-Host 'The COM class is missing after regsvr32. Nothing to use.'; Done 1 }
    $cam = Get-PnpDevice -Class Camera -ErrorAction SilentlyContinue | Where-Object FriendlyName -like 'Kiyo Studio*'
    Write-Host 'Installed: apps can now pick "Kiyo Studio" as their camera. Keep Kiyo Studio open to send the picture.'
    if ($cam) { Write-Host "Windows lists it as: $($cam[0].FriendlyName)" }
    Done 0
} catch {
    Write-Host "Install failed: $($_.Exception.Message)"
    Done 1
}
