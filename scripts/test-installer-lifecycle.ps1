param(
    [Parameter(Mandatory = $true)][string]$SourceDir,
    [string]$Version = ''
)

$ErrorActionPreference = 'Stop'
$helperPath = Join-Path $PSScriptRoot 'installer-lifecycle-helpers.ps1'
. $helperPath
Assert-GitHubHostedDisposableRunner
if ($env:RUNNER_OS -ne 'Windows' -or $env:RUNNER_ARCH -ne 'X64') {
    throw 'Installer lifecycle tests require a 64-bit GitHub-hosted Windows runner.'
}
if (Get-Process -Name JanusPic -ErrorAction SilentlyContinue) {
    throw 'Refusing installer lifecycle test while a JanusPic process is running.'
}

# The production AppId writes fixed per-user registry locations. A custom /DIR
# does not isolate those writes, so this real-install test is limited to the
# disposable GitHub-hosted runner assigned to this workflow job.
if (-not $env:RUNNER_TEMP) {
    throw 'RUNNER_TEMP is required for disposable installer lifecycle paths.'
}

$releaseBuildDir = (Resolve-Path -LiteralPath $SourceDir).Path
$exeSource = Join-Path $releaseBuildDir 'JanusPic.exe'
foreach ($requiredPayload in @('JanusPic.exe', 'JanusAiWorker.exe')) {
    if (-not (Test-Path -LiteralPath (Join-Path $releaseBuildDir $requiredPayload) -PathType Leaf)) {
        throw "Release payload does not contain ${requiredPayload}: $releaseBuildDir"
    }
}

if (-not $Version) {
    $Version = (Get-Item -LiteralPath $exeSource).VersionInfo.ProductVersion
    if ($Version -match '^([0-9]+\.[0-9]+\.[0-9]+)') { $Version = $Matches[1] }
}
if ($Version -notmatch '^([0-9]+)\.([0-9]+)\.([0-9]+)$') {
    throw "Version must be x.y.z and match the Release executable: $Version"
}
$versionParts = @([int]$Matches[1], [int]$Matches[2], [int]$Matches[3])
$exeVersion = (Get-Item -LiteralPath $exeSource).VersionInfo.ProductVersion
if ($exeVersion -notmatch '^([0-9]+\.[0-9]+\.[0-9]+)') {
    throw "Could not read a numeric product version from JanusPic.exe: $exeVersion"
}
if ($Matches[1] -ne $Version) {
    throw "Installer baseline $Version does not match executable version $($Matches[1])."
}
if ($versionParts[2] -gt 65535 -or $versionParts[2] -lt 0 -or $versionParts[1] -gt 65535) {
    throw 'Version components are outside the supported range.'
}
if ($versionParts[0] -gt 65535 -or $versionParts[1] -gt 65535 -or $versionParts[2] + 1 -gt 65535) {
    throw 'Version components are outside the Inno Setup version range including lifecycle increments.'
}

$runId = if ($env:GITHUB_RUN_ID) { $env:GITHUB_RUN_ID } else { 'refused' }
$runnerTemp = (Resolve-Path -LiteralPath $env:RUNNER_TEMP).Path
$testRoot = Get-DisposableChildPath $runnerTemp "JanusPic installer lifecycle 空格 $runId $([guid]::NewGuid().ToString('N'))"
$outputRoot = Join-Path $testRoot '输出 installers'
$installDir = Join-Path $testRoot '安装路径 with spaces'
$sentinelDir = Join-Path $env:LOCALAPPDATA "JanusPic\InstallerLifecycle-$runId-$([guid]::NewGuid().ToString('N'))"
$sentinelPath = Join-Path $sentinelDir 'installer-lifecycle-sentinel.txt'
$makeInstaller = Join-Path $PSScriptRoot 'make-installer.ps1'
$makePortable = Join-Path $PSScriptRoot 'make-portable.ps1'
$appId = '{4F6CCB90-BCBB-482A-A2D1-6CF3B5AC56E4}'
$uninstallSubkey = "Software\Microsoft\Windows\CurrentVersion\Uninstall\${appId}_is1"
$thumbnailClsid = '{F8C77E1C-832F-45E6-ACE7-7EC0C426E19B}'
$thumbnailIid = '{E357FCCD-A995-4576-B01F-234630154E96}'
$thumbnailRegistry = "Software\Classes\CLSID\$thumbnailClsid"
$approvedRegistry = "Software\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved"
$programsDir = [Environment]::GetFolderPath([Environment+SpecialFolder]::Programs)
$shortcutPath = Join-Path $programsDir 'JanusPic.lnk'
$uninstaller = Join-Path $installDir 'unins000.exe'

function Assert-True([bool]$Condition, [string]$Message) {
    if (-not $Condition) { throw "Installer lifecycle assertion failed: $Message" }
}

function Get-CurrentUserRegistryKey([string]$Subkey, [bool]$Writable = $false) {
    $base = [Microsoft.Win32.RegistryKey]::OpenBaseKey(
        [Microsoft.Win32.RegistryHive]::CurrentUser,
        [Microsoft.Win32.RegistryView]::Registry64)
    try { return $base.OpenSubKey($Subkey, $Writable) }
    finally { $base.Dispose() }
}

function Test-RegistryKey([string]$Subkey) {
    $key = Get-CurrentUserRegistryKey $Subkey
    if ($key) { $key.Dispose(); return $true }
    return $false
}

function Get-RegistryValue([string]$Subkey, [string]$Name = '') {
    $key = Get-CurrentUserRegistryKey $Subkey
    if (-not $key) { return $null }
    try {
        if ($key.GetValueNames() -notcontains $Name) { return $null }
        return $key.GetValue($Name, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
    }
    finally { $key.Dispose() }
}

function Assert-RegistryString([string]$Subkey, [string]$Name, [string]$Expected, [string]$Label) {
    $actual = Get-RegistryValue $Subkey $Name
    Assert-True ($actual -eq $Expected) "$Label expected '$Expected', got '$actual'"
}

function Assert-RegistryAbsent([string]$Subkey, [string]$Label) {
    Assert-True (-not (Test-RegistryKey $Subkey)) "$Label should be absent: HKCU\$Subkey"
}

function Get-AssociationValueState([string]$Subkey, [string]$Name) {
    $key = Get-CurrentUserRegistryKey $Subkey
    try {
        if (-not $key -or $key.GetValueNames() -notcontains $Name) {
            return [ordered]@{ Exists = $false } | ConvertTo-Json -Compress
        }
        return [ordered]@{
            Exists = $true
            Kind = $key.GetValueKind($Name).ToString()
            Value = $key.GetValue($Name, $null,
                [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
        } | ConvertTo-Json -Compress
    }
    finally { if ($key) { $key.Dispose() } }
}

function Assert-DefaultAssociationPreserved {
    foreach ($snapshot in $associationSnapshots) {
        $state = Get-AssociationValueState $snapshot.Subkey $snapshot.Name
        Assert-True ($state -ceq $snapshot.State) "default association remains unchanged: HKCU\$($snapshot.Subkey) [$($snapshot.Name)]"
    }
}

function Assert-InstalledState([string]$ExpectedInstallerVersion, [bool]$ShellTask, [bool]$ThumbnailTask) {
    Assert-DefaultAssociationPreserved
    Assert-True (Test-Path -LiteralPath $exeSource -PathType Leaf) 'source executable still exists'
    foreach ($payloadFile in @('JanusPic.exe', 'JanusAiWorker.exe')) {
        $sourceFile = Join-Path $SourceDir $payloadFile
        $installedFile = Join-Path $installDir $payloadFile
        Assert-True (Test-Path -LiteralPath $installedFile -PathType Leaf) "installed payload exists: $payloadFile"
        $sourceHash = (Get-FileHash -LiteralPath $sourceFile -Algorithm SHA256).Hash
        $installedHash = (Get-FileHash -LiteralPath $installedFile -Algorithm SHA256).Hash
        Assert-True ($sourceHash -eq $installedHash) "installed payload matches Release SHA-256: $payloadFile"
    }
    $installedExeVersion = (Get-Item -LiteralPath (Join-Path $installDir 'JanusPic.exe')).VersionInfo.ProductVersion
    Assert-True ($installedExeVersion -eq $exeVersion) 'EXE product version remains the Release payload version'

    $displayName = [string](Get-RegistryValue $uninstallSubkey 'DisplayName')
    Assert-True ($displayName -in @("JanusPic $ExpectedInstallerVersion", "JanusPic version $ExpectedInstallerVersion")) "uninstall display name has a known English Inno Setup form: '$displayName'"
    Assert-RegistryString $uninstallSubkey 'DisplayVersion' $ExpectedInstallerVersion 'installer version'
    Assert-True (Test-Path -LiteralPath $shortcutPath -PathType Leaf) 'Start Menu shortcut exists'
    $shortcut = (New-Object -ComObject WScript.Shell).CreateShortcut($shortcutPath)
    $installedExe = Join-Path $installDir 'JanusPic.exe'
    Assert-True ($shortcut.TargetPath -eq $installedExe) 'Start Menu shortcut targets the installed executable'
    . (Join-Path $PSScriptRoot 'windows-executable-resources.ps1')
    Assert-JanusExecutableResources -Path $installedExe -ExpectedVersion $Version
    $iconLocation = [string]$shortcut.IconLocation
    $iconParts = $iconLocation.Split(',', 2)
    $iconPath = $iconParts[0].Trim().Trim('"')
    $iconIndex = if ($iconParts.Count -gt 1) { $iconParts[1].Trim() } else { '0' }
    if ([string]::IsNullOrWhiteSpace($iconPath)) {
        Assert-True ($iconIndex -eq '0') 'default shortcut icon uses index zero'
    }
    else {
        Assert-True ([IO.Path]::GetFullPath($iconPath) -ieq [IO.Path]::GetFullPath($installedExe)) 'explicit shortcut icon path exactly matches the installed executable'
        Assert-True ($iconIndex -eq '0') 'explicit shortcut icon uses index zero'
    }
    Assert-RegistryString 'Software\Classes\JanusPic.Image' '' 'JanusPic Image' 'ProgID description'
    Assert-True (Test-Path -LiteralPath $sentinelPath -PathType Leaf) 'user data sentinel remains present during upgrade'

    $registeredApps = Get-RegistryValue 'Software\RegisteredApplications' 'JanusPic'
    Assert-True ($registeredApps -eq 'Software\JanusPic\Capabilities') 'RegisteredApplications points at JanusPic capabilities'
    Assert-RegistryString 'Software\JanusPic\Capabilities' 'ApplicationName' 'JanusPic' 'registered application capability'
    $jpgOpenWith = Get-CurrentUserRegistryKey 'Software\Classes\.jpg\OpenWithProgids'
    Assert-True ($null -ne $jpgOpenWith -and $jpgOpenWith.GetValueNames() -contains 'JanusPic.Image') '.jpg OpenWithProgids contains the JanusPic ProgID'
    if ($jpgOpenWith) { $jpgOpenWith.Dispose() }

    $shellRegistrations = @(
        'Software\Classes\SystemFileAssociations\image\shell\JanusPic.Open',
        'Software\Classes\SystemFileAssociations\image\shell\JanusPic.Browse',
        'Software\Classes\JanusPic.Image\shell\JanusPic.Open',
        'Software\Classes\JanusPic.Image\shell\JanusPic.Browse',
        'Software\Classes\Directory\shell\JanusPic.Browse',
        'Software\Classes\Directory\Background\shell\JanusPic.Browse')
    if ($ShellTask) {
        $fileCommand = '"' + $installedExe + '" "%1"'
        $browseFileCommand = '"' + $installedExe + '" --browse "%1"'
        $browseBackgroundCommand = '"' + $installedExe + '" --browse "%V"'
        $verbIcon = $installedExe + ',1'
        Assert-RegistryString ($shellRegistrations[0] + '\command') '' $fileCommand 'image context-menu command'
        Assert-RegistryString $shellRegistrations[0] 'Icon' $verbIcon 'image context-menu icon'
        Assert-RegistryString ($shellRegistrations[1] + '\command') '' $browseFileCommand 'image browse context-menu command'
        Assert-RegistryString $shellRegistrations[1] 'Icon' $verbIcon 'image browse context-menu icon'
        Assert-RegistryString ($shellRegistrations[2] + '\command') '' $fileCommand 'ProgID context-menu command'
        Assert-RegistryString $shellRegistrations[2] 'Icon' $verbIcon 'ProgID context-menu icon'
        Assert-RegistryString ($shellRegistrations[3] + '\command') '' $browseFileCommand 'ProgID browse context-menu command'
        Assert-RegistryString $shellRegistrations[3] 'Icon' $verbIcon 'ProgID browse context-menu icon'
        Assert-RegistryString ($shellRegistrations[4] + '\command') '' $browseFileCommand 'directory context-menu command'
        Assert-RegistryString $shellRegistrations[4] 'Icon' $verbIcon 'directory context-menu icon'
        Assert-RegistryString ($shellRegistrations[5] + '\command') '' $browseBackgroundCommand 'directory-background context-menu command'
        Assert-RegistryString $shellRegistrations[5] 'Icon' $verbIcon 'directory-background context-menu icon'
    }
    else {
        foreach ($verb in $shellRegistrations) {
            Assert-RegistryAbsent $verb 'shellcontext registration after task is disabled'
        }
    }

    if ($ThumbnailTask) {
        Assert-True (Test-Path -LiteralPath (Join-Path $installDir 'JanusPicThumbnailProvider.dll') -PathType Leaf) 'opt-in thumbnail provider DLL is installed'
        Assert-True (Test-RegistryKey $thumbnailRegistry) 'opt-in thumbnail CLSID is registered'
        Assert-RegistryString "$thumbnailRegistry\InprocServer32" '' (Join-Path $installDir 'JanusPicThumbnailProvider.dll') 'thumbnail COM server path'
        Assert-RegistryString $approvedRegistry $thumbnailClsid 'JanusPic Explorer Thumbnail Provider' 'approved shell extension'
    }
    else {
        Assert-RegistryAbsent $thumbnailRegistry 'thumbnail CLSID after task is disabled'
        Assert-True ((Get-RegistryValue $approvedRegistry $thumbnailClsid) -eq $null) 'thumbnail provider is removed from Approved when task is disabled'
    }
}

function Invoke-Setup([string]$SetupPath, [string]$Stage, [string]$Tasks = '') {
    $arguments = @('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/SP-', "/DIR=`"$installDir`"")
    $arguments += '/LANG=english'
    $logPath = Join-Path $testRoot "setup-$Stage-lifecycle.log"
    $arguments += "/LOG=`"$logPath`""
    if ($Tasks) { $arguments += "/TASKS=$Tasks" }
    $process = Start-Process -FilePath $SetupPath -ArgumentList $arguments -WindowStyle Hidden -PassThru
    if (-not $process.WaitForExit(120000)) {
        & (Join-Path $env:WINDIR 'System32\taskkill.exe') /PID $process.Id /T /F | Out-Null
        [void]$process.WaitForExit(10000)
        if (-not $process.HasExited) { $process.Kill() }
        throw "setup timed out after 120 seconds at stage $Stage; its process tree was terminated"
    }
    if ($process.ExitCode -ne 0) {
        if (Test-Path -LiteralPath $logPath) { Get-Content -LiteralPath $logPath -Tail 60 | Write-Host }
        throw "setup exited with code $($process.ExitCode)"
    }
}

function Invoke-Uninstall {
    if (Test-Path -LiteralPath $uninstaller -PathType Leaf) {
        $logPath = Join-Path $testRoot 'uninstall-lifecycle.log'
        $process = Start-Process -FilePath $uninstaller -ArgumentList @('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/LANG=english', "/LOG=`"$logPath`"") -WindowStyle Hidden -PassThru
        if (-not $process.WaitForExit(120000)) {
            & (Join-Path $env:WINDIR 'System32\taskkill.exe') /PID $process.Id /T /F | Out-Null
            [void]$process.WaitForExit(10000)
            if (-not $process.HasExited) { $process.Kill() }
            throw 'uninstaller timed out after 120 seconds; its process tree was terminated'
        }
        if ($process.ExitCode -ne 0) {
            if (Test-Path -LiteralPath $logPath) { Get-Content -LiteralPath $logPath -Tail 60 | Write-Host }
            throw "uninstaller exited with code $($process.ExitCode)"
        }
        # Inno Setup spawns a detached helper copy in %TEMP% to finish deleting unins000.exe
        # and closing its log file after the parent exits; wait briefly for handles to settle.
        $deadline = [DateTime]::UtcNow.AddSeconds(10)
        while ([DateTime]::UtcNow -lt $deadline) {
            $dirGone = -not (Test-Path -LiteralPath $installDir)
            $logFree = $true
            if (Test-Path -LiteralPath $logPath -PathType Leaf) {
                try {
                    $fs = [IO.File]::Open($logPath, [IO.FileMode]::Open, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
                    $fs.Dispose()
                }
                catch { $logFree = $false }
            }
            if ($dirGone -and $logFree) { break }
            Start-Sleep -Milliseconds 200
        }
    }
}

function Compile-Installer([string]$InstallerVersion) {
    $versionOutput = Join-Path $outputRoot $InstallerVersion
    New-Item -ItemType Directory -Force -Path $versionOutput | Out-Null
    & $makeInstaller -Version $InstallerVersion -SourceDir $SourceDir -OutputDir $versionOutput | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "make-installer.ps1 failed for $InstallerVersion with exit code $LASTEXITCODE" }
    $setupPath = Join-Path $versionOutput "JanusPic-$InstallerVersion-windows-x64-setup.exe"
    Assert-True (Test-Path -LiteralPath $setupPath -PathType Leaf) "production installer compiled: $setupPath"
    return $setupPath
}

function Get-NextInstallerVersion([int]$Increment) {
    $patch = $versionParts[2] + $Increment
    if ($patch -gt 65535) { throw 'Cannot generate distinct installer lifecycle versions.' }
    return "$($versionParts[0]).$($versionParts[1]).$patch"
}

# The fixed AppId means a path override cannot make a pre-existing installation
# safe to overwrite. A hosted runner should be clean; fail closed if it is not.
Assert-RegistryAbsent $uninstallSubkey 'pre-existing JanusPic installation'
foreach ($preexistingKey in @(
    'Software\Classes\JanusPic.Image',
    'Software\JanusPic\Capabilities',
    'Software\Classes\SystemFileAssociations\image\shell\JanusPic.Open',
    'Software\Classes\SystemFileAssociations\image\shell\JanusPic.Browse',
    'Software\Classes\Directory\shell\JanusPic.Browse',
    'Software\Classes\Directory\Background\shell\JanusPic.Browse',
    $thumbnailRegistry)) {
    Assert-RegistryAbsent $preexistingKey 'pre-existing JanusPic integration'
}
Assert-True ((Get-RegistryValue 'Software\RegisteredApplications' 'JanusPic') -eq $null) 'pre-existing RegisteredApplications value is absent'
if (Test-Path -LiteralPath $shortcutPath) {
    throw "Refusing to overwrite an existing JanusPic Start Menu shortcut: $shortcutPath"
}

$foreignHandlerPath = "Software\Classes\.jpg\shellex\$thumbnailIid"
# UserChoice is protected by Windows. Observe its existing values without
# attempting to forge or replace a hash; installing a viewer must not change it.
$userChoicePath = 'Software\Microsoft\Windows\CurrentVersion\Explorer\FileExts\.jpg\UserChoice'
$associationSnapshots = @(
    @{ Subkey = 'Software\Classes\.jpg'; Name = '' },
    @{ Subkey = $userChoicePath; Name = 'ProgId' },
    @{ Subkey = $userChoicePath; Name = 'Hash' }
)
foreach ($snapshot in $associationSnapshots) {
    $snapshot.State = Get-AssociationValueState $snapshot.Subkey $snapshot.Name
}
$foreignKeyExisted = $false
$foreignDefaultExisted = $false
$foreignDefaultOriginal = $null
$foreignDefaultKind = [Microsoft.Win32.RegistryValueKind]::String
$foreignPathCreatedBeforeTest = @{}
$foreignPathChain = @(
    $foreignHandlerPath,
    'Software\Classes\.jpg\shellex',
    'Software\Classes\.jpg'
)
$foreignClsid = '{A17E93AC-CF08-4B6B-8C2D-1699A937BC11}'
$installed = $false
$foreignRegistryTouched = $false
$lifecycleFailure = $null
try {
    if (Test-Path -LiteralPath $sentinelDir) {
        throw "Refusing to overwrite an existing user data sentinel directory: $sentinelDir"
    }
    New-Item -ItemType Directory -Force -Path $testRoot, $outputRoot, $sentinelDir | Out-Null
    Assert-NoReparsePoints $runnerTemp $testRoot
    $resolvedTestRoot = (Resolve-Path -LiteralPath $testRoot).Path
    if ([IO.Path]::GetFullPath($resolvedTestRoot) -ne [IO.Path]::GetFullPath($testRoot)) {
        throw 'Disposable test root resolved to an unexpected path.'
    }
    Set-Content -LiteralPath $sentinelPath -Value "lifecycle $runId" -Encoding UTF8

    $registryBase = [Microsoft.Win32.RegistryKey]::OpenBaseKey(
        [Microsoft.Win32.RegistryHive]::CurrentUser,
        [Microsoft.Win32.RegistryView]::Registry64)
    try {
        foreach ($path in $foreignPathChain) {
            $key = $registryBase.OpenSubKey($path)
            $foreignPathCreatedBeforeTest[$path] = ($null -ne $key)
            if ($key) { $key.Dispose() }
        }
        $foreignKey = $registryBase.OpenSubKey($foreignHandlerPath, $true)
        if ($foreignKey) {
            $foreignKeyExisted = $true
            $foreignDefaultExisted = $foreignKey.GetValueNames() -contains ''
            if ($foreignDefaultExisted) {
                $foreignDefaultOriginal = $foreignKey.GetValue('', $null,
                    [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
                $foreignDefaultKind = $foreignKey.GetValueKind('')
            }
            $foreignKey.Dispose()
        }
        $foreignRegistryTouched = $true
        $foreignKey = $registryBase.CreateSubKey($foreignHandlerPath)
        $foreignKey.SetValue('', $foreignClsid, [Microsoft.Win32.RegistryValueKind]::String)
        $foreignKey.Dispose()
    }
    finally { $registryBase.Dispose() }

    # Stage a clean, audited portable payload from the existing Release build.
    # The installer never consumes the build tree (which also contains tests).
    $portableOutputRoot = Join-Path $testRoot '便携包 output'
    & $makePortable -Version $Version -BuildDir $releaseBuildDir -OutputDir $portableOutputRoot | Out-Host
    $SourceDir = Join-Path $portableOutputRoot "JanusPic-$Version-portable-x64"
    Assert-True (Test-Path -LiteralPath (Join-Path $SourceDir 'JanusPic.exe') -PathType Leaf) 'clean portable payload was staged'

    # This is a same-payload AppId upgrade: only installer metadata changes.
    # EXE hash and product version are asserted at each stage; binary migration
    # across application versions is outside this test's claim.
    $installerVersions = @($Version, (Get-NextInstallerVersion 1))
    $setups = @($installerVersions | ForEach-Object { Compile-Installer $_ })

    Invoke-Setup $setups[0] 'baseline'
    $installed = $true
    Assert-InstalledState $installerVersions[0] $true $false
    Assert-True ((Get-RegistryValue "Software\Classes\.jpg\shellex\$thumbnailIid") -eq $foreignClsid) 'foreign thumbnail handler remains untouched during default install'

    Invoke-Setup $setups[1] 'opt-in' 'shellcontext,explorerthumbnails'
    Assert-InstalledState $installerVersions[1] $true $true
    Assert-True ((Get-RegistryValue $foreignHandlerPath) -eq $foreignClsid) 'foreign thumbnail handler remains untouched during opt-in upgrade'

    # Re-run the upgraded same-version installer with shell verbs closed.
    Invoke-Setup $setups[1] 'close-shellcontext' 'explorerthumbnails'
    Assert-InstalledState $installerVersions[1] $false $true
    Assert-True ((Get-RegistryValue $foreignHandlerPath) -eq $foreignClsid) 'foreign thumbnail handler remains untouched when shellcontext is closed'

    # Re-run once more with shell verbs enabled and thumbnail integration closed.
    Invoke-Setup $setups[1] 'reclose-thumbnails' 'shellcontext'
    Assert-InstalledState $installerVersions[1] $true $false
    Assert-True ((Get-RegistryValue $foreignHandlerPath) -eq $foreignClsid) 'foreign thumbnail handler remains untouched when thumbnail opt-in is closed'

    Invoke-Uninstall
    $installed = $false
    Assert-DefaultAssociationPreserved
    Assert-RegistryAbsent $uninstallSubkey 'uninstall registry entry after uninstall'
    Assert-RegistryAbsent 'Software\Classes\JanusPic.Image' 'ProgID after uninstall'
    Assert-True ((Get-RegistryValue 'Software\RegisteredApplications' 'JanusPic') -eq $null) 'RegisteredApplications value removed after uninstall'
    Assert-RegistryAbsent 'Software\JanusPic\Capabilities' 'application capabilities after uninstall'
    $jpgOpenWithAfterUninstall = Get-CurrentUserRegistryKey 'Software\Classes\.jpg\OpenWithProgids'
    Assert-True ($null -eq $jpgOpenWithAfterUninstall -or $jpgOpenWithAfterUninstall.GetValueNames() -notcontains 'JanusPic.Image') '.jpg OpenWithProgids value removed after uninstall'
    if ($jpgOpenWithAfterUninstall) { $jpgOpenWithAfterUninstall.Dispose() }
    foreach ($verb in @(
        'Software\Classes\SystemFileAssociations\image\shell\JanusPic.Open',
        'Software\Classes\SystemFileAssociations\image\shell\JanusPic.Browse',
        'Software\Classes\JanusPic.Image\shell\JanusPic.Open',
        'Software\Classes\JanusPic.Image\shell\JanusPic.Browse',
        'Software\Classes\Directory\shell\JanusPic.Browse',
        'Software\Classes\Directory\Background\shell\JanusPic.Browse')) {
        Assert-RegistryAbsent $verb 'shell verb after uninstall'
    }
    Assert-RegistryAbsent $thumbnailRegistry 'thumbnail CLSID after uninstall'
    Assert-True ((Get-RegistryValue $approvedRegistry $thumbnailClsid) -eq $null) 'Approved entry removed after uninstall'
    Assert-True (-not (Test-Path -LiteralPath $shortcutPath)) 'Start Menu shortcut removed after uninstall'
    Assert-True (-not (Test-Path -LiteralPath $installDir)) 'installation directory removed after uninstall'
    Assert-True (Test-Path -LiteralPath $sentinelPath -PathType Leaf) 'user data sentinel survives upgrade and uninstall'
    Assert-True ((Get-Content -LiteralPath $sentinelPath -Raw).Trim() -eq "lifecycle $runId") 'user data sentinel contents are unchanged'
    Assert-True ((Get-RegistryValue $foreignHandlerPath) -eq $foreignClsid) 'foreign thumbnail handler survives uninstall'

    Write-Host "PASS: same-payload production installer baseline/upgrade/task-toggle/uninstall ($($installerVersions -join ' -> ')); EXE payload stayed at $exeVersion."
}
catch {
    $lifecycleFailure = $_
    Write-Host "INSTALLER LIFECYCLE FAILURE: $($_.Exception.Message)"
    if (Test-Path -LiteralPath $testRoot) {
        Get-ChildItem -LiteralPath $testRoot -Filter '*-lifecycle.log' -Recurse -File -ErrorAction SilentlyContinue |
            ForEach-Object {
                Write-Host "--- $($_.Name) ---"
                Get-Content -LiteralPath $_.FullName -Tail 60 | Write-Host
            }
    }
    throw
}
finally {
    if ($installed -or (Test-Path -LiteralPath $uninstaller -PathType Leaf)) {
        try { Invoke-Uninstall }
        catch { Write-Warning "Best-effort cleanup uninstall failed: $_" }
    }

    # Restore only the exact foreign handler value this test owns. Any prior
    # value is returned verbatim; otherwise remove only empty keys we created.
    if ($foreignRegistryTouched) {
        $registryBase = [Microsoft.Win32.RegistryKey]::OpenBaseKey(
            [Microsoft.Win32.RegistryHive]::CurrentUser,
            [Microsoft.Win32.RegistryView]::Registry64)
        try {
            $foreignKey = $registryBase.OpenSubKey($foreignHandlerPath, $true)
            if ($foreignKey) {
                if ($foreignDefaultExisted) {
                    $foreignKey.SetValue('', $foreignDefaultOriginal, $foreignDefaultKind)
                }
                else {
                    $foreignKey.DeleteValue('', $false)
                }
                $canDeleteKey = -not $foreignKeyExisted -and $foreignKey.ValueCount -eq 0 -and $foreignKey.SubKeyCount -eq 0
                $foreignKey.Dispose()
                if ($canDeleteKey) { $registryBase.DeleteSubKey($foreignHandlerPath, $false) }
            }
            foreach ($path in $foreignPathChain) {
                if ($foreignPathCreatedBeforeTest[$path]) { continue }
                $key = $registryBase.OpenSubKey($path, $true)
                if (-not $key) { continue }
                $canDeleteKey = $key.ValueCount -eq 0 -and $key.SubKeyCount -eq 0
                $key.Dispose()
                if ($canDeleteKey) { $registryBase.DeleteSubKey($path, $false) }
            }
        }
        finally { $registryBase.Dispose() }
    }

    if (Test-Path -LiteralPath $sentinelPath) { Remove-Item -LiteralPath $sentinelPath -Force }
    if (Test-Path -LiteralPath $sentinelDir) {
        $sentinelChildren = @(Get-ChildItem -LiteralPath $sentinelDir -Force)
        if ($sentinelChildren.Count -eq 0) { Remove-Item -LiteralPath $sentinelDir -Force }
    }
    if (Test-Path -LiteralPath $testRoot) {
        try { Remove-DisposableDirectory $runnerTemp $testRoot }
        catch {
            if ($null -ne $lifecycleFailure) {
                Write-Warning "Best-effort disposable cleanup failed after earlier assertion failure: $_"
            }
            else { throw }
        }
    }
}
