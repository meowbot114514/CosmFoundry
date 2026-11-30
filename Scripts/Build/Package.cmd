@echo off
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Package.ps1" %*
exit /b %errorlevel%
