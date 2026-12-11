# Builds the Kiyo Studio setup exe (installer\kiyo-studio.iss) from the files build.cmd made. Run after build.cmd.
# Gets Inno Setup 6.7.4 (free) from its GitHub release and refuses it unless its SHA-256 is the pinned one below.
# The version comes from version.h (STUDIO_VER_STR). Writes <Out>\<Name>.exe and prints its size.
#   pwsh tools\build-installer.ps1 [-Name kiyo-studio-v0.6.3-windows-setup] [-Out .]
param([string]$Name = '', [string]$Out = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
if (-not $Out) { $Out = $root }
$h = Get-Content (Join-Path $root 'version.h') -Raw
if ($h -notmatch '#define STUDIO_VER_STR "([0-9.]+)"') { throw 'version.h: STUDIO_VER_STR missing' }
$ver = $Matches[1]
if (-not $Name) { $Name = "kiyo-studio-v$ver-windows-setup" }

$innoUrl = 'https://github.com/jrsoftware/issrc/releases/download/is-6_7_4/innosetup-6.7.4.exe'
$innoSha = 'a549929319f9120716677c685535ca4671e4b937b5fdc87e2585f32d8eb30e8c'
$tmp = if ($env:RUNNER_TEMP) { $env:RUNNER_TEMP } else { [IO.Path]::GetTempPath() }
$inno = Join-Path $tmp 'inno-6.7.4'
$iscc = Join-Path $inno 'ISCC.exe'
if (-not (Test-Path $iscc)) {
  $setup = Join-Path $tmp 'innosetup-6.7.4.exe'
  Invoke-WebRequest -Uri $innoUrl -OutFile $setup -UseBasicParsing
  $got = (Get-FileHash -Algorithm SHA256 $setup).Hash.ToLower()
  if ($got -ne $innoSha) { Remove-Item $setup; throw "Inno Setup SHA-256 is $got, pinned $innoSha, so it is not run" }
  $p = Start-Process $setup -ArgumentList @('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/SP-', '/CURRENTUSER', '/PORTABLE=1', "/DIR=`"$inno`"") -Wait -PassThru
  if ($p.ExitCode -ne 0 -or -not (Test-Path $iscc)) { throw "Inno Setup install failed (exit $($p.ExitCode))" }
}
& $iscc /Q "/DAppVer=$ver" "/DOutName=$Name" "/O$Out" (Join-Path $root 'installer\kiyo-studio.iss')
if ($LASTEXITCODE -ne 0) { throw "ISCC failed (exit $LASTEXITCODE)" }
$exe = Join-Path $Out "$Name.exe"
$vi = (Get-Item $exe).VersionInfo
if ($vi.ProductVersion -notlike "$ver*") { throw "setup ProductVersion $($vi.ProductVersion), want $ver" }
Write-Output ("built {0}: Kiyo Studio {1}, {2:N2} MB" -f "$Name.exe", $ver, ((Get-Item $exe).Length / 1MB))
