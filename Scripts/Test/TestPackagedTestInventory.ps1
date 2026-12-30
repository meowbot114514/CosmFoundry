# Check the package report validator against the checkout, without running UE.
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'StartTestMonitors.ps1')
Set-StrictMode -Version 2.0
. (Join-Path $PSScriptRoot 'PackagedTestInventory.ps1')
$source = Join-Path $PSScriptRoot '../../Source/CosmFoundry/Private/Tests'

function Assert-InventoryRejection {
    param([scriptblock]$Check, [string]$Message)
    try {
        & $Check
    } catch {
        if ($_.Exception.Message -notmatch $Message) { throw }
        return
    }
    throw "Expected inventory rejection matching '$Message'"
}

function New-InventoryReport {
    param([string[]]$Paths)
    [pscustomobject]@{
        tests = @($Paths | ForEach-Object { [pscustomobject]@{ fullTestPath = $_ } })
        succeeded = $Paths.Count
        succeededWithWarnings = 0
        failed = 0
        notRun = 0
    }
}

# Check real macro registrations, including multiline and nested names. New
# cases in these groups must be picked up without changing a count here.
$groups = @(
    'CosmFoundry.Baseline',
    'CosmFoundry.Flight',
    'CosmFoundry.Rendered.MapVesselMenu',
    'CosmFoundry.Mods.LocalPartLaunch',
    'CosmFoundry.Mods.RestoreSavedLaunch',
    'CosmFoundry.Mods.RejectMissingForSavedLaunch',
    'CosmFoundry.Persistence.SaveSurfaceFlight',
    'CosmFoundry.Persistence.ResumeSurfaceFlight'
)
foreach ($filter in $groups) {
    $expected = @(Get-CosmTestInventory -SourceDirectory $source -Filter $filter)
    if ($filter -eq 'CosmFoundry.Baseline') {
        if ($expected -notcontains 'CosmFoundry.Baseline.Schema5ColonyRoundTrip') { throw 'Missing multiline test' }
    } elseif ($filter -eq 'CosmFoundry.Flight') {
        if ($expected -notcontains 'CosmFoundry.Flight.Landing.HardContact') { throw 'Missing nested test' }
    } elseif ($expected.Count -ne 1 -or $expected[0] -ne $filter) {
        throw "Expected an exact match for $filter"
    }
    $report = New-InventoryReport -Paths $expected
    [array]::Reverse($report.tests)
    $report.succeeded--
    $report.succeededWithWarnings++
    Assert-CosmTestInventory -Expected $expected -Results $report
    Write-Host "$filter passed ($($expected.Count) registered)"
}

$expected = @('CosmFoundry.Flight.A', 'CosmFoundry.Flight.B')
$report = New-InventoryReport -Paths @('CosmFoundry.Flight.A', 'CosmFoundry.Flight.C')
Assert-InventoryRejection { Assert-CosmTestInventory -Expected $expected -Results $report } 'Test inventory mismatch'
$report = New-InventoryReport -Paths @('CosmFoundry.Flight.A', 'CosmFoundry.Flight.A')
Assert-InventoryRejection { Assert-CosmTestInventory -Expected $expected -Results $report } 'Test inventory mismatch'

foreach ($state in @('failed', 'notRun')) {
    $report = New-InventoryReport -Paths $expected
    $report.succeeded--
    $report.$state++
    Assert-InventoryRejection { Assert-CosmTestInventory -Expected $expected -Results $report } 'Passed 1 of 2'
}
$empty = New-InventoryReport -Paths @()
Assert-InventoryRejection { Assert-CosmTestInventory -Expected $expected -Results $empty } 'Test inventory mismatch'
Assert-InventoryRejection {
    Get-CosmTestInventory -SourceDirectory $source -Filter 'CosmFoundry.Flight.NoSuchGroup'
} 'No test registrations'
Write-Host 'Packaged test inventory checks passed (8 groups, 6 rejection cases).'
