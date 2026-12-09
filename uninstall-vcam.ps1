# Removes the Kiyo Studio virtual camera that install-vcam.ps1 added. Needs an administrator once.
#
# What it does: regsvr32 /u on "$env:ProgramFiles\Kiyo Studio\kiyo-vcam.dll" (removes the camera "Kiyo Studio"
# and HKLM\Software\Classes\CLSID\{2741267A-11E1-4FA7-B31F-B5333B6AB84D}), then deletes that DLL and the folder if empty.
# Kiyo Studio itself, its profiles and settings stay.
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
    Write-Host 'Removing the virtual camera needs an administrator; Windows will ask you.'
    $p = Start-Process powershell.exe -Verb RunAs -Wait -PassThru -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$PSCommandPath`"", '-Pause')
    exit $p.ExitCode
}

try {
    $dir = Join-Path $env:ProgramFiles 'Kiyo Studio'
    $dll = Join-Path $dir 'kiyo-vcam.dll'
    if (Test-Path $dll) {
        $r = Start-Process regsvr32.exe -ArgumentList @('/s', '/u', "`"$dll`"") -Wait -PassThru
        if ($r.ExitCode -ne 0) { Write-Host "regsvr32 /u exit $($r.ExitCode); removing the COM key directly." }
    }
    $key = 'HKLM:\Software\Classes\CLSID\{2741267A-11E1-4FA7-B31F-B5333B6AB84D}'
    if (Test-Path $key) { Remove-Item -Recurse -Force $key }
    if (Test-Path $dll) {
        try { Remove-Item -Force $dll }
        catch { Write-Host "The camera is removed, but $dll is still in use (an app or the Frame Server has it open). Restart Windows, then delete it." }
    }
    if ((Test-Path $dir) -and -not (Get-ChildItem $dir)) { Remove-Item $dir }
    Write-Host 'Uninstalled: the Kiyo Studio camera is gone. Kiyo Studio itself still works.'
    Done 0
} catch {
    Write-Host "Uninstall failed: $($_.Exception.Message)"
    Done 1
}
