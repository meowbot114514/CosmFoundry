$ErrorActionPreference = 'Stop'
& "$PSScriptRoot\Start.cmd" --build
if ($LASTEXITCODE) { throw 'Monitor build failed' }
& (Join-Path $PSScriptRoot '..\..\Scripts\Test\StartTestMonitors.ps1')
$exe = (Resolve-Path "$PSScriptRoot\..\..\Saved\Tools\CosmFlightMonitor.exe").Path
$dir = Join-Path (Split-Path $exe) ("Test-" + [guid]::NewGuid().ToString('N'))
New-Item -Path $dir -ItemType Directory | Out-Null
$target = Join-Path $dir 'live-4.json'
function New-MonitorFrame([int]$Frame) {
    return @{pid=4; frame=$Frame; ms=11.1; intervals=10; worst_ms=80; hitches=1; total_hitches=$Frame
        worst_frame=$Frame; budget_ms=16.67; hitch_ms=50; over_budget=2; ram=2345; peak=3456
        p95=18.5; p99=25.0; ut=12.5; altitude_m=1201.5; speed_mps=150; map=0; eva=0; warp=1
        soi_radius_m=5000000; body_rotation_s=86400; stage=1; throttle=0.5; rails=0; landed=0
        soi_geometric=1; surface_speed_mps=140; body_tilt_deg=5; soi_parent=1
        orbit_apo_m=200000; orbit_peri_m=190000; orbit_e=0.001; orbit_period_s=5400
        docked=0; impact_damage=0; nearest_entity_m=12.5
        charge_cap_ec=500; joint_utilization=0.02; vessels=1; debris=0
        object_base=100; object_new=2; object_retained=1; gc_epoch=3; diagnosis='No alert'
        gpu_passes=@{'Pass, A'=2.25}; growth=1; ram_rate=70.1
        worst_areas=@{Vessel=55.2}; areas=@{Vessel=3.2}; tasks=@(
        @{id='test';title='Test';progress=0.5;status='RUNNING';step='Probe'}
    );events=@('start')
        task_kind='MANUAL'; task_phase='LANDED'; next_event=''; nav_target='none'
        autopilot_program='MANUAL CONTROL'; autopilot_phase='LANDED'; autopilot_owns=$false
        autopilot_has_attitude=$false; autopilot_attitude_error_deg=-1
        charge_capacity_ec=500; net_ec_per_s=0.4; heat_k=300; heat_limit_k=1500; heat_shield_coverage=0.5
        max_joint_utilization=0.02; total_dv_mps=1234; current_stage_dv_mps=900
        viz_panels_open=1; viz_hub_open=1; viz_panels='VESSEL'; viz_snapshot_ms=0.12; viz_paint_ms=0.05
        telemetry_export_on=$true; telemetry_export_file='flight-test-samples.csv'
        telemetry_samples=10; telemetry_events=2; telemetry_rotations=0
        telemetry_ring_samples=8; telemetry_ring_events=1; auto_export=1
        alarms=@(@{severity=1;text='LOW FUEL STAGE 0'})
        recent_events=@(@{epoch=1.5;kind='STAGE';vessel='Vessel_0';detail='stage 1 -> 0';warning=$false})
        jobs=@(@{id=2;thread=200;name='TerrainUpload';state='Running';queue=1.5;work=4.2;return=-1},
               @{id=1;thread=100;name='Telemetry';state='Saved';queue=0.02;work=0.8;return=12.5})
        objects=@('FActorComponent +2 GC2 3.5 KiB','/Game/ExamplePath')
    }
}
function Write-MonitorFrame([int]$Frame) {
    $data = New-MonitorFrame $Frame
    [IO.File]::WriteAllText($target, ($data | ConvertTo-Json -Depth 6 -Compress))
}
function Test-MonitorExit($Process) {
    if (!$Process.WaitForExit(8000) -or $Process.ExitCode -ne 0) { throw 'Monitor did not export' }
}
$viewer = Start-Process $exe -PassThru -WindowStyle Hidden -ArgumentList "--dir ""$dir"" --snapshot ""$dir\live.png"" --samples 2"
for ($i=0; $i -lt 40 -and !(Test-Path "$dir\viewer.pulse"); ++$i) { Start-Sleep -Milliseconds 150 }
if (!(Test-Path "$dir\viewer.pulse")) { throw 'Missing viewer heartbeat' }
Write-MonitorFrame 1
Start-Sleep -Milliseconds 900
[IO.File]::SetLastWriteTimeUtc($target,[DateTime]::UtcNow.AddSeconds(-8))
Start-Sleep -Milliseconds 700
[IO.File]::WriteAllText($target, '{')
Start-Sleep -Milliseconds 700
Write-MonitorFrame 2
Test-MonitorExit $viewer
$frames = @(Get-Content "$dir\live.jsonl" | ForEach-Object { ConvertFrom-Json $_ })
if ($frames.Count -ne 2 -or $frames[0].frame -ne 1 -or $frames[1].frame -ne 2 -or $frames[1].tasks[0].progress -ne 0.5) {
    throw 'Unexpected recording after reconnect'
}
$summary = Get-Content "$dir\live.json" -Raw -Encoding UTF8 | ConvertFrom-Json
if ($summary.state -ne 'live' -or $summary.samples -ne 2 -or $summary.cursor -ne 1 -or $summary.frame -ne 2 -or $summary.side -ne 'tasks' -or $summary.view -ne 'frame' -or $summary.diag_tab -ne 'gpu') {
    throw "Live summary state mismatch: $($summary | ConvertTo-Json -Compress)"
}
if ($summary.low_fps -ne 40 -or $summary.jobs -ne 2 -or $summary.objects -ne 2 -or $summary.gpu_passes -ne 1 -or $summary.diagnosis -ne 'No alert') {
    throw "Live summary derived/array counts mismatch: $($summary | ConvertTo-Json -Compress)"
}
if ($summary.session.max_worst_ms -ne 80 -or $summary.session.hitch_samples -ne 2 -or $summary.session.max_peak -ne 3456 -or $summary.session.worst_sample_frame -ne 1) {
    throw "Live summary session stats mismatch: $($summary.session | ConvertTo-Json -Compress)"
}
$replay = Start-Process $exe -PassThru -WindowStyle Hidden -ArgumentList "--diagnostics --view Stall --file ""$dir\live.jsonl"" --snapshot ""$dir\replay.png"""
Test-MonitorExit $replay
$telemetry = Start-Process $exe -PassThru -WindowStyle Hidden -ArgumentList "--telemetry --file ""$dir\live.jsonl"" --snapshot ""$dir\telemetry.png"""
Test-MonitorExit $telemetry
$csv = @(Import-Csv "$dir\replay.csv")
if ($csv[1].'gpu_Pass, A_ms' -ne '2.25' -or $csv[1].ram_rate -ne '70.1') { throw 'Diagnostics export mismatch' }
if ($csv.Count -ne 2 -or $csv[1].worst_Vessel_ms -ne '55.2' -or $csv[0].avg_Vessel_ms -ne '3.2' -or $csv[1].gpu -ne '') {
    throw 'Unexpected worst-frame export or unavailable GPU field'
}
if ($csv[1].total_dv_mps -ne '1234' -or $csv[1].viz_panels_open -ne '1' -or $csv[1].heat_k -ne '300' -or $csv[1].telemetry_samples -ne '10') {
    throw 'Telemetry metrics export mismatch'
}
if ($csv[1].low_fps -ne '40' -or $csv[1].warp -ne '1' -or $csv[1].altitude_m -ne '1201.5' -or $csv[1].joint_utilization -ne '0.02' -or $csv[1].object_new -ne '2' -or $csv[1].orbit_apo_m -ne '200000') {
    throw 'Expanded numeric CSV export mismatch'
}
$rs = Get-Content "$dir\replay.json" -Raw -Encoding UTF8 | ConvertFrom-Json
if ($rs.state -ne 'offline' -or $rs.view -ne 'stall' -or $rs.side -ne 'diagnostics' -or $rs.diag_tab -ne 'gpu' -or $rs.samples -ne 2 -or $rs.cursor -ne 1) {
    throw "Replay summary mismatch: $($rs | ConvertTo-Json -Compress)"
}
if ($rs.low_fps -ne 40 -or $rs.jobs -ne 2 -or $rs.objects -ne 2 -or $rs.gpu_passes -ne 1 -or $rs.session.max_worst_ms -ne 80 -or $rs.session.hitch_samples -ne 2 -or $rs.session.max_peak -ne 3456 -or $rs.session.worst_sample -ne 0) {
    throw "Replay summary session mismatch: $($rs.session | ConvertTo-Json -Compress)"
}
$ts = Get-Content "$dir\telemetry.json" -Raw -Encoding UTF8 | ConvertFrom-Json
if ($ts.side -ne 'telemetry' -or $ts.view -ne 'frame' -or $ts.low_fps -ne 40) { throw 'Telemetry summary mismatch' }
foreach ($name in 'live.png','replay.png','telemetry.png','live.json','replay.json','telemetry.json') {
    if ((Get-Item "$dir\$name").Length -lt 200) { throw "Empty snapshot/artifact $name" }
}

# Diagnostics tabs: async jobs and object scan are now inspectable (previously JSON-only).
$diagJobs = Start-Process $exe -PassThru -WindowStyle Hidden -ArgumentList "--diagnostics --diag-tab jobs --view Stall --file ""$dir\live.jsonl"" --snapshot ""$dir\diag_jobs.png"""
Test-MonitorExit $diagJobs
$dj = Get-Content "$dir\diag_jobs.json" -Raw -Encoding UTF8 | ConvertFrom-Json
if ($dj.diag_tab -ne 'jobs' -or $dj.jobs -ne 2 -or $dj.side -ne 'diagnostics' -or $dj.view -ne 'stall') { throw 'Diagnostics jobs tab summary mismatch' }
$diagObjects = Start-Process $exe -PassThru -WindowStyle Hidden -ArgumentList "--diagnostics --diag-tab objects --file ""$dir\live.jsonl"" --snapshot ""$dir\diag_objects.png"""
Test-MonitorExit $diagObjects
$do = Get-Content "$dir\diag_objects.json" -Raw -Encoding UTF8 | ConvertFrom-Json
if ($do.diag_tab -ne 'objects' -or $do.objects -ne 2) { throw 'Diagnostics objects tab summary mismatch' }
if ((Get-Item "$dir\diag_jobs.png").Length -lt 1000 -or (Get-Item "$dir\diag_objects.png").Length -lt 1000) { throw 'Empty diagnostics tab snapshot' }

# Chart hover/click probes and session summary on a 6-frame replay.
$probeFile = Join-Path $dir 'probes.jsonl'
$probeLines = @()
for ($i = 1; $i -le 6; $i++) {
    $d = New-MonitorFrame $i
    $d.ms = 8.0 + $i
    $d.worst_ms = 10.0 + $i * 5
    $d.worst_frame = 100 + $i
    $d.hitches = if ($i -ge 5) { 1 } else { 0 }
    $d.total_hitches = if ($i -ge 5) { $i - 4 } else { 0 }
    $probeLines += ($d | ConvertTo-Json -Depth 6 -Compress)
}
[IO.File]::WriteAllLines($probeFile, $probeLines)
$probeStall = Start-Process $exe -PassThru -WindowStyle Hidden -ArgumentList "--file ""$probeFile"" --view Stall --snapshot ""$dir\probes_stall.png"""
Test-MonitorExit $probeStall
$ps = Get-Content "$dir\probes_stall.json" -Raw -Encoding UTF8 | ConvertFrom-Json
if ($ps.samples -ne 6 -or $ps.cursor -ne 5 -or $ps.view -ne 'stall' -or $ps.frame -ne 6 -or $ps.worst_frame -ne 106) { throw 'Probe replay summary mismatch' }
if ($ps.session.max_worst_ms -ne 40 -or $ps.session.worst_sample -ne 5 -or $ps.session.hitch_samples -ne 2 -or $ps.session.worst_sample_frame -ne 6 -or $ps.session.worst_frame -ne 106) { throw "Probe replay session mismatch: $($ps.session | ConvertTo-Json -Compress)" }

$hover = Start-Process $exe -PassThru -WindowStyle Hidden -ArgumentList "--file ""$probeFile"" --hover 439,250 --snapshot ""$dir\hover.png"""
Test-MonitorExit $hover
$hs = Get-Content "$dir\hover.json" -Raw -Encoding UTF8 | ConvertFrom-Json
if ($null -eq $hs.hover -or $hs.hover.sample_index -ne 3 -or $hs.hover.frame -ne 4 -or $hs.hover.view -ne 'frame' -or $hs.cursor -ne 5) {
    throw "Hover probe mismatch: $($hs.hover | ConvertTo-Json -Compress)"
}
$click = Start-Process $exe -PassThru -WindowStyle Hidden -ArgumentList "--file ""$probeFile"" --click 439,250 --snapshot ""$dir\click.png"""
Test-MonitorExit $click
$cs = Get-Content "$dir\click.json" -Raw -Encoding UTF8 | ConvertFrom-Json
if ($cs.cursor -ne 3 -or $cs.frame -ne 4 -or $null -ne $cs.hover -or $cs.samples -ne 6) {
    throw "Click probe mismatch: cursor=$($cs.cursor) frame=$($cs.frame)"
}
if ((Get-Item "$dir\hover.png").Length -lt 1000 -or (Get-Item "$dir\click.png").Length -lt 1000) { throw 'Empty chart probe snapshot' }
Write-Output "Monitor heartbeat, reconnect, malformed sample recovery, diagnostics tabs, chart hover/click probes, summary JSON, expanded CSV and telemetry view passed. $dir"
