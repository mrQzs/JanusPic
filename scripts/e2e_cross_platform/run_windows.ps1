param(
    [string]$Tier = "all",
    [string]$Env = "current",
    [string]$BuildDir = "",
    [switch]$Strict,
    [string]$ReportJson = "",
    [string]$RemoteRepoDir = "",
    [string]$Feature = "",
    [string]$CaseId = ""
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$Runner = Join-Path $PSScriptRoot "run_e2e.py"

$ArgsList = @("-B", $Runner, "--tier", $Tier, "--env", $Env, "--repo-root", $RepoRoot)
if ($BuildDir) { $ArgsList += @("--build-dir", $BuildDir) }
if ($Strict) { $ArgsList += "--strict" }
if ($ReportJson) { $ArgsList += @("--report-json", $ReportJson) }
if ($RemoteRepoDir) { $ArgsList += @("--remote-repo-dir", $RemoteRepoDir) }
if ($Feature) { $ArgsList += @("--feature", $Feature) }
if ($CaseId) { $ArgsList += @("--case-id", $CaseId) }

& python @ArgsList
exit $LASTEXITCODE
