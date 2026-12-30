[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$PackageArchive,
    [string]$BaselineArchive,
    [ValidateRange(1, 2147483)]
    [int]$FlightTimeoutSeconds = 600
)

$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "PackagedTestInventory.ps1")
$repo = (Resolve-Path (Join-Path $PSScriptRoot "../..")).Path
$runRoot = Join-Path $repo ("Saved/TestReports/Packaged-" + (Get-Date -Format "yyyyMMdd-HHmmss"))
$null = New-Item -ItemType Directory -Path $runRoot -Force

function Get-GameBinary([string]$Archive) {
    $root = (Resolve-Path -LiteralPath $Archive).Path
    $binary = Get-ChildItem -LiteralPath $root -Recurse -File -Filter "CosmFoundry*.exe" |
        Where-Object { $_.DirectoryName -like "*\Binaries\Win64" } |
        Select-Object -First 1
    if (-not $binary) { throw "CosmFoundry game binary missing in $root" }
    return $binary
}

function Invoke-Game($Binary, [string]$Label, [string]$UserDirectory, [string[]]$Arguments) {
    $logPath = Join-Path $runRoot "$Label.log"
    & (Join-Path $PSScriptRoot "StartTestMonitors.ps1") -SavedDir (Join-Path $UserDirectory "Saved")
    $argsForProcess = @(
        "-CosmStream",
        "-unattended", "-nop4", "-NoSound", "-NoSplash", "-noexceptionhandler",
        ('"-UserDir={0}"' -f $UserDirectory),
        ('"-abslog={0}"' -f $logPath)
    ) + $Arguments
    $duration = [Diagnostics.Stopwatch]::StartNew()
    $game = Start-Process -FilePath $Binary.FullName -WorkingDirectory $Binary.DirectoryName `
        -ArgumentList $argsForProcess -WindowStyle Hidden -PassThru
    # Only the outer process watchdog changes. Each scenario enforces its own deadline.
    $timeoutSeconds = if ($Label -eq "Flight") { $FlightTimeoutSeconds } else { 600 }
    if (-not $game.WaitForExit($timeoutSeconds * 1000)) {
        Stop-Process -Id $game.Id
        throw "$Label did not finish within $timeoutSeconds seconds. See $logPath"
    }
    $duration.Stop()
    if ($game.ExitCode -ne 0 -or -not (Test-Path -LiteralPath $logPath)) {
        throw "$Label exit code $($game.ExitCode). See $logPath"
    }
    Write-Host ("{0} finished in {1:N1} s" -f $Label, $duration.Elapsed.TotalSeconds)
    return $logPath
}

function Invoke-Automation([string]$Name, [string]$Filter, [string[]]$ExtraArguments) {
    $expected = @(Get-CosmTestInventory -SourceDirectory (Join-Path $repo 'Source/CosmFoundry/Private/Tests') -Filter $Filter)
    $report = Join-Path $runRoot $Name
    $testArgs = @(
        "-Deterministic", "-FPS=60",
        ('"-ExecCmds=Automation RunTests {0}; Quit"' -f $Filter),
        '"-TestExit=Automation Test Queue Empty"',
        ('"-ReportExportPath={0}"' -f $report)
    ) + $ExtraArguments
    $log = Invoke-Game $binary $Name $userDir $testArgs
    $reportFile = Join-Path $report "index.json"
    if (-not (Test-Path -LiteralPath $reportFile)) { throw "$Name did not write its JSON report. See $log" }
    $results = Get-Content -LiteralPath $reportFile -Raw -Encoding UTF8 | ConvertFrom-Json
    Assert-CosmTestInventory -Expected $expected -Results $results
    $count = $results.succeeded + $results.succeededWithWarnings
    if (-not (Select-String -LiteralPath $log -Pattern 'TEST COMPLETE\. EXIT CODE: 0')) {
        throw "$Name did not finish cleanly. See $log"
    }
    Write-Host "$Name passed $count test(s)"
}

function Measure-Rendering($Target, [string]$Label) {
    $profileUser = Join-Path $runRoot "$Label-profile"
    $null = New-Item -ItemType Directory -Path $profileUser -Force
    $log = Invoke-Game $Target $Label $profileUser @(
        "-RenderOffscreen", "-Windowed", "-ResX=1280", "-ResY=720",
        "-NoVSync", "-csvCaptureFrames=600", "-ExitAfterCsvProfiling", '"-ExecCmds=csv.ForceExit 1"'
    )
    $csv = Get-ChildItem -LiteralPath $profileUser -Recurse -File -Filter "*.csv" |
        Sort-Object LastWriteTime | Select-Object -Last 1
    if (-not $csv) { throw "No CSV frame profile for $Label. See $log" }
    Add-Type -AssemblyName Microsoft.VisualBasic
    $parser = [Microsoft.VisualBasic.FileIO.TextFieldParser]::new($csv.FullName)
    $parser.SetDelimiters(",")
    try {
        $timeColumn = [Array]::IndexOf($parser.ReadFields(), "FrameTime")
        if ($timeColumn -lt 0) { throw "FrameTime missing in $($csv.FullName)" }
        $frames = @(
            for ($index = 0; $index -lt 600 -and -not $parser.EndOfData; $index++) {
                $row = $parser.ReadFields()
                $value = 0.0
                if ($index -ge 120 -and $row.Length -gt $timeColumn -and
                    [double]::TryParse($row[$timeColumn], [Globalization.NumberStyles]::Float,
                        [Globalization.CultureInfo]::InvariantCulture, [ref]$value) -and $value -gt 0) {
                    $value
                }
            }
        ) | Sort-Object
    } finally {
        $parser.Dispose()
    }
    if ($frames.Count -lt 300) { throw "Too few rendered frames in $($csv.FullName)" }
    $load = Select-String -LiteralPath $log -Pattern 'Took ([0-9.]+) seconds to LoadMap\(/Engine/Maps/Entry\)' |
        Select-Object -First 1
    $cache = Select-String -LiteralPath $log -Pattern 'loaded baked planet asset.*load=([0-9]+) ms'
    if (-not $load -or -not $cache) { throw "Map or terrain timing missing for $Label. See $log" }
    $cacheMs = ($cache | ForEach-Object { [int]$_.Matches[0].Groups[1].Value } | Measure-Object -Sum).Sum
    [PSCustomObject]@{
        Build = $Label
        Frames = $frames.Count
        MedianFrameMs = [math]::Round($frames[[math]::Floor($frames.Count / 2)], 2)
        P95FrameMs = [math]::Round($frames[[math]::Ceiling($frames.Count * 0.95) - 1], 2)
        MapLoadSec = [double]$load.Matches[0].Groups[1].Value
        TerrainCacheReadMs = $cacheMs
    }
}

$binary = Get-GameBinary $PackageArchive
$gameRoot = Split-Path (Split-Path $binary.DirectoryName -Parent) -Parent
foreach ($group in @("Stage0", "PartPhysics")) {
    $relativeDir = "Tests/Fixtures/$group"
    $fixtureDir = Join-Path $gameRoot $relativeDir
    $null = New-Item -ItemType Directory -Path $fixtureDir -Force
    $fixtureFiles = Get-ChildItem -LiteralPath (Join-Path $repo $relativeDir) -File |
        Where-Object { $_.Extension -in ".json", ".sav" }
    foreach ($fixture in $fixtureFiles) {
        Copy-Item -LiteralPath $fixture.FullName -Destination $fixtureDir -Force
    }
}

$userDir = Join-Path $runRoot "User"
$mods = Join-Path $runRoot "Mods"
$emptyMods = Join-Path $runRoot "NoMods"
$null = New-Item -ItemType Directory -Path $userDir, $mods, $emptyMods -Force
Copy-Item -LiteralPath (Join-Path $repo "Tests/Fixtures/Mods/example.flightpack") -Destination $mods -Recurse
$slotArg = "-CosmRoundTripSlot=PackagedFlightPack"
$modsArg = '"-CosmModsDir={0}"' -f $mods
$emptyArg = '"-CosmModsDir={0}"' -f $emptyMods

Invoke-Automation "Gameplay" "CosmFoundry.Baseline" @("-nullrhi", $emptyArg)
Invoke-Automation "Flight" "CosmFoundry.Flight" @("-nullrhi", $emptyArg)
Invoke-Automation "Map" "CosmFoundry.Rendered.MapVesselMenu" @("-RenderOffscreen", "-Windowed", "-ResX=1280", "-ResY=720", $emptyArg)
Invoke-Automation "ModLaunch" "CosmFoundry.Mods.LocalPartLaunch" @("-nullrhi", $modsArg, $slotArg)
Invoke-Automation "ModRestart" "CosmFoundry.Mods.RestoreSavedLaunch" @("-nullrhi", $modsArg, $slotArg)
Invoke-Automation "ModMissing" "CosmFoundry.Mods.RejectMissingForSavedLaunch" @("-nullrhi", $emptyArg, $slotArg)
Invoke-Automation "SurfaceSave" "CosmFoundry.Persistence.SaveSurfaceFlight" @("-nullrhi", $emptyArg, "-CosmSurface", "-CosmRoundTripSlot=PackagedSurfaceFlight")
Invoke-Automation "SurfaceRestart" "CosmFoundry.Persistence.ResumeSurfaceFlight" @("-nullrhi", $emptyArg, "-CosmLoadSlot=PackagedSurfaceFlight")
$smoke = Invoke-Game $binary "TransferSmoke" $userDir @("-nullrhi", "-CosmAutoTransferSmoke", $emptyArg)
if (-not (Select-String -LiteralPath $smoke -Pattern 'CosmSmoke: AutoTransfer PASS')) {
    throw "Automatic transfer smoke did not pass. See $smoke"
}
if ($BaselineArchive) {
    $measurements = @(
        Measure-Rendering (Get-GameBinary $BaselineArchive) "v0.2.0"
        Measure-Rendering $binary "Refactored"
    )
    $measurements | Export-Csv -NoTypeInformation -Path (Join-Path $runRoot "Performance.csv")
    $measurements | Format-Table
}
Write-Host "Packaged checks passed. Reports in $runRoot"
