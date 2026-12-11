; Kiyo Studio for Windows: the setup exe. Per user, no administrator: installs into
; %LOCALAPPDATA%\Programs\Kiyo Studio, adds the Start menu shortcut and the Installed apps entry (kiyo-studio.exe
; --register writes both, the same ones a copy from the zip writes on its first start), and an uninstaller.
; Built by tools\build-installer.ps1 with Inno Setup 6.7.4 (pinned by SHA-256), which passes the version from version.h:
;   ISCC.exe /DAppVer=0.6.3 /DOutName=kiyo-studio-v0.6.3-windows-setup /O<out> installer\kiyo-studio.iss
#ifndef AppVer
  #error Pass /DAppVer=<STUDIO_VER_STR from version.h> (tools\build-installer.ps1 does)
#endif
#ifndef OutName
  #define OutName "kiyo-studio-" + AppVer + "-windows-setup"
#endif
#define Src ".."

[Setup]
AppId=KiyoStudio
AppName=Kiyo Studio
AppVersion={#AppVer}
AppVerName=Kiyo Studio {#AppVer}
AppPublisher=Mauricio Alonso Moya Tapia
AppPublisherURL=https://github.com/maumoya/Kiyo-Studio-WIN
AppSupportURL=https://github.com/maumoya/Kiyo-Studio-WIN/issues
AppCopyright=Copyright (c) Mauricio Alonso Moya Tapia
VersionInfoVersion={#AppVer}
VersionInfoProductVersion={#AppVer}
; per user: no UAC prompt; {autopf} is %LOCALAPPDATA%\Programs here
PrivilegesRequired=lowest
DefaultDirName={autopf}\Kiyo Studio
DisableProgramGroupPage=yes
; kiyo-studio.exe --register owns the one Installed apps row (HKCU ...\Uninstall\KiyoStudio) and points it at
; unins000.exe when it finds it, so Inno does not add a second row (KiyoStudio_is1)
CreateUninstallRegKey=no
LicenseFile={#Src}\LICENSE
SetupIconFile={#Src}\assets\kiyo.ico
UninstallDisplayIcon={app}\kiyo-studio.exe
OutputBaseFilename={#OutName}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
; the app's one-instance mutex: setup and uninstall ask you to close Kiyo Studio first
AppMutex=Local\KiyoStudioOneInstance

[Files]
Source: "{#Src}\kiyo-studio.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Src}\kiyoctl.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Src}\kiyo-sharp.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Src}\kiyo-vcam.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Src}\install-vcam.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Src}\uninstall-vcam.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Src}\tools\fetch-models.ps1"; DestDir: "{app}\tools"; Flags: ignoreversion
Source: "{#Src}\tools\onnxfix.exe"; DestDir: "{app}\tools"; Flags: ignoreversion
Source: "{#Src}\README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Src}\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Src}\NOTICE"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Src}\SECURITY.md"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
; the same path kiyo-studio.exe --register writes, so there is one shortcut, never two
Name: "{userprograms}\Kiyo Studio"; Filename: "{app}\kiyo-studio.exe"; WorkingDir: "{app}"; Comment: "Kiyo Studio: camera controls and picture effects"

[Run]
Filename: "{app}\kiyo-studio.exe"; Parameters: "--register"; StatusMsg: "Adding Kiyo Studio to Installed apps and Start..."; Flags: waituntilterminated
Filename: "{app}\kiyo-studio.exe"; Description: "Open Kiyo Studio"; Flags: postinstall nowait skipifsilent

[UninstallDelete]
; written by the app next to itself: the --version file and the models tools\fetch-models.ps1 downloads
Type: files; Name: "{app}\kiyo-studio.version"
Type: filesandordirs; Name: "{app}\models"

[Code]
const
  VcamKey = 'Software\Classes\CLSID\{2741267A-11E1-4FA7-B31F-B5333B6AB84D}';

{ Uninstall: remove the virtual camera if it is installed (uninstall-vcam.ps1 asks Windows for an administrator),
  then the per-user entries the app adds: Installed apps row, Start with Windows, kiyostudio:// links.
  Settings and profiles in the user folder stay, as with UNINSTALL ALL. }
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Rc, Show: Integer;
begin
  if CurUninstallStep <> usUninstall then Exit;
  if RegKeyExists(HKLM64, VcamKey) then begin
    if UninstallSilent then Show := SW_HIDE else Show := SW_SHOW;
    if not Exec(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
      '-NoProfile -ExecutionPolicy Bypass -File "' + ExpandConstant('{app}\uninstall-vcam.ps1') + '"',
      '', Show, ewWaitUntilTerminated, Rc) then
      Log('could not start uninstall-vcam.ps1')
    else
      Log('uninstall-vcam.ps1 exit ' + IntToStr(Rc));
  end;
  RegDeleteKeyIncludingSubkeys(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Uninstall\KiyoStudio');
  RegDeleteValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'KiyoStudio');
  RegDeleteKeyIncludingSubkeys(HKCU, 'Software\Classes\kiyostudio');
end;
