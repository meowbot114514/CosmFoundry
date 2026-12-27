@echo off
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0RunGame.ps1" -Scenario planetpainter %*
exit /b %ERRORLEVEL%
