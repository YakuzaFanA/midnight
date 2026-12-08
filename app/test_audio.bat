@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
set "BASS=..\vendor\bass"
if not exist build\sound mkdir build\sound
copy /y "%BASS%\*.dll" build\sound >nul
cl /nologo /EHsc /O2 /std:c++17 /W3 /DMIDNIGHT_AUDIO_TEST /I "%BASS%" test_audio.cpp audio.cpp /Fobuild\sound\ /Febuild\sound\test_audio.exe /link "%BASS%\bass.lib" "%BASS%\bassmix.lib" "%BASS%\bassloud.lib" user32.lib || exit /b 1
build\sound\test_audio.exe
