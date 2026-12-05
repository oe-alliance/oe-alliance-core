@echo off
setlocal
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Copy-Helper.ps1"
set "result=%errorlevel%"
pause
exit /b %result%
