@echo off
rem Build the controller firmware. Double-click or run in a terminal.
rem Uses -ExecutionPolicy Bypass so it also works when scripts are restricted.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0build.ps1" %*
pause
