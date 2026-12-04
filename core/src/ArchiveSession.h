#pragma once

// F21(规划P44)片2:压缩包会话——持有一个已抽取压缩包的临时目录 + 逻辑条目。
// shared_ptr 引用计数存活(设计 §3.1/§6.5 修快照悬空):navigator 持活跃会话;
// 片3 多图窗口(放映/对比/双页)从 archive 上下文启动时也持一份 shared_ptr,
// 会话存活至最后一个持有者析构,QTemporaryDir 随之清理——快照临时路径不悬空。
// dll 私有(同 DirectoryNavigator);仅 JANUS_HAS_LIBARCHIVE 时编入。

#include "ArchiveExtractor.h"   // ArchiveEntry / ArchiveOpenStatus

#include <QString>
#include <QTemporaryDir>
#include <QVector>

namespace janus::core {

class JANUS_CORE_API ArchiveSession {
public:
    explicit ArchiveSession(const QString& archivePath);

    bool    isValid() const { return m_tempDir.isValid(); }
    QString archivePath() const { return m_archivePath; }
    QString displayName() const { return m_displayName; }   // 压缩包文件名(标题用)
    QString tempDirPath() const { return m_tempDir.path(); }

    const QVector<ArchiveEntry>& entries() const { return m_entries; }
    void setEntries(QVector<ArchiveEntry> e) { m_entries = std::move(e); }

    ArchiveOpenStatus status() const { return m_status; }
    void setStatus(ArchiveOpenStatus s) { m_status = s; }
    const ArchiveScanSummary& summary() const { return m_summary; }
    void setSummary(const ArchiveScanSummary& s) { m_summary = s; }

private:
    QString           m_archivePath;
    QString           m_displayName;
    // autoRemove 默认开:最后一个 shared_ptr 析构时清理临时目录(设计 §6.5)。
    QTemporaryDir     m_tempDir;
    QVector<ArchiveEntry> m_entries;
    ArchiveOpenStatus m_status = ArchiveOpenStatus::Ok;
    ArchiveScanSummary m_summary;
};

}  // namespace janus::core
