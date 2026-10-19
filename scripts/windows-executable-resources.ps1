# Definitions only.  Loading a PE as a data file never executes its entry point
# or loads its dependencies.  This check is also usable for unsigned CI builds;
# the signed-release caller retains all of its separate trust checks.
function Assert-JanusExecutableResources {
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [Parameter(Mandatory = $true)][string]$ExpectedVersion
    )
    if ($ExpectedVersion -notmatch '^\d+\.\d+\.\d+$') {
        throw "ExpectedVersion must be x.y.z: $ExpectedVersion"
    }
    $Path = (Resolve-Path -LiteralPath $Path -ErrorAction Stop).Path
    $version = [Diagnostics.FileVersionInfo]::GetVersionInfo($Path)
    $expected = "$ExpectedVersion.0"
    $fileVersion = '{0}.{1}.{2}.{3}' -f $version.FileMajorPart,
        $version.FileMinorPart, $version.FileBuildPart, $version.FilePrivatePart
    $productVersion = '{0}.{1}.{2}.{3}' -f $version.ProductMajorPart,
        $version.ProductMinorPart, $version.ProductBuildPart, $version.ProductPrivatePart
    if ([string]::IsNullOrWhiteSpace($version.FileVersion) -or
        $fileVersion -cne $expected -or $productVersion -cne $expected -or
        $version.FileVersion -cne $expected -or $version.ProductVersion -cne $expected) {
        throw "Main executable version mismatch: expected $expected, got file '$($version.FileVersion)' / product '$($version.ProductVersion)'."
    }
    if ($version.OriginalFilename -cne 'JanusPic.exe' -or
        $version.ProductName -cne 'JanusPic') {
        throw 'Main executable identity mismatch: expected JanusPic.exe / JanusPic.'
    }

    if (-not ('Janus.Release.ExecutableIcons' -as [type])) {
        Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Runtime.InteropServices;

namespace Janus.Release {
    public static class ExecutableIcons {
        private delegate bool EnumNames(IntPtr module, IntPtr type, IntPtr name, IntPtr parameter);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr LoadLibraryExW(string path, IntPtr file, uint flags);
        [DllImport("kernel32.dll")] private static extern bool FreeLibrary(IntPtr module);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool EnumResourceNamesW(IntPtr module, IntPtr type, EnumNames callback, IntPtr parameter);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
        private static extern IntPtr FindResourceW(IntPtr module, IntPtr name, IntPtr type);
        [DllImport("kernel32.dll")] private static extern uint SizeofResource(IntPtr module, IntPtr resource);
        [DllImport("kernel32.dll")] private static extern IntPtr LoadResource(IntPtr module, IntPtr resource);
        [DllImport("kernel32.dll")] private static extern IntPtr LockResource(IntPtr resource);
        [DllImport("user32.dll")]
        private static extern IntPtr CreateIconFromResourceEx(IntPtr bits, uint bytes,
            bool icon, uint version, int width, int height, uint flags);
        [DllImport("user32.dll")] private static extern bool DestroyIcon(IntPtr icon);

        public static int[] ReadSizes(string path) {
            // LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE
            IntPtr module = LoadLibraryExW(path, IntPtr.Zero, 0x22);
            if (module == IntPtr.Zero) throw new Win32Exception(Marshal.GetLastWin32Error());
            var sizes = new SortedSet<int>();
            Exception failure = null;
            bool found = false;
            try {
                EnumNames callback = delegate(IntPtr m, IntPtr type, IntPtr name, IntPtr unused) {
                    try {
                        IntPtr group = FindResourceW(m, name, type);
                        uint length = SizeofResource(m, group);
                        if (length < 6 || length > 65536) throw new InvalidOperationException("Invalid icon group size.");
                        IntPtr bytes = LockResource(LoadResource(m, group));
                        if (bytes == IntPtr.Zero) throw new InvalidOperationException("Icon group cannot be read.");
                        int count = (ushort)Marshal.ReadInt16(bytes, 4);
                        if (Marshal.ReadInt16(bytes, 0) != 0 || Marshal.ReadInt16(bytes, 2) != 1 ||
                            count == 0 || 6 + count * 14 > length)
                            throw new InvalidOperationException("Invalid icon group header.");
                        for (int i = 0; i < count; ++i) {
                            int offset = 6 + i * 14;
                            int width = Marshal.ReadByte(bytes, offset);
                            int height = Marshal.ReadByte(bytes, offset + 1);
                            if (width == 0) width = 256;
                            if (height == 0) height = 256;
                            uint declared = (uint)Marshal.ReadInt32(bytes, offset + 8);
                            int id = (ushort)Marshal.ReadInt16(bytes, offset + 12);
                            IntPtr resource = FindResourceW(m, new IntPtr(id), new IntPtr(3)); // RT_ICON
                            if (resource == IntPtr.Zero || declared == 0 || declared != SizeofResource(m, resource))
                                throw new InvalidOperationException("Icon group refers to a missing or invalid icon image.");
                            IntPtr pixels = LockResource(LoadResource(m, resource));
                            if (pixels == IntPtr.Zero) throw new InvalidOperationException("Icon image cannot be read.");
                            IntPtr icon = CreateIconFromResourceEx(pixels, declared, true, 0x00030000, width, height, 0);
                            if (icon == IntPtr.Zero) throw new InvalidOperationException("Icon image cannot be decoded.");
                            DestroyIcon(icon);
                            if (width == height) sizes.Add(width);
                        }
                        found = true;
                        return true;
                    } catch (Exception e) { failure = e; return false; }
                };
                bool complete = EnumResourceNamesW(module, new IntPtr(14), callback, IntPtr.Zero); // RT_GROUP_ICON
                GC.KeepAlive(callback);
                if (failure != null) throw failure;
                if (!complete || !found) throw new InvalidOperationException("Main executable has no readable icon group.");
                var result = new int[sizes.Count];
                sizes.CopyTo(result);
                return result;
            } finally { FreeLibrary(module); }
        }
    }
}
'@ -ErrorAction Stop
    }
    $sizes = @([Janus.Release.ExecutableIcons]::ReadSizes($Path))
    foreach ($size in @(16, 24, 32, 48, 64, 128, 256)) {
        if ($sizes -notcontains $size) {
            throw "Main executable is missing its ${size}px product icon."
        }
    }
}

function Assert-JanusPortableExecutableResources {
    param(
        [Parameter(Mandatory = $true)][string]$ArchivePath,
        [Parameter(Mandatory = $true)][string]$ExpectedVersion
    )
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $archive = [IO.Compression.ZipFile]::OpenRead((Resolve-Path -LiteralPath $ArchivePath).Path)
    $temporary = Join-Path ([IO.Path]::GetTempPath()) ("JanusPic-resource-check-{0}.exe" -f [guid]::NewGuid().ToString('N'))
    try {
        # Case-insensitive duplicate detection matches the destination Windows
        # filesystem.  Never extract an archive-supplied path or execute it.
        $entries = @($archive.Entries | Where-Object {
            $_.FullName.Replace('\', '/').Split('/')[-1] -ieq 'JanusPic.exe'
        })
        if ($entries.Count -ne 1 -or $entries[0].FullName -ine 'JanusPic.exe') {
            throw 'Portable archive must contain exactly one root JanusPic.exe, without another nested copy.'
        }
        if ($entries[0].Length -le 0 -or $entries[0].Length -gt 64MB) {
            throw 'Portable main executable has an invalid size.'
        }
        $source = $entries[0].Open()
        try {
            $destination = [IO.File]::Open($temporary, [IO.FileMode]::CreateNew,
                [IO.FileAccess]::Write, [IO.FileShare]::None)
            try {
                $buffer = New-Object byte[] 65536
                $total = 0L
                while (($read = $source.Read($buffer, 0, $buffer.Length)) -gt 0) {
                    $total += $read
                    if ($total -gt 64MB -or $total -gt $entries[0].Length) {
                        throw 'Portable main executable exceeds its declared size.'
                    }
                    $destination.Write($buffer, 0, $read)
                }
                if ($total -ne $entries[0].Length) { throw 'Portable main executable is truncated.' }
            } finally { $destination.Dispose() }
        } finally { $source.Dispose() }
        Assert-JanusExecutableResources -Path $temporary -ExpectedVersion $ExpectedVersion
    } finally {
        $archive.Dispose()
        Remove-Item -LiteralPath $temporary -Force -ErrorAction SilentlyContinue
    }
}
