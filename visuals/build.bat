@echo off
setlocal
rem Builds midnight_visuals.dll. projectM must have been built first (vendor\projectm\build, static, /MT).
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "PM=%~dp0..\vendor\projectm"
set "GLEW=%PM%\glew-download\glew-2.3.1"
if not exist "%~dp0build" mkdir "%~dp0build"
cl /nologo /EHsc /O2 /std:c++17 /W3 /LD /MT /DGLEW_STATIC /DPROJECTM_STATIC_DEFINE /I "%GLEW%\include" /I "%PM%\libprojectM-4.1.8\src\api\include" /I "%PM%\build\src\api\include" /I "%PM%\build\include" "%~dp0midnight_visuals.cpp" /Fo"%~dp0build\\" /Fe"%~dp0build\midnight_visuals.dll" /link "%PM%\build\src\libprojectM\Release\libprojectM-4.lib" "%PM%\build\vendor\projectm-eval\projectm-eval\Release\libprojectM_eval.lib" "%GLEW%\lib\Release\x64\glew32s.lib" opengl32.lib user32.lib gdi32.lib || exit /b 1
