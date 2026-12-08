@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "ROOT=%~dp0.."
set "SDK=%ROOT%\vendor\aimp-sdk\Sources\Cpp"
if not exist "%~dp0build" mkdir "%~dp0build"
if exist "%~dp0test_ui.cpp" cl /nologo /EHsc /std:c++17 /W3 /I "%SDK%" "%~dp0test_ui.cpp" "%~dp0ui_view.cpp" "%~dp0ui_files.cpp" "%~dp0discord_presence.cpp" /Fo"%~dp0build\\" /Fe"%~dp0build\test_ui.exe" /link gdiplus.lib user32.lib gdi32.lib ole32.lib shell32.lib || exit /b 1
