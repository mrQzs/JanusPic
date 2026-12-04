#include "FolderWatch.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QTimer>

namespace {
qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

bool isVideo(const QString& suffix) {
    static const QSet<QString> kVideo = {
        QStringLiteral("mp4"), QStringLiteral("mov"), QStringLiteral("avi"), QStringLiteral("mkv"),
        QStringLiteral("m4v"), QStringLiteral("wmv"), QStringLiteral("mts"), QStringLiteral("m2ts"),
        QStringLiteral("3gp"), QStringLiteral("webm"), QStringLiteral("flv")};
    return kVideo.contains(suffix);
}
}  // namespace

FolderWatch::FolderWatch(QObject* parent) : QObject(parent) {
    m_timer = new QTimer(this);
    m_timer->setInterval(500);
    connect(m_timer, &QTimer::timeout, this, &FolderWatch::checkPending);
}

bool FolderWatch::start(const QString& dir, const QStringList& extensions, const QString& skipDir) {
    stop();
    const QFileInfo info(dir);
    if (!info.isDir()) return false;
    m_dir = info.absoluteFilePath();
    m_skipDir = skipDir.isEmpty() ? QString() : QDir(skipDir).absolutePath();
    m_extensions = QSet<QString>(extensions.cbegin(), extensions.cend());
    m_known.clear();
    m_pending.clear();
    m_paused = false;
    // 开始时已经在的文件不处理:只认之后新来的。
    for (const QFileInfo& f : QDir(m_dir).entryInfoList(QDir::Files | QDir::NoDotAndDotDot))
        m_known.insert(f.absoluteFilePath());
    m_watcher = new QFileSystemWatcher(this);
    if (!m_watcher->addPath(m_dir)) {
#ifdef Q_OS_LINUX
        QFile limitFile(QStringLiteral("/proc/sys/fs/inotify/max_user_watches"));
        QString limitText;
        if (limitFile.open(QIODevice::ReadOnly)) {
            limitText = QString::fromLatin1(limitFile.readAll()).trimmed();
        }
        qWarning("batch: QFileSystemWatcher::addPath failed for %s (Linux inotify max_user_watches=%s)",
                 qPrintable(m_dir),
                 limitText.isEmpty() ? "unknown" : qPrintable(limitText));
#else
        qWarning("batch: QFileSystemWatcher::addPath failed for %s", qPrintable(m_dir));
#endif
        stop();
        return false;
    }
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, &FolderWatch::scan);
    m_timer->start();
    return true;
}

void FolderWatch::stop() {
    delete m_watcher;
    m_watcher = nullptr;
    m_timer->stop();
    m_pending.clear();
}

void FolderWatch::setPaused(bool paused) { m_paused = paused; }

void FolderWatch::skip(const QString& path) { m_skip.insert(QFileInfo(path).absoluteFilePath()); }

bool FolderWatch::skipped(const QString& path) const {
    if (m_skip.contains(path)) return true;
    return !m_skipDir.isEmpty() && m_skipDir != m_dir && path.startsWith(m_skipDir + QLatin1Char('/'));
}

void FolderWatch::scan() {
    if (!m_watcher) return;
    for (const QFileInfo& f : QDir(m_dir).entryInfoList(QDir::Files | QDir::NoDotAndDotDot)) {
        const QString path = f.absoluteFilePath();
        if (m_known.contains(path) || m_pending.contains(path) || skipped(path)) continue;
        const QString suffix = f.suffix().toLower();
        if (!m_extensions.contains(suffix)) {
            m_known.insert(path);
            emit ignored(path, isVideo(suffix));
            continue;
        }
        m_pending.insert(path, {f.size(), f.lastModified(), nowMs()});
        emit waiting(path);
    }
}

void FolderWatch::checkPending() {
    if (m_pending.isEmpty()) return;
    // 有的拷贝工具不触发目录变化之外的通知:按定时器看大小和修改时间是否还在变。
    QStringList done, readyNow;
    for (auto it = m_pending.begin(); it != m_pending.end(); ++it) {
        const QFileInfo f(it.key());
        if (!f.exists()) {   // 临时文件被改名 / 删掉
            done << it.key();
            continue;
        }
        if (f.size() != it->size || f.lastModified() != it->modified) {
            it->size = f.size();
            it->modified = f.lastModified();
            it->stableSinceMs = nowMs();
            continue;
        }
        if (m_paused || nowMs() - it->stableSinceMs < m_stableMs || f.size() <= 0) continue;
        QFile probe(it.key());
        if (!probe.open(QIODevice::ReadOnly)) continue;   // 还被写入方独占着
        probe.close();
        done << it.key();
        readyNow << it.key();
    }
    for (const QString& path : done) {
        m_pending.remove(path);
        m_known.insert(path);
    }
    // 循环结束后再发:接收方可能当场 stop(),不能在遍历 m_pending 时清空它。
    for (const QString& path : readyNow) {
        if (!m_watcher) break;
        emit ready(path);
    }
}
