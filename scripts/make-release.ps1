param(
    [string]$Version = "",
    [string]$BuildDir = "",
    [string]$OutputDir = "",
    [string]$Repository = "mrQzs/JanusPic",
    [string]$CertificateThumbprint = "",
    # Bullet points shown in the update dialog (B11-04), one per item.
    [string[]]$Notes = @(),
    [switch]$AllowUnsigned
)
$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
if (-not $BuildDir) { $BuildDir = Join-Path $repo 'build\vs-x64\bin\Release' }
if (-not $OutputDir) { $OutputDir = Join-Path $repo 'dist' }
if (-not $Version) {
    $match = Select-String -Path (Join-Path $repo 'CMakeLists.txt') -Pattern 'VERSION\s+(\d+\.\d+\.\d+)' | Select-Object -First 1
    if (-not $match) { throw 'Cannot read project version.' }
    $Version = $match.Matches[0].Groups[1].Value
}
if (-not $CertificateThumbprint -and -not $AllowUnsigned) {
    throw 'Official releases require -CertificateThumbprint. Use -AllowUnsigned only for local packaging tests.'
}
if ($Version -notmatch '^\d+\.\d+\.\d+$') {
    throw "Version must be x.y.z: $Version"
}
if ($Repository -notmatch '^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$') {
    throw "Invalid GitHub repository name: $Repository"
}
$exe = Join-Path $BuildDir 'JanusPic.exe'
if (-not (Test-Path -LiteralPath $exe)) { throw "Release binary not found: $exe" }
$thumbnailProvider = Join-Path $BuildDir 'JanusPicThumbnailProvider.dll'
$aiWorker = Join-Path $BuildDir 'JanusAiWorker.exe'
if (-not (Test-Path -LiteralPath $aiWorker -PathType Leaf)) {
    throw "AI worker not found: $aiWorker"
}
if (-not (Test-Path -LiteralPath $thumbnailProvider -PathType Leaf)) {
    throw "Explorer thumbnail provider not found: $thumbnailProvider"
}

if ($CertificateThumbprint) {
    $ours = @($exe, $thumbnailProvider, $aiWorker)
    $ours += Get-ChildItem -LiteralPath $BuildDir -Filter 'janus-*.dll' -File | ForEach-Object FullName
    $pluginRoot = Join-Path $BuildDir 'plugins'
    if (Test-Path $pluginRoot) {
        $ours += Get-ChildItem -LiteralPath $pluginRoot -Filter '*.dll' -Recurse -File | ForEach-Object FullName
    }
    & (Join-Path $PSScriptRoot 'sign-windows.ps1') -Path $ours -CertificateThumbprint $CertificateThumbprint
}

& (Join-Path $PSScriptRoot 'make-portable.ps1') -Version $Version `
    -BuildDir $BuildDir -OutputDir $OutputDir
$portableDir = Join-Path $OutputDir "JanusPic-$Version-portable-x64"
$zip = "$portableDir.zip"
$installer = & (Join-Path $PSScriptRoot 'make-installer.ps1') `
    -Version $Version -SourceDir $portableDir -OutputDir $OutputDir `
    -CertificateThumbprint $CertificateThumbprint
$installer = [string]($installer | Select-Object -Last 1)
if ((Get-Item -LiteralPath $zip).Length -gt 512MB) {
    throw 'Portable archive exceeds the 512 MiB signed-release limit.'
}

# A local unsigned rerun must not inherit detached signatures from an older
# signed build in the same output directory.
foreach ($staleSignature in @(
    "$zip.p7s",
    (Join-Path $OutputDir 'latest.json.p7s'),
    (Join-Path $OutputDir 'SHA256SUMS.txt.p7s')
)) {
    Remove-Item -LiteralPath $staleSignature -Force -ErrorAction SilentlyContinue
}

function Artifact([string]$path, [string]$url, [string]$signature) {
    $item = Get-Item -LiteralPath $path
    [ordered]@{
        url = $url
        sha256 = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()
        size = $item.Length
        signature = $signature
    }
}
$baseUrl = "https://github.com/$Repository/releases/download/v$Version"
$installerSignature = if ($CertificateThumbprint) { 'authenticode' } else { 'unsigned-local-test' }
$portableSignature = if ($CertificateThumbprint) { 'cms-detached' } else { 'unsigned-local-test' }
$manifest = [ordered]@{
    schema = 1
    version = $Version
    publishedAt = [DateTime]::UtcNow.ToString('yyyy-MM-ddTHH:mm:ssZ')
    releaseNotesUrl = "https://github.com/$Repository/releases/tag/v$Version"
    artifacts = [ordered]@{
        'windows-x64-installer' = Artifact $installer "$baseUrl/$([IO.Path]::GetFileName($installer))" $installerSignature
        'windows-x64-portable' = Artifact $zip "$baseUrl/$([IO.Path]::GetFileName($zip))" $portableSignature
    }
}
if ($Notes.Count -gt 0) { $manifest['notes'] = @($Notes) }
$manifestPath = Join-Path $OutputDir 'latest.json'
$utf8NoBom = [Text.UTF8Encoding]::new($false)
[IO.File]::WriteAllText($manifestPath, ($manifest | ConvertTo-Json -Depth 8), $utf8NoBom)

$checksumPath = Join-Path $OutputDir 'SHA256SUMS.txt'
$checksumLines = @($installer, $zip) | ForEach-Object {
    "{0}  {1}" -f (Get-FileHash -LiteralPath $_ -Algorithm SHA256).Hash.ToLowerInvariant(), [IO.Path]::GetFileName($_)
}
[IO.File]::WriteAllLines($checksumPath, $checksumLines, $utf8NoBom)

if ($CertificateThumbprint) {
    Add-Type -AssemblyName System.Security.Cryptography.Pkcs
    $thumb = $CertificateThumbprint -replace '\s', ''
    $cert = Get-Item -LiteralPath "Cert:\CurrentUser\My\$thumb"
    # The portable archive gets its own detached signature.  The manifest and
    # checksum list are signed as well so consumers can verify either the
    # artifact directly or its release metadata.
    foreach ($path in @($zip, $manifestPath, $checksumPath)) {
        $content = [Security.Cryptography.Pkcs.ContentInfo]::new([IO.File]::ReadAllBytes($path))
        $cms = [Security.Cryptography.Pkcs.SignedCms]::new($content, $true)
        $signer = [Security.Cryptography.Pkcs.CmsSigner]::new($cert)
        $signer.IncludeOption = [Security.Cryptography.X509Certificates.X509IncludeOption]::ExcludeRoot
        $cms.ComputeSignature($signer)
        [IO.File]::WriteAllBytes("$path.p7s", $cms.Encode())
    }
}
Write-Host "RELEASE: $OutputDir"
Write-Host "MANIFEST: $manifestPath"
