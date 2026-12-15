@echo off
setlocal
pushd "%~dp0" || exit /b 1
set "out=..\..\Saved\Tools"
if not exist "%out%" mkdir "%out%"
set "exe=%out%\CosmFlightMonitor.exe"
"%SystemRoot%\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /target:winexe /optimize+ /codepage:65001 /r:System.Web.Extensions.dll /out:"%exe%" Monitor.cs Dashboard.cs
if errorlevel 1 exit /b 1
if /i "%~1"=="--build" exit /b 0
popd
start "" "%~dp0..\..\Saved\Tools\CosmFlightMonitor.exe" %*
