@echo off
rem Starts the phone voice tuner. The link is printed here and saved in %APPDATA%\Midnight\tuner_link.txt
cd /d "%~dp0"
python toolsoice_tuner_web.py
pause
