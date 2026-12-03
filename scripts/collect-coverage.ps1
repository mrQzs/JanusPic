param(
    [string]$BuildDir = '',
    [ValidateSet('Debug', 'RelWithDebInfo', 'Release')][string]$Configuration = 'Debug',
    [string]$OutputDir = '',
    [ValidateRange(0, 100)][double]$MinimumPercent = 50.0,
    [string]$OpenCppCoveragePath = '',
    [string]$TestExcludeRegex = '^(MainWindowRhiCanvasD3D11|ImageViewBackingD3D11|RhiResidencyWidgetD3D11|WindowsExecutableResources)$',
    [ValidateRange(1, 3600)][int]$TimeoutSeconds = 180
)

$ErrorActionPreference = 'Stop'

function Get-OpenCppCoverageCandidatePaths {
    $candidates = [System.Collections.Generic.List[string]]::new()
    if ($env:ProgramFiles) {
        $candidates.Add((Join-Path $env:ProgramFiles 'OpenCppCoverage\OpenCppCoverage.exe'))
    }
    if (${env:ProgramFiles(x86)}) {
        $candidates.Add((Join-Path ${env:ProgramFiles(x86)} 'OpenCppCoverage\OpenCppCoverage.exe'))
    }
    $candidates.Add('C:\Tools\OpenCppCoverage\OpenCppCoverage.exe')
    $candidates.Add('C:\OpenCppCoverage\OpenCppCoverage.exe')
    if ($env:LOCALAPPDATA) {
        $candidates.Add((Join-Path $env:LOCALAPPDATA 'Programs\OpenCppCoverage\OpenCppCoverage.exe'))
    }
    if ($env:USERPROFILE) {
        $candidates.Add((Join-Path $env:USERPROFILE 'scoop\apps\opencppcoverage\current\OpenCppCoverage.exe'))
    }
    $candidates.Add('C:\ProgramData\chocolatey\bin\OpenCppCoverage.exe')
    return @($candidates | Select-Object -Unique)
}

function Find-OpenCppCoverage {
    param(
        [string]$ExplicitPath = '',
        [string[]]$AdditionalCandidatePaths = @()
    )

    if (-not [string]::IsNullOrWhiteSpace($ExplicitPath)) {
        if (-not (Test-Path -LiteralPath $ExplicitPath -PathType Leaf)) {
            throw "Specified OpenCppCoverage executable was not found: '$ExplicitPath'"
        }
        return [pscustomobject]@{
            Found         = $true
            Path          = (Resolve-Path -LiteralPath $ExplicitPath).Path
            SearchedPaths = @($ExplicitPath)
        }
    }

    $searched = [System.Collections.Generic.List[string]]::new()
    foreach ($cmdName in @('OpenCppCoverage.exe', 'OpenCppCoverage')) {
        $searched.Add("PATH:$cmdName")
        $cmd = Get-Command -Name $cmdName -CommandType Application -ErrorAction SilentlyContinue |
            Select-Object -First 1
        if ($cmd -and -not [string]::IsNullOrWhiteSpace($cmd.Source) -and
            (Test-Path -LiteralPath $cmd.Source -PathType Leaf)) {
            return [pscustomobject]@{
                Found         = $true
                Path          = $cmd.Source
                SearchedPaths = @($searched)
            }
        }
    }

    $candidateList = if ($AdditionalCandidatePaths.Count -gt 0) {
        $AdditionalCandidatePaths
    } else {
        Get-OpenCppCoverageCandidatePaths
    }
    foreach ($candidate in $candidateList) {
        $searched.Add($candidate)
        if (Test-Path -LiteralPath $candidate -PathType Leaf) {
            return [pscustomobject]@{
                Found         = $true
                Path          = (Resolve-Path -LiteralPath $candidate).Path
                SearchedPaths = @($searched)
            }
        }
    }

    return [pscustomobject]@{
        Found         = $false
        Path          = $null
        SearchedPaths = @($searched)
    }
}

function Read-CoberturaCoverageSummary {
    param(
        [Parameter(Mandatory)][string]$XmlPath
    )

    if (-not (Test-Path -LiteralPath $XmlPath -PathType Leaf)) {
        throw "Cobertura XML report not found: '$XmlPath'"
    }

    $settings = [System.Xml.XmlReaderSettings]::new()
    $settings.DtdProcessing = [System.Xml.DtdProcessing]::Ignore
    $settings.XmlResolver = $null

    $doc = [System.Xml.XmlDocument]::new()
    $stream = [System.IO.File]::OpenRead((Resolve-Path -LiteralPath $XmlPath).Path)
    try {
        $reader = [System.Xml.XmlReader]::Create($stream, $settings)
        try {
            $doc.Load($reader)
        }
        finally {
            $reader.Dispose()
        }
    }
    finally {
        $stream.Dispose()
    }

    $root = $doc.SelectSingleNode('/coverage')
    if (-not $root) {
        throw "Invalid Cobertura XML in '$XmlPath': missing <coverage> root element."
    }

    $invariant = [System.Globalization.CultureInfo]::InvariantCulture
    [long]$linesCovered = 0
    [long]$linesValid = 0
    $hasCounts =
        [long]::TryParse($root.GetAttribute('lines-covered'), [System.Globalization.NumberStyles]::Integer, $invariant, [ref]$linesCovered) -and
        [long]::TryParse($root.GetAttribute('lines-valid'), [System.Globalization.NumberStyles]::Integer, $invariant, [ref]$linesValid)

    if (-not $hasCounts) {
        throw "Invalid Cobertura XML in '$XmlPath': missing integer lines-covered / lines-valid attributes."
    }
    if ($linesCovered -lt 0) {
        throw "Invalid Cobertura XML in '$XmlPath': negative lines-covered ($linesCovered)."
    }
    if ($linesValid -le 0) {
        throw "Cobertura XML in '$XmlPath' reports zero valid lines (lines-valid=$linesValid); refusing empty coverage result."
    }

    [double]$branchRate = 0.0
    $hasBranchRate = [double]::TryParse(
        $root.GetAttribute('branch-rate'),
        [System.Globalization.NumberStyles]::Float,
        $invariant,
        [ref]$branchRate)

    $linePercent = [Math]::Round(($linesCovered * 100.0) / $linesValid, 2)
    $branchPercent = if ($hasBranchRate) { [Math]::Round($branchRate * 100.0, 2) } else { 0.0 }

    $modules = [System.Collections.Generic.List[object]]::new()
    foreach ($pkg in $doc.SelectNodes('/coverage/packages/package')) {
        $pkgName = $pkg.GetAttribute('name')
        [double]$pkgLineRate = 0.0
        [void][double]::TryParse(
            $pkg.GetAttribute('line-rate'),
            [System.Globalization.NumberStyles]::Float,
            $invariant,
            [ref]$pkgLineRate)
        $modules.Add([pscustomobject]@{
            Name        = $pkgName
            LinePercent = [Math]::Round($pkgLineRate * 100.0, 2)
        })
    }

    return [pscustomobject]@{
        LinesCovered  = $linesCovered
        LinesValid    = $linesValid
        LinePercent   = $linePercent
        BranchPercent = $branchPercent
        Modules       = @($modules)
    }
}

function Assert-CoverageThreshold {
    param(
        [Parameter(Mandatory)][pscustomobject]$Summary,
        [Parameter(Mandatory)][double]$MinimumPercent
    )

    if ($Summary.LinesValid -le 0) {
        throw "Coverage summary has zero valid lines."
    }
    $actualPercent = ($Summary.LinesCovered * 100.0) / $Summary.LinesValid
    if ($actualPercent -lt $MinimumPercent) {
        throw ("Core line coverage {0:F3}% ({1}/{2}) is below minimum threshold {3:F2}%." -f `
            $actualPercent, $Summary.LinesCovered, $Summary.LinesValid, $MinimumPercent)
    }
}

function Resolve-QtRootForCoverage {
    param([string]$ResolvedBuildDir)

    if ($env:QT_ROOT_DIR -and (Test-Path -LiteralPath $env:QT_ROOT_DIR -PathType Container)) {
        return $env:QT_ROOT_DIR
    }
    $cachePath = Join-Path $ResolvedBuildDir 'CMakeCache.txt'
    if (Test-Path -LiteralPath $cachePath -PathType Leaf) {
        $match = Select-String -LiteralPath $cachePath -Pattern '^JANUS_QT_ROOT:[^=]*=(.+)$' |
            Select-Object -First 1
        if ($match) {
            $val = $match.Matches[0].Groups[1].Value.Trim()
            if ($val -and (Test-Path -LiteralPath $val -PathType Container)) {
                return $val
            }
        }
    }
    if (Test-Path -LiteralPath 'C:/Qt/6.10.1/msvc2022_64' -PathType Container) {
        return 'C:/Qt/6.10.1/msvc2022_64'
    }
    return ''
}

function Invoke-CollectCoverageMain {
    param(
        [string]$BuildDir = '',
        [string]$Configuration = 'Debug',
        [string]$OutputDir = '',
        [double]$MinimumPercent = 50.0,
        [string]$OpenCppCoveragePath = '',
        [string]$TestExcludeRegex = '^(MainWindowRhiCanvasD3D11|ImageViewBackingD3D11|RhiResidencyWidgetD3D11|WindowsExecutableResources)$',
        [int]$TimeoutSeconds = 180
    )

    $repoRoot = Split-Path -Parent $PSScriptRoot
    if ([string]::IsNullOrWhiteSpace($BuildDir)) {
        $BuildDir = Join-Path $repoRoot 'build/ci-vs-x64'
    }
    if (-not [IO.Path]::IsPathRooted($BuildDir)) {
        $BuildDir = Join-Path $repoRoot $BuildDir
    }
    if ([string]::IsNullOrWhiteSpace($OutputDir)) {
        $OutputDir = Join-Path $BuildDir 'coverage'
    }
    elseif (-not [IO.Path]::IsPathRooted($OutputDir)) {
        $OutputDir = Join-Path $repoRoot $OutputDir
    }

    $tool = Find-OpenCppCoverage -ExplicitPath $OpenCppCoveragePath
    if (-not $tool.Found) {
        Write-Host ("SKIP: OpenCppCoverage is not installed; skipping coverage collection without fabricating results. Checked: {0}" -f ($tool.SearchedPaths -join ', '))
        return 0
    }

    if (-not (Test-Path -LiteralPath $BuildDir -PathType Container)) {
        throw "Build directory does not exist: '$BuildDir'"
    }
    $binDir = Join-Path $BuildDir "bin/$Configuration"
    if (-not (Test-Path -LiteralPath $binDir -PathType Container)) {
        throw "Configuration binary directory does not exist: '$binDir'"
    }
    $pdbs = @(Get-ChildItem -LiteralPath $binDir -Filter '*.pdb' -File -ErrorAction SilentlyContinue)
    if ($pdbs.Count -eq 0) {
        throw "No .pdb files found in '$binDir'. OpenCppCoverage requires Debug or RelWithDebInfo symbols."
    }

    New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null
    $coberturaPath = Join-Path $OutputDir 'cobertura.xml'
    if (Test-Path -LiteralPath $coberturaPath) {
        Remove-Item -LiteralPath $coberturaPath -Force
    }
    $htmlDir = Join-Path $OutputDir 'html'

    $sourceDirs = @(
        'base/src', 'base/include',
        'plugin-sdk/src', 'plugin-sdk/include',
        'core/src', 'core/include',
        'libs',
        'ui-kit/src', 'ui-kit/include',
        'ui/src', 'ui/include',
        'app/src',
        'plugins'
    ) | ForEach-Object { Join-Path $repoRoot $_ } | Where-Object { Test-Path -LiteralPath $_ -PathType Container }

    $occArgs = [System.Collections.Generic.List[string]]::new()
    $occArgs.Add('--quiet')
    $occArgs.Add('--cover_children')
    $occArgs.Add('--continue_after_cpp_exception')
    $occArgs.Add('--modules')
    $occArgs.Add($binDir)
    foreach ($src in $sourceDirs) {
        $occArgs.Add('--sources')
        $occArgs.Add($src)
    }
    $occArgs.Add('--export_type')
    $occArgs.Add("cobertura:$coberturaPath")
    $occArgs.Add('--export_type')
    $occArgs.Add("html:$htmlDir")
    $occArgs.Add('--')
    $occArgs.Add('ctest')
    $occArgs.Add('--test-dir')
    $occArgs.Add($BuildDir)
    $occArgs.Add('-C')
    $occArgs.Add($Configuration)
    $occArgs.Add('--output-on-failure')
    $occArgs.Add('--no-tests=error')
    $occArgs.Add('--timeout')
    $occArgs.Add("$TimeoutSeconds")
    $occArgs.Add('--parallel')
    $occArgs.Add('1')
    if (-not [string]::IsNullOrWhiteSpace($TestExcludeRegex)) {
        $occArgs.Add('-E')
        $occArgs.Add($TestExcludeRegex)
    }

    $qtRoot = Resolve-QtRootForCoverage -ResolvedBuildDir $BuildDir
    $prevPath = $env:PATH
    $prevPlugin = $env:QT_PLUGIN_PATH
    $prevPlatform = $env:QT_QPA_PLATFORM
    $prevFontDir = $env:QT_QPA_FONTDIR
    $prevStderr = $env:QT_FORCE_STDERR_LOGGING
    try {
        if ($qtRoot) {
            $env:PATH = (Join-Path $qtRoot 'bin') + [IO.Path]::PathSeparator + $env:PATH
            $env:QT_PLUGIN_PATH = Join-Path $qtRoot 'plugins'
        }
        $env:QT_QPA_PLATFORM = 'offscreen'
        if ($env:WINDIR) {
            $env:QT_QPA_FONTDIR = Join-Path $env:WINDIR 'Fonts'
        }
        $env:QT_FORCE_STDERR_LOGGING = '1'

        & $tool.Path @occArgs
        if ($LASTEXITCODE -ne 0) {
            throw "OpenCppCoverage/CTest exited with code $LASTEXITCODE"
        }
    }
    finally {
        $env:PATH = $prevPath
        $env:QT_PLUGIN_PATH = $prevPlugin
        $env:QT_QPA_PLATFORM = $prevPlatform
        $env:QT_QPA_FONTDIR = $prevFontDir
        $env:QT_FORCE_STDERR_LOGGING = $prevStderr
    }

    $summary = Read-CoberturaCoverageSummary -XmlPath $coberturaPath
    Write-Host ("Coverage summary: {0:F2}% lines ({1}/{2}), {3:F2}% branches" -f `
        $summary.LinePercent, $summary.LinesCovered, $summary.LinesValid, $summary.BranchPercent)
    foreach ($mod in $summary.Modules) {
        Write-Host ("  Module {0}: {1:F2}%" -f $mod.Name, $mod.LinePercent)
    }
    Assert-CoverageThreshold -Summary $summary -MinimumPercent $MinimumPercent
    return 0
}

if ($MyInvocation.InvocationName -ne '.') {
    $exitCode = Invoke-CollectCoverageMain `
        -BuildDir $BuildDir `
        -Configuration $Configuration `
        -OutputDir $OutputDir `
        -MinimumPercent $MinimumPercent `
        -OpenCppCoveragePath $OpenCppCoveragePath `
        -TestExcludeRegex $TestExcludeRegex `
        -TimeoutSeconds $TimeoutSeconds
    exit $exitCode
}
