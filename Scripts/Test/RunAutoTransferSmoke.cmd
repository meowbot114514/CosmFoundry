@echo off
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0RunAutoTransferSmoke.ps1" %*
exit /b %errorlevel%
