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
if (-not (Test-Path (Join-Path $src "JanusAiWorker.exe"))) {
    throw "未找到 $src\JanusAiWorker.exe,请构建本地模型处理程序后再打包。"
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
# The audio backend is loaded dynamically, so a successful executable launch
# cannot prove that it was deployed. Require the audited Qt/FFmpeg set before
# touching an existing package output. A Qt upgrade needs a renewed audit.
$mediaLicenses = Join-Path $repo 'licenses\multimedia'
$mediaManifestPath = Join-Path $mediaLicenses 'runtime-manifest.json'
if (-not (Test-Path -LiteralPath $mediaManifestPath -PathType Leaf)) {
    throw '缺少 Qt Multimedia / FFmpeg 分发清单与许可。'
}
$mediaManifest = Get-Content -LiteralPath $mediaManifestPath -Raw | ConvertFrom-Json
$mediaRequired = @('Qt6Multimedia.dll', 'multimedia/ffmpegmediaplugin.dll',
    'avcodec-61.dll', 'avformat-61.dll', 'avutil-59.dll', 'swresample-5.dll', 'swscale-8.dll')
if ($mediaManifest.schema -ne 1 -or @($mediaManifest.files).Count -ne $mediaRequired.Count) {
    throw '无效的 Qt Multimedia / FFmpeg 分发清单。'
}
foreach ($relative in $mediaRequired) {
    $entry = @($mediaManifest.files | Where-Object { $_.path -ceq $relative })
    $file = Join-Path $src $relative
    if ($entry.Count -ne 1 -or -not (Test-Path -LiteralPath $file -PathType Leaf)) {
        throw "缺少音乐运行时: $relative。请重新构建 JanusPic，确认 windeployqt 部署 multimedia 和 FFmpeg。"
    }
    if ((Get-Item -LiteralPath $file).Length -ne $entry[0].size -or
        (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ine $entry[0].sha256) {
        throw "音乐运行时与已审计 Qt/FFmpeg 清单不符: $relative。升级运行库后请更新其来源、许可证和清单。"
    }
}
$mediaLicenseSources = @(Get-ChildItem -LiteralPath $mediaLicenses -File)
if (-not ($mediaLicenseSources.Name -contains 'NOTICE.md') -or
    -not ($mediaLicenseSources.Name -contains 'FFmpeg-LICENSE.LGPL-2.1-or-later.txt') -or
    -not ($mediaLicenseSources.Name -contains 'Qt-LGPL-3.0-only.txt')) {
    throw '音乐运行时许可证不完整。'
}
$snowLicenses = Join-Path $repo 'licenses\snow-apps'
$snowRequired = @('GPL-3.0-or-later.txt', 'snow_image_viewer-COPYRIGHT.txt',
    'snow_shot-COPYRIGHT.txt', 'NOTICE.md')
foreach ($relative in $snowRequired) {
    if (-not (Test-Path -LiteralPath (Join-Path $snowLicenses $relative) -PathType Leaf)) {
        throw "缺少 Snow 移植代码的许可或来源声明: $relative"
    }
}
foreach ($relative in @('LICENSE', 'LICENSING.md')) {
    if (-not (Test-Path -LiteralPath (Join-Path $repo $relative) -PathType Leaf)) {
        throw "缺少 JanusPic 许可说明: $relative"
    }
}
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
$dirs = @("generic", "iconengines", "imageformats", "multimedia", "networkinformation",
          "platforms", "sqldrivers", "styles", "tls", "translations", "plugins")
foreach ($d in $dirs) {
    $p = Join-Path $src $d
    if (Test-Path $p) { Copy-Item -Recurse $p (Join-Path $out $d) }
    else { Write-Warning "missing dir: $d" }
}

# The AI helper is small and ships with the app; models/runtime are optional
# downloads. Include redistribution notices without bundling model weights.
$aiLicenses = Join-Path $repo 'libs\ai\licenses'
if (Test-Path -LiteralPath $aiLicenses) {
    Copy-Item -LiteralPath $aiLicenses -Destination (Join-Path $out 'licenses') -Recurse
}
$mediaLicenseOut = Join-Path $out 'licenses\multimedia'
New-Item -ItemType Directory -Force -Path $mediaLicenseOut | Out-Null
foreach ($file in $mediaLicenseSources) { Copy-Item -LiteralPath $file.FullName -Destination $mediaLicenseOut }
$snowLicenseOut = Join-Path $out 'licenses\snow-apps'
New-Item -ItemType Directory -Force -Path $snowLicenseOut | Out-Null
foreach ($relative in $snowRequired) {
    Copy-Item -LiteralPath (Join-Path $snowLicenses $relative) -Destination $snowLicenseOut
}
Copy-Item -LiteralPath (Join-Path $repo 'LICENSE') -Destination $out
Copy-Item -LiteralPath (Join-Path $repo 'LICENSING.md') -Destination $out
foreach ($relative in $mediaRequired) {
    if (-not (Test-Path -LiteralPath (Join-Path $out $relative) -PathType Leaf)) {
        throw "音乐运行时未进入便携包: $relative"
    }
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
  JanusAiWorker.exe 本地模型处理程序
  jpegtran.exe   无损 JPEG 旋转工具(geometry 插件调用)
  plugins\       功能插件(缩放/调色/水印/批处理等)
  platforms\ imageformats\ 等  Qt 运行时插件
  multimedia\    幻灯片配乐后端（FFmpeg DLL 位于主程序同目录）

模型抠图、AI 超分与消除首次使用时按需下载模型与运行库，图片仅在本机处理。
通用复杂背景模式建议 16 GB 或更多系统内存；人像模式内存需求较低。
licenses\ 包含可选模型与运行库的第三方许可说明。
licenses\multimedia\ 包含 Qt Multimedia、FFmpeg 的许可、来源和版本清单。
licenses\snow-apps\ 包含移植代码的 GPL 许可、版权与来源说明。
组合版本的分发条件见 LICENSING.md；原有 Apache 许可保留在 LICENSE。

卸载:直接删除本目录即可(设置存储于系统用户配置,不影响)。
"@
Set-Content -Path (Join-Path $out "绿色版说明.txt") -Value $readme -Encoding UTF8

# --- 5. 校验:不应存在任何测试产物/残渣 ---
$licenseFiles = @('BiRefNet-MIT.txt', 'miniz-MIT.txt', 'MODNet-Apache-2.0.txt',
                  'ONNXRuntime-MIT.txt', 'ONNXRuntime-ThirdPartyNotices.txt',
                  'RealESRGAN-BSD-3-Clause.txt', 'LaMa-Apache-2.0.txt',
                  'WindowsML-Runtime-License.txt', 'WindowsML-ThirdPartyNotices.txt') |
    ForEach-Object { Join-Path (Join-Path $out 'licenses') $_ }
$licenseFiles += $mediaLicenseSources | ForEach-Object { Join-Path $mediaLicenseOut $_.Name }
$licenseFiles += $snowRequired | ForEach-Object { Join-Path $snowLicenseOut $_ }
foreach ($gplPluginId in @('com.janus.resize', 'com.janus.keybindings')) {
    $pluginLicenseOut = Join-Path $out "plugins\$gplPluginId\licenses"
    $licenseFiles += Join-Path $pluginLicenseOut 'Apache-2.0.txt'
    $licenseFiles += $snowRequired | ForEach-Object {
        Join-Path (Join-Path $pluginLicenseOut 'snow-apps') $_
    }
}
$leak = Get-ChildItem $out -Recurse -File | Where-Object {
    $_.Name -cmatch '^t[A-Z]' -or
    $_.Name -cmatch '^test-' -or
    ($_.Extension -in ".txt", ".csv" -and $_.Name -ne "绿色版说明.txt" -and
        $_.FullName -notin $licenseFiles)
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
