$ErrorActionPreference = 'Stop'
$scriptsRoot = Split-Path -Parent (Split-Path -Parent $PSCommandPath)
$coverageScript = Join-Path $scriptsRoot 'collect-coverage.ps1'

# 1. Verify PowerShell AST parses cleanly.
$tokens = $null
$parseErrors = $null
[System.Management.Automation.Language.Parser]::ParseFile(
    $coverageScript, [ref]$tokens, [ref]$parseErrors) | Out-Null
if ($parseErrors.Count -gt 0) {
    throw "PowerShell parser reported errors in ${coverageScript}: $($parseErrors -join '; ')"
}

# Dot-source helper functions without executing Invoke-CollectCoverageMain.
. $coverageScript

# 2. Explicit non-existent -OpenCppCoveragePath must fail closed.
$badExplicitRejected = $false
try {
    Find-OpenCppCoverage -ExplicitPath 'Z:\nonexistent\OpenCppCoverage.exe' | Out-Null
}
catch {
    $badExplicitRejected = $_.Exception.Message -match 'was not found'
}
if (-not $badExplicitRejected) {
    throw 'Find-OpenCppCoverage did not fail closed on an explicit missing path.'
}

# 3. Missing OpenCppCoverage must report Found=$false and script invocation skips cleanly (exit 0) without fabricating XML.
$tempRoot = Join-Path ([IO.Path]::GetTempPath()) ("JanusCoverageTest_" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force -Path $tempRoot | Out-Null
try {
    $fakeOutDir = Join-Path $tempRoot 'coverage-out'
    if (-not (Get-Command OpenCppCoverage.exe -ErrorAction SilentlyContinue) -and
        -not (Find-OpenCppCoverage).Found) {
        $skipOutput = & pwsh -NoProfile -NonInteractive -ExecutionPolicy Bypass -File $coverageScript `
            -BuildDir $tempRoot -OutputDir $fakeOutDir 2>&1
        if ($LASTEXITCODE -ne 0) {
            throw "collect-coverage.ps1 failed on missing OpenCppCoverage: exit=$LASTEXITCODE`n$skipOutput"
        }
        $skipText = ($skipOutput | Out-String)
        if ($skipText -notmatch 'SKIP: OpenCppCoverage is not installed') {
            throw "collect-coverage.ps1 did not emit expected skip notice:`n$skipText"
        }
        if (Test-Path -LiteralPath (Join-Path $fakeOutDir 'cobertura.xml')) {
            throw 'collect-coverage.ps1 must not create cobertura.xml when OpenCppCoverage is missing.'
        }
    }

    # 4. Cobertura XML parsing & threshold enforcement (with DTD declaration).
    $passXml = Join-Path $tempRoot 'pass.xml'
    Set-Content -LiteralPath $passXml -Encoding UTF8 -Value @'
<?xml version="1.0"?>
<!DOCTYPE coverage SYSTEM "http://cobertura.sourceforge.net/xml/coverage-04.dtd">
<coverage line-rate="0.60" branch-rate="0.45" lines-covered="60" lines-valid="100" version="1.0" timestamp="0">
  <packages>
    <package name="janus-core.dll" line-rate="0.65" branch-rate="0.50">
      <classes />
    </package>
  </packages>
</coverage>
'@
    $passSummary = Read-CoberturaCoverageSummary -XmlPath $passXml
    if ($passSummary.LinesCovered -ne 60 -or $passSummary.LinesValid -ne 100 -or $passSummary.LinePercent -ne 60.0) {
        throw "Unexpected pass summary: $($passSummary | ConvertTo-Json -Compress)"
    }
    Assert-CoverageThreshold -Summary $passSummary -MinimumPercent 50.0

    $failXml = Join-Path $tempRoot 'fail.xml'
    Set-Content -LiteralPath $failXml -Encoding UTF8 -Value @'
<?xml version="1.0"?>
<!DOCTYPE coverage SYSTEM "http://cobertura.sourceforge.net/xml/coverage-04.dtd">
<coverage line-rate="0.49" branch-rate="0.20" lines-covered="49" lines-valid="100" version="1.0" timestamp="0">
  <packages />
</coverage>
'@
    $failSummary = Read-CoberturaCoverageSummary -XmlPath $failXml
    $thresholdRejected = $false
    try {
        Assert-CoverageThreshold -Summary $failSummary -MinimumPercent 50.0
    }
    catch {
        $thresholdRejected = $_.Exception.Message -match 'below minimum threshold'
    }
    if (-not $thresholdRejected) {
        throw 'Assert-CoverageThreshold failed to reject 49% against 50% minimum.'
    }

    $emptyXml = Join-Path $tempRoot 'empty.xml'
    Set-Content -LiteralPath $emptyXml -Encoding UTF8 -Value @'
<?xml version="1.0"?>
<!DOCTYPE coverage SYSTEM "http://cobertura.sourceforge.net/xml/coverage-04.dtd">
<coverage line-rate="0.0" branch-rate="0.0" lines-covered="0" lines-valid="0" version="1.0" timestamp="0">
  <packages />
</coverage>
'@
    $emptyRejected = $false
    try {
        Read-CoberturaCoverageSummary -XmlPath $emptyXml | Out-Null
    }
    catch {
        $emptyRejected = $_.Exception.Message -match 'zero valid lines'
    }
    if (-not $emptyRejected) {
        throw 'Read-CoberturaCoverageSummary failed to reject lines-valid=0.'
    }

    # 5. Unrounded threshold comparison (49999/100000 = 49.999% must fail 50.0%).
    $nearMissXml = Join-Path $tempRoot 'nearmiss.xml'
    Set-Content -LiteralPath $nearMissXml -Encoding UTF8 -Value @'
<?xml version="1.0"?>
<coverage line-rate="0.49999" branch-rate="0.0" lines-covered="49999" lines-valid="100000" version="1.0" timestamp="0">
  <packages />
</coverage>
'@
    $nearMissSummary = Read-CoberturaCoverageSummary -XmlPath $nearMissXml
    $nearMissRejected = $false
    try {
        Assert-CoverageThreshold -Summary $nearMissSummary -MinimumPercent 50.0
    }
    catch {
        $nearMissRejected = $_.Exception.Message -match 'below minimum threshold'
    }
    if (-not $nearMissRejected) {
        throw 'Assert-CoverageThreshold failed to reject 49999/100000 (49.999%) against 50.0% minimum.'
    }

    # 6. Negative lines-covered must be rejected during Cobertura parsing.
    $negativeXml = Join-Path $tempRoot 'negative.xml'
    Set-Content -LiteralPath $negativeXml -Encoding UTF8 -Value @'
<?xml version="1.0"?>
<coverage line-rate="-0.01" branch-rate="0.0" lines-covered="-1" lines-valid="100" version="1.0" timestamp="0">
  <packages />
</coverage>
'@
    $negativeRejected = $false
    try {
        Read-CoberturaCoverageSummary -XmlPath $negativeXml | Out-Null
    }
    catch {
        $negativeRejected = $_.Exception.Message -match 'negative lines-covered'
    }
    if (-not $negativeRejected) {
        throw 'Read-CoberturaCoverageSummary failed to reject negative lines-covered.'
    }

    # 7. Stale cobertura.xml must be removed before invoking OpenCppCoverage so silent tool failure cannot pass.
    $staleBuildDir = Join-Path $tempRoot 'stale-build'
    $staleBinDir = Join-Path $staleBuildDir 'bin\Debug'
    $staleOutDir = Join-Path $tempRoot 'stale-out'
    New-Item -ItemType Directory -Force -Path $staleBinDir | Out-Null
    New-Item -ItemType Directory -Force -Path $staleOutDir | Out-Null
    Set-Content -LiteralPath (Join-Path $staleBinDir 'dummy.pdb') -Encoding ASCII -Value 'pdb'
    $staleCobertura = Join-Path $staleOutDir 'cobertura.xml'
    Set-Content -LiteralPath $staleCobertura -Encoding UTF8 -Value @'
<?xml version="1.0"?>
<coverage line-rate="0.99" branch-rate="0.99" lines-covered="99" lines-valid="100" version="1.0" timestamp="0">
  <packages />
</coverage>
'@
    $stubScript = Join-Path $tempRoot 'stub-occ.ps1'
    Set-Content -LiteralPath $stubScript -Encoding UTF8 -Value '$global:LASTEXITCODE = 0'
    $staleRejected = $false
    try {
        Invoke-CollectCoverageMain -BuildDir $staleBuildDir -Configuration Debug -OutputDir $staleOutDir -OpenCppCoveragePath $stubScript | Out-Null
    }
    catch {
        $staleRejected = $_.Exception.Message -match 'Cobertura XML report not found'
    }
    if (-not $staleRejected) {
        throw 'Invoke-CollectCoverageMain reused a stale cobertura.xml when the coverage tool exited 0 without producing output.'
    }
    if (Test-Path -LiteralPath $staleCobertura) {
        throw 'Invoke-CollectCoverageMain did not remove pre-existing cobertura.xml before running the coverage tool.'
    }
}
finally {
    if (Test-Path -LiteralPath $tempRoot) {
        Remove-Item -LiteralPath $tempRoot -Recurse -Force
    }
}

Write-Output 'PowerShell coverage helper tests passed.'
