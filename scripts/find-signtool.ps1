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
