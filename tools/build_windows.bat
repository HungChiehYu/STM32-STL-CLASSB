@echo off
rem build_windows.bat - wrapper for build_windows.ps1 (see WINDOWS_BUILD_GUIDE.md)
rem Usage: tools\build_windows.bat [Debug^|Release] [extra ps1 args...]
setlocal
set "CONFIG=%~1"
if "%CONFIG%"=="" set "CONFIG=Release"
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0build_windows.ps1" -Config %CONFIG% %2 %3 %4 %5 %6 %7 %8 %9
exit /b %ERRORLEVEL%
