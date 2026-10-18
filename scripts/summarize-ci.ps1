param(
    [Parameter(Mandatory)][ValidateSet('Debug', 'Release')][string]$Configuration,
    [string]$BuildDirectory = '',
    [string]$SummaryPath = $env:GITHUB_STEP_SUMMARY
)

$ErrorActionPreference = 'Stop'
if (-not $BuildDirectory) {
    $BuildDirectory = Join-Path (Split-Path -Parent $PSScriptRoot) 'build/ci-vs-x64'
}

# Keep diagnostics in the run's log and summary. These remain available even
# when the account cannot accept artifact uploads; build/test exit codes are
# still enforced by ci-windows.ps1.
$summary = [System.Collections.Generic.List[string]]::new()
$summary.Add("## Windows $Configuration CI")
$reportPath = Join-Path $BuildDirectory "ctest-$Configuration.xml"
if (Test-Path -LiteralPath $reportPath) {
    [xml]$report = Get-Content -LiteralPath $reportPath -Raw
    $cases = @($report.SelectNodes('//testcase'))
    $failed = @($report.SelectNodes('//testcase[failure or error]'))
    $skipped = @($report.SelectNodes('//testcase[skipped]'))
    $summary.Add("Tests: $($cases.Count); failures: $($failed.Count); skipped: $($skipped.Count).")
    foreach ($case in $failed) {
        $summary.Add("- Failed: $($case.GetAttribute('name'))")
    }
} else {
    $summary.Add('No test report was produced. See the configure/build step for the failure.')
}
$summary.Add('Full command output is retained in this workflow run. Diagnostic artifact uploads are opt-in for manual runs and expire after one day.')

$text = $summary -join [Environment]::NewLine
Write-Output $text
if ($SummaryPath) {
    Add-Content -LiteralPath $SummaryPath -Value $text -Encoding utf8
}

# CTest's failure output is already printed by the main step. Include the last
# build lines too, so early compiler/linker failures remain easy to locate.
$buildLog = Join-Path $BuildDirectory "build-$Configuration.log"
if (Test-Path -LiteralPath $buildLog) {
    Write-Output "Last build messages ($Configuration):"
    Get-Content -LiteralPath $buildLog -Tail 60
}
