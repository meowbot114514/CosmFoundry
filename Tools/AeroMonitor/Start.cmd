@echo off
setlocal
pushd "%~dp0" || exit /b 1
set "out=..\..\Saved\Tools"
if not exist "%out%" mkdir "%out%"
set "exe=%out%\CosmAeroMonitor.exe"
"%SystemRoot%\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /target:winexe /platform:x64 /optimize+ /codepage:65001 /r:System.Drawing.dll /r:System.Windows.Forms.dll /r:System.Management.dll /r:System.Web.Extensions.dll /out:"%exe%.new.exe" AeroMonitor.cs AeroDashboard.cs AeroFlow.cs
if errorlevel 1 exit /b 1
move /y "%exe%.new.exe" "%exe%" >nul 2>nul
if errorlevel 1 (
    rem Keep a running viewer alive while installing the next build.
    ren "%exe%" "CosmAeroMonitor.running-%RANDOM%.exe" || exit /b 1
    move /y "%exe%.new.exe" "%exe%" >nul || exit /b 1
)
if /i "%~1"=="--build" (
    popd
    exit /b 0
)
popd
start "" "%~dp0..\..\Saved\Tools\CosmAeroMonitor.exe" %*
