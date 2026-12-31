#include <QCoreApplication>
#include "UpdateInstaller.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QUuid>
#include <QVersionNumber>
#include <QtConcurrent>

#include "janus/base/NetworkProxyPolicy.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/ui/UiShellRegistry.h"
#include "UiShellBackend.h"

#include <vector>
#ifndef Q_OS_WIN
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifndef JANUS_UPDATE_PUBLISHER
#define JANUS_UPDATE_PUBLISHER "JanusPic"
#endif

namespace janus::ui {

namespace {

struct VerificationResult {
    bool trusted = false;
    QString error;
    StagedSeamlessUpdate stagedPlan;
};

QString versionFromInstallerName(const QString& path, QString* error) {
    if (!QFileInfo(path).isFile()) {
        if (error) *error = qtTrId("安装器文件不存在");
        return {};
    }
    static const QRegularExpression kInstallerName(
        QStringLiteral("^JanusPic-([0-9]+(?:\\.[0-9]+){1,3})-(?:windows-x64-setup\\.exe|darwin-(?:arm64|x64)\\.(?:dmg|pkg))$"),
        QRegularExpression::CaseInsensitiveOption);
    const auto match = kInstallerName.match(QFileInfo(path).fileName());
    if (!match.hasMatch()) {
        if (error) *error = qtTrId("安装器文件名缺少可信版本信息");
        return {};
    }
    return match.captured(1);
}

bool computeFileSha256AndSize(const QString& path,
                              QByteArray* outSha256Hex,
                              qint64* outSize,
                              QString* error = nullptr) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = qtTrId("无法读取更新校验文件");
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray chunk;
    chunk.resize(1 << 20);
    qint64 total = 0;
    while (!file.atEnd()) {
        const qint64 read = file.read(chunk.data(), chunk.size());
        if (read <= 0) {
            if (error) *error = qtTrId("读取更新文件不完整");
            return false;
        }
        total += read;
        hash.addData(QByteArrayView(chunk.constData(), read));
    }
    if (outSha256Hex) *outSha256Hex = hash.result().toHex().toLower();
    if (outSize) *outSize = total;
    return true;
}

bool fileMatchesSizeAndSha256(const QString& path,
                              qint64 expectedSize,
                              const QByteArray& expectedSha256Hex,
                              const QString& incompleteMsg,
                              const QString& hashFailMsg,
                              QString* error) {
    QFileInfo info(path);
    if (!info.isFile() || info.isSymLink() || expectedSize <= 0 || info.size() != expectedSize) {
        if (error) *error = incompleteMsg;
        return false;
    }
    QByteArray actualHex;
    qint64 actualSize = 0;
    if (!computeFileSha256AndSize(path, &actualHex, &actualSize, error)
        || actualSize != expectedSize) {
        if (error && error->isEmpty()) *error = incompleteMsg;
        return false;
    }
    if (actualHex != expectedSha256Hex.toLower()) {
        if (error) *error = hashFailMsg;
        return false;
    }
    return true;
}

bool artifactBytesMatch(const QString& path,
                        const UpdateArtifact& artifact,
                        QString* error) {
    return fileMatchesSizeAndSha256(
        path, artifact.size, artifact.sha256Hex,
        qtTrId("安装器下载不完整"),
        qtTrId("安装器 SHA-256 校验失败"),
        error);
}

bool startInstallerProcess(const QString& path,
                           const QString& targetAppDir = {},
                           bool relaunchAfter = false) {
    const auto svc = janus::ui::platform::resolveShellService<janus::spi::IAppUpdateService>(
        &janus::ui::UiShellRegistry::appUpdateService,
        &janus::ui::UiShellRegistry::setAppUpdateService,
        &janus::ui::platform::createDefaultAppUpdateService);
    if (!svc) return false;

    const QStringList qArgs =
        UpdateInstaller::buildSilentInstallerArguments(targetAppDir, relaunchAfter);
    std::vector<std::string> stdArgs;
    stdArgs.reserve(static_cast<size_t>(qArgs.size()));
    for (const QString& arg : qArgs) {
        const QByteArray utf8 = arg.toUtf8();
        stdArgs.emplace_back(utf8.constData(), static_cast<size_t>(utf8.size()));
    }
    const QByteArray pathUtf8 = path.toUtf8();
    return svc->launchInstaller(
        std::string_view(pathUtf8.constData(), static_cast<size_t>(pathUtf8.size())),
        stdArgs);
}

bool extractPortableZipSecurely(const QString& zipPath,
                                const QString& extractDir,
                                QString* outPayloadDir,
                                QString* error) {
    QDir(extractDir).removeRecursively();
    if (!QDir().mkpath(extractDir)) {
        if (error) *error = qtTrId("无法创建便携版解压暂存目录");
        return false;
    }

#ifdef Q_OS_WIN
    const QString scriptPath = extractDir + QStringLiteral(".extract.ps1");
    const auto removeScript = qScopeGuard([&scriptPath] { QFile::remove(scriptPath); });
    {
        QFile sf(scriptPath);
        if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            if (error) *error = qtTrId("无法准备便携版解压脚本");
            return false;
        }
        static const QByteArray kExtractPs1 = QByteArrayLiteral(
            "param([Parameter(Mandatory=$true)][string]$ZipPath,\n"
            "      [Parameter(Mandatory=$true)][string]$DestDir)\n"
            "$ErrorActionPreference = 'Stop'\n"
            "Add-Type -AssemblyName System.IO.Compression.FileSystem\n"
            "$destRoot = [IO.Path]::GetFullPath($DestDir).TrimEnd('\\','/') + [IO.Path]::DirectorySeparatorChar\n"
            "$zip = [IO.Compression.ZipFile]::OpenRead($ZipPath)\n"
            "try {\n"
            "    foreach ($entry in $zip.Entries) {\n"
            "        $rawName = $entry.FullName\n"
            "        if ([string]::IsNullOrWhiteSpace($rawName)) { continue }\n"
            "        if ([IO.Path]::IsPathRooted($rawName)) { throw \"Rooted zip entry rejected: $rawName\" }\n"
            "        $target = [IO.Path]::GetFullPath((Join-Path $DestDir $rawName))\n"
            "        if (-not $target.StartsWith($destRoot, [StringComparison]::OrdinalIgnoreCase)) {\n"
            "            throw \"Zip-Slip traversal rejected: $rawName\"\n"
            "        }\n"
            "        if ($rawName.EndsWith('/') -or $rawName.EndsWith('\\')) {\n"
            "            New-Item -ItemType Directory -Force -Path $target | Out-Null\n"
            "        } else {\n"
            "            $parent = [IO.Path]::GetDirectoryName($target)\n"
            "            if ($parent) { New-Item -ItemType Directory -Force -Path $parent | Out-Null }\n"
            "            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $target, $true)\n"
            "        }\n"
            "    }\n"
            "} finally {\n"
            "    $zip.Dispose()\n"
            "}\n");
        if (sf.write(kExtractPs1) != kExtractPs1.size() || !sf.flush()) {
            if (error) *error = qtTrId("无法写入便携版解压脚本");
            return false;
        }
    }

    QProcess proc;
    proc.start(QStringLiteral("powershell.exe"),
               {QStringLiteral("-NoProfile"),
                QStringLiteral("-NonInteractive"),
                QStringLiteral("-ExecutionPolicy"),
                QStringLiteral("Bypass"),
                QStringLiteral("-WindowStyle"),
                QStringLiteral("Hidden"),
                QStringLiteral("-File"),
                QDir::toNativeSeparators(scriptPath),
                QStringLiteral("-ZipPath"),
                QDir::toNativeSeparators(zipPath),
                QStringLiteral("-DestDir"),
                QDir::toNativeSeparators(extractDir)});
    if (!proc.waitForFinished(120000) || proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        const QString stderrText = QString::fromLocal8Bit(proc.readAllStandardError()).trimmed();
        QDir(extractDir).removeRecursively();
        if (error) {
            *error = stderrText.contains(QStringLiteral("Zip-Slip"), Qt::CaseInsensitive)
                || stderrText.contains(QStringLiteral("Rooted zip"), Qt::CaseInsensitive)
                ? qtTrId("便携更新包含有越界路径，已拒绝解压")
                : qtTrId("解压便携更新包失败");
        }
        return false;
    }
#else
    {
        QProcess scanProc;
        scanProc.start(QStringLiteral("python3"),
                       {QStringLiteral("-c"),
                        QStringLiteral(
                            "import os, sys, zipfile\n"
                            "zp = sys.argv[1]\n"
                            "with zipfile.ZipFile(zp) as zf:\n"
                            "    names = zf.namelist()\n"
                            "    if not names:\n"
                            "        raise RuntimeError('EmptyZip')\n"
                            "    for name in names:\n"
                            "        norm = name.replace('\\\\', '/')\n"
                            "        if norm.startswith('/') or '..' in norm.split('/'):\n"
                            "            raise RuntimeError('Zip-Slip: ' + name)\n"),
                        zipPath});
        if (!scanProc.waitForFinished(60000) || scanProc.exitStatus() != QProcess::NormalExit || scanProc.exitCode() != 0) {
            const QString errText = QString::fromUtf8(scanProc.readAllStandardError());
            QDir(extractDir).removeRecursively();
            if (error) {
                *error = errText.contains(QStringLiteral("Zip-Slip"), Qt::CaseInsensitive)
                    ? qtTrId("便携更新包含有越界路径，已拒绝解压")
                    : qtTrId("解压便携更新包失败");
            }
            return false;
        }
    }
#ifdef Q_OS_MACOS
    QProcess proc;
    proc.start(QStringLiteral("/usr/bin/ditto"),
               {QStringLiteral("-x"), QStringLiteral("-k"), zipPath, extractDir});
#else
    QProcess proc;
    proc.start(QStringLiteral("python3"),
               {QStringLiteral("-c"),
                QStringLiteral(
                    "import os, sys, zipfile\n"
                    "zp, dst = sys.argv[1], os.path.realpath(sys.argv[2])\n"
                    "with zipfile.ZipFile(zp) as zf:\n"
                    "    for m in zf.infolist():\n"
                    "        t = os.path.realpath(os.path.join(dst, m.filename))\n"
                    "        if not (t == dst or t.startswith(dst + os.sep)):\n"
                    "            raise RuntimeError('Zip-Slip')\n"
                    "        zf.extract(m, dst)\n"),
                zipPath, extractDir});
#endif
    if (!proc.waitForFinished(120000) || proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        QDir(extractDir).removeRecursively();
        if (error) *error = qtTrId("解压便携更新包失败");
        return false;
    }
#endif

    // Clean __MACOSX AppleDouble metadata folder if ditto/zip left one alongside JanusPic.app.
    QDir(QDir(extractDir).filePath(QStringLiteral("__MACOSX"))).removeRecursively();

    // Unwrap single top-level wrapper folder (e.g. JanusPic-1.2.0-portable-x64/ or JanusPic.app).
    QString payloadDir = extractDir;
    QDir rootDir(extractDir);
    const QFileInfoList topEntries =
        rootDir.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot);
    if (topEntries.size() == 1 && topEntries.first().isDir() && !topEntries.first().isSymLink()) {
        payloadDir = topEntries.first().absoluteFilePath();
        // If wrapped inside an outer folder that contains a single JanusPic.app, unwrap to .app.
        if (!payloadDir.endsWith(QStringLiteral(".app"), Qt::CaseInsensitive)) {
            const QFileInfoList inner =
                QDir(payloadDir).entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot);
            if (inner.size() == 1 && inner.first().isDir() && !inner.first().isSymLink()
                && inner.first().fileName().endsWith(QStringLiteral(".app"), Qt::CaseInsensitive)) {
                payloadDir = inner.first().absoluteFilePath();
            }
        }
    }

    const QString cleanPayloadRoot = QDir::cleanPath(payloadDir);
    const bool isMacAppBundle =
        cleanPayloadRoot.endsWith(QStringLiteral(".app"), Qt::CaseInsensitive);

    // Audit symlinks inside extracted tree: Windows rejects all symlinks; macOS .app bundles
    // allow only relative internal bundle symlinks (e.g. Versions/Current, ../Resources/plugins)
    // whose lexical target stays strictly inside JanusPic.app.
    QDirIterator it(payloadDir,
                    QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString entryPath = it.next();
        const QFileInfo fi = it.fileInfo();
        if (!fi.isSymLink()) continue;
#ifdef Q_OS_MACOS
        if (isMacAppBundle) {
            char linkBuf[4096];
            const QByteArray nativePath = QFile::encodeName(entryPath);
            const ssize_t n = ::readlink(nativePath.constData(), linkBuf, sizeof(linkBuf) - 1);
            if (n > 0) {
                linkBuf[n] = '\0';
                const QString rawLink = QFile::decodeName(QByteArray(linkBuf, int(n)));
                if (!rawLink.startsWith(QLatin1Char('/')) && !QDir::isAbsolutePath(rawLink)) {
                    const QString lexicalTarget =
                        QDir::cleanPath(fi.dir().absoluteFilePath(rawLink));
                    if (lexicalTarget == cleanPayloadRoot
                        || lexicalTarget.startsWith(cleanPayloadRoot + QLatin1Char('/'))) {
                        continue;
                    }
                }
            }
        }
#endif
        QDir(extractDir).removeRecursively();
        if (error) *error = qtTrId("便携更新包含有不受信任的符号链接");
        return false;
    }

#ifdef Q_OS_WIN
    const QString mainExeRel = QStringLiteral("JanusPic.exe");
#elif defined(Q_OS_MACOS)
    const QString mainExeRel = isMacAppBundle
        ? QStringLiteral("Contents/MacOS/JanusPic")
        : QStringLiteral("JanusPic");
#else
    const QString mainExeRel = QStringLiteral("JanusPic");
#endif
    const QFileInfo mainExeInfo(QDir(payloadDir).filePath(mainExeRel));
    if (!mainExeInfo.exists() || !mainExeInfo.isFile() || mainExeInfo.isSymLink()) {
        QDir(extractDir).removeRecursively();
        if (error) *error = qtTrId("便携更新包缺少主程序可执行文件");
        return false;
    }

    if (outPayloadDir) *outPayloadDir = payloadDir;
    return true;
}

QString resolveMacBundleTargetRoot(const QString& dirOrBundle) {
#ifdef Q_OS_MACOS
    if (dirOrBundle.trimmed().isEmpty()) return {};
    const QString cleaned = QDir::cleanPath(dirOrBundle.trimmed());
    const QFileInfo fi(cleaned);
    if (fi.isDir() && fi.fileName().endsWith(QStringLiteral(".app"), Qt::CaseInsensitive))
        return fi.absoluteFilePath();
    QDir d(cleaned);
    for (int depth = 0; depth < 4; ++depth) {
        if (d.dirName().endsWith(QStringLiteral(".app"), Qt::CaseInsensitive)
            && (QFileInfo::exists(d.filePath(QStringLiteral("Contents/Info.plist")))
                || QFileInfo::exists(d.filePath(QStringLiteral("Contents/MacOS"))))) {
            return d.absolutePath();
        }
        if (!d.cdUp()) break;
    }
#else
    Q_UNUSED(dirOrBundle);
#endif
    return {};
}

QString stagedExecutablePathForPayload(const QString& payloadPath) {
#ifdef Q_OS_WIN
    return QDir(payloadPath).filePath(QStringLiteral("JanusPic.exe"));
#elif defined(Q_OS_MACOS)
    if (payloadPath.endsWith(QStringLiteral(".app"), Qt::CaseInsensitive))
        return QDir(payloadPath).filePath(QStringLiteral("Contents/MacOS/JanusPic"));
    const QString nestedApp = QDir(payloadPath).filePath(QStringLiteral("JanusPic.app"));
    if (QFileInfo(nestedApp).isDir())
        return QDir(nestedApp).filePath(QStringLiteral("Contents/MacOS/JanusPic"));
    return QDir(payloadPath).filePath(QStringLiteral("JanusPic"));
#else
    return QDir(payloadPath).filePath(QStringLiteral("JanusPic"));
#endif
}

bool probeDirectoryWritable(const QString& dirPath) {
    if (dirPath.trimmed().isEmpty() || !QFileInfo(dirPath).isDir())
        return false;
    const QString probe = QDir(dirPath).filePath(
        QStringLiteral(".janus_upd_probe_%1")
            .arg(QUuid::createUuid().toString(QUuid::Id128).left(12)));
    QFile f(probe);
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return false;
    const bool ok = (f.write("1", 1) == 1) && f.flush();
    f.close();
    QFile::remove(probe);
    return ok;
}

#ifdef Q_OS_MACOS
bool writeMacBundleSwapScriptFile(const QString& scriptPath, QString* error) {
    QFile sf(scriptPath);
    if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) *error = qtTrId("无法生成便携版静默替换脚本");
        return false;
    }
    static const QByteArray kSwapSh = QByteArrayLiteral(
        "#!/bin/sh\n"
        "set -eu\n"
        "STAGED=\"$1\"\n"
        "TARGET=\"$2\"\n"
        "WAIT_PID=\"$3\"\n"
        "RELAUNCH=\"$4\"\n"
        "[ -d \"$STAGED\" ] || exit 2\n"
        "[ -d \"$TARGET\" ] || exit 2\n"
        "if [ \"$WAIT_PID\" -gt 0 ] 2>/dev/null; then\n"
        "    i=0\n"
        "    while kill -0 \"$WAIT_PID\" 2>/dev/null; do\n"
        "        i=$((i + 1))\n"
        "        [ \"$i\" -le 200 ] || exit 3\n"
        "        /bin/sleep 0.1\n"
        "    done\n"
        "    j=0\n"
        "    while /usr/bin/pgrep -f \"$TARGET/Contents/Helpers/JanusAiWorker\" >/dev/null 2>&1; do\n"
        "        j=$((j + 1))\n"
        "        [ \"$j\" -le 30 ] || break\n"
        "        /bin/sleep 0.1\n"
        "    done\n"
        "fi\n"
        "PARENT_DIR=\"$(/usr/bin/dirname \"$TARGET\")\"\n"
        "BASE_NAME=\"$(/usr/bin/basename \"$TARGET\")\"\n"
        "TAG=\"$$_$(/bin/date +%s)\"\n"
        "NEXT_PATH=\"$PARENT_DIR/.${BASE_NAME}.next.${TAG}\"\n"
        "BAK_PATH=\"$PARENT_DIR/.${BASE_NAME}.bak.${TAG}\"\n"
        "/bin/rm -rf \"$NEXT_PATH\" \"$BAK_PATH\"\n"
        "if ! /usr/bin/ditto \"$STAGED\" \"$NEXT_PATH\"; then\n"
        "    /bin/rm -rf \"$NEXT_PATH\"\n"
        "    exit 4\n"
        "fi\n"
        "/usr/bin/xattr -dr com.apple.quarantine \"$NEXT_PATH\" >/dev/null 2>&1 || true\n"
        "/bin/mv \"$TARGET\" \"$BAK_PATH\"\n"
        "if ! /bin/mv \"$NEXT_PATH\" \"$TARGET\"; then\n"
        "    /bin/mv \"$BAK_PATH\" \"$TARGET\" >/dev/null 2>&1 || true\n"
        "    /bin/rm -rf \"$NEXT_PATH\" >/dev/null 2>&1 || true\n"
        "    exit 5\n"
        "fi\n"
        "/bin/rm -rf \"$BAK_PATH\" \"$STAGED\" >/dev/null 2>&1 || true\n"
        "if [ \"$RELAUNCH\" = \"1\" ]; then\n"
        "    /usr/bin/open -n \"$TARGET\" >/dev/null 2>&1 &\n"
        "fi\n");
    if (sf.write(kSwapSh) != kSwapSh.size() || !sf.flush()) {
        if (error) *error = qtTrId("无法写入便携版静默替换脚本");
        return false;
    }
    sf.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    return true;
}
#endif

bool writePortableSwapScriptFile(const QString& scriptPath, QString* error) {
    QFile sf(scriptPath);
    if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) *error = qtTrId("无法生成便携版静默替换脚本");
        return false;
    }
    static const QByteArray kSwapPs1 = QByteArrayLiteral(
        "param(\n"
        "    [Parameter(Mandatory=$true)][string]$StagedDir,\n"
        "    [Parameter(Mandatory=$true)][string]$TargetDir,\n"
        "    [int64]$WaitPid = 0,\n"
        "    [int]$Relaunch = 0\n"
        ")\n"
        "$ErrorActionPreference = 'Stop'\n"
        "if (-not (Test-Path -LiteralPath $StagedDir -PathType Container)) { throw 'StagedDir missing' }\n"
        "if (-not (Test-Path -LiteralPath $TargetDir -PathType Container)) { throw 'TargetDir missing' }\n"
        "if ($WaitPid -gt 0) {\n"
        "    $proc = Get-Process -Id $WaitPid -ErrorAction SilentlyContinue\n"
        "    if ($proc) {\n"
        "        if (-not $proc.WaitForExit(20000)) { exit 2 }\n"
        "    }\n"
        "    $normTarget = [IO.Path]::GetFullPath($TargetDir).TrimEnd('\\') + '\\'\n"
        "    $deadline = (Get-Date).AddSeconds(3)\n"
        "    while ((Get-Date) -lt $deadline) {\n"
        "        $workers = @(Get-Process -Name 'JanusAiWorker' -ErrorAction SilentlyContinue |\n"
        "            Where-Object { $_.Path -and $_.Path.StartsWith($normTarget, [StringComparison]::OrdinalIgnoreCase) })\n"
        "        if ($workers.Count -eq 0) { break }\n"
        "        Start-Sleep -Milliseconds 80\n"
        "    }\n"
        "}\n"
        "$stagedRoot = [IO.Path]::GetFullPath($StagedDir).TrimEnd('\\') + '\\'\n"
        "$targetRoot = [IO.Path]::GetFullPath($TargetDir).TrimEnd('\\') + '\\'\n"
        "$backupRoot = Join-Path $TargetDir ('.janus_update_backup_' + [guid]::NewGuid().ToString('N').Substring(0,8))\n"
        "$backedUp = New-Object System.Collections.Generic.List[string]\n"
        "$createdOnly = New-Object System.Collections.Generic.List[string]\n"
        "try {\n"
        "    New-Item -ItemType Directory -Force -Path $backupRoot | Out-Null\n"
        "    $files = Get-ChildItem -LiteralPath $StagedDir -Recurse -File\n"
        "    foreach ($f in $files) {\n"
        "        $fullSrc = [IO.Path]::GetFullPath($f.FullName)\n"
        "        if (-not $fullSrc.StartsWith($stagedRoot, [StringComparison]::OrdinalIgnoreCase)) { continue }\n"
        "        $rel = $fullSrc.Substring($stagedRoot.Length)\n"
        "        if ($rel -eq '.janus_staged_marker') { continue }\n"
        "        $dst = Join-Path $TargetDir $rel\n"
        "        $dstDir = [IO.Path]::GetDirectoryName($dst)\n"
        "        if ($dstDir -and -not (Test-Path -LiteralPath $dstDir)) {\n"
        "            New-Item -ItemType Directory -Force -Path $dstDir | Out-Null\n"
        "        }\n"
        "        if (Test-Path -LiteralPath $dst -PathType Leaf) {\n"
        "            $bak = Join-Path $backupRoot $rel\n"
        "            $bakDir = [IO.Path]::GetDirectoryName($bak)\n"
        "            if ($bakDir -and -not (Test-Path -LiteralPath $bakDir)) {\n"
        "                New-Item -ItemType Directory -Force -Path $bakDir | Out-Null\n"
        "            }\n"
        "            Copy-Item -LiteralPath $dst -Destination $bak -Force\n"
        "            $backedUp.Add($rel) | Out-Null\n"
        "        } else {\n"
        "            $createdOnly.Add($rel) | Out-Null\n"
        "        }\n"
        "        Copy-Item -LiteralPath $fullSrc -Destination $dst -Force\n"
        "    }\n"
        "    Remove-Item -LiteralPath $backupRoot -Recurse -Force -ErrorAction SilentlyContinue\n"
        "    Remove-Item -LiteralPath $StagedDir -Recurse -Force -ErrorAction SilentlyContinue\n"
        "} catch {\n"
        "    foreach ($rel in $createdOnly) {\n"
        "        $dst = Join-Path $TargetDir $rel\n"
        "        Remove-Item -LiteralPath $dst -Force -ErrorAction SilentlyContinue\n"
        "    }\n"
        "    foreach ($rel in $backedUp) {\n"
        "        $bak = Join-Path $backupRoot $rel\n"
        "        $dst = Join-Path $TargetDir $rel\n"
        "        if (Test-Path -LiteralPath $bak -PathType Leaf) {\n"
        "            Copy-Item -LiteralPath $bak -Destination $dst -Force -ErrorAction SilentlyContinue\n"
        "        }\n"
        "    }\n"
        "    Remove-Item -LiteralPath $backupRoot -Recurse -Force -ErrorAction SilentlyContinue\n"
        "    throw\n"
        "}\n"
        "if ($Relaunch -eq 1) {\n"
        "    $exe = Join-Path $TargetDir 'JanusPic.exe'\n"
        "    if (Test-Path -LiteralPath $exe -PathType Leaf) {\n"
        "        Start-Process -FilePath $exe -WorkingDirectory $TargetDir | Out-Null\n"
        "    }\n"
        "}\n");
    if (sf.write(kSwapPs1) != kSwapPs1.size() || !sf.flush()) {
        if (error) *error = qtTrId("无法写入便携版静默替换脚本");
        return false;
    }
    return true;
}

bool launchDetachedPortableSwapProcess(const StagedSeamlessUpdate& plan,
                                       qint64 waitPid,
                                       QString* error) {
#ifdef Q_OS_WIN
    const QString scriptDir = QFileInfo(plan.payloadPath).absolutePath();
    if (!QDir().mkpath(scriptDir)) {
        if (error) *error = qtTrId("无法准备便携版更新运行目录");
        return false;
    }
    const QString scriptPath = QDir(scriptDir).filePath(
        QStringLiteral("apply_portable_update_%1.ps1")
            .arg(QUuid::createUuid().toString(QUuid::Id128).left(8)));
    if (!writePortableSwapScriptFile(scriptPath, error))
        return false;

    const bool started = QProcess::startDetached(
        QStringLiteral("powershell.exe"),
        {QStringLiteral("-NoProfile"),
         QStringLiteral("-NonInteractive"),
         QStringLiteral("-ExecutionPolicy"),
         QStringLiteral("Bypass"),
         QStringLiteral("-WindowStyle"),
         QStringLiteral("Hidden"),
         QStringLiteral("-File"),
         QDir::toNativeSeparators(scriptPath),
         QStringLiteral("-StagedDir"),
         QDir::toNativeSeparators(plan.payloadPath),
         QStringLiteral("-TargetDir"),
         QDir::toNativeSeparators(plan.targetAppDir),
         QStringLiteral("-WaitPid"),
         QString::number(waitPid),
         QStringLiteral("-Relaunch"),
         plan.relaunchAfter ? QStringLiteral("1") : QStringLiteral("0")});
    if (!started && error)
        *error = qtTrId("无法启动便携版静默更新进程");
    return started;
#elif defined(Q_OS_MACOS)
    const QString targetBundle = resolveMacBundleTargetRoot(plan.targetAppDir);
    const QString effectiveTarget = targetBundle.isEmpty() ? plan.targetAppDir : targetBundle;
    const QString scriptDir = QFileInfo(plan.payloadPath).absolutePath();
    if (!QDir().mkpath(scriptDir)) {
        if (error) *error = qtTrId("无法准备便携版更新运行目录");
        return false;
    }
    const QString scriptPath = QDir(scriptDir).filePath(
        QStringLiteral("apply_mac_bundle_update_%1.sh")
            .arg(QUuid::createUuid().toString(QUuid::Id128).left(8)));
    if (!writeMacBundleSwapScriptFile(scriptPath, error))
        return false;

    const bool started = QProcess::startDetached(
        QStringLiteral("/bin/sh"),
        {scriptPath,
         plan.payloadPath,
         effectiveTarget,
         QString::number(waitPid),
         plan.relaunchAfter ? QStringLiteral("1") : QStringLiteral("0")});
    if (!started && error)
        *error = qtTrId("无法启动便携版静默更新进程");
    return started;
#else
    Q_UNUSED(plan);
    Q_UNUSED(waitPid);
    if (error) *error = qtTrId("当前平台暂不支持便携目录静默替换");
    return false;
#endif
}

}  // namespace

UpdateInstaller::UpdateInstaller(QObject* parent)
    : QObject(parent), m_nam(new QNetworkAccessManager(this)) {
    janus::base::applyNetworkProxy(*m_nam);
}

UpdateInstaller::~UpdateInstaller() {
    if (m_reply) m_reply->abort();
    resetTransfer(true);
}

bool UpdateInstaller::isInstalledDeployment(const QString& appDir) {
    if (appDir.trimmed().isEmpty())
        return false;
    return QFileInfo::exists(QDir(appDir).filePath(QStringLiteral("unins000.exe")));
}

bool UpdateInstaller::isTargetDirectoryWritable(const QString& appDir) {
    if (appDir.trimmed().isEmpty())
        return false;
#ifdef Q_OS_MACOS
    const QString bundleRoot = resolveMacBundleTargetRoot(appDir);
    if (!bundleRoot.isEmpty()) {
        const QString canon = QFileInfo(bundleRoot).canonicalFilePath();
        if (canon.startsWith(QStringLiteral("/Volumes/"))
            || canon.contains(QStringLiteral("/AppTranslocation/"))) {
            return false;
        }
        const QString parentDir = QFileInfo(bundleRoot).dir().absolutePath();
        return probeDirectoryWritable(parentDir) && probeDirectoryWritable(bundleRoot);
    }
#endif
    return probeDirectoryWritable(appDir);
}

bool UpdateInstaller::hasUsableSeamlessArtifact(const UpdateRelease& release,
                                                const QString& appDir) {
#ifdef Q_OS_MACOS
    if (!release.hostSeamlessArchiveArtifact().isPortableUsable())
        return false;
    return appDir.trimmed().isEmpty() || isTargetDirectoryWritable(appDir);
#else
    if (isInstalledDeployment(appDir))
        return release.hostInstallerArtifact().isUsable();
    return release.hostSeamlessArchiveArtifact().isPortableUsable()
        || release.hostInstallerArtifact().isUsable();
#endif
}

QStringList UpdateInstaller::buildSilentInstallerArguments(const QString& targetAppDir,
                                                           bool relaunchAfter) {
    QStringList args{
        QStringLiteral("/SP-"),
        QStringLiteral("/VERYSILENT"),
        QStringLiteral("/SUPPRESSMSGBOXES"),
        QStringLiteral("/NORESTART"),
        QStringLiteral("/CLOSEAPPLICATIONS")
    };
    if (!targetAppDir.trimmed().isEmpty()) {
        QString winDir = targetAppDir.trimmed();
        winDir.replace(QLatin1Char('/'), QLatin1Char('\\'));
        args.push_back(QStringLiteral("/DIR=") + winDir);
    }
    if (relaunchAfter) {
        args.push_back(QStringLiteral("/JANUSRELAUNCH=1"));
    }
    return args;
}

QString UpdateInstaller::officialPublisher() {
    return QString::fromUtf8(JANUS_UPDATE_PUBLISHER).trimmed();
}

void UpdateInstaller::setSignatureVerifierForTest(SignatureVerifier verifier) {
    m_signatureVerifier = std::move(verifier);
}

void UpdateInstaller::download(const UpdateRelease& release) {
    startArtifactDownload(release, /*usePortableZip=*/false, QString{});
}

void UpdateInstaller::stageForAppDirectory(const UpdateRelease& release,
                                           const QString& appDir) {
    const QString rawAppDir = appDir.trimmed().isEmpty()
        ? QCoreApplication::applicationDirPath()
        : QDir::cleanPath(appDir.trimmed());
#ifdef Q_OS_MACOS
    const QString macBundle = resolveMacBundleTargetRoot(rawAppDir);
    const QString resolvedAppDir = macBundle.isEmpty() ? rawAppDir : macBundle;
#else
    const QString resolvedAppDir = rawAppDir;
#endif
    const bool usePortable = !isInstalledDeployment(resolvedAppDir)
        && release.hostSeamlessArchiveArtifact().isPortableUsable();
    if (usePortable && !isTargetDirectoryWritable(resolvedAppDir)) {
        emit failed(qtTrId("便携版所在目录没有写入权限，无法无感升级"));
        return;
    }
    startArtifactDownload(release, usePortable, resolvedAppDir);
}

void UpdateInstaller::startArtifactDownload(const UpdateRelease& release,
                                            bool usePortableZip,
                                            const QString& targetAppDir) {
    if (isBusy()) {
        emit failed(qtTrId("已有更新正在下载"));
        return;
    }
    const UpdateArtifact chosen = usePortableZip
        ? release.hostSeamlessArchiveArtifact()
        : release.hostInstallerArtifact();
    const bool artifactValid = usePortableZip ? chosen.isPortableUsable() : chosen.isUsable();
    if (!artifactValid || chosen.size > UpdateChecker::kMaxArtifactBytes) {
        emit failed(usePortableZip
                        ? qtTrId("更新清单中的便携包信息无效")
                        : qtTrId("更新清单中的安装器信息无效"));
        return;
    }
    const bool local = chosen.url.isLocalFile();
    if ((!local && chosen.url.scheme().compare(
                       QLatin1String("https"), Qt::CaseInsensitive) != 0)
        || (local && !m_allowLocalFiles)) {
        emit failed(usePortableZip
                        ? qtTrId("更新包下载地址必须使用 HTTPS")
                        : qtTrId("安装器下载地址必须使用 HTTPS"));
        return;
    }

    static const QRegularExpression kSafeVersion(
        QStringLiteral("^[0-9]+(?:\\.[0-9]+){1,3}$"));
    if (!kSafeVersion.match(release.version).hasMatch()) {
        emit failed(qtTrId("更新版本号无效"));
        return;
    }

    const QString root = QDir(QStandardPaths::writableLocation(
                                  QStandardPaths::TempLocation))
                             .absoluteFilePath(
                                 QStringLiteral("JanusPic/updates/%1")
                                     .arg(release.version));
    if (!QDir().mkpath(root)) {
        emit failed(qtTrId("无法创建更新临时目录"));
        return;
    }

#if defined(Q_OS_MACOS) && defined(Q_PROCESSOR_ARM_64)
    const QString fileName = usePortableZip
        ? QStringLiteral("JanusPic-%1-darwin-arm64.app.zip").arg(release.version)
        : QStringLiteral("JanusPic-%1-darwin-arm64.dmg").arg(release.version);
#elif defined(Q_OS_MACOS)
    const QString fileName = usePortableZip
        ? QStringLiteral("JanusPic-%1-darwin-x64.app.zip").arg(release.version)
        : QStringLiteral("JanusPic-%1-darwin-x64.dmg").arg(release.version);
#else
    const QString fileName = usePortableZip
        ? QStringLiteral("JanusPic-%1-portable-x64.zip").arg(release.version)
        : QStringLiteral("JanusPic-%1-windows-x64-setup.exe").arg(release.version);
#endif
    m_targetPath = QDir(root).absoluteFilePath(fileName);
    m_partialPath = m_targetPath + QLatin1Char('.')
                  + QUuid::createUuid().toString(QUuid::Id128)
                  + QStringLiteral(".part");
    m_file = std::make_unique<QFile>(m_partialPath);
    if (!m_file->open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        failAndReset(qtTrId("无法创建安装器临时文件：%1")
                         .arg(m_file->errorString()));
        return;
    }

    m_release = release;
    m_activeArtifact = chosen;
    m_downloadingPortableZip = usePortableZip;
    m_targetAppDir = targetAppDir;
    m_stagedPlan = {};
    m_hash = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
    m_received = 0;
    m_cancelled = false;
    m_failureReason.clear();

    QNetworkRequest request(chosen.url);
    request.setTransferTimeout(60000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("JanusPic/%1 updater")
                          .arg(QCoreApplication::applicationVersion()));
    janus::base::applyNetworkProxy(*m_nam);
    m_reply = m_nam->get(request);
    m_reply->setReadBufferSize(1 << 20);

    connect(m_reply, &QNetworkReply::downloadProgress, this,
            [this](qint64 received, qint64) {
        emit progress(received, m_activeArtifact.size);
    });
    connect(m_reply, &QNetworkReply::readyRead, this,
            [this] { consumeReplyData(); });
    connect(m_reply, &QNetworkReply::finished, this, [this, root] {
        if (!m_reply) return;
        QNetworkReply* completed = m_reply;
        consumeReplyData(); // finished can carry a final unread chunk.
        const auto networkError = completed->error();
        const QString networkMessage = completed->errorString();
        completed->deleteLater();
        m_reply = nullptr;

        if (m_cancelled) {
            failAndReset(qtTrId("更新下载已取消"));
            return;
        }
        if (!m_failureReason.isEmpty()) {
            failAndReset(m_failureReason);
            return;
        }
        if (networkError != QNetworkReply::NoError) {
            failAndReset(networkMessage);
            return;
        }
        if (!m_file || !m_file->flush() || m_received != m_activeArtifact.size) {
            failAndReset(m_downloadingPortableZip
                             ? qtTrId("便携更新包下载不完整")
                             : qtTrId("安装器下载不完整"));
            return;
        }
        m_file->close();
        if (!m_hash
            || m_hash->result().toHex().toLower()
                    != m_activeArtifact.sha256Hex.toLower()) {
            failAndReset(m_downloadingPortableZip
                             ? qtTrId("便携更新包 SHA-256 校验失败")
                             : qtTrId("安装器 SHA-256 校验失败"));
            return;
        }

        m_file.reset();
        m_hash.reset();
        const QString partialPath = m_partialPath;
        const QString finalArtifactPath = m_targetPath;
        const QString expectedVersion = m_release.version;
        const QString targetAppDir = m_targetAppDir.isEmpty()
            ? QCoreApplication::applicationDirPath()
            : m_targetAppDir;
        const UpdateArtifact verifiedArtifact = m_activeArtifact;
        const bool isPortableZip = m_downloadingPortableZip;
        const SignatureVerifier sigVerifier = m_signatureVerifier;
        const SignatureVerifier portVerifier = m_portableVerifier;

        auto* watcher = new QFutureWatcher<VerificationResult>(this);
        m_verificationWatcher = watcher;
        connect(watcher, &QFutureWatcher<VerificationResult>::finished, this,
                [this, watcher, isPortableZip] {
            VerificationResult result;
            try {
                result = watcher->future().takeResult();
            } catch (...) {
                result.error = qtTrId("安装器签名校验异常");
            }
            if (m_verificationWatcher == watcher)
                m_verificationWatcher = nullptr;
            watcher->deleteLater();
            if (m_cancelled) {
                if (!result.stagedPlan.payloadPath.isEmpty()
                    && result.stagedPlan.kind == StagedSeamlessUpdate::Kind::PortableDirectorySwap) {
                    QDir(result.stagedPlan.payloadPath).removeRecursively();
                }
                failAndReset(qtTrId("更新下载已取消"));
                return;
            }
            if (!result.trusted) {
                failAndReset(result.error.isEmpty()
                                 ? qtTrId("安装器数字签名无效")
                                 : result.error);
                return;
            }

            if (isPortableZip) {
                QFile::remove(m_partialPath);
                m_partialPath.clear();
                m_stagedPlan = result.stagedPlan;
                m_targetPath = m_stagedPlan.payloadPath;
                emit progress(m_received, m_activeArtifact.size);
                emit stagedReady(m_stagedPlan);
                emit ready(m_targetPath);
                return;
            }

            QFile::remove(m_targetPath);
            if (!QFile::rename(m_partialPath, m_targetPath)) {
                failAndReset(qtTrId("无法完成安装器下载"));
                return;
            }
            m_partialPath.clear();
            m_stagedPlan = result.stagedPlan;
            m_stagedPlan.payloadPath = m_targetPath;
            emit progress(m_received, m_activeArtifact.size);
            emit stagedReady(m_stagedPlan);
            emit ready(m_targetPath);
        });

        watcher->setFuture(QtConcurrent::run(
            [partialPath, finalArtifactPath, root, expectedVersion, targetAppDir,
             verifiedArtifact, isPortableZip, sigVerifier, portVerifier] {
                janus::base::HeavyWorkPermit permit;
                VerificationResult result;
                try {
                    if (isPortableZip) {
                        const QString extractTmp = QDir(root).absoluteFilePath(
                            QStringLiteral("staged_extract_%1")
                                .arg(QUuid::createUuid().toString(QUuid::Id128).left(10)));
                        QString payloadDir;
                        if (!extractPortableZipSecurely(partialPath, extractTmp, &payloadDir, &result.error))
                            return result;

                        const QString exePath = stagedExecutablePathForPayload(payloadDir);
                        const bool isAppBundle =
                            payloadDir.endsWith(QStringLiteral(".app"), Qt::CaseInsensitive);
                        bool versionTrusted = false;
                        if (portVerifier) {
                            versionTrusted = portVerifier(exePath, &result.error);
                        } else {
                            versionTrusted = UpdateInstaller::verifyPortableExecutableVersion(
                                isAppBundle ? payloadDir : exePath, expectedVersion, &result.error);
#ifdef Q_OS_MACOS
                            if (versionTrusted && isAppBundle) {
                                versionTrusted = UpdateInstaller::verifyAuthenticode(
                                    payloadDir, &result.error);
                            }
#endif
                        }
                        if (!versionTrusted) {
                            QDir(extractTmp).removeRecursively();
                            return result;
                        }

                        QByteArray exeSha256;
                        qint64 exeSize = 0;
                        if (!computeFileSha256AndSize(exePath, &exeSha256, &exeSize, &result.error)
                            || exeSize <= 0) {
                            QDir(extractTmp).removeRecursively();
                            return result;
                        }

                        const QString stagedContainer =
                            QDir(root).absoluteFilePath(QStringLiteral("staged_portable"));
                        QDir(stagedContainer).removeRecursively();
                        QString finalStagedDir = stagedContainer;
                        if (isAppBundle) {
                            if (!QDir().mkpath(stagedContainer)) {
                                QDir(extractTmp).removeRecursively();
                                result.error = qtTrId("无法落盘便携更新暂存目录");
                                return result;
                            }
                            finalStagedDir =
                                QDir(stagedContainer).filePath(QFileInfo(payloadDir).fileName());
                        }
                        if (!QDir().rename(payloadDir, finalStagedDir)) {
                            QDir(extractTmp).removeRecursively();
                            result.error = qtTrId("无法落盘便携更新暂存目录");
                            return result;
                        }
                        if (payloadDir != extractTmp)
                            QDir(extractTmp).removeRecursively();

                        result.trusted = true;
                        result.stagedPlan.kind = StagedSeamlessUpdate::Kind::PortableDirectorySwap;
                        result.stagedPlan.version = expectedVersion;
                        result.stagedPlan.payloadPath = finalStagedDir;
                        result.stagedPlan.targetAppDir = targetAppDir;
                        result.stagedPlan.expectedSha256 = exeSha256;
                        result.stagedPlan.expectedSize = exeSize;
                        return result;
                    }

                    result.trusted = sigVerifier
                        ? sigVerifier(partialPath, &result.error)
                        : UpdateInstaller::verifyInstallerIdentity(
                              partialPath, expectedVersion, &result.error);
                    if (result.trusted) {
                        result.stagedPlan.kind = StagedSeamlessUpdate::Kind::SilentInstaller;
                        result.stagedPlan.version = expectedVersion;
                        result.stagedPlan.payloadPath = finalArtifactPath;
                        result.stagedPlan.targetAppDir = targetAppDir;
                        result.stagedPlan.expectedSha256 = verifiedArtifact.sha256Hex.toLower();
                        result.stagedPlan.expectedSize = verifiedArtifact.size;
                    }
                } catch (...) {
                    result.error = qtTrId("安装器签名校验异常");
                }
                return result;
            }));
    });
}

void UpdateInstaller::launchInstallerAsync(const QString& path,
                                           bool relaunchAfter,
                                           const QString& targetAppDir) {
    if (isBusy()) {
        emit failed(qtTrId("已有更新正在处理"));
        return;
    }

    const bool isStagedPortable =
        (m_stagedPlan.kind == StagedSeamlessUpdate::Kind::PortableDirectorySwap
         && !path.isEmpty() && path == m_stagedPlan.payloadPath);

    if (!isStagedPortable
        && (path != m_targetPath || !m_release.hostInstallerArtifact().isUsable())) {
        emit failed(qtTrId("安装器文件不存在"));
        return;
    }

    if (!isStagedPortable) {
        QString nameError;
        const QString nameVersion = versionFromInstallerName(path, &nameError);
        if (nameVersion.isEmpty() || nameVersion != m_release.version) {
            emit failed(nameError.isEmpty()
                            ? qtTrId("安装器版本不匹配")
                            : nameError);
            return;
        }
    }

    m_cancelled = false;
    const UpdateRelease release = m_release;
    StagedSeamlessUpdate activePlan = m_stagedPlan;
    activePlan.relaunchAfter = relaunchAfter;
    if (!targetAppDir.trimmed().isEmpty())
        activePlan.targetAppDir = QDir::cleanPath(targetAppDir.trimmed());
    else if (activePlan.targetAppDir.isEmpty())
        activePlan.targetAppDir = QCoreApplication::applicationDirPath();

    const SignatureVerifier sigVerifier = m_signatureVerifier;
    const SignatureVerifier portVerifier = m_portableVerifier;
    auto* watcher = new QFutureWatcher<VerificationResult>(this);
    m_verificationWatcher = watcher;
    connect(watcher, &QFutureWatcher<VerificationResult>::finished, this,
            [this, watcher, path, isStagedPortable, activePlan] {
        VerificationResult result;
        try {
            result = watcher->future().takeResult();
        } catch (...) {
            result.error = qtTrId("安装器签名校验异常");
        }
        if (m_verificationWatcher == watcher)
            m_verificationWatcher = nullptr;
        watcher->deleteLater();
        if (m_cancelled) {
            if (isStagedPortable) QDir(path).removeRecursively();
            else QFile::remove(path);
            m_targetPath.clear();
            m_stagedPlan = {};
            failAndReset(qtTrId("更新下载已取消"));
            return;
        }
        if (!result.trusted) {
            if (isStagedPortable) QDir(path).removeRecursively();
            else QFile::remove(path);
            m_targetPath.clear();
            m_stagedPlan = {};
            failAndReset(result.error.isEmpty()
                             ? qtTrId("安装器数字签名无效")
                             : result.error);
            return;
        }

        bool started = false;
        QString launchErr;
        try {
            if (isStagedPortable) {
                started = m_portableSwapLauncher
                    ? m_portableSwapLauncher(activePlan, QCoreApplication::applicationPid())
                    : launchDetachedPortableSwapProcess(
                          activePlan, QCoreApplication::applicationPid(), &launchErr);
            } else {
                started = m_processLauncher
                    ? m_processLauncher(path)
                    : startInstallerProcess(path, activePlan.targetAppDir, activePlan.relaunchAfter);
            }
        } catch (...) {
            started = false;
        }
        if (!started) {
            failAndReset(launchErr.isEmpty() ? qtTrId("无法启动安装器") : launchErr);
            return;
        }
        m_targetPath.clear();
        m_stagedPlan = {};
        emit launched();
    });

    watcher->setFuture(QtConcurrent::run(
        [path, release, isStagedPortable, activePlan, sigVerifier, portVerifier] {
            janus::base::HeavyWorkPermit permit;
            VerificationResult result;
            try {
                if (isStagedPortable) {
                    const QString exePath = stagedExecutablePathForPayload(path);
                    const bool isAppBundle =
                        path.endsWith(QStringLiteral(".app"), Qt::CaseInsensitive);
                    if (!fileMatchesSizeAndSha256(
                            exePath,
                            activePlan.expectedSize,
                            activePlan.expectedSha256,
                            qtTrId("便携更新包暂存文件缺失"),
                            qtTrId("便携更新包 SHA-256 复验失败"),
                            &result.error)) {
                        return result;
                    }
                    if (!UpdateInstaller::isTargetDirectoryWritable(activePlan.targetAppDir)) {
                        result.error = qtTrId("便携版所在目录没有写入权限，无法无感升级");
                        return result;
                    }
                    if (portVerifier) {
                        result.trusted = portVerifier(exePath, &result.error);
                    } else {
                        result.trusted = UpdateInstaller::verifyPortableExecutableVersion(
                            isAppBundle ? path : exePath, activePlan.version, &result.error);
#ifdef Q_OS_MACOS
                        if (result.trusted && isAppBundle)
                            result.trusted = UpdateInstaller::verifyAuthenticode(path, &result.error);
#endif
                    }
                    return result;
                }

                if (!artifactBytesMatch(path, release.hostInstallerArtifact(), &result.error))
                    return result;
                result.trusted = sigVerifier
                    ? sigVerifier(path, &result.error)
                    : UpdateInstaller::verifyInstallerIdentity(
                          path, release.version, &result.error);
            } catch (...) {
                result.error = qtTrId("安装器签名校验异常");
            }
            return result;
        }));
}

void UpdateInstaller::consumeReplyData() {
    if (!m_reply || !m_file || !m_hash || !m_failureReason.isEmpty()) return;
    const QByteArray chunk = m_reply->readAll();
    if (chunk.isEmpty()) return;
    if (chunk.size() > m_activeArtifact.size - m_received
        || chunk.size() > UpdateChecker::kMaxArtifactBytes - m_received) {
        m_failureReason = qtTrId("安装器大小超过清单声明");
        m_reply->abort();
        return;
    }
    if (m_file->write(chunk) != chunk.size()) {
        m_failureReason = qtTrId("写入安装器失败：%1")
                              .arg(m_file->errorString());
        m_reply->abort();
        return;
    }
    m_hash->addData(chunk);
    m_received += chunk.size();
}

void UpdateInstaller::cancel() {
    if (!isBusy()) return;
    m_cancelled = true;
    if (m_reply) m_reply->abort();
}

void UpdateInstaller::failAndReset(const QString& error) {
    resetTransfer(true);
    emit failed(error);
}

void UpdateInstaller::resetTransfer(bool removePartial) {
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->deleteLater();
        m_reply = nullptr;
    }
    if (m_verificationWatcher) {
        m_verificationWatcher->disconnect(this);
        m_verificationWatcher->deleteLater();
        m_verificationWatcher = nullptr;
    }
    if (m_file) m_file->close();
    m_file.reset();
    m_hash.reset();
    if (removePartial && !m_partialPath.isEmpty()) QFile::remove(m_partialPath);
    m_partialPath.clear();
    m_failureReason.clear();
    m_received = 0;
    m_cancelled = false;
}

bool UpdateInstaller::launchInstaller(const QString& path,
                                      QString* error,
                                      bool relaunchAfter,
                                      const QString& targetAppDir) {
    const QString expectedVersion = versionFromInstallerName(path, error);
    if (expectedVersion.isEmpty()) return false;
    QString trustError;
    if (!verifyInstallerIdentity(path, expectedVersion, &trustError)) {
        if (error) *error = trustError;
        return false;
    }
    const bool ok = startInstallerProcess(path, targetAppDir, relaunchAfter);
    if (!ok && error) *error = qtTrId("无法启动安装器");
    return ok;
}

bool UpdateInstaller::executeSeamlessExitPlan(
    const StagedSeamlessUpdate& plan,
    qint64 waitPid,
    QString* error,
    const SignatureVerifier& signatureVerifierOverride,
    const PortableSwapLauncher& swapLauncherOverride) {
    if (!plan.isValid()) {
        if (error) *error = qtTrId("无效的静默更新计划");
        return false;
    }

    if (plan.kind == StagedSeamlessUpdate::Kind::SilentInstaller) {
        QString nameError;
        const QString nameVersion = versionFromInstallerName(plan.payloadPath, &nameError);
        if (nameVersion.isEmpty() || (!plan.version.isEmpty() && nameVersion != plan.version)) {
            if (error) *error = nameError.isEmpty() ? qtTrId("安装器版本不匹配") : nameError;
            return false;
        }
        if (plan.expectedSize > 0 && !plan.expectedSha256.isEmpty()) {
            if (!fileMatchesSizeAndSha256(
                    plan.payloadPath,
                    plan.expectedSize,
                    plan.expectedSha256,
                    qtTrId("安装器下载不完整"),
                    qtTrId("安装器 SHA-256 校验失败"),
                    error)) {
                QFile::remove(plan.payloadPath);
                return false;
            }
        }
        const bool trusted = signatureVerifierOverride
            ? signatureVerifierOverride(plan.payloadPath, error)
            : verifyInstallerIdentity(plan.payloadPath, nameVersion, error);
        if (!trusted) {
            QFile::remove(plan.payloadPath);
            return false;
        }
        const bool ok = startInstallerProcess(plan.payloadPath, plan.targetAppDir, plan.relaunchAfter);
        if (!ok && error) *error = qtTrId("无法启动安装器");
        return ok;
    }

    if (plan.kind == StagedSeamlessUpdate::Kind::PortableDirectorySwap) {
        const QString exePath = stagedExecutablePathForPayload(plan.payloadPath);
        const bool isAppBundle =
            plan.payloadPath.endsWith(QStringLiteral(".app"), Qt::CaseInsensitive);
        if (!fileMatchesSizeAndSha256(
                exePath,
                plan.expectedSize,
                plan.expectedSha256,
                qtTrId("便携更新包暂存文件缺失"),
                qtTrId("便携更新包 SHA-256 复验失败"),
                error)) {
            QDir(plan.payloadPath).removeRecursively();
            return false;
        }
        if (!isTargetDirectoryWritable(plan.targetAppDir)) {
            if (error) *error = qtTrId("便携版所在目录没有写入权限，无法无感升级");
            return false;
        }
        bool trusted = false;
        if (signatureVerifierOverride) {
            trusted = signatureVerifierOverride(exePath, error);
        } else {
            trusted = verifyPortableExecutableVersion(
                isAppBundle ? plan.payloadPath : exePath, plan.version, error);
#ifdef Q_OS_MACOS
            if (trusted && isAppBundle)
                trusted = verifyAuthenticode(plan.payloadPath, error);
#endif
        }
        if (!trusted) {
            QDir(plan.payloadPath).removeRecursively();
            return false;
        }
        if (swapLauncherOverride)
            return swapLauncherOverride(plan, waitPid);
        return launchDetachedPortableSwapProcess(plan, waitPid, error);
    }

    return false;
}

bool UpdateInstaller::applyPortableDirectorySwapSync(const QString& stagedDir,
                                                     const QString& targetAppDir,
                                                     QString* error) {
    if (!QFileInfo(stagedDir).isDir() || !QFileInfo(targetAppDir).isDir()) {
        if (error) *error = qtTrId("便携更新目录不存在");
        return false;
    }
#ifdef Q_OS_WIN
    const QString scriptPath = QDir(QFileInfo(stagedDir).absolutePath()).filePath(
        QStringLiteral("apply_portable_sync_%1.ps1")
            .arg(QUuid::createUuid().toString(QUuid::Id128).left(8)));
    const auto removeScript = qScopeGuard([&scriptPath] { QFile::remove(scriptPath); });
    if (!writePortableSwapScriptFile(scriptPath, error))
        return false;

    QProcess proc;
    proc.start(QStringLiteral("powershell.exe"),
               {QStringLiteral("-NoProfile"),
                QStringLiteral("-NonInteractive"),
                QStringLiteral("-ExecutionPolicy"),
                QStringLiteral("Bypass"),
                QStringLiteral("-WindowStyle"),
                QStringLiteral("Hidden"),
                QStringLiteral("-File"),
                QDir::toNativeSeparators(scriptPath),
                QStringLiteral("-StagedDir"),
                QDir::toNativeSeparators(stagedDir),
                QStringLiteral("-TargetDir"),
                QDir::toNativeSeparators(targetAppDir),
                QStringLiteral("-WaitPid"),
                QStringLiteral("0"),
                QStringLiteral("-Relaunch"),
                QStringLiteral("0")});
    if (!proc.waitForFinished(60000) || proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        if (error) {
            const QString errOut = QString::fromLocal8Bit(proc.readAllStandardError()).trimmed();
            *error = errOut.isEmpty() ? qtTrId("便携版文件替换失败并已回滚") : errOut;
        }
        return false;
    }
    return true;
#elif defined(Q_OS_MACOS)
    const QString targetBundle = resolveMacBundleTargetRoot(targetAppDir);
    const QString effectiveTarget = targetBundle.isEmpty() ? targetAppDir : targetBundle;
    const QString scriptPath = QDir(QFileInfo(stagedDir).absolutePath()).filePath(
        QStringLiteral("apply_mac_bundle_sync_%1.sh")
            .arg(QUuid::createUuid().toString(QUuid::Id128).left(8)));
    const auto removeScript = qScopeGuard([&scriptPath] { QFile::remove(scriptPath); });
    if (!writeMacBundleSwapScriptFile(scriptPath, error))
        return false;

    QProcess proc;
    proc.start(QStringLiteral("/bin/sh"),
               {scriptPath, stagedDir, effectiveTarget,
                QStringLiteral("0"), QStringLiteral("0")});
    if (!proc.waitForFinished(60000) || proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        if (error) {
            const QString errOut = QString::fromUtf8(proc.readAllStandardError()).trimmed();
            *error = errOut.isEmpty() ? qtTrId("便携版文件替换失败并已回滚") : errOut;
        }
        return false;
    }
    return true;
#else
    Q_UNUSED(stagedDir);
    Q_UNUSED(targetAppDir);
    if (error) *error = qtTrId("当前平台暂不支持便携目录静默替换");
    return false;
#endif
}

bool UpdateInstaller::verifyPortableExecutableVersion(const QString& exePath,
                                                      const QString& expectedVersion,
                                                      QString* error) {
    const auto svc = platform::resolveShellService<janus::spi::IAppUpdateService>(
        &UiShellRegistry::appUpdateService,
        &UiShellRegistry::setAppUpdateService,
        &platform::createDefaultAppUpdateService);
    if (!svc) {
        if (error) *error = qtTrId("无法初始化版本校验服务");
        return false;
    }
    const QByteArray pathUtf8 = exePath.toUtf8();
    const QByteArray verUtf8 = expectedVersion.toUtf8();
    const auto res = svc->verifyPackageVersion(
        std::string_view(pathUtf8.constData(), static_cast<size_t>(pathUtf8.size())),
        std::string_view(verUtf8.constData(), static_cast<size_t>(verUtf8.size())));
    if (res.status == janus::spi::IAppUpdateService::UpdateVerifyResult::Status::VersionReadFailed) {
        if (error) *error = qtTrId("无法读取更新程序版本信息");
        return false;
    }
    if (res.status == janus::spi::IAppUpdateService::UpdateVerifyResult::Status::VersionMismatch) {
        const QString actualText =
            QString::fromUtf8(res.actualVersion.data(), qsizetype(res.actualVersion.size()));
        if (error) {
            *error = qtTrId("安装器版本不匹配：应为“%1”，实际为“%2”")
                         .arg(expectedVersion, actualText);
        }
        return false;
    }
    return res.status == janus::spi::IAppUpdateService::UpdateVerifyResult::Status::Ok;
}

bool UpdateInstaller::verifyInstallerIdentity(const QString& path,
                                              const QString& expectedVersion,
                                              QString* error) {
    if (!verifyAuthenticode(path, error)) return false;
    const auto svc = platform::resolveShellService<janus::spi::IAppUpdateService>(
        &UiShellRegistry::appUpdateService,
        &UiShellRegistry::setAppUpdateService,
        &platform::createDefaultAppUpdateService);
    const QByteArray pathUtf8 = path.toUtf8();
    const QByteArray verUtf8 = expectedVersion.toUtf8();
    const auto res = svc
        ? svc->verifyPackageVersion(
              std::string_view(pathUtf8.constData(), static_cast<size_t>(pathUtf8.size())),
              std::string_view(verUtf8.constData(), static_cast<size_t>(verUtf8.size())))
        : janus::spi::IAppUpdateService::UpdateVerifyResult{};
    if (!svc || !svc->supportsInAppSignatureVerification()) return false;
    if (res.status == janus::spi::IAppUpdateService::UpdateVerifyResult::Status::VersionReadFailed) {
        if (error) *error = qtTrId("无法读取安装器版本信息");
        return false;
    }
    if (res.status == janus::spi::IAppUpdateService::UpdateVerifyResult::Status::VersionMismatch) {
        const QString actualText =
            QString::fromUtf8(res.actualVersion.data(), qsizetype(res.actualVersion.size()));
        if (error) {
            *error = qtTrId("安装器版本不匹配：应为“%1”，实际为“%2”")
                         .arg(expectedVersion, actualText);
        }
        return false;
    }
    return res.status == janus::spi::IAppUpdateService::UpdateVerifyResult::Status::Ok;
}

bool UpdateInstaller::verifyAuthenticode(const QString& path, QString* error) {
    const auto svc = platform::resolveShellService<janus::spi::IAppUpdateService>(
        &UiShellRegistry::appUpdateService,
        &UiShellRegistry::setAppUpdateService,
        &platform::createDefaultAppUpdateService);
    if (!svc || !svc->supportsInAppSignatureVerification()) {
        if (error) *error = qtTrId("当前平台不支持 Authenticode 校验");
        return false;
    }
    const QByteArray pathUtf8 = path.toUtf8();
    const QString expected = officialPublisher();
    const QByteArray pubUtf8 = expected.toUtf8();
    const auto res = svc->verifyPackageSignature(
        std::string_view(pathUtf8.constData(), static_cast<size_t>(pathUtf8.size())),
        std::string_view(pubUtf8.constData(), static_cast<size_t>(pubUtf8.size())));
    if (res.status == janus::spi::IAppUpdateService::UpdateVerifyResult::Status::TrustFailed) {
        if (error) {
            *error = qtTrId("安装器 Authenticode 校验失败（错误 0x%1）")
                         .arg(quint32(res.trustErrorCode), 8, 16, QLatin1Char('0'));
        }
        return false;
    }
    if (res.status == janus::spi::IAppUpdateService::UpdateVerifyResult::Status::PublisherMismatch) {
        const QString publisher =
            QString::fromUtf8(res.actualPublisher.data(), qsizetype(res.actualPublisher.size()));
        if (error) {
            *error = qtTrId("安装器发布者不匹配：应为“%1”，实际为“%2”")
                         .arg(expected, publisher.isEmpty() ? qtTrId("未知") : publisher);
        }
        return false;
    }
    return res.status == janus::spi::IAppUpdateService::UpdateVerifyResult::Status::Ok;
}

}  // namespace janus::ui
