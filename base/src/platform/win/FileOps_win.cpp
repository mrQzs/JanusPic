#include "BasePlatformHooks.h"

#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QStorageInfo>

#include <qt_windows.h>

#include <string>

namespace janus::base::platform {

bool clearFileReadOnlyAttribute(const QString& path) {
    const QFileInfo fi(path);
    if (!fi.exists()) return false;
    QFile::setPermissions(path,
                          fi.permissions() | QFileDevice::WriteOwner | QFileDevice::WriteUser);
    const std::wstring nativePath = QDir::toNativeSeparators(path).toStdWString();
    const DWORD attrs = GetFileAttributesW(nativePath.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY)) {
        return SetFileAttributesW(nativePath.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY) != FALSE;
    }
    return true;
}

QString platformIpcRuntimeDir(const QString& /*user*/, const QString& /*xdgRuntimeDirEnv*/) {
    // Windows uses named pipes in \\.\pipe\ and lock files in QDir::temp().
    return {};
}

QString platformFallbackShortIpcDir() {
    return {};
}

bool isVolumeReadOnly(const QString& dirPath) {
    QString probe = QDir::cleanPath(dirPath);
    while (!probe.isEmpty() && !QFileInfo::exists(probe)) {
        const QString parent = QFileInfo(probe).path();
        if (parent == probe) break;
        probe = parent;
    }
    const QStorageInfo disk(probe.isEmpty() ? dirPath : probe);
    return !disk.isValid() || !disk.isReady() || disk.isReadOnly();
}

}  // namespace janus::base::platform
