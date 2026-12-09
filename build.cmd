@echo off
rem Build kiyoctl.exe, kiyo-sharp.exe and the Kiyo Studio window (kiyo-studio.exe) with the Visual Studio C++ build tools (cl).
rem Run from a Developer Command Prompt, or this finds vcvars64.bat itself.
setlocal
where cl >nul 2>nul && goto build
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS goto novs
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
:build
cd /d "%~dp0"
set FLAGS=/nologo /W4 /WX /O2 /EHsc /MT
rc /nologo /fo kiyoctl.res kiyoctl.rc || exit /b 1
cl %FLAGS% kiyoctl.cpp kiyoctl.res /Fe:kiyoctl.exe || exit /b 1
rc /nologo /fo kiyo-sharp.res kiyo-sharp.rc || exit /b 1
cl %FLAGS% kiyo-sharp.cpp kiyo-sharp.res /Fe:kiyo-sharp.exe || exit /b 1
cl %FLAGS% test_sharp.cpp /Fe:test_sharp.exe || exit /b 1
cl %FLAGS% test_gamer.cpp /Fe:test_gamer.exe || exit /b 1
rc /nologo /fo kiyo-studio.res kiyo-studio.rc || exit /b 1
cl %FLAGS% /std:c++20 /permissive- /DUNICODE /D_UNICODE /c kiyo-ml.cpp kiyo-dev.cpp kiyo-mp.cpp fx-core.cpp fx-engine.cpp fx-looks.cpp check-signals.cpp check-ui.cpp || exit /b 1
cl %FLAGS% /DUNICODE /D_UNICODE kiyo-studio.cpp kiyo-ml.obj kiyo-dev.obj kiyo-mp.obj fx-core.obj fx-engine.obj fx-looks.obj check-signals.obj check-ui.obj kiyo-studio.res /Fe:kiyo-studio.exe /link /SUBSYSTEM:WINDOWS windowsapp.lib setupapi.lib cfgmgr32.lib comdlg32.lib sapi.lib ole32.lib bcrypt.lib gdiplus.lib windowscodecs.lib d2d1.lib dwrite.lib || exit /b 1
cl %FLAGS% /DUNICODE /D_UNICODE test_mp.cpp kiyo-mp.obj kiyo-ml.obj /Fe:test_mp.exe || exit /b 1
cl %FLAGS% /std:c++20 /permissive- /DUNICODE /D_UNICODE test_fx.cpp fx-core.obj fx-engine.obj fx-looks.obj kiyo-mp.obj kiyo-ml.obj /Fe:test_fx.exe /link windowsapp.lib gdiplus.lib windowscodecs.lib ole32.lib || exit /b 1
cl %FLAGS% /std:c++20 /permissive- /DUNICODE /D_UNICODE test_check.cpp check-signals.obj check-ui.obj kiyo-mp.obj kiyo-ml.obj /Fe:test_check.exe /link windowsapp.lib user32.lib gdi32.lib ole32.lib windowscodecs.lib d2d1.lib dwrite.lib || exit /b 1
cl %FLAGS% /std:c++17 tools\onnxfix.cpp /Fe:tools\onnxfix.exe || exit /b 1
rc /nologo /fo kiyo-vcam.res kiyo-vcam.rc || exit /b 1
cl %FLAGS% /DUNICODE /D_UNICODE /LD kiyo-vcam.cpp kiyo-vcam.res /Fe:kiyo-vcam.dll /link /DEF:kiyo-vcam.def || exit /b 1
cl %FLAGS% test_vcam.cpp /Fe:test_vcam.exe || exit /b 1
del /q *.obj *.res *.exp *.lib 2>nul
echo built kiyoctl.exe, kiyo-sharp.exe, test_sharp.exe, test_gamer.exe, kiyo-studio.exe, test_mp.exe, test_fx.exe, test_check.exe, tools\onnxfix.exe, kiyo-vcam.dll and test_vcam.exe
exit /b 0
:novs
echo build: no Visual Studio C++ build tools found
exit /b 1
