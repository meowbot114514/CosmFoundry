[CmdletBinding()]
param(
    [ValidateSet(
        "title",
        "planetlab",
        "planetpainter",
        "aerolab",
        "career",
        "menu",
        "demo",
        "normal",
        "pqs",
        "fixed",
        "tour",
        "vesper",
        "dustmoon",
        "ceria",
        "ember",
        "dock",
        "dockmanual",
        "dockfar",
        "mach",
        "reentry",
        "flat",
        "faces",
        "unlit",
        "flatcolor",
        "fixedground",
        "pqsground",
        "drop",
        "hold8",
        "hold22",
        "flatcolorground",
        "flatcolorland",
        "wireframe",
        "daynight",
        "smoke",
        "custom"
    )]
    [string]$Scenario = "title",
    [string]$ProjectFile,
    [string]$EngineRoot = $env:UE_5_8_ROOT,
    [int]$Width = 1600,
    [int]$Height = 900,
    [int]$FixedLevel = 5,
    [ValidateRange(0,4)][int]$AeroDebug = 0,
    [switch]$NoInfiniteFuel,
    # A/B the rotation default without editing code: 0 freezes planets, 1 is the
    # shipped behaviour. Both cvars move together so the pair stays consistent.
    [ValidateSet("0", "1")][string]$PlanetRotation,
    [switch]$BuildFirst,
    [switch]$Wait,
    [switch]$DryRun,
    [string[]]$ExtraArgs = @()
)

$ErrorActionPreference = "Stop"
$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = (Resolve-Path (Join-Path $ScriptDir "..\..")).Path

# Built once at script scope: $PSBoundParameters inside Start-Game only describes
# that function, so the switch has to be resolved here.
$RotationArgs = @()
if ($PSBoundParameters.ContainsKey("PlanetRotation")) {
    # ExecCmds runs before the first world tick, so the first frame already has the
    # requested rotation state.
    $RotationArgs += "-ExecCmds=cosm.PlanetRotation $PlanetRotation, cosm.SurfaceCorotation $PlanetRotation"
}

function Resolve-Engine {
    param([string]$Requested)
    $candidates = @()
    if ($Requested) { $candidates += $Requested }
    if ($env:UE_5_8_ROOT) { $candidates += $env:UE_5_8_ROOT }
    $candidates += @(
        "E:\UE\UE_5.8",
        "C:\Program Files\Epic Games\UE_5.8",
        "D:\UE\UE_5.8"
    )
    foreach ($candidate in $candidates) {
        if (-not $candidate) { continue }
        $editor = Join-Path $candidate "Engine\Binaries\Win64\UnrealEditor.exe"
        if (Test-Path $editor) {
            return (Resolve-Path $candidate).Path
        }
    }
    throw "UE 5.8 editor not found. Set UE_5_8_ROOT or pass -EngineRoot."
}

function Get-DllTime {
    param([string]$Project)
    $dll = Join-Path (Split-Path $Project -Parent) "Binaries\Win64\UnrealEditor-CosmFoundry.dll"
    if (Test-Path $dll) {
        return (Get-Item $dll).LastWriteTime
    }
    return $null
}

function Resolve-TestProject {
    param([string]$Requested)
    if ($Requested) {
        if (-not (Test-Path $Requested)) {
            throw "Project not found: $Requested"
        }
        return (Resolve-Path $Requested).Path
    }
    if ($env:COSM_TEST_PROJECT) {
        if (-not (Test-Path $env:COSM_TEST_PROJECT)) {
            throw "COSM_TEST_PROJECT not found: $env:COSM_TEST_PROJECT"
        }
        return (Resolve-Path $env:COSM_TEST_PROJECT).Path
    }

    $repoProject = Join-Path $RepoRoot "CosmFoundry.uproject"
    $repoDllTime = Get-DllTime $repoProject

    # Local workflow keeps a fast-build mirror on C:. Use it only when it is
    # actually newer than the repository worktree; otherwise stay on E:.
    $mirrorProject = "C:\uep\CosmFoundry\CosmFoundry.uproject"
    if (Test-Path $mirrorProject) {
        $mirrorDllTime = Get-DllTime $mirrorProject
        if ($mirrorDllTime -and (-not $repoDllTime -or $mirrorDllTime -gt $repoDllTime)) {
            return (Resolve-Path $mirrorProject).Path
        }
    }
    return (Resolve-Path $repoProject).Path
}

function Test-StaleGameModule {
    param([string]$Project)
    $moduleTime = Get-DllTime $Project
    if (-not $moduleTime) { return $false }

    $projectDir = Split-Path $Project -Parent
    $sourceDirs = @(Join-Path $projectDir 'Source')
    $sourceDirs += @(Get-ChildItem (Join-Path $projectDir 'Plugins') -Directory -ErrorAction SilentlyContinue |
        ForEach-Object { Join-Path $_.FullName 'Source' })
    $newerSource = Get-ChildItem -LiteralPath $sourceDirs -Recurse -File -Include '*.cpp','*.h','*.cs' -ErrorAction SilentlyContinue |
        Where-Object { $_.LastWriteTime -gt $moduleTime } | Select-Object -First 1
    return $null -ne $newerSource
}

function Get-ScenarioArgs {
    param([string]$Name)
    switch ($Name) {
        "title"    { return @() }
        "planetlab" { return @("-CosmPlanetLab") }
        "planetpainter" { return @("-CosmPlanetPainter") }
        "aerolab" { return @("-CosmAeroLab") }
        "career"   { return @("-CosmCareer") }
        "demo"     { return @("-CosmDemoBase", "-CosmStartBody=Foundry-1", "-CosmStartAlt=120") }
        "normal"   { return @("-CosmStartBody=Foundry-1", "-CosmStartAlt=120") }
        "pqs"      { return @("-CosmStartBody=Foundry-1", "-CosmStartAlt=80") }
        "fixed"    { return @("-CosmFixedLOD=$FixedLevel", "-CosmStartBody=Foundry-1", "-CosmStartAlt=80") }
        "tour"     { return @("-CosmPlanetTour") }
        "vesper"   { return @("-CosmStartBody=Vesper", "-CosmStartAlt=80") }
        "dustmoon" { return @("-CosmStartBody=Dustmoon", "-CosmStartAlt=90") }
        "ceria"    { return @("-CosmStartBody=Ceria", "-CosmStartAlt=80") }
        "ember"    { return @("-CosmStartBody=Ember", "-CosmStartAlt=100") }
        "dock"     { return @("-CosmStartBody=Foundry-1", "-CosmDockDemo", "-CosmStockMissions") }
        # Same 75 m practice start as dock, but guidance is cancelled at once so
        # the ship is handed over for manual RCS approach.
        "dockmanual" { return @("-CosmStartBody=Foundry-1", "-CosmDockDemo", "-CosmDockManual", "-CosmStockMissions") }
        "dockfar"  { return @("-CosmStartBody=Foundry-1", "-CosmDockDemo", "-CosmDockFar", "-CosmStockMissions") }
        "mach"     { return @("-CosmStartBody=Foundry-1", "-CosmMachDemo") }
        "reentry"  { return @("-CosmStartBody=Foundry-1", "-CosmStartAlt=20") }
        "flat"     { return @("-CosmFlatTerrain", "-CosmStartBody=Dustmoon", "-CosmStartAlt=80") }
        "faces"    { return @("-CosmFixedLOD=0", "-CosmStartBody=Dustmoon", "-CosmStartAlt=80") }
        "unlit"    { return @("-CosmUnlitTerrain", "-CosmStartBody=Dustmoon", "-CosmStartAlt=20") }
        "flatcolor" { return @("-CosmUnlitTerrain", "-CosmFlatColor", "-CosmStartBody=Dustmoon", "-CosmStartAlt=20") }
        "fixedground" { return @("-CosmFixedLOD=$FixedLevel", "-CosmStartBody=Foundry-1", "-CosmStartAlt=2") }
        "pqsground"  { return @("-CosmStartBody=Foundry-1", "-CosmStartAlt=2") }
        "drop"       { return @("-CosmStartBody=Foundry-1", "-CosmStartAlt=80", "-CosmDropLanding", "-CosmDropDelay=15", "-CosmLandingLog", "-CosmOriginLog") }
        "hold8"      { return @("-CosmStartBody=Foundry-1", "-CosmStartAlt=8", "-CosmHoldAlt=8", "-CosmNoShell") }
        "hold22"     { return @("-CosmStartBody=Foundry-1", "-CosmStartAlt=22", "-CosmHoldAlt=22", "-CosmNoShell") }
        "flatcolorground" { return @("-CosmUnlitTerrain", "-CosmFlatColor", "-CosmStartBody=Foundry-1", "-CosmStartAlt=2") }
        "flatcolorland" { return @("-CosmUnlitTerrain", "-CosmFlatColor", "-CosmNoOcean", "-CosmNoShell", "-CosmStartBody=Foundry-1", "-CosmStartAlt=2") }
        "wireframe" { return @("-CosmWireframe", "-CosmNoOcean", "-CosmNoShell", "-CosmStartBody=Foundry-1", "-CosmStartAlt=2") }
        # Ground-level start for the day/night visual check: stand on the equator,
        # raise warp, and watch the terminator cross. Rotation is on by default.
        # No start-orbit override: the session places the hull on the terrain.
        # -CosmStartAlt puts the craft in a datum-relative orbit, which on a body
        # with 5 km mountains can spawn it inside one.
        # The session does not place a hull on its own: without a start override the
        # world stays in the 400 km observer state and nothing is possessed, so the
        # scenario never reached the surface it is named for. Start 2 km up, which
        # is the same probe the other ground scenarios use.
        "daynight"  { return @("-CosmStartBody=Foundry-1", "-CosmStartAlt=2") }
        default    { return @() }
    }
}

function Get-CustomArgs {
    $body = Read-Host "Body name (default Foundry-1)"
    if ([string]::IsNullOrWhiteSpace($body)) { $body = "Foundry-1" }
    $altText = Read-Host "Altitude km (default 80)"
    if ([string]::IsNullOrWhiteSpace($altText)) { $altText = "80" }
    return @("-CosmStartBody=$body", "-CosmStartAlt=$altText")
}

function Invoke-Smoke {
    param([string]$Project, [string]$Engine)
    $smoke = Join-Path $RepoRoot "Scripts\Test\RunAutoTransferSmoke.ps1"
    $smokeArgs = @("-ProjectFile", $Project, "-EngineRoot", $Engine)
    Write-Host "Running auto-transfer smoke..." -ForegroundColor Cyan
    & $smoke @smokeArgs
    exit $LASTEXITCODE
}

function Start-Game {
    param([string]$Name)

    $project = Resolve-TestProject $ProjectFile
    $engine = Resolve-Engine $EngineRoot
    $editor = Join-Path $engine "Engine\Binaries\Win64\UnrealEditor.exe"

    if ($BuildFirst) {
        Write-Host "Building $project ..." -ForegroundColor Cyan
        $build = Join-Path $RepoRoot "Scripts\Build\Build.ps1"
        & $build -ProjectFile $project -EngineRoot $engine
        if ($LASTEXITCODE -ne 0) {
            throw "Build failed."
        }
    } elseif (Test-StaleGameModule $project) {
        Write-Warning "Game binaries predate the source in $project. Use -BuildFirst to launch the current code."
    }

    if ($Name -eq "smoke") {
        if ($DryRun) {
            Write-Host "DRY RUN: would run auto-transfer smoke on $project"
            return
        }
        Invoke-Smoke $project $engine
    }

    $scenarioArgs = @()
    if ($Name -eq "custom") {
        $scenarioArgs = @(Get-CustomArgs)
    } else {
        $scenarioArgs = @(Get-ScenarioArgs $Name)
    }

    $logDir = Join-Path $RepoRoot "Saved\Logs"
    New-Item -ItemType Directory -Force -Path $logDir | Out-Null
    $stamp = Get-Date -Format "yyyyMMdd-HHmmss"
    $logPath = Join-Path $logDir "Launch-$Name-$stamp.log"

    $gameArgs = @(
        $project,
        "-game",
        "-windowed",
        "-ResX=$Width",
        "-ResY=$Height",
        "-nosplash",
        "-abslog=$logPath"
    )
    # Retain the existing developer profiles, including the original demo.
    # Playable entry points use the normal audio device and fuel simulation.
    if ($Name -notin @("title", "career")) {
        $gameArgs += "-NoSound"
        if (-not $NoInfiniteFuel -and $Name -notin @("dock","dockmanual","dockfar")) {
            $gameArgs += "-CosmInfiniteFuel"
        }
    }
    if ($AeroDebug -gt 0) {
        $commands = if ($RotationArgs.Count) { $RotationArgs[0].Substring(10) + ", " } else { "" }
        $gameArgs += ('-ExecCmds="' + $commands + "cosm.Vessel.DrawAero $AeroDebug" + '"')
    } else { $gameArgs += $RotationArgs }
    $gameArgs += $scenarioArgs
    $gameArgs += $ExtraArgs

    Write-Host ""
    Write-Host "CosmFoundry quick launch" -ForegroundColor Green
    Write-Host "  Scenario : $Name"
    Write-Host "  Project  : $project"
    Write-Host "  Engine   : $engine"
    Write-Host "  Log      : $logPath"
    if ($scenarioArgs.Count -gt 0) {
        Write-Host "  Args     : $($scenarioArgs -join ' ')"
    }
    Write-Host ""

    if ($DryRun) {
        Write-Host "DRY RUN: $editor $($gameArgs -join ' ')"
        return
    }

    & (Join-Path $PSScriptRoot "StartTestMonitors.ps1") -SavedDir (Join-Path (Split-Path $project -Parent) "Saved")
    $gameArgs += "-CosmStream"
    $process = Start-Process -FilePath $editor -ArgumentList $gameArgs `
        -WorkingDirectory (Split-Path $project -Parent) -PassThru
    Write-Host "Started UnrealEditor PID $($process.Id)" -ForegroundColor Green
    Write-Host "Use the window, or close it from the title bar."

    if ($Wait) {
        $process.WaitForExit()
        Write-Host "UnrealEditor exited with code $($process.ExitCode)"
        exit $process.ExitCode
    }
}

if ($Scenario -ne "menu") {
    Start-Game $Scenario
    exit 0
}

while ($true) {
    Write-Host ""
    Write-Host "CosmFoundry quick launch" -ForegroundColor Cyan
    Write-Host "  1) Foundry-1 120 km orbit"
    Write-Host "  2) Foundry-1 80 km PQS"
    Write-Host "  3) Fixed LOD $FixedLevel (Foundry-1 80 km)"
    Write-Host "  4) Multi-planet tour"
    Write-Host "  5) Vesper 80 km"
    Write-Host "  6) Dustmoon 90 km"
    Write-Host "  7) Ceria 80 km"
    Write-Host "  8) Foundry-1 20 km reentry"
    Write-Host "  9) Auto-transfer smoke (headless)"
    Write-Host " 10) Custom body / altitude"
    Write-Host " 11) Flat sphere (no height) - Dustmoon"
    Write-Host " 12) Six faces, one chunk each - Dustmoon"
    Write-Host " 13) Unlit vertex color - Dustmoon"
    Write-Host " 14) Fixed LOD $FixedLevel at 2 km - Foundry-1"
    Write-Host " 15) Unlit + flat white color - Dustmoon"
    Write-Host " 16) Dynamic PQS at 2 km - Foundry-1"
    Write-Host " 17) Unlit + flat white at 2 km - Foundry-1"
    Write-Host " 18) Unlit + flat white + no ocean + no shell - Foundry-1"
    Write-Host " 19) Wireframe + no ocean + no shell - Foundry-1"
    Write-Host " 20) Landing drop + origin/jitter probe - Foundry-1"
    Write-Host " 21) Hold 8 km AGL, no shell - Foundry-1"
    Write-Host " 22) Hold 22 km AGL, no shell - Foundry-1"
    Write-Host " 23) Initial demo - Equator Base -> VAB -> launch"
    Write-Host " 24) Title screen - game audio and finite fuel"
    Write-Host " 25) Career - game audio and finite fuel"
    Write-Host " 26) F-35A Mach pass - 3 km AGL"
    Write-Host " 27) D01 docking - final approach from 75 m"
    Write-Host " 28) D01 docking - orbital rendezvous and capture"
    Write-Host " 29) D01 docking - manual approach from 75 m"
    Write-Host "  0) Exit"
    $choice = Read-Host "Select"
    switch ($choice) {
        "1" { Start-Game "normal"; exit 0 }
        "2" { Start-Game "pqs"; exit 0 }
        "3" { Start-Game "fixed"; exit 0 }
        "4" { Start-Game "tour"; exit 0 }
        "5" { Start-Game "vesper"; exit 0 }
        "6" { Start-Game "dustmoon"; exit 0 }
        "7" { Start-Game "ceria"; exit 0 }
        "8" { Start-Game "reentry"; exit 0 }
        "9" { Start-Game "smoke"; exit 0 }
        "10" { Start-Game "custom"; exit 0 }
        "11" { Start-Game "flat"; exit 0 }
        "12" { Start-Game "faces"; exit 0 }
        "13" { Start-Game "unlit"; exit 0 }
        "14" { Start-Game "fixedground"; exit 0 }
        "15" { Start-Game "flatcolor"; exit 0 }
        "16" { Start-Game "pqsground"; exit 0 }
        "17" { Start-Game "flatcolorground"; exit 0 }
        "18" { Start-Game "flatcolorland"; exit 0 }
        "19" { Start-Game "wireframe"; exit 0 }
        "20" { Start-Game "drop"; exit 0 }
        "21" { Start-Game "hold8"; exit 0 }
        "22" { Start-Game "hold22"; exit 0 }
        "23" { Start-Game "demo"; exit 0 }
        "24" { Start-Game "title"; exit 0 }
        "25" { Start-Game "career"; exit 0 }
        "26" { Start-Game "mach"; exit 0 }
        "27" { Start-Game "dock"; exit 0 }
        "28" { Start-Game "dockfar"; exit 0 }
        "29" { Start-Game "dockmanual"; exit 0 }
        "0" { exit 0 }
        default { Write-Host "Unknown choice: $choice" -ForegroundColor Yellow }
    }
}
