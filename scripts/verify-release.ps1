param(
    [Parameter(Mandatory = $true)][string]$ReleaseDir,
    [string]$ExpectedVersion = "",
    [string]$ExpectedPublisher = "JanusPic",
    [string]$Repository = "mrQzs/JanusPic"
)

$ErrorActionPreference = 'Stop'
$repositoryRoot = Split-Path -Parent $PSScriptRoot
if (-not $ExpectedVersion) {
    $match = Select-String -Path (Join-Path $repositoryRoot 'CMakeLists.txt') `
        -Pattern 'VERSION\s+(\d+\.\d+\.\d+)' | Select-Object -First 1
    if (-not $match) { throw 'Cannot read the expected project version.' }
    $ExpectedVersion = $match.Matches[0].Groups[1].Value
}
if ($ExpectedVersion -notmatch '^\d+\.\d+\.\d+$') {
    throw "ExpectedVersion must be x.y.z: $ExpectedVersion"
}
if ([string]::IsNullOrWhiteSpace($ExpectedPublisher)) {
    throw 'ExpectedPublisher must not be empty.'
}
if ($Repository -notmatch '^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$') {
    throw "Invalid GitHub repository name: $Repository"
}

$ReleaseDir = (Resolve-Path -LiteralPath $ReleaseDir).Path
Add-Type -AssemblyName System.Security.Cryptography.Pkcs

function Read-VerifiedCms([string]$Name, [long]$MaxContentBytes) {
    $path = Join-Path $ReleaseDir $Name
    $signaturePath = "$path.p7s"
    if (-not (Test-Path -LiteralPath $path -PathType Leaf) -or
        -not (Test-Path -LiteralPath $signaturePath -PathType Leaf)) {
        throw "Missing signed release metadata: $Name"
    }
    $contentItem = Get-Item -LiteralPath $path
    $signatureItem = Get-Item -LiteralPath $signaturePath
    if ($contentItem.Length -le 0 -or $contentItem.Length -gt $MaxContentBytes) {
        throw "Signed content has an invalid size: $Name ($($contentItem.Length) bytes)"
    }
    if ($signatureItem.Length -le 0 -or $signatureItem.Length -gt 1MB) {
        throw "Detached CMS has an invalid size: $Name.p7s"
    }
    $cms = [Security.Cryptography.Pkcs.SignedCms]::new(
        [Security.Cryptography.Pkcs.ContentInfo]::new(
            [IO.File]::ReadAllBytes($path)), $true)
    $cms.Decode([IO.File]::ReadAllBytes($signaturePath))
    if ($cms.SignerInfos.Count -ne 1) {
        throw "Expected exactly one CMS signer for $Name."
    }
    $cms.CheckSignature($false)
    $certificate = $cms.SignerInfos[0].Certificate
    $publisher = $certificate.GetNameInfo(
        [Security.Cryptography.X509Certificates.X509NameType]::SimpleName,
        $false)
    if ($publisher -cne $ExpectedPublisher) {
        throw "Release metadata signer mismatch: expected '$ExpectedPublisher', got '$publisher'."
    }
    $hasCodeSigningEku = $false
    foreach ($extension in $certificate.Extensions) {
        if ($extension.Oid.Value -ne '2.5.29.37') { continue }
        $eku = [Security.Cryptography.X509Certificates.X509EnhancedKeyUsageExtension]$extension
        $hasCodeSigningEku = @($eku.EnhancedKeyUsages |
            Where-Object Value -eq '1.3.6.1.5.5.7.3.3').Count -gt 0
    }
    if (-not $hasCodeSigningEku) {
        throw "CMS signer for $Name is not a code-signing certificate."
    }
    return $certificate.Thumbprint
}

$manifestSigner = Read-VerifiedCms 'latest.json' 1MB
$checksumsSigner = Read-VerifiedCms 'SHA256SUMS.txt' 1MB
$portableName = "JanusPic-$ExpectedVersion-portable-x64.zip"
$portableSigner = Read-VerifiedCms $portableName 512MB
if ($manifestSigner -cne $checksumsSigner -or
    $manifestSigner -cne $portableSigner) {
    throw 'Portable archive and release metadata were signed by different certificates.'
}

$manifestPath = Join-Path $ReleaseDir 'latest.json'
$manifest = Get-Content -LiteralPath $manifestPath -Raw -Encoding UTF8 |
    ConvertFrom-Json
if ($manifest.schema -ne 1) { throw "Unsupported manifest schema: $($manifest.schema)" }
if ($manifest.version -cne $ExpectedVersion) {
    throw "Manifest version mismatch: expected $ExpectedVersion, got $($manifest.version)."
}
$publishedAt = [datetimeoffset]::MinValue
if (-not [datetimeoffset]::TryParseExact(
        [string]$manifest.publishedAt, 'yyyy-MM-ddTHH:mm:ssZ',
        [Globalization.CultureInfo]::InvariantCulture,
        [Globalization.DateTimeStyles]::AssumeUniversal,
        [ref]$publishedAt)) {
    throw "Invalid manifest publishedAt: $($manifest.publishedAt)"
}
$expectedNotes = "https://github.com/$Repository/releases/tag/v$ExpectedVersion"
if ([string]$manifest.releaseNotesUrl -cne $expectedNotes) {
    throw "Unexpected release notes URL: $($manifest.releaseNotesUrl)"
}

$expectedArtifacts = [ordered]@{
    'windows-x64-installer' = [ordered]@{
        signature = 'authenticode'; maxBytes = 512MB
        fileName = "JanusPic-$ExpectedVersion-windows-x64-setup.exe"
    }
    'windows-x64-portable' = [ordered]@{
        signature = 'cms-detached'; maxBytes = 512MB
        fileName = $portableName
    }
}
$artifactProperties = @($manifest.artifacts.PSObject.Properties)
if ($artifactProperties.Count -ne $expectedArtifacts.Count) {
    throw "Expected $($expectedArtifacts.Count) manifest artifacts, got $($artifactProperties.Count)."
}

$verifiedArtifacts = [ordered]@{}
foreach ($kind in $expectedArtifacts.Keys) {
    $property = $manifest.artifacts.PSObject.Properties[$kind]
    if (-not $property) { throw "Manifest is missing artifact: $kind" }
    $artifact = $property.Value
    $expected = $expectedArtifacts[$kind]
    if ([string]$artifact.signature -cne $expected.signature) {
        throw "Unexpected signature policy for ${kind}: $($artifact.signature)"
    }
    if ([string]$artifact.sha256 -cnotmatch '^[0-9a-f]{64}$') {
        throw "Invalid lowercase SHA-256 for ${kind}."
    }
    $artifactSize = 0L
    if (-not [long]::TryParse([string]$artifact.size, [ref]$artifactSize) -or
        $artifactSize -le 0 -or $artifactSize -gt $expected.maxBytes) {
        throw "Invalid artifact size for ${kind}: $($artifact.size)"
    }

    try { $uri = [uri]([string]$artifact.url) } catch {
        throw "Invalid artifact URL for ${kind}: $($artifact.url)"
    }
    $expectedUrl = "https://github.com/$Repository/releases/download/v$ExpectedVersion/$($expected.fileName)"
    if ($uri.AbsoluteUri -cne $expectedUrl) {
        throw "Unexpected artifact URL for ${kind}: $($artifact.url)"
    }
    $file = Join-Path $ReleaseDir $expected.fileName
    if (-not (Test-Path -LiteralPath $file -PathType Leaf)) {
        throw "Missing artifact: $file"
    }
    $item = Get-Item -LiteralPath $file
    $actualHash = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($actualHash -cne [string]$artifact.sha256 -or
        $item.Length -ne $artifactSize) {
        throw "Artifact digest/size mismatch: $file"
    }
    $verifiedArtifacts[$expected.fileName] = $actualHash

    if ($kind -eq 'windows-x64-installer') {
        $signature = Get-AuthenticodeSignature -LiteralPath $file
        if ($signature.Status -ne 'Valid') {
            throw "Invalid Authenticode signature: $file ($($signature.Status))"
        }
        if (-not $signature.TimeStamperCertificate) {
            throw "Installer has no trusted Authenticode timestamp: $file"
        }
        $publisher = $signature.SignerCertificate.GetNameInfo(
            [Security.Cryptography.X509Certificates.X509NameType]::SimpleName,
            $false)
        if ($publisher -cne $ExpectedPublisher) {
            throw "Installer publisher mismatch: $publisher"
        }
        if ($signature.SignerCertificate.Thumbprint -cne $manifestSigner) {
            throw 'Installer and release metadata were signed by different certificates.'
        }
        $versionInfo = [Diagnostics.FileVersionInfo]::GetVersionInfo($file)
        $expectedParts = @($ExpectedVersion.Split('.') | ForEach-Object { [int]$_ })
        if ($versionInfo.FileMajorPart -ne $expectedParts[0] -or
            $versionInfo.FileMinorPart -ne $expectedParts[1] -or
            $versionInfo.FileBuildPart -ne $expectedParts[2] -or
            $versionInfo.FilePrivatePart -ne 0) {
            $actualVersion = '{0}.{1}.{2}.{3}' -f $versionInfo.FileMajorPart,
                $versionInfo.FileMinorPart, $versionInfo.FileBuildPart,
                $versionInfo.FilePrivatePart
            throw "Installer file version mismatch: expected $ExpectedVersion.0, got $actualVersion."
        }
    }
}

# The Explorer provider is an in-process COM server loaded by a Windows shell
# surrogate.  Verify the exact DLL shipped inside the signed portable archive,
# not merely a loose build-tree copy.
Add-Type -AssemblyName System.IO.Compression.FileSystem
$portablePath = Join-Path $ReleaseDir $portableName
. (Join-Path $PSScriptRoot 'windows-executable-resources.ps1')
# Verify the shipped main PE, not a possibly newer loose build-tree copy.
# The archive's CMS signature was already verified above.
Assert-JanusPortableExecutableResources -ArchivePath $portablePath -ExpectedVersion $ExpectedVersion
$archive = [IO.Compression.ZipFile]::OpenRead($portablePath)
$providerEntries = @($archive.Entries | Where-Object {
    $_.FullName.Replace('\', '/') -eq 'JanusPicThumbnailProvider.dll'
})
if ($providerEntries.Count -ne 1) {
    $archive.Dispose()
    throw "Portable archive must contain exactly one root JanusPicThumbnailProvider.dll."
}
$providerTemp = Join-Path ([IO.Path]::GetTempPath()) `
    ("JanusPicThumbnailProvider-{0}.dll" -f [guid]::NewGuid().ToString('N'))
try {
    $entryStream = $providerEntries[0].Open()
    try {
        $outputStream = [IO.File]::Open(
            $providerTemp, [IO.FileMode]::CreateNew,
            [IO.FileAccess]::Write, [IO.FileShare]::None)
        try { $entryStream.CopyTo($outputStream) }
        finally { $outputStream.Dispose() }
    } finally { $entryStream.Dispose() }
    $archive.Dispose()
    $archive = $null

    $providerSignature = Get-AuthenticodeSignature -LiteralPath $providerTemp
    if ($providerSignature.Status -ne 'Valid') {
        throw "Invalid Explorer provider signature: $($providerSignature.Status)"
    }
    if (-not $providerSignature.TimeStamperCertificate) {
        throw 'Explorer provider has no trusted Authenticode timestamp.'
    }
    $providerPublisher = $providerSignature.SignerCertificate.GetNameInfo(
        [Security.Cryptography.X509Certificates.X509NameType]::SimpleName,
        $false)
    if ($providerPublisher -cne $ExpectedPublisher) {
        throw "Explorer provider publisher mismatch: $providerPublisher"
    }
    if ($providerSignature.SignerCertificate.Thumbprint -cne $manifestSigner) {
        throw 'Explorer provider and release metadata were signed by different certificates.'
    }
    $providerVersion = [Diagnostics.FileVersionInfo]::GetVersionInfo($providerTemp)
    $versionParts = @($ExpectedVersion.Split('.') | ForEach-Object { [int]$_ })
    if ($providerVersion.FileMajorPart -ne $versionParts[0] -or
        $providerVersion.FileMinorPart -ne $versionParts[1] -or
        $providerVersion.FileBuildPart -ne $versionParts[2] -or
        $providerVersion.FilePrivatePart -ne 0) {
        $actualProviderVersion = '{0}.{1}.{2}.{3}' -f `
            $providerVersion.FileMajorPart, $providerVersion.FileMinorPart,
            $providerVersion.FileBuildPart, $providerVersion.FilePrivatePart
        throw "Explorer provider file version mismatch: expected $ExpectedVersion.0, got $actualProviderVersion."
    }
} finally {
    if ($archive) { $archive.Dispose() }
    Remove-Item -LiteralPath $providerTemp -Force -ErrorAction SilentlyContinue
}

$checksumPath = Join-Path $ReleaseDir 'SHA256SUMS.txt'
$checksumEntries = @{}
foreach ($line in @(Get-Content -LiteralPath $checksumPath -Encoding UTF8)) {
    if ($line -cnotmatch '^(?<hash>[0-9a-f]{64})  (?<name>[^\\/:*?"<>|]+)$') {
        throw "Malformed SHA256SUMS entry: $line"
    }
    if ($checksumEntries.ContainsKey($Matches.name)) {
        throw "Duplicate SHA256SUMS entry: $($Matches.name)"
    }
    $checksumEntries[$Matches.name] = $Matches.hash
}
if ($checksumEntries.Count -ne $verifiedArtifacts.Count) {
    throw 'SHA256SUMS does not contain exactly the released artifacts.'
}
foreach ($entry in $verifiedArtifacts.GetEnumerator()) {
    if (-not $checksumEntries.ContainsKey($entry.Key) -or
        $checksumEntries[$entry.Key] -cne $entry.Value) {
        throw "SHA256SUMS mismatch: $($entry.Key)"
    }
}

Write-Host "Release $ExpectedVersion signatures, identity, URLs, sizes and hashes are valid."
