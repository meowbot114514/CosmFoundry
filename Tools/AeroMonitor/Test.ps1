$ErrorActionPreference = 'Stop'
& "$PSScriptRoot\Start.cmd" --build
if ($LASTEXITCODE) { throw 'AeroMonitor build failed' }
& (Join-Path $PSScriptRoot '..\..\Scripts\Test\StartTestMonitors.ps1')
$exe = (Resolve-Path "$PSScriptRoot\..\..\Saved\Tools\CosmAeroMonitor.exe").Path
$root = Join-Path (Split-Path $exe) ("TestAero-" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root | Out-Null
$inv = [Globalization.CultureInfo]::InvariantCulture
function F([double]$v) { return $v.ToString('R', $inv) }
$headerCols = @(
    'universe_s','body','vessel','vessel_guid','stage','alt_m','air_density_kg_m3','air_pressure_pa','air_temperature_k',
    'sound_speed_mps','speed_mps','mach','q_pa','aoa_deg','slip_deg','mass_kg','fuel_kg','throttle','thrust_n',
    'drag_n','lift_n','induced_drag_n','load_n','torque_x_nm','torque_y_nm','torque_z_nm','cp_x_m','cp_y_m','cp_z_m',
    'cd','cl','cm','ref_area_m2','ref_diameter_m','limited',
    'omega_x_rad_s','omega_y_rad_s','omega_z_rad_s','drag_dir_x','drag_dir_y','drag_dir_z','lift_dir_x','lift_dir_y','lift_dir_z',
    'drag_fx_n','drag_fy_n','drag_fz_n','lift_fx_n','lift_fy_n','lift_fz_n',
    'vertical_mps','apo_m','peri_m','ecc','inc_deg','orbit_bound','stage_fuel_kg','stage_fuel_cap_kg','stage_fuels_kg',
    'mass_nonfuel_kg','payload_mass_kg',
    'hottest_shield_k','peak_flux_wm2','total_loss_kg','ablator_fraction','shield_coverage','critical_k','critical_limit_k',
    'critical_part_id','critical_shield_prot','chute_too_hot','heat_flux_wm2','heat_temp_k',
    'min_joint_strength_n','joint_utilization','damaged_joint_count',
    'part_ids','part_temps_k','part_ablated_kg','part_limits_k','part_core_k','part_mass_kg','part_fuel_kg',
    'part_forces_n','part_points_m'
)
$header = $headerCols -join ','
if ($headerCols.Count -ne 85) { throw "Test header must have 85 columns, got $($headerCols.Count)" }
function Row([double]$t, [double]$mach, [double]$q, [string]$vessel = 'Vessel_1', [int]$limited = 0, [double]$aoa = 4.0,
             [double]$omega = 0.0, [double]$heatK = 600.0, [double]$joint = 0.42, [int]$dmg = 0, [int]$chute = 0,
             [double]$vz = -12.5, [int]$bound = 1, [string]$guid = '63B80E274F8243C3B208CAA249EBBF31') {
    $f = @(
        (F $t), '"Foundry-1"', ('"' + $vessel.Replace('"', '""') + '"'), ('"' + $guid + '"'), '0',
        '1201.5', '1.2249', '101311.5', '288.14', '340.29', (F ($mach * 340.0)), (F $mach), (F $q), (F $aoa), '-0.5',
        '143384', '124034', '0.5', '2400000', '400000', '30000', '1200', '500000', '-2.3', '220.5', '0.1', '-0.1', '0.0', '6.5',
        '1.1036', '0.0963', '0.1909', '11.0', '3.75', $limited.ToString($inv),
        (F $omega), (F ($omega * 0.5)), (F (-$omega * 0.25)),
        '0.6', '0', '-0.8', '0.8', '0', '0.6',
        '240000', '0', '-320000', '32000', '0', '24000',
        (F $vz), '200000', '190000', '0.001', '5.0', $bound.ToString($inv),
        '100000', '150000', '100000.000000|20000.000000|5000.000000', '50000', '0',
        '1400', '1200000', '12.5', '0.9', '0.95', (F $heatK), '1500', '"heat_shield"', '0.5', $chute.ToString($inv), '1200000', (F $heatK),
        '2000000', (F $joint), $dmg.ToString($inv),
        'nose_cone|tank_l|fin_basic', ((F $heatK) + '|410.50|350.00'), '0|1.5|0', '1200.00|1500.00|1500.00',
        '-1.00|400.50|-1.00', '120.5|2500.75|80.25', '0|1000.5|0',
        '1000:0:0|0:500:-2000|2500:0:0', '0:0:1|0:0:2|0:0:-1.5'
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
if (!(Near $j.latest.omega_x_rad_s 0) -or @($j.latest.part_ids).Count -ne 3) { throw "Extended row arrays were not parsed in live mode" }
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
$row5 = Row 0.4 0.5 25000 'Vessel_1' 1 12.5 0.0 1450.0 0.9 2 1
[IO.File]::AppendAllText($fileC, $row4.Substring(25) + "`n" + "garbage,line,too,short`n" + $row5 + "`n")
if (!$p.WaitForExit(15000) -or $p.ExitCode -ne 0) { throw "Tail snapshot failed code=$($p.ExitCode)" }
$j = Get-Content (Join-Path $dirB 'tail.json') -Raw -Encoding UTF8 | ConvertFrom-Json
if ($j.rows -ne 5 -or $j.skipped -ne 1) { throw "Tail rows/skipped mismatch: rows=$($j.rows) skipped=$($j.skipped)" }
if (!(Near $j.latest.mach 0.5) -or !(Near $j.latest.q_pa 25000) -or $j.latest.limited -ne 1) { throw "Tail latest mismatch" }
if (!(Near $j.stats.max_mach 0.5) -or !(Near $j.stats.max_q_pa 25000) -or $j.stats.limited_rows -ne 1) { throw "Tail stats mismatch" }
if (!(Near $j.stats.max_critical_k 1450) -or !(Near $j.stats.max_joint_utilization 0.9)) { throw "Tail thermal/structure stats mismatch" }
if ($j.stats.alarm_samples -ne 1 -or $j.stats.critical_alarm_samples -ne 1 -or !(Near $j.stats.first_alarm_time_s 0.4) -or !(Near $j.stats.last_alarm_time_s 0.4)) { throw "Tail alarm trace stats mismatch" }
if (@($j.alarms).Count -lt 3) { throw "Tail thermal/structure alarms were not raised" }
if ((Get-Item $pngB).Length -lt 10000) { throw 'Empty tail snapshot' }

# 3. Replay: --file, quoted vessel with comma and quote, missing trailing newline, no telemetry dir.
$rep = Join-Path $root 'replay.csv'
$rows = @(
    (Row 1.0 0.3 1000 'Vessel "A", 2' 0 2.0),
    (Row 1.5 0.9 9000 'Vessel "A", 2' 1 8.0),
    (Row 2.0 0.6 4000 'Vessel "A", 2' 0 5.0)
)
[IO.File]::WriteAllText($rep, $header + "`n" + ($rows -join "`n"))
$pngR = Join-Path $root 'replay.png'
$noTel = Join-Path $root 'no-telemetry'
$j = Wait-Snapshot "--file `"$rep`" --telemetry-dir `"$noTel`" --snapshot `"$pngR`" --timeout 10" (Join-Path $root 'replay.json') $pngR
if ($j.mode -ne 'history' -or $j.state -ne 'HISTORY' -or $j.rows -ne 3 -or $j.skipped -ne 0) { throw "Replay mode/rows mismatch: rows=$($j.rows) skipped=$($j.skipped)" }
if ($j.latest.vessel -ne 'Vessel "A", 2') { throw "Quoted vessel parse mismatch: [$($j.latest.vessel)]" }
if (!(Near $j.latest.mach 0.6) -or !(Near $j.stats.max_mach 0.9) -or $j.stats.limited_rows -ne 1) { throw "Replay stats mismatch" }
if ($j.view -ne 'flow' -or $j.geometry.source -ne 'fallback' -or $j.geometry.part_count -lt 5) { throw "Replay should fall back to schematic geometry in flow view" }
if ($j.links.telemetry.linked) { throw "Replay without telemetry directory should not link" }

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
    '0,0.000000,0.000000,1.000000,nose_cone,0,0.000000,0.000000,2.250000,1.400000,1.400000,1.500000,0,0,0,1,0.000000,0.000000,3',
    '0,0.000000,0.000000,1.000000,tank_l,0,0.000000,0.000000,0.000000,2.000000,2.000000,3.000000,0,0,0,1,0.000000,0.000000,1',
    '0,0.000000,0.000000,1.000000,fin_basic,0,1.200000,0.000000,-0.500000,0.150000,2.000000,1.800000,0,0,0,1,2.000000,0.000000,8',
    '1,0.000000,0.000000,0.500000,tank_m,1,0.000000,0.000000,2.500000,1.200000,1.200000,2.000000,0,0,0,1,0.000000,0.000000,1'
)
[IO.File]::WriteAllText($partsG, $partsHeader + "`n" + ($partsRows -join "`n") + "`n")
$pngG = Join-Path $dirG 'flow.png'
$j = Wait-Snapshot "--file `"$csvG`" --telemetry-dir `"$noTel`" --view flow --cursor maxq --snapshot `"$pngG`" --timeout 10" (Join-Path $dirG 'flow.json') $pngG
if ($j.view -ne 'flow' -or $j.rows -ne 3 -or $j.skipped -ne 0) { throw "Flow snapshot mismatch: view=$($j.view) rows=$($j.rows)" }
if ($j.geometry.source -ne 'parts' -or $j.geometry.part_count -ne 3 -or $j.geometry.block_stage -ne 0 -or !(Near $j.geometry.length_m 4.5)) {
    throw "Geometry sidecar mismatch: source=$($j.geometry.source) parts=$($j.geometry.part_count) block=$($j.geometry.block_stage) len=$($j.geometry.length_m)"
}
if (!(Near $j.latest.mach 1.5) -or !(Near $j.latest.q_pa 30000) -or $j.cursor -ne 1) { throw "maxq cursor mismatch: cursor=$($j.cursor) mach=$($j.latest.mach)" }
$pngT = Join-Path $dirG 'telemetry.png'
$j = Wait-Snapshot "--file `"$csvG`" --telemetry-dir `"$noTel`" --view telemetry --cursor 0.2 --snapshot `"$pngT`" --timeout 10" (Join-Path $dirG 'telemetry.json') $pngT
if ($j.view -ne 'telemetry' -or !(Near $j.latest.mach 0.9) -or $j.cursor -ne 2 -or $j.geometry.part_count -ne 3) { throw "Telemetry replay mismatch" }

# 5. Extensions 1-3: thermal/structure, attitude/force vectors/parts, telemetry samples + events link.
$dirX = Join-Path $root 'ext'
New-Item -ItemType Directory -Path $dirX | Out-Null
$csvX = Join-Path $dirX 'flight-aero-20260103-000000-001.csv'
$rowsX = @(
    (Row 0.0 0.5 1000 'Vessel_1' 0 2.0 0.0 600.0 0.2 0 0 -12.0 1),
    (Row 0.1 1.5 30000 'Vessel_1' 0 4.0 0.4 1450.0 0.9 2 1 -12.5 1),
    (Row 0.2 0.9 12000 'Vessel_1' 0 4.0 0.8 1300.0 0.8 2 1 -13.0 1)
)
[IO.File]::WriteAllText($csvX, $header + "`n" + ($rowsX -join "`n") + "`n")
$partsX = Join-Path $dirX 'flight-aero-20260103-000000-001.parts.csv'
[IO.File]::WriteAllText($partsX, $partsHeader + "`n" + ($partsRows[0..2] -join "`n") + "`n")
$telDir = Join-Path $root 'Telemetry\Flights'
New-Item -ItemType Directory -Path $telDir | Out-Null
$telHeader = 'utc,universe_sec,vessel_guid,vessel,soi,altitude_m,speed_mps,vertical_mps,apo_m,peri_m,ecc,inc_deg,mass_kg,fuel_kg,stage,throttle,thrust_n,accel_mps2,q_pa,ec,ec_cap,heat_flux_wm2,heat_k,guidance_kind,guidance_phase,node_dv_mps,sas_mode,flags,state_version'
function TelRow([double]$t, [string]$guid = '63B80E274F8243C3B208CAA249EBBF31', [double]$vz = -10.5) {
    return (@('2026-12-28T00:00:00', (F $t), ('"' + $guid + '"'), '"Foundry-1"', '"Foundry-1"', '1201.5', '150.0', (F $vz),
        '200000', '195000', '0.002', '5.0', '150000', '100000', '0', '0.5', '2400000', '12.5', '4000', '450', '500',
        '1250000', '1420', '1', '1', '120', '2', '28', '1') -join ',')
}
$telSamples = Join-Path $telDir 'flight-20260103-000000-ABC123-samples.csv'
$telEvents = Join-Path $telDir 'flight-20260103-000000-ABC123-events.csv'
$telRows = @(
    (TelRow 0.0 '63B80E274F8243C3B208CAA249EBBF31' -10.0),
    (TelRow 0.1 '63B80E274F8243C3B208CAA249EBBF31' -10.5),
    (TelRow 0.1 'AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA' -999.0),
    (TelRow 0.2 '63B80E274F8243C3B208CAA249EBBF31' -11.0),
    (TelRow 50.0 '63B80E274F8243C3B208CAA249EBBF31' -77.0)
)
[IO.File]::WriteAllText($telSamples, $telHeader + "`n" + ($telRows -join "`n") + "`n")
$evHeader = 'utc,universe_sec,vessel_guid,vessel,kind,warning,detail,mass_kg,fuel_kg'
$evRows = @(
    '2026-12-28T00:00:00,0.050000,"63B80E274F8243C3B208CAA249EBBF31","Vessel_1","STAGE",0,"stage 0 -> 1",150000,100000',
    '2026-12-28T00:00:00,0.050000,"AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA","Other","DOCK",0,"other vessel event",1,0',
    '2026-12-28T00:00:00,0.180000,"63B80E274F8243C3B208CAA249EBBF31","Vessel_1","APOAPSIS",1,"apoapsis 200.0 km",149000,99000'
)
[IO.File]::WriteAllText($telEvents, $evHeader + "`n" + ($evRows -join "`n") + "`n")
$pngX = Join-Path $dirX 'flow_load.png'
$j = Wait-Snapshot "--file `"$csvX`" --telemetry-dir `"$telDir`" --view flow --color load --cursor 0.1 --snapshot `"$pngX`" --timeout 10" (Join-Path $dirX 'flow_load.json') $pngX
if ($j.view -ne 'flow' -or $j.color_mode -ne 'load' -or $j.rows -ne 3 -or $j.skipped -ne 0) { throw "Extension flow snapshot mismatch" }
if (!(Near $j.latest.omega_x_rad_s 0.4) -or !(Near $j.latest.drag_dir_z -0.8) -or !(Near $j.latest.drag_fx_n 240000)) { throw "Attitude/force vector columns not parsed" }
if (!(Near $j.latest.vertical_mps -12.5) -or $j.latest.orbit_bound -ne 1 -or !(Near $j.latest.apo_m 200000) -or !(Near $j.latest.ecc 0.001)) { throw "Orbit columns not parsed" }
if (!(Near $j.latest.stage_fuel_kg 100000) -or @($j.latest.stage_fuels_kg).Count -ne 3) { throw "Stage fuel columns not parsed" }
if (!(Near $j.latest.critical_k 1450) -or !(Near $j.latest.critical_limit_k 1500) -or $j.latest.critical_part_id -ne 'heat_shield' -or $j.latest.chute_too_hot -ne 1) { throw "Thermal summary columns not parsed" }
if (!(Near $j.latest.joint_utilization 0.9) -or $j.latest.damaged_joint_count -ne 2 -or !(Near $j.latest.min_joint_strength_n 2000000)) { throw "Structure columns not parsed" }
if (@($j.latest.part_ids).Count -ne 3 -or !(Near $j.latest.part_temps_k[0] 1450) -or !(Near $j.parts[0].force_mag_n 1000) -or !(Near $j.parts[2].force_mag_n 2500)) { throw "Per-part arrays not parsed" }
if (!(Near $j.thermal.peak_flux_wm2 1200000) -or !(Near $j.thermal.ablator_fraction 0.9) -or !(Near $j.thermal.shield_coverage 0.95) -or !(Near $j.thermal.hottest_shield_k 1400)) { throw "Thermal section mismatch" }
if (!(Near $j.structure.joint_utilization 0.9) -or $j.structure.damaged_joint_count -ne 2) { throw "Structure section mismatch" }
$alarmText = (@($j.alarms) | ForEach-Object { $_.text }) -join ' | '
if (@($j.alarms).Count -lt 3 -or $alarmText -notmatch 'CHUTE HOT' -or $alarmText -notmatch 'HEAT' -or $alarmText -notmatch 'JOINT') { throw "Alarms mismatch: $alarmText" }
if ([Math]::Abs($j.attitude.quat_x) + [Math]::Abs($j.attitude.quat_y) + [Math]::Abs($j.attitude.quat_z) -lt 1e-6) { throw "Integrated attitude did not rotate" }
if (-not $j.links.telemetry.linked -or !(Near $j.links.telemetry.sample.universe_sec 0.1)) { throw "Telemetry sample was not linked by guid+time" }
if (!(Near $j.links.telemetry.sample.vertical_mps -10.5) -or !(Near $j.links.telemetry.sample.accel_mps2 12.5) -or !(Near $j.links.telemetry.sample.ec 450) -or !(Near $j.links.telemetry.sample.ec_cap 500)) { throw "Linked telemetry scalar fields mismatch" }
if ($j.links.telemetry.sample.sas_name -ne 'PROGRADE' -or $j.links.telemetry.sample.guidance_kind_name -ne 'ASCENT' -or $j.links.telemetry.sample.guidance_phase_name -ne 'GravityTurn') { throw "Linked guidance/SAS names mismatch" }
if (!(Near $j.links.telemetry.sample.node_dv_mps 120) -or !(Near $j.links.telemetry.sample.heat_flux_wm2 1250000) -or !(Near $j.links.telemetry.sample.heat_k 1420)) { throw "Linked node/heat fields mismatch" }
if ($j.links.telemetry.events_total -ne 2 -or @($j.links.telemetry.events).Count -ne 1 -or $j.links.telemetry.events[0].kind -ne 'STAGE') { throw "Linked events mismatch: total=$($j.links.telemetry.events_total) near=$(@($j.links.telemetry.events).Count)" }
if (!(Near $j.stats.max_heat_flux_wm2 1200000) -or !(Near $j.stats.max_critical_k 1450) -or !(Near $j.stats.max_joint_utilization 0.9)) { throw "Extended session stats mismatch" }
if ($j.stats.alarm_samples -ne 2 -or $j.stats.critical_alarm_samples -ne 2 -or !(Near $j.stats.first_alarm_time_s 0.1) -or !(Near $j.stats.last_alarm_time_s 0.2)) { throw "Extended alarm trace stats mismatch" }
if ($null -ne $j.hover) { throw "hover should be null without --hover" }
if (!(Near $j.stats.max_heat_flux_time_s 0.0) -or !(Near $j.stats.max_critical_k_time_s 0.1) -or !(Near $j.stats.max_joint_utilization_time_s 0.1)) { throw "Peak stat timing mismatch" }
$massG = 143384 * 9.80665
if (!(Near $j.derived.ld_ratio 0.075) -or !(Near $j.derived.cda_m2 12.1396) -or !(Near $j.derived.load_g (500000 / $massG)) -or !(Near $j.derived.decel_g (400000 / $massG)) -or !(Near $j.derived.tw_ratio (2400000 / $massG))) { throw "Derived aero metrics mismatch" }
if (!(Near $j.derived.ballistic_coeff_kg_m2 (143384 / 12.1396)) -or $j.derived.has_cp_offset -ne $true -or $j.derived.cp_com_stable -ne $false) { throw "Derived ballistic/CP flags mismatch" }
if (!(Near $j.geometry.com_m[2] 1.0) -or !(Near $j.derived.cp_com_dz_m -5.5) -or !(Near $j.derived.cp_com_margin_d (-5.5 / 3.75)) -or !(Near $j.derived.cp_com_dr_m 0.1)) { throw "CP-COM stability metrics mismatch" }
if (!(Near $j.parts[0].arm_m[2] 0.0) -or !(Near $j.parts[0].moment_y_nm 0.0) -or !(Near $j.parts[1].moment_nm[0] -500.0) -or !(Near $j.parts[2].arm_m[2] -2.5) -or !(Near $j.parts[2].moment_y_nm -6250.0)) { throw "Per-part arm/moment mismatch" }
if ($null -ne $j.selected_part) { throw "selected_part should be null without --select" }

$pngP = Join-Path $dirX 'parts.png'
$j = Wait-Snapshot "--file `"$csvX`" --telemetry-dir `"$telDir`" --view parts --cursor 0.1 --snapshot `"$pngP`" --timeout 10" (Join-Path $dirX 'parts.json') $pngP
if ($j.view -ne 'parts' -or $j.geometry.source -ne 'parts' -or $j.geometry.part_count -ne 3) { throw "PARTS view snapshot mismatch" }
if ($j.parts[0].part_id -ne 'nose_cone' -or $j.parts[0].limit_k -ne 1200 -or !(Near $j.parts[0].temp_k 1450) -or !(Near $j.parts[0].force_n[0] 1000) -or !(Near $j.parts[0].point_m[2] 1)) { throw "Per-part JSON rows mismatch" }
if (-not $j.links.telemetry.linked -or $j.links.telemetry.sample.sas_mode -ne 2) { throw "PARTS view telemetry link mismatch" }

# 5b. Display content: selected part detail (hot core), moment sort, CP-COM + derived metrics.
$pngSelP = Join-Path $dirX 'parts_selected.png'
$j = Wait-Snapshot "--file `"$csvX`" --telemetry-dir `"$telDir`" --view parts --cursor 0.1 --select tank_l --snapshot `"$pngSelP`" --timeout 10" (Join-Path $dirX 'parts_selected.json') $pngSelP
if ($j.selected_part.part_id -ne 'tank_l' -or $j.selected_part.stage -ne 0 -or !(Near $j.selected_part.temp_k 410.5) -or !(Near $j.selected_part.core_k 400.5) -or !(Near $j.selected_part.limit_k 1500) -or !(Near $j.selected_part.moment_nm[0] -500.0) -or !(Near $j.selected_part.arm_m[2] 1.0)) { throw "Selected part detail mismatch" }
$pngSelF = Join-Path $dirX 'flow_selected.png'
$j = Wait-Snapshot "--file `"$csvX`" --telemetry-dir `"$telDir`" --view flow --color load --cursor 0.1 --select fin_basic --snapshot `"$pngSelF`" --timeout 10" (Join-Path $dirX 'flow_selected.json') $pngSelF
if ($j.selected_part.part_id -ne 'fin_basic' -or $j.selected_part.flags -ne 8 -or !(Near $j.selected_part.dims_m[0] 0.15) -or !(Near $j.selected_part.moment_y_nm -6250.0) -or !(Near $j.selected_part.force_n[0] 2500.0)) { throw "Selected flow part detail mismatch" }
$pngSelS = Join-Path $dirX 'parts_small.png'
$j = Wait-Snapshot "--file `"$csvX`" --telemetry-dir `"$telDir`" --view parts --size 1140x820 --cursor 0.1 --select fin_basic --snapshot `"$pngSelS`" --timeout 10" (Join-Path $dirX 'parts_small.json') $pngSelS
if ($j.selected_part.part_id -ne 'fin_basic' -or (Get-Item $pngSelS).Length -lt 10000) { throw "Small-size selected PARTS snapshot mismatch" }

# 6. Legacy 35-column CSV still parses; missing layers stay unavailable without alarms.
$dirL = Join-Path $root 'legacy'
New-Item -ItemType Directory -Path $dirL | Out-Null
$legacyHeader = ($headerCols[0..34] -join ',')
$legacyRows = @(
    (((Row 1.0 0.4 2000 'Legacy' 0 2.0).Split(','))[0..34] -join ','),
    (((Row 1.1 0.6 4000 'Legacy' 0 3.0).Split(','))[0..34] -join ',')
)
$csvL = Join-Path $dirL 'flight-aero-20260104-000000-001.csv'
[IO.File]::WriteAllText($csvL, $legacyHeader + "`n" + ($legacyRows -join "`n") + "`n")
$pngL = Join-Path $dirL 'legacy_parts.png'
$j = Wait-Snapshot "--file `"$csvL`" --telemetry-dir `"$noTel`" --view parts --cursor 1.1 --snapshot `"$pngL`" --timeout 10" (Join-Path $dirL 'legacy_parts.json') $pngL
if ($j.view -ne 'parts' -or $j.rows -ne 2 -or $j.skipped -ne 0 -or !(Near $j.latest.mach 0.6)) { throw "Legacy CSV parse mismatch" }
if (@($j.latest.part_ids).Count -ne 0 -or @($j.parts).Count -ne 0 -or @($j.alarms).Count -ne 0) { throw "Legacy row should not invent per-part/alarm data" }
if (!(Near $j.latest.omega_x_rad_s 0) -or $j.links.telemetry.linked) { throw "Legacy row should keep zero/default extensions" }
if ($j.geometry.source -ne 'fallback') { throw "Legacy CSV without parts sidecar should use schematic geometry" }
if ($null -ne $j.latest.applied_scale) { throw "Legacy records must not invent raw loads" }
if ($j.stats.alarm_samples -ne 0 -or $j.stats.critical_alarm_samples -ne 0 -or !(Near $j.stats.first_alarm_time_s 0) -or !(Near $j.stats.last_alarm_time_s 0)) { throw "Legacy CSV should have no alarm trace" }

# 7. Interactive telemetry charts: hover probe, click-to-jump, PARTS row probes, alarm trace.
$dirT = Join-Path $root 'charts'
New-Item -ItemType Directory -Path $dirT | Out-Null
$csvT = Join-Path $dirT 'flight-aero-20260105-000000-001.csv'
$rowsT = @(
    (Row 0.0 0.5 1000 'Vessel_1' 0 1.0 0.0 600.0 0.2 0 0 -12.0 1),
    (Row 20.0 0.9 4000 'Vessel_1' 0 2.0 0.0 700.0 0.3 0 0 -12.0 1),
    (Row 40.0 1.3 9000 'Vessel_1' 0 3.0 0.0 1300.0 0.8 0 0 -12.0 1),
    (Row 60.0 1.7 16000 'Vessel_1' 0 4.0 0.0 1400.0 0.9 1 0 -12.0 1),
    (Row 80.0 2.1 25000 'Vessel_1' 0 5.0 0.0 1450.0 0.95 2 1 -12.0 1),
    (Row 100.0 2.5 36000 'Vessel_1' 0 6.0 0.0 900.0 0.4 0 0 -12.0 1)
)
[IO.File]::WriteAllText($csvT, $header + "`n" + ($rowsT -join "`n") + "`n")
$pngCT = Join-Path $dirT 'telemetry.png'
$j = Wait-Snapshot "--file `"$csvT`" --telemetry-dir `"$noTel`" --view telemetry --size 1360x900 --cursor 100 --snapshot `"$pngCT`" --timeout 10" (Join-Path $dirT 'telemetry.json') $pngCT
if ($j.rows -ne 6 -or $j.cursor -ne 5 -or $null -ne $j.hover) { throw "Chart fixture baseline mismatch" }
if ($j.stats.alarm_samples -ne 3 -or $j.stats.critical_alarm_samples -ne 1 -or !(Near $j.stats.first_alarm_time_s 40) -or !(Near $j.stats.last_alarm_time_s 80)) { throw "Alarm trace fixture mismatch" }

$pngHM = Join-Path $dirT 'hover_mach.png'
$j = Wait-Snapshot "--file `"$csvT`" --telemetry-dir `"$noTel`" --view telemetry --size 1360x900 --cursor 100 --hover 272,320 --snapshot `"$pngHM`" --timeout 10" (Join-Path $dirT 'hover_mach.json') $pngHM
if ($j.hover.target -ne 'chart' -or $j.hover.chart -ne 'mach' -or $j.hover.chart_index -ne 0 -or $j.hover.sample_index -ne 3 -or !(Near $j.hover.time_s 60) -or $j.cursor -ne 5) { throw "Mach hover probe mismatch: $($j.hover | ConvertTo-Json -Compress)" }
$pngHQ = Join-Path $dirT 'hover_q.png'
$j = Wait-Snapshot "--file `"$csvT`" --telemetry-dir `"$noTel`" --view telemetry --size 1360x900 --cursor 100 --hover 764,320 --snapshot `"$pngHQ`" --timeout 10" (Join-Path $dirT 'hover_q.json') $pngHQ
if ($j.hover.chart -ne 'q' -or $j.hover.chart_index -ne 1 -or $j.hover.sample_index -ne 3 -or !(Near $j.hover.time_s 60)) { throw "Q hover probe mismatch: $($j.hover | ConvertTo-Json -Compress)" }
$pngHA = Join-Path $dirT 'hover_angles.png'
$j = Wait-Snapshot "--file `"$csvT`" --telemetry-dir `"$noTel`" --view telemetry --size 1360x900 --cursor 100 --hover 272,649 --snapshot `"$pngHA`" --timeout 10" (Join-Path $dirT 'hover_angles.json') $pngHA
if ($j.hover.chart -ne 'angles' -or $j.hover.chart_index -ne 2 -or $j.hover.sample_index -ne 3 -or !(Near $j.hover.time_s 60)) { throw "Angles hover probe mismatch: $($j.hover | ConvertTo-Json -Compress)" }
$pngHP = Join-Path $dirT 'hover_polar.png'
$j = Wait-Snapshot "--file `"$csvT`" --telemetry-dir `"$noTel`" --view telemetry --size 1360x900 --cursor 100 --hover 800,650 --snapshot `"$pngHP`" --timeout 10" (Join-Path $dirT 'hover_polar.json') $pngHP
if ($j.hover.chart -ne 'polar' -or $j.hover.chart_index -ne 3 -or $j.hover.sample_index -ne 3 -or !(Near $j.hover.time_s 60)) { throw "Polar hover probe mismatch: $($j.hover | ConvertTo-Json -Compress)" }

$pngCM = Join-Path $dirT 'click_mach.png'
$j = Wait-Snapshot "--file `"$csvT`" --telemetry-dir `"$noTel`" --view telemetry --size 1360x900 --cursor 100 --click 272,320 --snapshot `"$pngCM`" --timeout 10" (Join-Path $dirT 'click_mach.json') $pngCM
if ($j.cursor -ne 3 -or !(Near $j.latest.universe_s 60) -or $j.state -ne 'HISTORY' -or $null -ne $j.hover) { throw "Chart click jump mismatch: cursor=$($j.cursor) time=$($j.latest.universe_s)" }

$pngPH = Join-Path $dirX 'parts_hover_row.png'
$j = Wait-Snapshot "--file `"$csvX`" --telemetry-dir `"$telDir`" --view parts --size 1360x900 --cursor 0.1 --hover 100,245 --snapshot `"$pngPH`" --timeout 10" (Join-Path $dirX 'parts_hover_row.json') $pngPH
if ($j.hover.target -ne 'part' -or $j.hover.part_id -ne 'fin_basic' -or $null -ne $j.selected_part) { throw "PARTS row hover probe mismatch: $($j.hover | ConvertTo-Json -Compress)" }
$pngPC = Join-Path $dirX 'parts_click_row.png'
$j = Wait-Snapshot "--file `"$csvX`" --telemetry-dir `"$telDir`" --view parts --size 1360x900 --cursor 0.1 --click 100,245 --snapshot `"$pngPC`" --timeout 10" (Join-Path $dirX 'parts_click_row.json') $pngPC
if ($j.selected_part.part_id -ne 'fin_basic' -or !(Near $j.selected_part.moment_y_nm -6250) -or $null -ne $j.hover) { throw "PARTS row click probe mismatch" }

# 8. Offline SU2 CFD reference view: heatmap/surface charts, nearest-Mach selection, pinned case.
$cfdDir = (Resolve-Path (Join-Path $PSScriptRoot "..\..\Tools\AeroReferenceData\cfd")).Path
$dirC = Join-Path $root 'cfd'
New-Item -ItemType Directory -Path $dirC | Out-Null
$pngC1 = Join-Path $dirC 'cfd_m2.png'
$j = Wait-Snapshot "--file `"$csvT`" --telemetry-dir `"$noTel`" --view cfd --cfd-dir `"$cfdDir`" --cfd-case cylinder_m2 --cursor 40 --snapshot `"$pngC1`" --timeout 15" (Join-Path $dirC 'cfd_m2.json') $pngC1
if ($j.view -ne 'cfd' -or $null -eq $j.cfd) { throw "CFD view snapshot missing cfd block" }
if ($j.cfd.case -ne 'cylinder_m2' -or !(Near $j.cfd.mach 2.0) -or $j.cfd.pinned -ne $true -or $j.cfd.loaded -ne 2) { throw "CFD pinned case mismatch: $($j.cfd | ConvertTo-Json -Compress)" }
if (!(Near $j.cfd.cd 1.471882) -or $j.cfd.surface_points -ne 128 -or $j.cfd.field_nx -ne 73 -or $j.cfd.field_ny -ne 65 -or $j.cfd.contours -lt 3) { throw "CFD M2 dataset metadata mismatch" }
if ($j.cfd.cp_max -lt 1.0 -or $j.cfd.cp_min -gt 0.0 -or $j.cfd.field_mach_max -lt 2.0 -or $j.cfd.mesh_cells -ne 16384 -or $j.cfd.iterations -ne 8000) { throw "CFD M2 field ranges mismatch" }
if ((Get-Item $pngC1).Length -lt 20000) { throw "CFD field snapshot looks empty" }
$pngC2 = Join-Path $dirC 'cfd_m03_nearest.png'
$j = Wait-Snapshot "--file `"$csvT`" --telemetry-dir `"$noTel`" --view cfd --cfd-dir `"$cfdDir`" --cursor 0 --snapshot `"$pngC2`" --timeout 15" (Join-Path $dirC 'cfd_m03_nearest.json') $pngC2
if ($j.cfd.case -ne 'cylinder_m03' -or $j.cfd.pinned -ne $false -or !(Near $j.cfd.mach 0.3) -or $j.cfd.cp_min -gt -0.5) { throw "CFD nearest-Mach (M0.3) mismatch: $($j.cfd | ConvertTo-Json -Compress)" }
$pngC3 = Join-Path $dirC 'cfd_m2_nearest.png'
$j = Wait-Snapshot "--file `"$csvT`" --telemetry-dir `"$noTel`" --view cfd --cfd-dir `"$cfdDir`" --cursor 80 --snapshot `"$pngC3`" --timeout 15" (Join-Path $dirC 'cfd_m2_nearest.json') $pngC3
if ($j.cfd.case -ne 'cylinder_m2' -or $j.cfd.pinned -ne $false) { throw "CFD nearest-Mach (M2.1) mismatch: $($j.cfd | ConvertTo-Json -Compress)" }
$pngC4 = Join-Path $dirC 'cfd_click_chip.png'
$j = Wait-Snapshot "--file `"$csvT`" --telemetry-dir `"$noTel`" --view cfd --cfd-dir `"$cfdDir`" --cursor 80 --click 566,211 --snapshot `"$pngC4`" --timeout 15" (Join-Path $dirC 'cfd_click_chip.json') $pngC4
if ($j.cfd.case -ne 'cylinder_m03' -or $j.cfd.pinned -ne $true) { throw "CFD case-chip click mismatch: $($j.cfd | ConvertTo-Json -Compress)" }


# 9. The three limiter fields follow the original 85 columns.
$csvCap = Join-Path $dirL 'flight-aero-20260104-000000-002.csv'
$rowCap = (Row 2.0 1.15 40000 'Capped' 1) + ',24000,150,0.5'
[IO.File]::WriteAllText($csvCap, $header + ",raw_force_n,raw_torque_nm,applied_scale`n" + $rowCap + "`n")
$pngCap = Join-Path $dirL 'cap.png'
$j = Wait-Snapshot "--file `"$csvCap`" --snapshot `"$pngCap`" --timeout 10" (Join-Path $dirL 'cap.json') $pngCap
if ($j.latest.raw_force_n -ne 24000 -or $j.latest.raw_torque_nm -ne 150 -or $j.latest.applied_scale -ne 0.5) { throw "Raw loads missing" }

# 10. Aircraft sidecar: +X up / +Z nose geometry is displayed upright/horizontal.
$dirF = Join-Path $root 'aircraft'
New-Item -ItemType Directory -Path $dirF | Out-Null
$csvF = Join-Path $dirF 'flight-aero-20260105-000000-001.csv'
[IO.File]::WriteAllText($csvF, $header + "`n" + (Row 0.0 0.7 20000 'f35a') + "`n" + (Row 0.1 0.8 25000 'f35a') + "`n")
$partsF = Join-Path $dirF 'flight-aero-20260105-000000-001.parts.csv'
$partsHeaderF = $partsHeader + ',parent_name,component_kind,component_index'
$partsRowsF = @(
    '0,0.000000,0.000000,-0.735000,f35a,0,0.000000,0.000000,0.000000,3.323000,10.722000,15.670000,0,0,0,1,42.700000,0.000000,0,, -1,0',
    '0,0.000000,0.000000,-0.735000,FuselageCenter,0,0.000000,0.000000,-0.500000,1.850000,2.150000,3.900000,0,0,0,1,0.000000,0.000000,32,f35a,0,0',
    '0,0.000000,0.000000,-0.735000,WingInnerR,0,-0.320000,1.860000,0.050000,0.240000,2.780000,4.400000,0,0,0,1,12.500000,0.000000,32,f35a,3,8',
    '0,0.000000,0.000000,-0.735000,Nozzle,0,0.000000,0.000000,-6.950000,1.050000,1.050000,1.800000,0,0,0,1,0.000000,0.000000,32,f35a,6,18'
)
[IO.File]::WriteAllText($partsF, $partsHeaderF + "`n" + ($partsRowsF -join "`n") + "`n")
$pngF = Join-Path $dirF 'aircraft_flow3d.png'
$j = Wait-Snapshot "--file `"$csvF`" --telemetry-dir `"$noTel`" --view flow --cursor 0.1 --snapshot `"$pngF`" --timeout 10" (Join-Path $dirF 'aircraft_flow3d.json') $pngF
if ($j.geometry.is_aircraft -ne $true -or $j.attitude.frame -ne 'aircraft-up-x') { throw "Aircraft display frame mismatch: is_aircraft=$($j.geometry.is_aircraft) frame=$($j.attitude.frame)" }
if ($j.geometry.part_count -ne 4) { throw "Aircraft component geometry count mismatch: $($j.geometry.part_count)" }

# 11. Large replay: streaming parse keeps at most MaxSamples+TrimBatch rows.
$dirM = Join-Path $root 'memory'
New-Item -ItemType Directory -Path $dirM | Out-Null
$csvM = Join-Path $dirM 'flight-aero-20260106-000000-001.csv'
$swM = New-Object IO.StreamWriter($csvM, $false, [Text.UTF8Encoding]::new($false))
try {
    $swM.WriteLine($header)
    for ($i = 0; $i -lt 12000; $i++) {
        $swM.WriteLine((Row (0.1 * $i) (0.2 + 0.00005 * $i) (1000 + $i) 'LargeReplay'))
    }
} finally { $swM.Dispose() }
$pngM = Join-Path $dirM 'large.png'
$j = Wait-Snapshot "--file `"$csvM`" --telemetry-dir `"$noTel`" --view parts --snapshot `"$pngM`" --timeout 20" (Join-Path $dirM 'large.json') $pngM
if ($j.rows -gt 8200 -or $j.rows -lt 8000) { throw "Large replay was not trimmed to the bounded window: rows=$($j.rows)" }
if ($j.skipped -ne 0 -or !(Near $j.latest.universe_s 1199.9)) { throw "Large replay tail mismatch: skipped=$($j.skipped) t=$($j.latest.universe_s)" }
if ($j.memory.working_set_mb -ge 300) { throw "Large replay memory too high: $($j.memory.working_set_mb) MB" }
Write-Output ("Large replay memory: rows={0} working_set={1:N1} MB managed={2:N1} MB" -f $j.rows, $j.memory.working_set_mb, $j.memory.managed_mb)

# 12. Per-airframe-component / per-hull loads: parse, display mode and JSON export.
$dirC = Join-Path $root 'components'
New-Item -ItemType Directory -Path $dirC | Out-Null
$csvC = Join-Path $dirC 'flight-aero-20260107-000000-001.csv'
$partsC = Join-Path $dirC 'flight-aero-20260107-000000-001.parts.csv'
$compC = 'FuselageCenter:1200:0:-800:0:0:-0.5:0.1|WingInnerR:4000:0:-1200:-0.32:1.86:0.05:1.2|Nozzle:0:0:-500:0:0:-6.95:0.02|VerticalTailL:0:-600:-100:0.5:-1.42:-5.735:0.2'
$rowsC = @(
    ((Row 0.0 0.7 20000 'f35a') + ',24000,150,0.5,' + $compC),
    ((Row 0.1 0.8 25000 'f35a') + ',26000,160,0.45,' + $compC)
)
[IO.File]::WriteAllText($csvC, $header + ",raw_force_n,raw_torque_nm,applied_scale,aircraft_components`n" + ($rowsC -join "`n") + "`n")
[IO.File]::WriteAllText($partsC, $partsHeaderF + "`n" + ($partsRowsF -join "`n") + "`n")
$pngC = Join-Path $dirC 'components_flow.png'
$j = Wait-Snapshot "--file `"$csvC`" --telemetry-dir `"$noTel`" --view flow --color comp --cursor 0.1 --snapshot `"$pngC`" --timeout 10" (Join-Path $dirC 'components_flow.json') $pngC
if ($j.color_mode -ne 'component' -or $j.geometry.is_aircraft -ne $true -or $j.attitude.frame -ne 'aircraft-up-x') {
    throw "Component loads mode/frame mismatch: color=$($j.color_mode) aircraft=$($j.geometry.is_aircraft) frame=$($j.attitude.frame)"
}
if (@($j.aircraft_components).Count -ne 4) { throw "Aircraft component load count mismatch: $(@($j.aircraft_components).Count)" }
$wingC = @($j.aircraft_components | Where-Object { $_.name -eq 'WingInnerR' })[0]
if ($null -eq $wingC -or !(Near $wingC.force_mag_n 4176.122) -or !(Near $wingC.force_n[0] 4000) -or !(Near $wingC.cl 1.2)) {
    throw "WingInnerR component load mismatch: mag=$($wingC.force_mag_n)"
}
$wingP = @($j.aircraft_components | Where-Object { $_.name -eq 'WingInnerR' })[0]
if (!(Near $wingP.point_m[0] -0.32) -or !(Near $wingP.point_m[2] 0.05)) { throw "WingInnerR component point mismatch" }

Write-Output "AeroMonitor live rotation, incremental tail, malformed-row recovery, replay, flow 2D/3D geometry, thermal/structure layer, attitude/force vectors, per-part loads, per-component/hull loads, telemetry link, chart probes, alarms, offline CFD, legacy compatibility, aircraft upright display and bounded-memory large replay passed. $root"
