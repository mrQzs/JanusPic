param(
    [Parameter(Mandatory)][ValidateSet('Debug', 'Release')][string]$Configuration,
    [string]$QtRoot = $env:QT_ROOT_DIR,
    [ValidateRange(1, 32)][int]$Parallel = 2,
    [ValidateSet('All', 'Configure', 'Build', 'Test')][string]$Stage = 'All',
    [ValidateSet('ci-vs-x64', 'vs-x64')][string]$Preset = 'ci-vs-x64',
    [string]$ThirdPartyDir = '',
    [switch]$RequireArchive,
    [switch]$EnableJxlGate,
    [switch]$RequireOrtFixtureTests
)

$ErrorActionPreference = 'Stop'
$repositoryRoot = Split-Path -Parent $PSScriptRoot
$buildDirectory = Join-Path $repositoryRoot "build/$Preset"
$previousPlatform = $env:QT_QPA_PLATFORM
$previousPluginPath = $env:QT_PLUGIN_PATH
$previousStderrLogging = $env:QT_FORCE_STDERR_LOGGING
$previousFontDirectory = $env:QT_QPA_FONTDIR
$previousJxlGate = $env:JANUS_REQUIRE_JXL
$previousOrtGate = $env:JANUS_REQUIRE_ORT_FIXTURE_TESTS

# PowerShell's ErrorActionPreference alone does not catch native nonzero exits.
function Invoke-Checked([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Program failed with exit code $LASTEXITCODE"
    }
}

if (-not $QtRoot) { $QtRoot = 'C:/Qt/6.10.1/msvc2022_64' }
$QtRoot = (Resolve-Path -LiteralPath $QtRoot).Path
if (-not (Test-Path -LiteralPath (Join-Path $QtRoot 'bin/windeployqt.exe'))) {
    throw "QtRoot must point to a Windows Qt 6.10.1 MSVC 2022 x64 installation."
}

# The VS generator can compile without a developer shell, but windeployqt
# needs VCINSTALLDIR to find/deploy the Debug CRT on a clean hosted runner.
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vsInstall = & $vswhere -latest -version '[17.0,18.0)' -products '*' `
    -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ($LASTEXITCODE -ne 0 -or -not $vsInstall) {
    throw 'Visual Studio 2022 with the x64 C++ toolchain is required.'
}
& (Join-Path $vsInstall 'Common7/Tools/Launch-VsDevShell.ps1') `
    -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
if (-not $env:VCINSTALLDIR) { throw 'Could not initialize the MSVC developer environment.' }
$previousPath = $env:PATH

Push-Location $repositoryRoot
try {
    $env:PATH = (Join-Path $QtRoot 'bin') + [IO.Path]::PathSeparator + $env:PATH
    # windeployqt deploys qwindows, not the offscreen platform used by tests.
    $env:QT_PLUGIN_PATH = Join-Path $QtRoot 'plugins'
    # QtTest on Windows otherwise sends its text report to OutputDebugString,
    # leaving CTest failure logs empty when there is no attached console.
    $env:QT_FORCE_STDERR_LOGGING = '1'
    if ($Stage -in @('All', 'Configure')) {
        Invoke-Checked python @('scripts/check-dependencies.py')
        $cmakeArgs = [System.Collections.Generic.List[string]]@(
            '--preset', $Preset, "-DJANUS_QT_ROOT=$QtRoot"
        )
        if ($Preset -eq 'vs-x64') {
            $cmakeArgs.Add('-DJANUS_ENABLE_THIRDPARTY=ON')
        }
        if (-not [string]::IsNullOrWhiteSpace($ThirdPartyDir)) {
            if (-not (Test-Path -LiteralPath $ThirdPartyDir -PathType Container)) {
                throw "ThirdPartyDir does not exist: $ThirdPartyDir"
            }
            $resolvedThirdParty = (Resolve-Path -LiteralPath $ThirdPartyDir).Path
            $cmakeArgs.Add("-DJANUS_3RDPARTY_DIR=$resolvedThirdParty")
        }
        if ($RequireArchive) {
            $cmakeArgs.Add('-DJANUS_REQUIRE_ARCHIVE=ON')
        }
        Invoke-Checked cmake $cmakeArgs.ToArray()
        Invoke-Checked cmake @('--build', $buildDirectory, '--config', $Configuration,
            '--target', 'janus_update_translations', '--parallel', "$Parallel")
        & (Join-Path $PSScriptRoot 'verify-translations.ps1')
        Invoke-Checked git @('diff', '--exit-code', '--', 'translations/januspic_en_US.ts')
    }

    if ($Stage -in @('All', 'Build')) {
        # This project uses headers, not C++ modules. The CI preset disables
        # the otherwise redundant C++20 module-scanning compiler pass.
        $buildLog = Join-Path $buildDirectory "build-$Configuration.log"
        Invoke-Checked cmake @('--build', $buildDirectory, '--config', $Configuration,
            '--parallel', "$Parallel", '--', '/nologo', '/verbosity:minimal',
            "/fileLoggerParameters:LogFile=$buildLog;Verbosity=normal")
        if ($Configuration -eq 'Debug') {
            foreach ($runtime in @('msvcp140d.dll', 'vcruntime140d.dll')) {
                if (-not (Test-Path -LiteralPath (Join-Path $buildDirectory "bin/Debug/$runtime"))) {
                    throw "Debug runtime was not deployed: $runtime"
                }
            }
        }
    }

    if ($Stage -in @('All', 'Test')) {
        # These GUI/registry/file-watcher tests share process-global OS facilities;
        # run them serially, with a per-test timeout and no blanket failure retries.
        $env:QT_QPA_PLATFORM = 'offscreen'
        # The offscreen plugin uses FreeType instead of the Windows font
        # database. Point it at installed fonts so UI/OCR fixtures render text.
        $env:QT_QPA_FONTDIR = Join-Path $env:WINDIR 'Fonts'
        if ($EnableJxlGate) {
            $env:JANUS_REQUIRE_JXL = '1'
        }
        if ($RequireOrtFixtureTests) {
            $env:JANUS_REQUIRE_ORT_FIXTURE_TESTS = '1'
        }
        Invoke-Checked ctest @('--test-dir', $buildDirectory, '-C', $Configuration,
            '--output-on-failure', '--no-tests=error', '--timeout', '180', '--parallel', '1',
            '--output-junit', (Join-Path $buildDirectory "ctest-$Configuration.xml"))
    }
}
finally {
    $env:PATH = $previousPath
    $env:QT_QPA_PLATFORM = $previousPlatform
    $env:QT_PLUGIN_PATH = $previousPluginPath
    $env:QT_FORCE_STDERR_LOGGING = $previousStderrLogging
    $env:QT_QPA_FONTDIR = $previousFontDirectory
    $env:JANUS_REQUIRE_JXL = $previousJxlGate
    $env:JANUS_REQUIRE_ORT_FIXTURE_TESTS = $previousOrtGate
    Pop-Location
}
