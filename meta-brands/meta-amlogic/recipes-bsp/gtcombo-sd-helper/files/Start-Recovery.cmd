@echo off
setlocal
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Start-Recovery.ps1"
set "result=%errorlevel%"
pause
exit /b %result%
