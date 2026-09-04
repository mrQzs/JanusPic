param(
    [Parameter(Mandatory = $true)]
    [string[]]$Path,
    [string]$CertificateThumbprint = "",
    [string]$CertificatePath = "",
    [string]$CertificatePassword = "",
    [string]$TimestampUrl = "http://timestamp.digicert.com"
)
$ErrorActionPreference = "Stop"

function Find-SignTool {
    $command = Get-Command signtool.exe -ErrorAction SilentlyContinue
    if ($command) { return $command.Source }
    $roots = @(
        "C:\Program Files (x86)\Windows Kits\10\bin",
        "C:\Program Files\Windows Kits\10\bin"
    )
    foreach ($root in $roots) {
        if (-not (Test-Path $root)) { continue }
        $candidate = Get-ChildItem $root -Filter signtool.exe -Recurse -File |
            Where-Object FullName -Match '\\x64\\signtool\.exe$' |
            Sort-Object FullName -Descending | Select-Object -First 1
        if ($candidate) { return $candidate.FullName }
    }
    throw "signtool.exe not found (install the Windows SDK)."
}

$files = foreach ($item in $Path) {
    $resolved = Resolve-Path -LiteralPath $item -ErrorAction Stop
    if ((Get-Item -LiteralPath $resolved).PSIsContainer) {
        Get-ChildItem -LiteralPath $resolved -Recurse -File |
            Where-Object { $_.Extension -in '.exe', '.dll' }
    } else {
        Get-Item -LiteralPath $resolved
    }
}
$files = $files | Sort-Object FullName -Unique
if (-not $files) { throw "No files to sign." }
if (-not $CertificateThumbprint -and -not $CertificatePath) {
    throw "Provide -CertificateThumbprint or -CertificatePath."
}

$signTool = Find-SignTool
foreach ($file in $files) {
    $args = @('sign', '/fd', 'SHA256', '/td', 'SHA256', '/tr', $TimestampUrl)
    if ($CertificateThumbprint) {
        $args += @('/sha1', ($CertificateThumbprint -replace '\s', ''))
    } else {
        $args += @('/f', (Resolve-Path -LiteralPath $CertificatePath).Path)
        if ($CertificatePassword) { $args += @('/p', $CertificatePassword) }
    }
    $args += $file.FullName
    & $signTool @args | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "Signing failed: $($file.FullName)" }
    & $signTool verify /pa /all $file.FullName | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "Signature verification failed: $($file.FullName)" }
}
Write-Host "Signed and verified $($files.Count) file(s)."
