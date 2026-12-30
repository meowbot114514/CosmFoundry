[CmdletBinding()]
param([string]$SavedDir)
if (!$SavedDir) { $SavedDir = Join-Path $PSScriptRoot "..\..\Saved" }

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$SavedDir = [IO.Path]::GetFullPath($SavedDir)
if (![Environment]::UserInteractive) { throw 'Both live test monitors require an interactive desktop.' }
if (!('CosmTestWindows' -as [type])) {
    Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class CosmTestWindows {
    [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindowAsync(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int w, int height, uint flags);
}
'@
}
$desktop = [Diagnostics.Process]::GetCurrentProcess().SessionId
$telemetry = Join-Path $SavedDir 'Telemetry'
$flight = Join-Path $SavedDir 'AeroLab\Flight'
$null = New-Item -ItemType Directory -Force -Path $telemetry,$flight
foreach ($tool in 'AeroMonitor','FlightMonitor') {
    $name = "Cosm$tool"
    $dir = if ($tool -eq 'FlightMonitor') { $telemetry } else { $flight }
    $exe = Join-Path $root "Saved\Tools\$name.exe"
    $proc = $null
    foreach ($item in Get-CimInstance Win32_Process -Filter "Name='$name.exe' AND SessionId=$desktop") {
        if ($item.ExecutablePath -ieq $exe -and $item.CommandLine -and
            $item.CommandLine -match [regex]::Escape('"' + $dir + '"') -and
            $item.CommandLine -match '--test-live' -and
            $item.CommandLine -notmatch '--(file|snapshot|pid)\b' -and
            ($tool -ne 'FlightMonitor' -or $item.CommandLine -match '--diagnostics')) {
            $proc = Get-Process -Id $item.ProcessId -ErrorAction SilentlyContinue
            if ($proc -and $proc.MainWindowTitle.EndsWith('[FOLLOW]')) { break }
            $proc = $null
        }
    }
    $newWindow = !$proc
    if ($newWindow) {
        $launcher = Join-Path $root "Tools\$tool\Start.cmd"
        if (!(Test-Path -LiteralPath $exe) -or (Get-ChildItem (Split-Path $launcher) -Filter '*.cs' |
                Where-Object LastWriteTimeUtc -gt (Get-Item $exe).LastWriteTimeUtc)) {
            & $launcher --build
            if ($LASTEXITCODE -ne 0) { throw "Cannot build $name" }
        }
        $options = if ($tool -eq 'FlightMonitor') { '--diagnostics' } else { '--view flow --telemetry-dir "' + (Join-Path $telemetry 'Flights') + '"' }
        $proc = Start-Process -FilePath $exe -ArgumentList ('--test-live --dir "' + $dir + '" ' + $options) -WindowStyle Normal -PassThru
    }
    $deadline = [DateTime]::UtcNow.AddSeconds(20)
    do {
        $proc.Refresh()
        if ($proc.HasExited) { throw "$name exited before the test." }
        $h = $proc.MainWindowHandle
        if ($h -ne [IntPtr]::Zero -and [CosmTestWindows]::IsWindowVisible($h)) {
            if ([CosmTestWindows]::IsIconic($h)) {
                $null = [CosmTestWindows]::ShowWindowAsync($h,9)
            } elseif ($proc.Responding -and $proc.MainWindowTitle.EndsWith('[FOLLOW]')) {
                $signal = Join-Path $telemetry 'viewer.pulse'
                if ($tool -eq 'AeroMonitor' -or ((Test-Path $signal) -and
                    ([DateTime]::UtcNow - (Get-Item $signal).LastWriteTimeUtc).TotalSeconds -lt 5)) { break }
            }
        }
        if ([DateTime]::UtcNow -ge $deadline) { throw "$name did not show a live window." }
        Start-Sleep -Milliseconds 120
    } while ($true)
    if ($newWindow) {
        Add-Type -AssemblyName System.Windows.Forms
        $area = [Windows.Forms.Screen]::PrimaryScreen.WorkingArea
        $w = [Math]::Max(1060,[int]($area.Width/2))
        $x = if ($tool -eq 'FlightMonitor') { $area.Right-$w } else { $area.Left }
        $null = [CosmTestWindows]::SetWindowPos($h,[IntPtr]::Zero,$x,$area.Top,$w,[Math]::Min(900,$area.Height),0x0014)
    }
    Write-Host "  Live monitor $name PID $($proc.Id) -> $dir"
}
