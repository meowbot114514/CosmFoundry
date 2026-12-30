@echo off
setlocal
pushd "%~dp0" || exit /b 1
set "out=..\..\Saved\Tools"
if not exist "%out%" mkdir "%out%"
set "exe=%out%\CosmFlightMonitor.exe"
"%SystemRoot%\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /target:winexe /optimize+ /codepage:65001 /r:System.Web.Extensions.dll /r:System.Management.dll /out:"%exe%.new.exe" Monitor.cs Dashboard.cs
if errorlevel 1 exit /b 1
move /y "%exe%.new.exe" "%exe%" >nul 2>nul
if errorlevel 1 (
    rem Keep an open viewer and its unsaved samples alive while installing the next build.
    ren "%exe%" "CosmFlightMonitor.running-%RANDOM%.exe" || exit /b 1
    move /y "%exe%.new.exe" "%exe%" >nul || exit /b 1
)
if /i "%~1"=="--build" (
    popd
    exit /b 0
)
popd
start "" "%~dp0..\..\Saved\Tools\CosmFlightMonitor.exe" %*
