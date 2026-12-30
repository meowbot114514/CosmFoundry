$ErrorActionPreference = 'Stop'
& "$PSScriptRoot\Start.cmd" --build
if ($LASTEXITCODE) { throw 'Monitor build failed' }
& (Join-Path $PSScriptRoot '..\..\Scripts\Test\StartTestMonitors.ps1')
$exe = (Resolve-Path "$PSScriptRoot\..\..\Saved\Tools\CosmFlightMonitor.exe").Path
$dir = Join-Path (Split-Path $exe) ("Test-" + [guid]::NewGuid().ToString('N'))
New-Item -Path $dir -ItemType Directory | Out-Null
$target = Join-Path $dir 'live-4.json'
function Write-MonitorFrame([int]$Frame) {
    $data = @{pid=4; frame=$Frame; ms=11.1; intervals=10; worst_ms=80; hitches=1; total_hitches=$Frame
        worst_frame=$Frame; budget_ms=16.67; hitch_ms=50; over_budget=2; ram=2345; peak=3456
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
    }
    [IO.File]::WriteAllText($target, ($data | ConvertTo-Json -Depth 5 -Compress))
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
foreach ($name in 'live.png','replay.png','telemetry.png') {
    if ((Get-Item "$dir\$name").Length -lt 1000) { throw "Empty snapshot $name" }
}
Write-Output "Monitor heartbeat, reconnect, malformed sample recovery, telemetry view and replay passed. $dir"
