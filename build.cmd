@echo off
rem Builds out\HybridPowerMon.dll (TrafficMonitor plugin, x64) and out\harness.exe with Visual Studio 2022 or the
rem Build Tools (C++ workload).
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo Visual Studio C++ tools not found & exit /b 1)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist out mkdir out
cl /nologo /LD /EHsc /O2 /std:c++17 /W4 /utf-8 /I third_party src\HybridPowerMon.cpp /Fo:out\ /Fe:out\HybridPowerMon.dll || exit /b 1
cl /nologo /EHsc /O2 /std:c++17 /W4 /utf-8 /I third_party src\harness.cpp /Fo:out\ /Fe:out\harness.exe || exit /b 1
echo BUILD OK
