@echo off
if "%~1"=="" (
    call "%~dp0Scripts\Test\RunGame.cmd" -Scenario title
) else (
    call "%~dp0Scripts\Test\RunGame.cmd" %*
)
exit /b %ERRORLEVEL%
