function Assert-GitHubHostedDisposableRunner {
    if ($env:GITHUB_ACTIONS -ne 'true' -or $env:RUNNER_ENVIRONMENT -ne 'github-hosted') {
        throw 'Real installer lifecycle tests require a GitHub-hosted disposable runner.'
    }
}

function Assert-NoReparsePoints([string]$RootPath, [string]$TargetPath) {
    $root = (Resolve-Path -LiteralPath $RootPath).Path.TrimEnd([char[]]@('\', '/'))
    $target = [IO.Path]::GetFullPath($TargetPath)
    $prefix = $root + [IO.Path]::DirectorySeparatorChar
    if (-not $target.StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase)) {
        throw "Disposable path escapes its runner temp root: $target"
    }

    $rootItem = Get-Item -LiteralPath $root -Force
    if (($rootItem.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) {
        throw "Runner temp root is a reparse point: $root"
    }

    $relative = $target.Substring($prefix.Length)
    $cursor = $root
    foreach ($part in $relative.Split([char][IO.Path]::DirectorySeparatorChar, [StringSplitOptions]::RemoveEmptyEntries)) {
        $cursor = Join-Path $cursor $part
        if (Test-Path -LiteralPath $cursor) {
            $item = Get-Item -LiteralPath $cursor -Force
            if (($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) {
                throw "Disposable path contains a reparse point: $cursor"
            }
        }
    }

    if (Test-Path -LiteralPath $target -PathType Container) {
        Get-ChildItem -LiteralPath $target -Force -Recurse | ForEach-Object {
            if (($_.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) {
                throw "Disposable tree contains a reparse point: $($_.FullName)"
            }
        }
    }
}

function Get-DisposableChildPath([string]$RootPath, [string]$ChildName) {
    if ([IO.Path]::IsPathRooted($ChildName) -or $ChildName -match '[\\/]') {
        throw 'Disposable child name must be a single relative path component.'
    }
    $root = (Resolve-Path -LiteralPath $RootPath).Path.TrimEnd([char[]]@('\', '/'))
    $candidate = [IO.Path]::GetFullPath((Join-Path $root $ChildName))
    Assert-NoReparsePoints $root $candidate
    if (Test-Path -LiteralPath $candidate) {
        throw "Disposable test root already exists: $candidate"
    }
    return $candidate
}

function Remove-DisposableDirectory([string]$RootPath, [string]$TargetPath) {
    if (-not (Test-Path -LiteralPath $TargetPath)) { return }
    Assert-NoReparsePoints $RootPath $TargetPath
    if (-not (Test-Path -LiteralPath $TargetPath -PathType Container)) {
        throw "Refusing to recursively remove a non-directory disposable path: $TargetPath"
    }
    $maxAttempts = 20
    for ($attempt = 1; $attempt -le $maxAttempts; $attempt++) {
        try {
            Remove-Item -LiteralPath $TargetPath -Recurse -Force -ErrorAction Stop
            return
        }
        catch {
            if ($attempt -ge $maxAttempts -or -not (Test-Path -LiteralPath $TargetPath)) {
                throw
            }
            Start-Sleep -Milliseconds 250
        }
    }
}
