$ErrorActionPreference = 'Stop'
& "$PSScriptRoot\Start.cmd" --build
if ($LASTEXITCODE) { throw 'AeroMonitor build failed' }
$exe = (Resolve-Path "$PSScriptRoot\..\..\Saved\Tools\CosmAeroMonitor.exe").Path
$root = Join-Path (Split-Path $exe) ("TestAero-" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root | Out-Null
$inv = [Globalization.CultureInfo]::InvariantCulture
$header = 'universe_s,body,vessel,vessel_guid,stage,alt_m,air_density_kg_m3,air_pressure_pa,air_temperature_k,sound_speed_mps,speed_mps,mach,q_pa,aoa_deg,slip_deg,mass_kg,fuel_kg,throttle,thrust_n,drag_n,lift_n,induced_drag_n,load_n,torque_x_nm,torque_y_nm,torque_z_nm,cp_x_m,cp_y_m,cp_z_m,cd,cl,cm,ref_area_m2,ref_diameter_m,limited'
function Row([double]$t, [double]$mach, [double]$q, [string]$vessel = 'Vessel_1', [int]$limited = 0, [double]$aoa = 4.0) {
    $f = @(
        $t.ToString('R', $inv),
        '"Foundry-1"',
        ('"' + $vessel.Replace('"', '""') + '"'),
        '"63B80E274F8243C3B208CAA249EBBF31"',
        '0',
        '1201.5',
        '1.2249',
        '101311.5',
        '288.14',
        '340.29',
        ($mach * 340.0).ToString('R', $inv),
        $mach.ToString('R', $inv),
        $q.ToString('R', $inv),
        $aoa.ToString('R', $inv),
        '-0.5',
        '143384',
        '124034',
        '0.5',
        '2400000',
        '400000',
        '30000',
        '1200',
        '500000',
        '-2.3',
        '220.5',
        '0.1',
        '-0.1',
        '0.0',
        '6.5',
        '1.1036',
        '0.0963',
        '0.1909',
        '11.0',
        '3.75',
        $limited.ToString($inv)
    )
    return ($f -join ',')
}
function Wait-Snapshot([string]$argLine, [string]$jsonPath, [string]$pngPath) {
    $p = Start-Process $exe -PassThru -WindowStyle Hidden -ArgumentList $argLine
    if (!$p.WaitForExit(20000) -or $p.ExitCode -ne 0) { throw "Monitor did not export snapshot ($argLine) code=$($p.ExitCode)" }
    if (!(Test-Path $jsonPath)) { throw "Missing sidecar $jsonPath" }
    if (!(Test-Path $pngPath) -or (Get-Item $pngPath).Length -lt 10000) { throw "Empty snapshot $pngPath" }
    return (Get-Content $jsonPath -Raw -Encoding UTF8 | ConvertFrom-Json)
}
function Near([double]$a, [double]$b) { return [Math]::Abs($a - $b) -le [Math]::Max(1e-6, [Math]::Abs($b) * 1e-6) }

# 1. Live mode: adopt session A, then rotate to a newer session B while waiting.
$dirA = Join-Path $root 'live'
New-Item -ItemType Directory -Path $dirA | Out-Null
$fileA = Join-Path $dirA 'flight-aero-20260101-000000-001.csv'
[IO.File]::WriteAllText($fileA, $header + "`n" + (Row 0.0 0.5 2000) + "`n")
$pngA = Join-Path $dirA 'live.png'
$p = Start-Process $exe -PassThru -WindowStyle Hidden -ArgumentList "--dir `"$dirA`" --snapshot `"$pngA`" --samples 2 --timeout 15"
Start-Sleep -Milliseconds 800
$fileB = Join-Path $dirA 'flight-aero-20260101-000001-002.csv'
[IO.File]::WriteAllText($fileB, $header + "`n" + (Row 0.1 0.8 3000) + "`n" + (Row 0.2 1.2 6000) + "`n")
if (!$p.WaitForExit(15000) -or $p.ExitCode -ne 0) { throw "Live rotation snapshot failed code=$($p.ExitCode)" }
$j = Get-Content (Join-Path $dirA 'live.json') -Raw -Encoding UTF8 | ConvertFrom-Json
if ($j.mode -ne 'live' -or $j.rows -ne 2 -or $j.skipped -ne 0) { throw "Live rotation rows/mode mismatch: rows=$($j.rows) mode=$($j.mode) skipped=$($j.skipped)" }
if ((Split-Path $j.source -Leaf) -ne (Split-Path $fileB -Leaf)) { throw "Did not switch to newer session: $($j.source)" }
if (!(Near $j.latest.mach 1.2) -or !(Near $j.stats.max_q_pa 6000)) { throw "Live latest values mismatch" }
if ($j.state -ne 'LIVE') { throw "Expected LIVE state, got $($j.state)" }
if ((Get-Item $pngA).Length -lt 10000) { throw 'Empty live snapshot' }

# 2. Incremental tailing: partial line, malformed row, limiter flag and stats.
$dirB = Join-Path $root 'tail'
New-Item -ItemType Directory -Path $dirB | Out-Null
$fileC = Join-Path $dirB 'flight-aero-20260101-010000-001.csv'
[IO.File]::WriteAllText($fileC, $header + "`n" + (Row 0.0 0.1 100) + "`n" + (Row 0.1 0.2 200) + "`n")
$pngB = Join-Path $dirB 'tail.png'
$p = Start-Process $exe -PassThru -WindowStyle Hidden -ArgumentList "--dir `"$dirB`" --snapshot `"$pngB`" --samples 5 --timeout 15"
Start-Sleep -Milliseconds 800
$row3 = Row 0.2 0.3 300
$row4 = Row 0.3 0.4 400
[IO.File]::AppendAllText($fileC, $row3 + "`n" + $row4.Substring(0, 25))
Start-Sleep -Milliseconds 600
$row5 = Row 0.4 0.5 25000 'Vessel_1' 1 12.5
[IO.File]::AppendAllText($fileC, $row4.Substring(25) + "`n" + "garbage,line,too,short`n" + $row5 + "`n")
if (!$p.WaitForExit(15000) -or $p.ExitCode -ne 0) { throw "Tail snapshot failed code=$($p.ExitCode)" }
$j = Get-Content (Join-Path $dirB 'tail.json') -Raw -Encoding UTF8 | ConvertFrom-Json
if ($j.rows -ne 5 -or $j.skipped -ne 1) { throw "Tail rows/skipped mismatch: rows=$($j.rows) skipped=$($j.skipped)" }
if (!(Near $j.latest.mach 0.5) -or !(Near $j.latest.q_pa 25000) -or $j.latest.limited -ne 1) { throw "Tail latest mismatch" }
if (!(Near $j.stats.max_mach 0.5) -or !(Near $j.stats.max_q_pa 25000) -or $j.stats.limited_rows -ne 1) { throw "Tail stats mismatch" }
if ((Get-Item $pngB).Length -lt 10000) { throw 'Empty tail snapshot' }

# 3. Replay: --file, quoted vessel with comma and quote, missing trailing newline.
$rep = Join-Path $root 'replay.csv'
$rows = @(
    (Row 1.0 0.3 1000 'Vessel "A", 2' 0 2.0),
    (Row 1.5 0.9 9000 'Vessel "A", 2' 1 8.0),
    (Row 2.0 0.6 4000 'Vessel "A", 2' 0 5.0)
)
[IO.File]::WriteAllText($rep, $header + "`n" + ($rows -join "`n"))
$pngR = Join-Path $root 'replay.png'
$j = Wait-Snapshot "--file `"$rep`" --snapshot `"$pngR`" --timeout 10" (Join-Path $root 'replay.json') $pngR
if ($j.mode -ne 'history' -or $j.state -ne 'HISTORY' -or $j.rows -ne 3 -or $j.skipped -ne 0) { throw "Replay mode/rows mismatch: rows=$($j.rows) skipped=$($j.skipped)" }
if ($j.latest.vessel -ne 'Vessel "A", 2') { throw "Quoted vessel parse mismatch: [$($j.latest.vessel)]" }
if (!(Near $j.latest.mach 0.6) -or !(Near $j.stats.max_mach 0.9) -or $j.stats.limited_rows -ne 1) { throw "Replay stats mismatch" }
if ($j.view -ne 'flow' -or $j.geometry.source -ne 'fallback' -or $j.geometry.part_count -lt 5) { throw "Replay should fall back to schematic geometry in flow view" }

# 4. Flow views with a recorder geometry sidecar, maxq cursor and telemetry view.
$dirG = Join-Path $root 'geom'
New-Item -ItemType Directory -Path $dirG | Out-Null
$csvG = Join-Path $dirG 'flight-aero-20260102-000000-001.csv'
$rowsG = @(
    (Row 0.0 0.4 2000),
    (Row 0.1 1.5 30000),
    (Row 0.2 0.9 12000)
)
[IO.File]::WriteAllText($csvG, $header + "`n" + ($rowsG -join "`n") + "`n")
$partsG = Join-Path $dirG 'flight-aero-20260102-000000-001.parts.csv'
$partsHeader = 'vessel_stage,com_x_m,com_y_m,com_z_m,name,part_stage,rel_x_m,rel_y_m,rel_z_m,dim_x_m,dim_y_m,dim_z_m,qx,qy,qz,qw,wing_area_m2,top_diameter_m,flags'
$partsRows = @(
    '0,0.000000,0.000000,1.000000,tank_l,0,0.000000,0.000000,0.000000,2.000000,2.000000,3.000000,0,0,0,1,0.000000,0.000000,1',
    '0,0.000000,0.000000,1.000000,nose_cone,0,0.000000,0.000000,2.250000,1.400000,1.400000,1.500000,0,0,0,1,0.000000,0.000000,3',
    '0,0.000000,0.000000,1.000000,fin_basic,0,1.200000,0.000000,-0.500000,0.150000,2.000000,1.800000,0,0,0,1,2.000000,0.000000,8',
    '1,0.000000,0.000000,0.500000,tank_m,1,0.000000,0.000000,2.500000,1.200000,1.200000,2.000000,0,0,0,1,0.000000,0.000000,1'
)
[IO.File]::WriteAllText($partsG, $partsHeader + "`n" + ($partsRows -join "`n") + "`n")
$pngG = Join-Path $dirG 'flow.png'
$j = Wait-Snapshot "--file `"$csvG`" --view flow --cursor maxq --snapshot `"$pngG`" --timeout 10" (Join-Path $dirG 'flow.json') $pngG
if ($j.view -ne 'flow' -or $j.rows -ne 3 -or $j.skipped -ne 0) { throw "Flow snapshot mismatch: view=$($j.view) rows=$($j.rows)" }
if ($j.geometry.source -ne 'parts' -or $j.geometry.part_count -ne 3 -or $j.geometry.block_stage -ne 0 -or !(Near $j.geometry.length_m 4.5)) {
    throw "Geometry sidecar mismatch: source=$($j.geometry.source) parts=$($j.geometry.part_count) block=$($j.geometry.block_stage) len=$($j.geometry.length_m)"
}
if (!(Near $j.latest.mach 1.5) -or !(Near $j.latest.q_pa 30000) -or $j.cursor -ne 1) { throw "maxq cursor mismatch: cursor=$($j.cursor) mach=$($j.latest.mach)" }
$pngT = Join-Path $dirG 'telemetry.png'
$j = Wait-Snapshot "--file `"$csvG`" --view telemetry --cursor 0.2 --snapshot `"$pngT`" --timeout 10" (Join-Path $dirG 'telemetry.json') $pngT
if ($j.view -ne 'telemetry' -or !(Near $j.latest.mach 0.9) -or $j.cursor -ne 2 -or $j.geometry.part_count -ne 3) { throw "Telemetry replay mismatch" }

Write-Output "AeroMonitor live rotation, incremental tail, malformed-row recovery, replay, flow 2D/3D geometry and view switching passed. $root"
