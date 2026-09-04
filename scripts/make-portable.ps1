# JanusPic 绿色版打包脚本
# 白名单式收集 build/vs-x64/bin/Release 运行时集合,剔除测试产物与
# 开发残留,附带 VC143 CRT(app-local,免装 redist),产出:
#   dist/JanusPic-<ver>-portable-x64/  +  同名 .zip
# 前置:已完成 Release 构建(cmake --build build/vs-x64 --config Release)。
param(
    # 留空则自动从顶层 CMakeLists.txt 的 project(VERSION ...) 解析。
    [string]$Version = "",
    [string]$BuildDir = "",
    [string]$OutputDir = ""
)
$ErrorActionPreference = "Stop"

$repo = Split-Path -Parent $PSScriptRoot
$src  = if ($BuildDir) { $BuildDir } else { Join-Path $repo "build\vs-x64\bin\Release" }
$dist = if ($OutputDir) { $OutputDir } else { Join-Path $repo "dist" }

if (-not (Test-Path (Join-Path $src "JanusPic.exe"))) {
    throw "未找到 $src\JanusPic.exe,请先完成 Release 构建。"
}
if (-not $Version) {
    $m = Select-String -Path (Join-Path $repo "CMakeLists.txt") -Pattern 'VERSION\s+(\d+\.\d+\.\d+)' | Select-Object -First 1
    if (-not $m) { throw "无法从 CMakeLists.txt 解析版本号,请用 -Version 显式指定。" }
    $Version = $m.Matches[0].Groups[1].Value
}
if ($Version -notmatch '^\d+\.\d+\.\d+$') {
    throw "版本号必须为 x.y.z: $Version"
}
$src = (Resolve-Path -LiteralPath $src).Path
New-Item -ItemType Directory -Force -Path $dist | Out-Null
$dist = (Resolve-Path -LiteralPath $dist).Path

$name = "JanusPic-$Version-portable-x64"
$out  = Join-Path $dist $name
$zip  = Join-Path $dist "$name.zip"

$distPrefix = $dist.TrimEnd([IO.Path]::DirectorySeparatorChar,
                            [IO.Path]::AltDirectorySeparatorChar) `
            + [IO.Path]::DirectorySeparatorChar
$outFull = [IO.Path]::GetFullPath($out)
if (-not $outFull.StartsWith($distPrefix, [StringComparison]::OrdinalIgnoreCase)) {
    throw "拒绝删除输出目录之外的路径: $outFull"
}

if (Test-Path -LiteralPath $outFull) { Remove-Item -LiteralPath $outFull -Recurse -Force }
if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
New-Item -ItemType Directory -Force $out | Out-Null

# --- 1. 根目录文件:exe + 运行时 DLL(排除测试产物) ---
# 测试产物命名特征:t + 大写字母开头(tAerialOverlay.exe / tPluginBadAbi.dll);
# tiff.dll 第二字母小写,不会误伤。txt/csv 等开发残渣被扩展名白名单挡掉。
$rootFiles = Get-ChildItem $src -File | Where-Object {
    $_.Extension -in ".exe", ".dll" -and
    $_.Name -cnotmatch '^t[A-Z]' -and
    $_.Name -cnotmatch '^test-'
}
foreach ($f in $rootFiles) { Copy-Item $f.FullName $out }

# --- 2. Qt 插件目录 + 产品插件目录(Testing/、plugin-manager-fixtures/ 等测试目录不在清单) ---
$dirs = @("generic", "iconengines", "imageformats", "networkinformation",
          "platforms", "sqldrivers", "styles", "tls", "translations", "plugins")
foreach ($d in $dirs) {
    $p = Join-Path $src $d
    if (Test-Path $p) { Copy-Item -Recurse $p (Join-Path $out $d) }
    else { Write-Warning "missing dir: $d" }
}

# --- 3. VC143 CRT(app-local,目标机免装 VC++ 运行库) ---
$crt = Get-ChildItem "C:\Program Files\Microsoft Visual Studio\2022\*\VC\Redist\MSVC\*\x64\Microsoft.VC143.CRT" -ErrorAction SilentlyContinue |
       Sort-Object FullName -Descending | Select-Object -First 1
if (-not $crt) {
    $crt = Get-ChildItem "C:\Program Files (x86)\Microsoft Visual Studio\2022\*\VC\Redist\MSVC\*\x64\Microsoft.VC143.CRT" -ErrorAction SilentlyContinue |
           Sort-Object FullName -Descending | Select-Object -First 1
}
if (-not $crt) { throw "未找到 VC143 CRT redist 目录(需要 VS2022)。" }
Copy-Item (Join-Path $crt.FullName "*.dll") $out
Write-Host "CRT from: $($crt.FullName)"

# --- 4. 说明文件 ---
$readme = @"
JanusPic $Version 绿色版 (x64)
==============================

免安装:解压到任意目录,双击 JanusPic.exe 即可运行。
自带 Qt 运行时与 VC++ 运行库,无需额外安装依赖。

系统要求:Windows 10 x64 及以上。

目录说明:
  JanusPic.exe   主程序
  jpegtran.exe   无损 JPEG 旋转工具(geometry 插件调用)
  plugins\       功能插件(缩放/调色/水印/批处理等)
  platforms\ imageformats\ 等  Qt 运行时插件

卸载:直接删除本目录即可(设置存储于系统用户配置,不影响)。
"@
Set-Content -Path (Join-Path $out "绿色版说明.txt") -Value $readme -Encoding UTF8

# --- 5. 校验:不应存在任何测试产物/残渣 ---
$leak = Get-ChildItem $out -Recurse -File | Where-Object {
    $_.Name -cmatch '^t[A-Z]' -or
    $_.Name -cmatch '^test-' -or
    ($_.Extension -in ".txt", ".csv" -and $_.Name -ne "绿色版说明.txt")
}
if ($leak) {
    $leak | ForEach-Object { Write-Warning "疑似残留:$($_.FullName)" }
    throw "打包校验失败,存在疑似测试残留。"
}

# --- 6. 压缩 ---
Compress-Archive -Path "$out\*" -DestinationPath $zip -CompressionLevel Optimal

$size    = (Get-ChildItem $out -Recurse -File | Measure-Object Length -Sum).Sum / 1MB
$zipSize = (Get-Item $zip).Length / 1MB
$fileCnt = (Get-ChildItem $out -Recurse -File | Measure-Object).Count
Write-Host ("DONE dir={0:N1}MB zip={1:N1}MB files={2}" -f $size, $zipSize, $fileCnt)
Write-Host "OUT: $out"
Write-Host "ZIP: $zip"
