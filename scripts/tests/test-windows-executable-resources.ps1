param(
    [Parameter(Mandatory = $true)][string]$Executable,
    [Parameter(Mandatory = $true)][string]$ExpectedVersion
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path (Split-Path -Parent $PSScriptRoot) 'windows-executable-resources.ps1')
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

# Only temporary copies are edited. These APIs inspect and rewrite PE resource
# data without executing the application or loading its dependent DLLs.
if (-not ('Janus.Tests.Win32ResourceMutation' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Runtime.InteropServices;

namespace Janus.Tests {
    public static class Win32ResourceMutation {
        private sealed class Entry {
            public int Id;
            public string Name;
            public ushort Language;
        }
        private delegate bool EnumNames(IntPtr module, IntPtr type, IntPtr name, IntPtr parameter);
        private delegate bool EnumLanguages(IntPtr module, IntPtr type, IntPtr name,
            ushort language, IntPtr parameter);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr LoadLibraryExW(string path, IntPtr file, uint flags);
        [DllImport("kernel32.dll")]
        private static extern bool FreeLibrary(IntPtr module);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool EnumResourceNamesW(IntPtr module, IntPtr type,
            EnumNames callback, IntPtr parameter);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool EnumResourceLanguagesW(IntPtr module, IntPtr type,
            IntPtr name, EnumLanguages callback, IntPtr parameter);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr BeginUpdateResourceW(string path, bool deleteExisting);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool UpdateResourceW(IntPtr update, IntPtr type, IntPtr name,
            ushort language, IntPtr data, uint size);
        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool EndUpdateResourceW(IntPtr update, bool discard);

        public static void DeleteType(string path, int resourceType) {
            var entries = new List<Entry>();
            Exception failure = null;
            IntPtr module = LoadLibraryExW(path, IntPtr.Zero, 0x22);
            if (module == IntPtr.Zero) throw new Win32Exception(Marshal.GetLastWin32Error());
            try {
                EnumNames names = delegate(IntPtr m, IntPtr type, IntPtr name, IntPtr parameter) {
                    try {
                        bool numeric = (unchecked((ulong)name.ToInt64()) >> 16) == 0;
                        int id = numeric ? name.ToInt32() : 0;
                        string text = numeric ? null : Marshal.PtrToStringUni(name);
                        EnumLanguages languages = delegate(IntPtr unusedModule, IntPtr unusedType,
                            IntPtr unusedName, ushort language, IntPtr unusedParameter) {
                            try {
                                entries.Add(new Entry { Id = id, Name = text, Language = language });
                                return true;
                            } catch (Exception e) { failure = e; return false; }
                        };
                        bool languagesComplete = EnumResourceLanguagesW(m, type, name, languages, IntPtr.Zero);
                        GC.KeepAlive(languages);
                        if (!languagesComplete) {
                            if (failure == null) failure = new Win32Exception(Marshal.GetLastWin32Error());
                            return false;
                        }
                        return true;
                    } catch (Exception e) { failure = e; return false; }
                };
                bool namesComplete = EnumResourceNamesW(module, new IntPtr(resourceType), names, IntPtr.Zero);
                GC.KeepAlive(names);
                if (failure != null) throw failure;
                if (!namesComplete || entries.Count == 0)
                    throw new InvalidOperationException("Fixture source is missing resource type " + resourceType);
            } finally { FreeLibrary(module); }

            // Release the resource mapping before requesting a write handle.
            IntPtr update = BeginUpdateResourceW(path, false);
            if (update == IntPtr.Zero) throw new Win32Exception(Marshal.GetLastWin32Error());
            try {
                foreach (Entry entry in entries) {
                    IntPtr name = entry.Name == null ? new IntPtr(entry.Id) : Marshal.StringToHGlobalUni(entry.Name);
                    try {
                        if (!UpdateResourceW(update, new IntPtr(resourceType), name,
                                entry.Language, IntPtr.Zero, 0))
                            throw new Win32Exception(Marshal.GetLastWin32Error());
                    } finally {
                        if (entry.Name != null) Marshal.FreeHGlobal(name);
                    }
                }
                bool committed = EndUpdateResourceW(update, false);
                update = IntPtr.Zero;
                if (!committed) throw new Win32Exception(Marshal.GetLastWin32Error());
            } finally {
                if (update != IntPtr.Zero) EndUpdateResourceW(update, true);
            }
        }
    }
}
'@ -ErrorAction Stop
}

function Assert-FailsWith {
    param([scriptblock]$Action, [string]$Message)
    $failure = $null
    try { & $Action | Out-Null } catch { $failure = $_.Exception }
    if ($null -eq $failure) { throw "Expected resource validation to fail with '$Message'." }
    if ($failure.ToString().IndexOf($Message, [StringComparison]::OrdinalIgnoreCase) -lt 0) {
        throw "Expected failure containing '$Message', got: $($failure.ToString())"
    }
}

function New-FixtureArchive {
    param([string]$Path, [object[]]$Entries)
    $output = [IO.File]::Open($Path, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::None)
    $archive = $null
    try {
        $archive = [IO.Compression.ZipArchive]::new($output, [IO.Compression.ZipArchiveMode]::Create, $false)
        foreach ($item in $Entries) {
            $entry = $archive.CreateEntry($item.Name, [IO.Compression.CompressionLevel]::Fastest)
            $input = [IO.File]::OpenRead($item.Path)
            try {
                $stream = $entry.Open()
                try { $input.CopyTo($stream) } finally { $stream.Dispose() }
            } finally { $input.Dispose() }
        }
    } finally {
        if ($null -ne $archive) { $archive.Dispose() }
        $output.Dispose()
    }
}

$Executable = (Resolve-Path -LiteralPath $Executable).Path
if (-not (Test-Path -LiteralPath $Executable -PathType Leaf)) { throw 'Executable must be an existing file.' }
$originalHash = (Get-FileHash -LiteralPath $Executable -Algorithm SHA256).Hash
$temporaryRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\', '/') + [IO.Path]::DirectorySeparatorChar
$fixtureName = 'JanusPic-resource-tests-' + [guid]::NewGuid().ToString('N')
$fixtureRoot = [IO.Path]::GetFullPath((Join-Path $temporaryRoot $fixtureName))
if (-not $fixtureRoot.StartsWith($temporaryRoot, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Unsafe fixture directory.'
}
$null = New-Item -ItemType Directory -Path $fixtureRoot
try {
    Assert-JanusExecutableResources -Path $Executable -ExpectedVersion $ExpectedVersion
    $wrongVersion = if ($ExpectedVersion -eq '0.0.0') { '0.0.1' } else { '0.0.0' }
    Assert-FailsWith { Assert-JanusExecutableResources -Path $Executable -ExpectedVersion $wrongVersion } 'version mismatch'

    $missingVersion = Join-Path $fixtureRoot 'missing-version.exe'
    $missingGroup = Join-Path $fixtureRoot 'missing-icon-group.exe'
    $missingImage = Join-Path $fixtureRoot 'missing-icon-image.exe'
    foreach ($copy in @($missingVersion, $missingGroup, $missingImage)) {
        Copy-Item -LiteralPath $Executable -Destination $copy
    }
    [Janus.Tests.Win32ResourceMutation]::DeleteType($missingVersion, 16)
    Assert-FailsWith { Assert-JanusExecutableResources -Path $missingVersion -ExpectedVersion $ExpectedVersion } 'version mismatch'
    [Janus.Tests.Win32ResourceMutation]::DeleteType($missingGroup, 14)
    Assert-FailsWith { Assert-JanusExecutableResources -Path $missingGroup -ExpectedVersion $ExpectedVersion } 'no readable icon group'
    [Janus.Tests.Win32ResourceMutation]::DeleteType($missingImage, 3)
    Assert-FailsWith { Assert-JanusExecutableResources -Path $missingImage -ExpectedVersion $ExpectedVersion } 'missing or invalid icon image'

    $validZip = Join-Path $fixtureRoot 'valid.zip'
    New-FixtureArchive -Path $validZip -Entries @(@{ Name = 'JanusPic.exe'; Path = $Executable })
    Assert-JanusPortableExecutableResources -ArchivePath $validZip -ExpectedVersion $ExpectedVersion

    $nestedZip = Join-Path $fixtureRoot 'nested-only.zip'
    New-FixtureArchive -Path $nestedZip -Entries @(@{ Name = 'nested/JanusPic.exe'; Path = $Executable })
    Assert-FailsWith { Assert-JanusPortableExecutableResources -ArchivePath $nestedZip -ExpectedVersion $ExpectedVersion } 'exactly one root JanusPic.exe'

    $duplicateZip = Join-Path $fixtureRoot 'duplicate-case.zip'
    New-FixtureArchive -Path $duplicateZip -Entries @(
        @{ Name = 'JanusPic.exe'; Path = $Executable },
        @{ Name = 'januspic.EXE'; Path = $Executable }
    )
    Assert-FailsWith { Assert-JanusPortableExecutableResources -ArchivePath $duplicateZip -ExpectedVersion $ExpectedVersion } 'exactly one root JanusPic.exe'

    $ambiguousZip = Join-Path $fixtureRoot 'root-and-nested.zip'
    New-FixtureArchive -Path $ambiguousZip -Entries @(
        @{ Name = 'JanusPic.exe'; Path = $Executable },
        @{ Name = 'old-version/JanusPic.exe'; Path = $Executable }
    )
    Assert-FailsWith { Assert-JanusPortableExecutableResources -ArchivePath $ambiguousZip -ExpectedVersion $ExpectedVersion } 'exactly one root JanusPic.exe'

    $missingIconZip = Join-Path $fixtureRoot 'missing-icon-payload.zip'
    New-FixtureArchive -Path $missingIconZip -Entries @(@{ Name = 'JanusPic.exe'; Path = $missingImage })
    Assert-FailsWith { Assert-JanusPortableExecutableResources -ArchivePath $missingIconZip -ExpectedVersion $ExpectedVersion } 'missing or invalid icon image'
} finally {
    try {
        $resolved = [IO.Path]::GetFullPath($fixtureRoot)
        if (-not $resolved.StartsWith($temporaryRoot, [StringComparison]::OrdinalIgnoreCase) -or
            [IO.Path]::GetFileName($resolved) -cne $fixtureName) {
            throw 'Refusing to clean an unexpected resource-test directory.'
        }
        if (Test-Path -LiteralPath $resolved) {
            if ((Get-Item -LiteralPath $resolved).Attributes -band [IO.FileAttributes]::ReparsePoint) {
                throw 'Refusing to traverse a substituted resource-test directory.'
            }
            Remove-Item -LiteralPath $resolved -Recurse -Force
        }
    } finally {
        if ((Get-FileHash -LiteralPath $Executable -Algorithm SHA256).Hash -cne $originalHash) {
            throw 'Resource regression tests changed the original executable.'
        }
    }
}

Write-Output 'PASS: 10 executable/ZIP resource checks; original executable bytes unchanged.'
