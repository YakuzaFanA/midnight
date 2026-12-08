@echo off
rem Opens the DJ voice tuner. Move the sliders, press Speak, hear the result.
cd /d "%~dp0"
start "" pythonw toolsoice_tuner.py
