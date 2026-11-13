param(
    [string]$BuildDir = '',
    [string]$OutputDir = '',
    [string]$Version = '',
    [string]$QtVersion = '',
    [string]$Repository = 'mrQzs/JanusPic',
    [string]$ExpectedPublisher = 'JanusPic',
    [Parameter(Mandatory = $true)][string]$CertificateThumbprint,
    [ValidateRange(1, 90)][int]$CatalogLifetimeDays = 30,
    [string[]]$PluginIds = @(),
    [ValidateSet('official', 'third-party')][string]$Maintainer = 'official',
    [string]$CatalogNotesPath = '',
    [string]$RevocationsPath = ''
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
if (-not $BuildDir) { $BuildDir = Join-Path $repo 'build\vs-x64\bin\Release' }
if (-not $OutputDir) { $OutputDir = Join-Path $repo 'dist' }
if (-not $Version) {
    $match = Select-String -LiteralPath (Join-Path $repo 'CMakeLists.txt') -Pattern 'VERSION\s+(\d+\.\d+\.\d+)' | Select-Object -First 1
    if (-not $match) { throw 'Cannot determine the host release version.' }
    $Version = $match.Matches[0].Groups[1].Value
}
function Test-MarketVersion([string]$Value) {
    if ($Value -notmatch '^(0|[1-9][0-9]{0,4})\.(0|[1-9][0-9]{0,4})\.(0|[1-9][0-9]{0,4})$') { return $false }
    foreach ($part in $Value.Split('.')) { if ([int]$part -gt 65535) { return $false } }
    return $true
}
if (-not (Test-MarketVersion $Version)) { throw 'Version must be x.y.z with components in 0..65535.' }
if ($Repository -notmatch '^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$') { throw 'Invalid release repository.' }
if ([string]::IsNullOrWhiteSpace($ExpectedPublisher)) { throw 'ExpectedPublisher must be configured.' }
$BuildDir = (Resolve-Path -LiteralPath $BuildDir).Path
$pluginRoot = Join-Path $BuildDir 'plugins'
if (-not (Test-Path -LiteralPath $pluginRoot -PathType Container)) { throw 'Built plugins directory is missing.' }
$qtFile = Join-Path $BuildDir 'Qt6Core.dll'
if (-not (Test-Path -LiteralPath $qtFile -PathType Leaf)) { throw 'Release Qt6Core.dll is required.' }
$qtProductVersion = (Get-Item -LiteralPath $qtFile).VersionInfo.ProductVersion
if ($qtProductVersion -notmatch '^(\d+\.\d+\.\d+)(?:\.0)?$') { throw "Cannot identify Qt version: $qtProductVersion" }
$actualQtVersion = $Matches[1]
if (-not $QtVersion) { $QtVersion = $actualQtVersion }
if ($QtVersion -cne $actualQtVersion) { throw 'Requested Qt version differs from the built Qt runtime.' }

Add-Type -AssemblyName System.Security.Cryptography.Pkcs
$thumb = $CertificateThumbprint -replace '\s', ''
if ($thumb -notmatch '^[0-9A-Fa-f]{40}$') { throw 'CertificateThumbprint must identify a signing certificate.' }
$cert = Get-Item -LiteralPath "Cert:\CurrentUser\My\$thumb"
if (-not $cert.HasPrivateKey) { throw 'The signing certificate has no private key.' }
if ($cert.NotBefore.ToUniversalTime() -gt [DateTime]::UtcNow -or
    $cert.NotAfter.ToUniversalTime() -lt [DateTime]::UtcNow) { throw 'The signing certificate is not currently valid.' }
$publisher = $cert.GetNameInfo([Security.Cryptography.X509Certificates.X509NameType]::SimpleName, $false)
if ($publisher -cne $ExpectedPublisher) { throw "Signing publisher mismatch: $publisher" }
$hasCodeSigning = $false
foreach ($extension in $cert.Extensions) {
    if ($extension.Oid.Value -eq '2.5.29.37') {
        $eku = [Security.Cryptography.X509Certificates.X509EnhancedKeyUsageExtension]$extension
        $hasCodeSigning = @($eku.EnhancedKeyUsages | Where-Object Value -eq '1.3.6.1.5.5.7.3.3').Count -gt 0
    }
}
if (-not $hasCodeSigning) { throw 'An explicit code-signing EKU is required.' }
# Packages must target the same signed application identity that the runtime
# verifier will pin. Run this after make-release.ps1 signs the application.
$exe = Join-Path $BuildDir 'JanusPic.exe'
$appSignature = Get-AuthenticodeSignature -LiteralPath $exe
if ($appSignature.Status -ne 'Valid' -or $appSignature.SignerCertificate.Thumbprint -ine $cert.Thumbprint) {
    throw 'JanusPic.exe must already be validly signed with this same release certificate.'
}
$appVersion = (Get-Item -LiteralPath $exe).VersionInfo.ProductVersion
if ($appVersion -notmatch '^(\d+\.\d+\.\d+)(?:\.0)?$' -or $Matches[1] -cne $Version) {
    throw 'The signed application version does not match the requested host version.'
}

function Assert-SafePath([string]$Relative) {
    if (-not $Relative -or $Relative.Length -gt 220 -or $Relative.Contains('\')) { throw "Unsafe package path: $Relative" }
    foreach ($part in $Relative.Split('/')) {
        if ($part -notmatch '^[A-Za-z0-9_][A-Za-z0-9._-]*$' -or $part.EndsWith('.') -or
            $part -match '^(?i:con|prn|aux|nul|com[1-9]|lpt[1-9])(?:\.|$)') { throw "Unsafe package path: $Relative" }
    }
}
function Get-PackageFiles([string]$Root) {
    $pending = [Collections.Generic.Queue[string]]::new()
    $pending.Enqueue($Root)
    $result = [Collections.Generic.List[IO.FileInfo]]::new()
    $directoryCount = 0
    while ($pending.Count -gt 0) {
        $directory = Get-Item -LiteralPath ($pending.Dequeue())
        if (($directory.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) { throw 'Package directories must not be reparse points.' }
        if (++$directoryCount -gt 256) { throw 'Too many resource directories.' }
        foreach ($item in Get-ChildItem -LiteralPath $directory.FullName -Force) {
            if (($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) { throw "Package cannot contain links: $($item.FullName)" }
            if ($item.PSIsContainer) { $pending.Enqueue($item.FullName) }
            else {
                $result.Add($item)
                if ($result.Count -gt 128) { throw 'Package exceeds 128 files.' }
            }
        }
    }
    return $result.ToArray() | Sort-Object FullName
}
function Hash-Bytes([byte[]]$Bytes) {
    $hash = [Security.Cryptography.SHA256]::Create()
    try { return ([BitConverter]::ToString($hash.ComputeHash($Bytes))).Replace('-', '').ToLowerInvariant() }
    finally { $hash.Dispose() }
}
function Write-SignedBytes([string]$Path, [byte[]]$Bytes) {
    $cms = [Security.Cryptography.Pkcs.SignedCms]::new(
        [Security.Cryptography.Pkcs.ContentInfo]::new($Bytes), $true)
    $signer = [Security.Cryptography.Pkcs.CmsSigner]::new($cert)
    $signer.IncludeOption = [Security.Cryptography.X509Certificates.X509IncludeOption]::ExcludeRoot
    $signer.DigestAlgorithm = [Security.Cryptography.Oid]::new('2.16.840.1.101.3.4.2.1')
    $cms.ComputeSignature($signer)
    $cms.CheckSignature($false)
    [IO.File]::WriteAllBytes($Path, $Bytes)
    [IO.File]::WriteAllBytes("$Path.p7s", $cms.Encode())
}

[void][IO.Directory]::CreateDirectory($OutputDir)
$OutputDir = (Resolve-Path -LiteralPath $OutputDir).Path
$staging = Join-Path $OutputDir ('.market-staging-' + [Guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($staging)
$entries = [Collections.Generic.List[object]]::new()
$seenIds = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
$matchedRequested = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
$utf8 = [Text.UTF8Encoding]::new($false)
$hostInfo = [ordered]@{version=$Version; qtVersion=$QtVersion; abi='janus-plugin-2.3'; platform='windows-x64'; buildType='Release'}
$baseUrl = "https://github.com/$Repository/releases/download/v$Version"
$notesByPlugin = @{}
if ($CatalogNotesPath) {
    $notesRaw = [IO.File]::ReadAllText((Resolve-Path -LiteralPath $CatalogNotesPath).Path, [Text.Encoding]::UTF8) | ConvertFrom-Json
    foreach ($prop in $notesRaw.PSObject.Properties) {
        $notesByPlugin[$prop.Name] = $prop.Value
    }
}
$revokedList = [Collections.Generic.List[object]]::new()
if ($RevocationsPath) {
    $revRaw = @([IO.File]::ReadAllText((Resolve-Path -LiteralPath $RevocationsPath).Path, [Text.Encoding]::UTF8) | ConvertFrom-Json)
    if ($revRaw.Count -gt 256) { throw 'Revocations list exceeds 256 entries.' }
    $seenRevoked = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($rev in $revRaw) {
        $revId = [string]$rev.id
        $revVer = if ($null -ne $rev.version) { [string]$rev.version } else { '' }
        $revReason = if ($null -ne $rev.reason) { ([string]$rev.reason).Trim() } else { '' }
        if ($revId.Length -gt 128 -or $revId -cnotmatch '^[a-z][a-z0-9]*(?:\.[a-z0-9][a-z0-9-]*)+$' -or
            ($revVer -and -not (Test-MarketVersion $revVer)) -or
            [string]::IsNullOrWhiteSpace($revReason) -or ([string]$rev.reason).Length -gt 1024 -or
            -not $seenRevoked.Add("$revId@$revVer")) {
            throw "Invalid revocation entry for plugin: $revId"
        }
        $revObj = [ordered]@{id=$revId; reason=$revReason}
        if ($revVer) { $revObj['version'] = $revVer }
        $revokedList.Add($revObj)
    }
}
try {
    foreach ($directory in Get-ChildItem -LiteralPath $pluginRoot -Directory | Sort-Object Name) {
        if ($PluginIds.Count -gt 0 -and $directory.Name -cnotin $PluginIds) { continue }
        if (-not $seenIds.Add($directory.Name)) { throw "Duplicate plugin ID: $($directory.Name)" }
        [void]$matchedRequested.Add($directory.Name)
        Assert-SafePath $directory.Name
        $files = @(Get-PackageFiles $directory.FullName)
        $manifestPath = Join-Path $directory.FullName 'plugin.json'
        if (-not (Test-Path -LiteralPath $manifestPath -PathType Leaf)) { throw "Missing plugin.json: $($directory.Name)" }
        if ((Get-Item -LiteralPath $manifestPath).Length -gt 1MB) { throw 'Plugin manifest exceeds 1 MiB.' }
        $metadata = [IO.File]::ReadAllText($manifestPath, [Text.Encoding]::UTF8) | ConvertFrom-Json
        if ($metadata.manifest_version -ne 1 -or $metadata.id -cne $directory.Name -or
            $metadata.id.Length -gt 128 -or $metadata.id -cnotmatch '^[a-z][a-z0-9]*(?:\.[a-z0-9][a-z0-9-]*)+$' -or
            $metadata.abi -cne $hostInfo.abi -or $metadata.load_mode -cne 'in-process' -or
            -not (Test-MarketVersion $metadata.version) -or
            $metadata.lazy -isnot [bool] -or $metadata.tier -isnot [long] -and $metadata.tier -isnot [int] -or
            $metadata.tier -lt 0 -or $metadata.tier -gt 7 -or
            [string]::IsNullOrWhiteSpace($metadata.name) -or $metadata.name.Length -gt 160 -or
            $metadata.author.Length -gt 160 -or $metadata.license.Length -gt 160 -or $metadata.category.Length -gt 80) {
            throw "Invalid plugin metadata: $($directory.Name)"
        }
        foreach ($property in @('permissions','depends_on','third_party','ui_anchors')) {
            $values = $metadata.$property
            if ($values -isnot [array] -or $values.Count -gt 64) { throw "Invalid plugin metadata array: $property" }
            foreach ($value in $values) {
                if ($value -isnot [string] -or -not $value -or $value.Length -gt 240) { throw "Invalid plugin metadata item: $property" }
                if ($property -eq 'depends_on' -and ($value.Length -gt 128 -or $value -cnotmatch '^[a-z][a-z0-9]*(?:\.[a-z0-9][a-z0-9-]*)+$')) {
                    throw 'Invalid plugin dependency ID.'
                }
            }
        }
        $entryName = ($metadata.id -split '\.')[-1] + '.dll'
        $entryPath = Join-Path $directory.FullName $entryName
        if (-not (Test-Path -LiteralPath $entryPath -PathType Leaf)) { throw "Missing entry DLL: $entryName" }
        # make-release normally signed this exact DLL already. Re-signing an
        # unchanged file adds a fresh timestamp and changes the immutable
        # package hash, so retain a currently valid signature by this signer.
        $existingSignature = Get-AuthenticodeSignature -LiteralPath $entryPath
        if ($existingSignature.Status -ne 'Valid' -or $existingSignature.SignerCertificate.Thumbprint -ine $cert.Thumbprint) {
            & (Join-Path $PSScriptRoot 'sign-windows.ps1') -Path $entryPath -CertificateThumbprint $thumb
        }
        $signature = Get-AuthenticodeSignature -LiteralPath $entryPath
        if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Thumbprint -ine $cert.Thumbprint) { throw 'Plugin DLL signing identity mismatch.' }
        $paths = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
        $encodedFiles = [Collections.Generic.List[object]]::new()
        [long]$decodedTotal = 0
        foreach ($file in $files) {
            $relative = $file.FullName.Substring($directory.FullName.Length + 1).Replace('\', '/')
            Assert-SafePath $relative
            if (-not $paths.Add($relative)) { throw "Duplicate package path: $relative" }
            $extension = [IO.Path]::GetExtension($relative).ToLowerInvariant()
            $resources = @('.json','.txt','.md','.png','.jpg','.jpeg','.svg','.webp','.qm','.qss','.ttf','.otf','.icc','.icm')
            if ($relative -cne $entryName -and $extension -notin $resources) { throw "Unsupported non-resource file: $relative" }
            $file.Refresh()
            if ($file.Length -gt 32MB) { throw "Package file exceeds 32 MiB: $relative" }
            $decodedTotal += $file.Length
            if ($decodedTotal -gt 48MB) { throw 'Decoded package exceeds 48 MiB.' }
            $data = [IO.File]::ReadAllBytes($file.FullName)
            if ($data.LongLength -ne $file.Length) { throw "Package file changed while reading: $relative" }
            $encodedFiles.Add([ordered]@{path=$relative;size=$data.LongLength;sha256=(Hash-Bytes $data);data=[Convert]::ToBase64String($data)})
        }
        if (-not $paths.Contains('plugin.json') -or -not $paths.Contains($entryName)) { throw 'Required package files were not included.' }
        $description = [string]$metadata.name
        $package = [ordered]@{schema=1;metadata=$metadata;description=$description;host=$hostInfo;files=$encodedFiles.ToArray()}
        $bytes = $utf8.GetBytes(($package | ConvertTo-Json -Depth 16 -Compress -WarningAction Stop))
        if ($bytes.LongLength -gt 64MB) { throw 'Encoded .jplug exceeds 64 MiB.' }
        $name = "JanusPic-plugin-$($metadata.id)-$($metadata.version)-host-$Version-windows-x64.jplug"
        $existingPackage = Join-Path $OutputDir $name
        if (Test-Path -LiteralPath $existingPackage) {
            $existingFile = Get-Item -LiteralPath $existingPackage
            if ($existingFile.PSIsContainer -or
                ($existingFile.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0 -or
                $existingFile.Length -ne $bytes.LongLength -or
                (Hash-Bytes ([IO.File]::ReadAllBytes($existingPackage))) -cne (Hash-Bytes $bytes)) {
                throw "Package $name already exists with different content. Increment the plugin version before publishing changed content."
            }
        }
        Write-SignedBytes (Join-Path $staging $name) $bytes
        $entryMaintainer = $Maintainer
        $compatNote = ''
        $entryRevoked = $false
        $entryRevokeReason = ''
        if ($notesByPlugin.ContainsKey($metadata.id)) {
            $noteInfo = $notesByPlugin[$metadata.id]
            if ($null -ne $noteInfo.maintainer) {
                if ([string]$noteInfo.maintainer -cnotin @('official', 'third-party')) { throw "Invalid maintainer for $($metadata.id)" }
                $entryMaintainer = [string]$noteInfo.maintainer
            }
            if ($null -ne $noteInfo.compatibilityNote) {
                if ($noteInfo.compatibilityNote -isnot [string] -or $noteInfo.compatibilityNote.Length -gt 1024) {
                    throw "Invalid compatibilityNote for $($metadata.id)"
                }
                $compatNote = $noteInfo.compatibilityNote.Trim()
            }
            if ($null -ne $noteInfo.revoked) {
                if ($noteInfo.revoked -isnot [bool]) { throw "Invalid revoked flag for $($metadata.id)" }
                $entryRevoked = [bool]$noteInfo.revoked
            }
            if ($null -ne $noteInfo.revocationReason) {
                if ($noteInfo.revocationReason -isnot [string] -or $noteInfo.revocationReason.Length -gt 1024) {
                    throw "Invalid revocationReason for $($metadata.id)"
                }
                $entryRevokeReason = $noteInfo.revocationReason.Trim()
            }
            if (($entryRevoked -and -not $entryRevokeReason) -or (-not $entryRevoked -and $entryRevokeReason)) {
                throw "Revoked flag and revocationReason mismatch for $($metadata.id)"
            }
        }
        $catalogEntry = [ordered]@{
            metadata=$metadata
            description=$description
            maintainer=$entryMaintainer
            host=$hostInfo
            package=[ordered]@{url="$baseUrl/$name";sha256=(Hash-Bytes $bytes);size=$bytes.LongLength}
        }
        if ($compatNote) { $catalogEntry['compatibilityNote'] = $compatNote }
        if ($entryRevoked) {
            $catalogEntry['revoked'] = $true
            $catalogEntry['revocationReason'] = $entryRevokeReason
        }
        $entries.Add($catalogEntry)
        if ($entries.Count -gt 256) { throw 'Plugin catalog exceeds 256 entries.' }
    }
    foreach ($id in $PluginIds) { if (-not $matchedRequested.Contains($id)) { throw "Requested plugin was not found: $id" } }
    if ($entries.Count -eq 0 -and $revokedList.Count -eq 0) { throw 'No plugins or revocations were available to publish.' }
    $generated = [DateTime]::UtcNow
    $catalog = [ordered]@{schema=1;generatedAt=$generated.ToString('yyyy-MM-ddTHH:mm:ssZ');expiresAt=$generated.AddDays($CatalogLifetimeDays).ToString('yyyy-MM-ddTHH:mm:ssZ');entries=$entries.ToArray()}
    if ($revokedList.Count -gt 0) { $catalog['revoked'] = $revokedList.ToArray() }
    $catalogBytes = $utf8.GetBytes(($catalog | ConvertTo-Json -Depth 16 -Compress -WarningAction Stop))
    if ($catalogBytes.LongLength -gt 1MB) { throw 'Plugin catalog exceeds 1 MiB.' }
    Write-SignedBytes (Join-Path $staging 'plugins-catalog.json') $catalogBytes
    # Publish locally only, after every package has passed generation/signing.
    # The catalog is moved last so an interrupted run cannot advertise absent files.
    foreach ($file in Get-ChildItem -LiteralPath $staging -File | Where-Object Name -NotLike 'plugins-catalog.json*') {
        Move-Item -LiteralPath $file.FullName -Destination (Join-Path $OutputDir $file.Name) -Force
    }
    foreach ($name in @('plugins-catalog.json.p7s','plugins-catalog.json')) {
        Move-Item -LiteralPath (Join-Path $staging $name) -Destination (Join-Path $OutputDir $name) -Force
    }
    Write-Output "Created $($entries.Count) signed .jplug packages and plugins-catalog.json in $OutputDir. No network publication was performed."
} finally {
    $resolvedStaging = [IO.Path]::GetFullPath($staging)
    $outputPrefix = [IO.Path]::GetFullPath($OutputDir).TrimEnd([IO.Path]::DirectorySeparatorChar) + [IO.Path]::DirectorySeparatorChar
    if ($resolvedStaging.StartsWith($outputPrefix, [StringComparison]::OrdinalIgnoreCase) -and
        [IO.Path]::GetFileName($resolvedStaging).StartsWith('.market-staging-') -and
        (Test-Path -LiteralPath $resolvedStaging -PathType Container)) {
        Remove-Item -LiteralPath $resolvedStaging -Recurse -Force
    }
}
