@echo off
rem Phase 0 spike build. Needs VS 2022 Build Tools (C++) + Windows 11 SDK.
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d %~dp0
if not exist out mkdir out
cl /nologo /EHsc /O2 /W3 /std:c++17 /DUNICODE /D_UNICODE camtool.cpp /Fe:out\camtool.exe /Fo:out\ || exit /b 1
cl /nologo /EHsc /O2 /W3 /std:c++17 /LD /DUNICODE /D_UNICODE kiyovcam.cpp /Fe:out\kiyovcam.dll /Fo:out\ /link /DEF:kiyovcam.def || exit /b 1
echo BUILD OK
