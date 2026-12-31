param(
    [Parameter(Mandatory = $true)][string]$Version,
    [Parameter(Mandatory = $true)][string]$SourceDir,
    [string]$OutputDir = "",
    [string]$CertificateThumbprint = "",
    [string]$TimestampUrl = "http://timestamp.digicert.com"
)
$ErrorActionPreference = "Stop"
if ($Version -notmatch '^\d+\.\d+\.\d+$') {
    throw "Version must be x.y.z: $Version"
}
$repo = Split-Path -Parent $PSScriptRoot
if (-not $OutputDir) { $OutputDir = Join-Path $repo 'dist' }
$SourceDir = (Resolve-Path -LiteralPath $SourceDir).Path
if (-not (Test-Path -LiteralPath (Join-Path $SourceDir 'JanusPic.exe') -PathType Leaf)) {
    throw "JanusPic.exe not found in source directory: $SourceDir"
}
New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null
$OutputDir = (Resolve-Path -LiteralPath $OutputDir).Path

$iscc = Get-Command ISCC.exe -ErrorAction SilentlyContinue
if (-not $iscc) {
    $candidate = @(
        "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe",
        "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
        "$env:ProgramFiles\Inno Setup 6\ISCC.exe"
    ) | Where-Object { $_ -and (Test-Path -LiteralPath $_) } | Select-Object -First 1
    if (-not $candidate) { throw 'ISCC.exe not found (install Inno Setup 6).' }
    $isccPath = $candidate
} else { $isccPath = $iscc.Source }

$args = @(
    "/DAppVersion=$Version",
    "/DSourceDir=$SourceDir",
    "/DOutputDir=$OutputDir"
)
if ($CertificateThumbprint) {
    $signTool = & (Join-Path $PSScriptRoot 'find-signtool.ps1')
    $thumb = $CertificateThumbprint -replace '\s', ''
    $command = "`"$signTool`" sign /fd SHA256 /td SHA256 /tr $TimestampUrl /sha1 $thumb `$f"
    $args += "/Sjanus=$command"
    $args += '/DSignToolName=janus'
}
$args += (Join-Path $repo 'packaging\JanusPic.iss')
& $isccPath @args | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'Inno Setup compilation failed.' }

$output = Join-Path $OutputDir "JanusPic-$Version-windows-x64-setup.exe"
if (-not (Test-Path -LiteralPath $output)) { throw "Installer not produced: $output" }
Write-Host "INSTALLER: $output"
return $output
