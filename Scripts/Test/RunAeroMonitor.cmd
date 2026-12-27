@echo off
setlocal
if /i "%~1"=="--build" (
    call "%~dp0..\..\Tools\AeroMonitor\Start.cmd" --build
    exit /b %ERRORLEVEL%
)
call "%~dp0..\..\Tools\AeroMonitor\Start.cmd" %*
exit /b %ERRORLEVEL%
