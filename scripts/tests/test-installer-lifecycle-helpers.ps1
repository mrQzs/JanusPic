$ErrorActionPreference = 'Stop'
$scriptsRoot = Split-Path -Parent (Split-Path -Parent $PSCommandPath)
. (Join-Path $scriptsRoot 'installer-lifecycle-helpers.ps1')

foreach ($scriptPath in @(
    (Join-Path $scriptsRoot 'installer-lifecycle-helpers.ps1'),
    (Join-Path $scriptsRoot 'test-installer-lifecycle.ps1'))) {
    $tokens = $null
    $parseErrors = $null
    [System.Management.Automation.Language.Parser]::ParseFile(
        $scriptPath, [ref]$tokens, [ref]$parseErrors) | Out-Null
    if ($parseErrors.Count -gt 0) {
        throw "PowerShell parser reported errors in ${scriptPath}: $($parseErrors -join '; ')"
    }
}

$guardRejected = $false
try { Assert-GitHubHostedDisposableRunner }
catch { $guardRejected = $_.Exception.Message -match 'GitHub-hosted disposable runner' }
if (-not $guardRejected) {
    throw 'The real-installer runner guard did not reject this non-hosted environment.'
}

$tempRoot = [IO.Path]::GetTempPath()
$childName = "JanusPic lifecycle test 空格 $([guid]::NewGuid().ToString('N'))"
$safePath = Get-DisposableChildPath $tempRoot $childName
if (-not $safePath.StartsWith((Resolve-Path -LiteralPath $tempRoot).Path, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'The helper generated a path outside the temp root.'
}

$escapedRejected = $false
try { Get-DisposableChildPath $tempRoot '..\escaped' | Out-Null }
catch { $escapedRejected = $_.Exception.Message -match 'single relative path component' }
if (-not $escapedRejected) { throw 'The helper accepted a traversal path.' }

$resolvedTempRoot = (Resolve-Path -LiteralPath $tempRoot).Path.TrimEnd([char[]]@('\', '/'))
$rootItselfRejected = $false
try { Assert-NoReparsePoints $tempRoot $resolvedTempRoot }
catch { $rootItselfRejected = $_.Exception.Message -match 'escapes its runner temp root' }
if (-not $rootItselfRejected) { throw 'The helper accepted the runner temp root itself as a disposable target.' }

$siblingPath = $resolvedTempRoot + '-sibling-' + [guid]::NewGuid().ToString('N')
$siblingRejected = $false
try { Assert-NoReparsePoints $tempRoot $siblingPath }
catch { $siblingRejected = $_.Exception.Message -match 'escapes its runner temp root' }
if (-not $siblingRejected) { throw 'The helper accepted a sibling path sharing the temp root prefix.' }

$existingPath = Join-Path $resolvedTempRoot ("JanusPic existing lifecycle $([guid]::NewGuid().ToString('N'))")
New-Item -ItemType Directory -Path $existingPath | Out-Null
try {
    $existingRejected = $false
    try { Get-DisposableChildPath $tempRoot (Split-Path -Leaf $existingPath) | Out-Null }
    catch { $existingRejected = $_.Exception.Message -match 'already exists' }
    if (-not $existingRejected) { throw 'The helper accepted an existing disposable root.' }
}
finally { Remove-Item -LiteralPath $existingPath -Force }

$junctionTarget = Join-Path $resolvedTempRoot ("JanusPic junction target $([guid]::NewGuid().ToString('N'))")
$junctionPath = Join-Path $resolvedTempRoot ("JanusPic junction $([guid]::NewGuid().ToString('N'))")
New-Item -ItemType Directory -Path $junctionTarget | Out-Null
try {
    New-Item -ItemType Junction -Path $junctionPath -Target $junctionTarget | Out-Null
    $junctionRejected = $false
    try { Remove-DisposableDirectory $tempRoot $junctionPath }
    catch { $junctionRejected = $_.Exception.Message -match 'reparse point' }
    if (-not $junctionRejected) { throw 'The helper accepted a disposable directory containing a junction.' }
}
finally {
    if (Test-Path -LiteralPath $junctionPath) { Remove-Item -LiteralPath $junctionPath -Force }
    if (Test-Path -LiteralPath $junctionTarget) { Remove-Item -LiteralPath $junctionTarget -Force -Recurse }
}

New-Item -ItemType Directory -Path $safePath | Out-Null
Set-Content -LiteralPath (Join-Path $safePath 'sentinel.txt') -Value 'disposable'
Remove-DisposableDirectory $tempRoot $safePath
if (Test-Path -LiteralPath $safePath) { throw 'The helper failed to remove its contained disposable path.' }

Write-Output 'PowerShell lifecycle helper tests passed.'
