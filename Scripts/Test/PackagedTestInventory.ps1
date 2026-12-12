# UE's report counts cannot detect a missing test replaced by another test.
# Compare full test names with the registrations in this checkout.
function Get-CosmTestInventory {
    param(
        [Parameter(Mandatory = $true)][string]$SourceDirectory,
        [Parameter(Mandatory = $true)][string]$Filter
    )
    $pattern = 'IMPLEMENT_SIMPLE_AUTOMATION_TEST\s*\(\s*\w+\s*,\s*"(' +
        [regex]::Escape($Filter) + '(?:\.\w+)*)"'
    $tests = @(
        foreach ($source in Get-ChildItem -LiteralPath $SourceDirectory -Recurse -File -Filter '*.cpp') {
            $code = Get-Content -LiteralPath $source.FullName -Raw -Encoding UTF8
            foreach ($match in [regex]::Matches($code, $pattern)) {
                $match.Groups[1].Value
            }
        }
    )
    if ($tests.Count -eq 0) { throw "No test registrations for $Filter in $SourceDirectory" }
    if ($tests.Count -ne @($tests | Sort-Object -Unique).Count) { throw "Duplicate registrations for $Filter" }
    $tests | Sort-Object
}

function Assert-CosmTestInventory {
    param(
        [Parameter(Mandatory = $true)][string[]]$Expected,
        [Parameter(Mandatory = $true)]$Results
    )
    $reported = @($Results.tests | ForEach-Object { $_.fullTestPath })
    $difference = @(Compare-Object -ReferenceObject $Expected -DifferenceObject $reported)
    if ($difference.Count) {
        $names = ($difference | ForEach-Object { "$($_.SideIndicator) $($_.InputObject)" }) -join ', '
        throw "Test inventory mismatch (<= missing, => unexpected): $names"
    }
    $passed = $Results.succeeded + $Results.succeededWithWarnings
    if ($Results.failed -or $Results.notRun -or $passed -ne $Expected.Count) {
        throw "Passed $passed of $($Expected.Count) registered tests"
    }
}
