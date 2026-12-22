@echo off
setlocal
call "%~dp0..\plugin\ui_sources.bat"
rem "build.bat x86" makes the 32-bit app, with the 32-bit BASS files from vendor\bass\x86
set "ARCH=64" & set "BASS=..\vendor\bass" & set "OUT=build"
if /i "%~1"=="x86" set "ARCH=32" & set "BASS=..\vendor\bass\x86" & set "OUT=build\x86"
rem "build.bat win7" is the 32-bit app for Windows 7: the older compiler, no media card, icu.dll only if present
set "MEDIA=media_controls.cpp" & set "WINVER=" & set "TOOLSET=" & set "MODERN=windowsapp.lib" & set "SUB=WINDOWS"
if /i "%~1"=="win7" set "ARCH=32" & set "BASS=..\vendor\bass\x86" & set "OUT=build\win7" & set "MEDIA=media_controls_none.cpp" & set "WINVER=/D_WIN32_WINNT=0x0601 /DWINVER=0x0601" & set "TOOLSET=-vcvars_ver=14.44" & set "MODERN=/DELAYLOAD:icu.dll" & set "SUB=WINDOWS,6.01"
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars%ARCH%.bat" %TOOLSET% >nul || exit /b 1
cd /d "%~dp0"
if not exist %OUT% mkdir %OUT%
rc /nologo /fo %OUT%\midnight.res midnight.rc || exit /b 1
rem Windows' media interfaces need C++20
cl /nologo /c /EHsc /O2 /std:c++20 /W3 %WINVER% /I ..\plugin %MEDIA% /Fo%OUT%\media_controls.obj || exit /b 1
cl /nologo /EHsc /O2 /std:c++17 /W3 /MP %WINVER% /I ..\plugin /I "%BASS%" main.cpp player.cpp audio.cpp ..\plugin\plugin.cpp ..\plugin\ui_host.cpp %UI_SOURCES% ..\plugin\album_names.cpp ..\plugin\ui_files.cpp ..\plugin\discord_presence.cpp /Fo%OUT%\ /Fe%OUT%\Midnight.exe /link %OUT%\media_controls.obj /SUBSYSTEM:%SUB% /MANIFEST:NO %OUT%\midnight.res "%BASS%\bass.lib" "%BASS%\bassmix.lib" "%BASS%\bassloud.lib" ole32.lib shell32.lib advapi32.lib gdiplus.lib user32.lib gdi32.lib winmm.lib dwmapi.lib propsys.lib %MODERN% delayimp.lib /DELAYLOAD:bass.dll /DELAYLOAD:bassmix.dll /DELAYLOAD:bassloud.dll || exit /b 1
copy /y "%BASS%\bass.dll" %OUT% >nul
if exist "%BASS%\basswasapi.dll" copy /y "%BASS%\basswasapi.dll" %OUT% >nul
copy /y "%BASS%\bassflac.dll" %OUT% >nul
copy /y "%BASS%\bassmix.dll" %OUT% >nul
copy /y "%BASS%\bassloud.dll" %OUT% >nul
if not exist %OUT%\fonts mkdir %OUT%\fonts
copy /y fonts\* %OUT%\fonts >nul
