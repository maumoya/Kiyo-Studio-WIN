@echo off
rem Builds age-bench.exe with the app's own age.h, age-weights.h and face mesh code (kiyo-mp.cpp, kiyo-ml.cpp).
setlocal
where cl >nul 2>nul && goto build
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS (echo Visual Studio C++ build tools not found & exit /b 1)
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
:build
cd /d "%~dp0"
cl /nologo /W4 /WX /O2 /EHsc /MT /std:c++20 /permissive- /DUNICODE /D_UNICODE age-bench.cpp ..\..\kiyo-mp.cpp ..\..\kiyo-ml.cpp /Fe:age-bench.exe /link windowsapp.lib || exit /b 1
del *.obj >nul 2>nul
echo built age-bench.exe
