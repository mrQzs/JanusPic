param([Parameter(Mandatory = $true)][string]$OutputDir)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Security.Cryptography.Pkcs
[void][IO.Directory]::CreateDirectory($OutputDir)
$OutputDir = [IO.Path]::GetFullPath($OutputDir)
$contentBytes = [Text.Encoding]::UTF8.GetBytes('{"schema":1,"purpose":"temporary market signature test"}')
[IO.File]::WriteAllBytes((Join-Path $OutputDir 'content.json'), $contentBytes)
$resources = [Collections.Generic.List[IDisposable]]::new()

function New-FixtureCertificate([string]$Name, [bool]$CodeSigning, [bool]$Expired) {
    $key = [Security.Cryptography.RSA]::Create()
    $key.KeySize = 2048
    $resources.Add($key)
    $request = [Security.Cryptography.X509Certificates.CertificateRequest]::new(
        'CN=JanusPic Market Fixture', $key,
        [Security.Cryptography.HashAlgorithmName]::SHA256,
        [Security.Cryptography.RSASignaturePadding]::Pkcs1)
    $request.CertificateExtensions.Add(
        [Security.Cryptography.X509Certificates.X509BasicConstraintsExtension]::new($false, $false, 0, $true))
    $request.CertificateExtensions.Add(
        [Security.Cryptography.X509Certificates.X509KeyUsageExtension]::new(
            [Security.Cryptography.X509Certificates.X509KeyUsageFlags]::DigitalSignature, $true))
    if ($CodeSigning) {
        $usages = [Security.Cryptography.OidCollection]::new()
        [void]$usages.Add([Security.Cryptography.Oid]::new('1.3.6.1.5.5.7.3.3'))
        $request.CertificateExtensions.Add(
            [Security.Cryptography.X509Certificates.X509EnhancedKeyUsageExtension]::new($usages, $false))
    }
    $start = [DateTimeOffset]::UtcNow.AddMinutes(-5)
    $end = [DateTimeOffset]::UtcNow.AddDays(1)
    if ($Expired) { $start = $start.AddDays(-3); $end = $end.AddDays(-2) }
    $certificate = $request.CreateSelfSigned($start, $end)
    $resources.Add($certificate)
    # Only public certificates and detached signatures reach disk. Private
    # keys remain in these disposable memory objects; no Cert:\ store is used.
    [IO.File]::WriteAllBytes((Join-Path $OutputDir "$Name.cer"), $certificate.RawData)
    return $certificate
}

function Write-Signature([string]$Name, [object[]]$Certificates, [string]$Digest = '2.16.840.1.101.3.4.2.1') {
    $content = [Security.Cryptography.Pkcs.ContentInfo]::new($contentBytes)
    $cms = [Security.Cryptography.Pkcs.SignedCms]::new($content, $true)
    foreach ($certificate in $Certificates) {
        $signer = [Security.Cryptography.Pkcs.CmsSigner]::new($certificate)
        $signer.IncludeOption = [Security.Cryptography.X509Certificates.X509IncludeOption]::EndCertOnly
        $signer.DigestAlgorithm = [Security.Cryptography.Oid]::new($Digest)
        $cms.ComputeSignature($signer)
    }
    [IO.File]::WriteAllBytes((Join-Path $OutputDir "$Name.p7s"), $cms.Encode())
}

try {
    $valid = New-FixtureCertificate 'valid' $true $false
    $other = New-FixtureCertificate 'other' $true $false
    $expired = New-FixtureCertificate 'expired' $true $true
    $noEku = New-FixtureCertificate 'no-eku' $false $false
    Write-Signature 'valid' @($valid)
    Write-Signature 'other' @($other)
    Write-Signature 'expired' @($expired)
    Write-Signature 'no-eku' @($noEku)
    Write-Signature 'multiple' @($valid, $other)
    Write-Signature 'sha1' @($valid) '1.3.14.3.2.26'
    Write-Output 'Temporary public certificates and detached CMS fixtures generated without modifying certificate stores.'
} finally {
    foreach ($resource in $resources) { $resource.Dispose() }
}
