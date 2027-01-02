@echo off
rem ---------------------------------------------------------------------------
rem CosmFoundry quick launch.
rem
rem   LaunchGame.cmd                       title screen
rem   LaunchGame.cmd normal                flight start at 120 km
rem   LaunchGame.cmd daynight              ground start for the day/night check
rem   LaunchGame.cmd daynight -PlanetRotation 0
rem                                        same, with rotation frozen (A/B)
rem   LaunchGame.cmd drop                  drop-and-land probe at 80 km
rem   LaunchGame.cmd -DryRun               print the command line, do not launch
rem   LaunchGame.cmd help                  this text
rem
rem Planet rotation and surface corotation are ON by default since the surface
rem attachment work landed. -PlanetRotation 0 restores the pre-rotation
rem behaviour for both switches at once.
rem
rem Every scenario lives in Scripts\Test\RunGame.ps1 (Get-ScenarioArgs).
rem ---------------------------------------------------------------------------
if /I "%~1"=="help" goto usage
if /I "%~1"=="?" goto usage
if /I "%~1"=="/?" goto usage
if /I "%~1"=="/help" goto usage

if "%~1"=="" (
    call "%~dp0Scripts\Test\RunGame.cmd" -Scenario title
) else (
    call "%~dp0Scripts\Test\RunGame.cmd" %*
)
exit /b %ERRORLEVEL%

:usage
echo.
echo  CosmFoundry quick launch
echo.
echo    LaunchGame.cmd  [scenario] [options]
echo.
echo  Scenarios (most used)
echo    title      title screen (default)
echo    career     career start
echo    normal     flight start, 120 km over Foundry-1
echo    dock       D01 docking approach from 75 m, finite fuel
echo    dockmanual D01 docking approach from 75 m, manual RCS control
echo    dockfar    D01 full orbital rendezvous and docking, finite fuel
echo    mach       F-35A transonic flight, 3 km above terrain
echo    daynight   ground start, equator - for the day/night visual check
echo    drop       drop-and-land probe at 80 km
echo    dustmoon   flight start over Dustmoon
echo    smoke      headless auto-transfer smoke run
echo    custom     prompts for body and altitude
echo.
echo  Options
echo    -PlanetRotation 0^|1   freeze / enable planet rotation (A/B both cvars)
echo    -NoInfiniteFuel        disable the QA infinite-fuel flag
echo    -AeroDebug 0..4        aerodynamic flight overlays
echo    -BuildFirst            build before launching
echo    -DryRun                print the command line only
echo    -Width ^<px^> -Height ^<px^>   window size (default 1600x900)
echo    -ExtraArgs "-Foo -Bar" extra args passed to the game
echo                           e.g. -ExtraArgs "-CosmLmbLook" for left-drag look
echo.
echo  Full scenario list: Scripts\Test\RunGame.ps1 (ValidateSet at the top).
echo.
exit /b 0
