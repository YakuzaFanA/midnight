@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist build\test mkdir build\test
cl /nologo /EHsc /std:c++17 /W3 /MP /I "..\vendor\aimp-sdk\Sources\Cpp" /I ..\plugin test_player.cpp player.cpp ..\plugin\ui_view.cpp ..\plugin\ui_files.cpp ..\plugin\discord_presence.cpp /Fobuild\test\ /Febuild\test_player.exe /link ole32.lib shell32.lib gdiplus.lib user32.lib gdi32.lib propsys.lib || exit /b 1
build\test_player.exe
