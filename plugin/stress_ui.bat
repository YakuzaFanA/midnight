@echo off
setlocal
call "%~dp0ui_sources.bat"
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist build\stress mkdir build\stress
cl /nologo /EHsc /O2 /std:c++17 /W3 stress_ui.cpp %UI_SOURCES% album_names.cpp ui_files.cpp discord_presence.cpp /Fobuild\stress\ /Febuild\stress_ui.exe /link gdiplus.lib user32.lib gdi32.lib ole32.lib shell32.lib || exit /b 1
for %%s in (1 2 3 4) do build\stress_ui.exe %%s 6000 || exit /b 1
