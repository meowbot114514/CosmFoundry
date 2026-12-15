$ErrorActionPreference = 'Stop'
& "$PSScriptRoot\Start.cmd" --build
if ($LASTEXITCODE) { throw 'Monitor build failed' }
$exe = (Resolve-Path "$PSScriptRoot\..\..\Saved\Tools\CosmFlightMonitor.exe").Path
$dir = Join-Path (Split-Path $exe) ("Test-" + [guid]::NewGuid().ToString('N'))
New-Item -Path $dir -ItemType Directory | Out-Null
$target = Join-Path $dir 'live-4.json'
function Write-MonitorFrame([int]$Frame) {
    $data = @{pid=4; frame=$Frame; ms=11.1; areas=@{Vessel=3.2}; tasks=@(
        @{id='test';title='Test';progress=0.5;status='RUNNING';step='Probe'}
    );events=@('start')}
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
$replay = Start-Process $exe -PassThru -WindowStyle Hidden -ArgumentList "--file ""$dir\live.jsonl"" --snapshot ""$dir\replay.png"""
Test-MonitorExit $replay
foreach ($name in 'live.png','replay.png') {
    if ((Get-Item "$dir\$name").Length -lt 1000) { throw "Empty snapshot $name" }
}
Write-Output "Monitor heartbeat, reconnect, malformed sample recovery and replay passed. $dir"
