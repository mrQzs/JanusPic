#include "ArchiveSession.h"

#include <QDir>
#include <QFileInfo>

namespace janus::core {

namespace {

// 临时根 tempPath()/JanusPic/archive/,模板 sess-XXXXXX 唯一(设计 §6.5;与既有
// 粘贴/下载临时同根 tempPath()/JanusPic)。崩溃残留清理列后续片(需 PID/锁文件)。
QString archiveTempTemplate() {
    QDir base(QDir::tempPath());
    base.mkpath(QStringLiteral("JanusPic/archive"));
    return base.absoluteFilePath(QStringLiteral("JanusPic/archive/sess-XXXXXX"));
}

}  // namespace

ArchiveSession::ArchiveSession(const QString& archivePath)
    : m_archivePath(archivePath),
      m_displayName(QFileInfo(archivePath).fileName()),
      m_tempDir(archiveTempTemplate()) {}

}  // namespace janus::core
