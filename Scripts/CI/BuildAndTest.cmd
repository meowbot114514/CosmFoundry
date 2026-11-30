@echo off
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0BuildAndTest.ps1" %*
exit /b %errorlevel%
