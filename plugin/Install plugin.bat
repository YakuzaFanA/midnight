@echo off
rem Double-click this file. It asks for administrator permission, closes AIMP, removes any old aimp_spotify.dll, and installs aimp_midnight.dll next to it.
net session >nul 2>&1
if %errorlevel% neq 0 (
    powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)
taskkill /im AIMP.exe /f >nul 2>&1
timeout /t 2 /nobreak >nul
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1"
echo.
pause
