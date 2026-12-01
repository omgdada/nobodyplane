@echo off
rem Flash the controller board (needs ST-Link wired to header J1).
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0flash.ps1" %*
pause
