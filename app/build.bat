@echo off
setlocal
call "%~dp0..\plugin\ui_sources.bat"
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build
set "BASS=..\vendor\bass"
rc /nologo /fo build\midnight.res midnight.rc || exit /b 1
rem Windows' media interfaces need C++20
cl /nologo /c /EHsc /O2 /std:c++20 /W3 /I ..\plugin media_controls.cpp /Fobuild\ || exit /b 1
cl /nologo /EHsc /O2 /std:c++17 /W3 /MP /I ..\plugin /I "%BASS%" main.cpp player.cpp audio.cpp ..\plugin\plugin.cpp ..\plugin\ui_host.cpp %UI_SOURCES% ..\plugin\album_names.cpp ..\plugin\ui_files.cpp ..\plugin\discord_presence.cpp /Fobuild\ /Febuild\Midnight.exe /link build\media_controls.obj /SUBSYSTEM:WINDOWS /MANIFEST:NO build\midnight.res "%BASS%\bass.lib" "%BASS%\bassmix.lib" "%BASS%\bassloud.lib" ole32.lib shell32.lib advapi32.lib gdiplus.lib user32.lib gdi32.lib winmm.lib dwmapi.lib propsys.lib windowsapp.lib delayimp.lib /DELAYLOAD:bass.dll /DELAYLOAD:bassmix.dll /DELAYLOAD:bassloud.dll || exit /b 1
copy /y "%BASS%\bass.dll" build >nul
if exist "%BASS%\basswasapi.dll" copy /y "%BASS%\basswasapi.dll" build >nul
copy /y "%BASS%\bassflac.dll" build >nul
copy /y "%BASS%\bassmix.dll" build >nul
copy /y "%BASS%\bassloud.dll" build >nul
if not exist build\fonts mkdir build\fonts
copy /y fonts\* build\fonts >nul
