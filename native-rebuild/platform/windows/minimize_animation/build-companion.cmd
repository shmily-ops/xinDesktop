@echo off
setlocal DisableDelayedExpansion
call "%~1" %~2 >nul
if errorlevel 1 exit /b 1
set "VSLANG=1033"
cmake -S "%~3" -B "%~4" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl -DBUILD_TESTING=%~5
if errorlevel 1 exit /b 1
cmake --build "%~4" --target %~6 --parallel 2
exit /b %errorlevel%
