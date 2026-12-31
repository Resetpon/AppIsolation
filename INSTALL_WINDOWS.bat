@echo off
setlocal

echo AppIsolation - Windows 11 x64 setup
echo This installs the development toolchain and builds the application.
echo Visual Studio Installer may request UAC confirmation.
echo.

powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\setup-windows.ps1"
set "EXITCODE=%ERRORLEVEL%"

echo.
if "%EXITCODE%"=="0" (
    echo SETUP SUCCEEDED.
    echo Application: "%~dp0dist\AppIsolation.exe"
) else (
    echo SETUP FAILED with exit code %EXITCODE%.
    echo Review diagnostics\setup.log and the support ZIP in diagnostics.
)

echo.
pause
exit /b %EXITCODE%
