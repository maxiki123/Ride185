@echo off
cd /d "%~dp0"
python -X utf8 battery_report.py %*
pause
