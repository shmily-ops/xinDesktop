@echo off
setlocal DisableDelayedExpansion
cd /d "%~dp0" || exit /b 1
set "VSCMD_SKIP_SENDTELEMETRY=1"
set "VSROOT="
set "LOCATOR=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%LOCATOR%" goto :noVS
for /f "usebackq tokens=*" %%I in (`"%LOCATOR%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%I"
if not defined VSROOT goto :noVS
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b 1
chcp 65001 >nul
set "VSLANG=1033"
set "CC=cl.exe"
set "CXX=cl.exe"
set "PATH=%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"
if not defined CMAKE_BUILD_PARALLEL_LEVEL set "CMAKE_BUILD_PARALLEL_LEVEL=6"
where pwsh.exe >nul 2>nul || (echo Install PowerShell 7 and add pwsh.exe to PATH. & exit /b 1)
pwsh.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Build.ps1" %*
exit /b %errorlevel%
:noVS
echo Install Visual Studio Build Tools with Desktop development with C++ and Windows SDK.
exit /b 1
