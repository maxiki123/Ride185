@echo off
cd /d "%~dp0"
chcp 65001 >nul
python -X utf8 read_battery_usb.py
pause
