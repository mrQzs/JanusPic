#include "BasePlatformHooks.h"

#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>

#include <sys/statvfs.h>

namespace janus::base::platform {

bool clearFileReadOnlyAttribute(const QString& path) {
    const QFileInfo fi(path);
    if (!fi.exists()) return false;
    return QFile::setPermissions(
        path, fi.permissions() | QFileDevice::WriteOwner | QFileDevice::WriteUser);
}

QString platformIpcRuntimeDir(const QString& user, const QString& xdgRuntimeDirEnv) {
    const QString suffix = user.trimmed().isEmpty() ? QStringLiteral("default") : user.trimmed();
    const auto tryRoot = [&suffix](const QString& root) -> QString {
        if (root.trimmed().isEmpty()) return {};
        const QString dir = QDir(root.trimmed()).filePath(QStringLiteral("JanusPic-") + suffix);
        if (QDir().mkpath(dir)) {
            QFile::setPermissions(dir,
                                  QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                      | QFileDevice::ExeOwner);
            if (QFileInfo(dir).isWritable()) {
                return dir;
            }
        }
        return {};
    };

    const QString ohosCache = qEnvironmentVariable("JANUS_OHOS_CACHE_DIR");
    if (const QString found = tryRoot(ohosCache); !found.isEmpty()) return found;
    if (const QString found = tryRoot(xdgRuntimeDirEnv); !found.isEmpty()) return found;
    return tryRoot(QDir::tempPath());
}

QString platformFallbackShortIpcDir() {
    const QFileInfo tmp(QStringLiteral("/tmp"));
    return (tmp.exists() && tmp.isDir() && tmp.isWritable()) ? QStringLiteral("/tmp") : QString();
}

bool isVolumeReadOnly(const QString& dirPath) {
    QString probe = QDir::cleanPath(dirPath);
    while (!probe.isEmpty() && !QFileInfo::exists(probe)) {
        const QString parent = QFileInfo(probe).path();
        if (parent == probe) break;
        probe = parent;
    }
    if (probe.isEmpty()) probe = QStringLiteral("/");
    struct statvfs vfs{};
    if (::statvfs(QFile::encodeName(probe).constData(), &vfs) != 0) {
        return true;
    }
    return (vfs.f_flag & ST_RDONLY) != 0;
}

}  // namespace janus::base::platform
