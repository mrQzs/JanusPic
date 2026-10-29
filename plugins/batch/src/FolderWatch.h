#pragma once

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>

class QFileSystemWatcher;
class QTimer;

// B9-T3 文件夹监控:盯住一个文件夹(不含子文件夹),新出现的图片写完并稳定一段时间后才交出去处理。
// 开始时已在的文件不算;本任务自己写出的文件、输出目录里的文件跳过,免得循环处理。
class FolderWatch final : public QObject {
    Q_OBJECT
public:
    explicit FolderWatch(QObject* parent = nullptr);

    // extensions:要处理的扩展名(小写,不带点);skipDir:输出目录(为空则不跳)。
    bool start(const QString& dir, const QStringList& extensions, const QString& skipDir);
    void stop();
    void setPaused(bool paused);
    bool paused() const { return m_paused; }
    bool active() const { return m_watcher != nullptr; }
    QString directory() const { return m_dir; }
    void setStableMs(int ms) { m_stableMs = ms; }   // 默认 3000;测试调短
    void skip(const QString& path);                 // 本任务写出的文件

signals:
    void waiting(const QString& path);              // 新文件,等它写完
    void ready(const QString& path);                // 写完了,可以处理
    void ignored(const QString& path, bool video);  // 不是要处理的格式

private:
    struct Pending {
        qint64 size = -1;
        QDateTime modified;
        qint64 stableSinceMs = 0;
    };
    void scan();
    void checkPending();
    bool skipped(const QString& path) const;

    QFileSystemWatcher* m_watcher = nullptr;
    QTimer* m_timer = nullptr;
    QString m_dir;
    QString m_skipDir;
    QSet<QString> m_extensions;
    QSet<QString> m_known;      // 已经见过(开始时就在的、已交出的、已忽略的)
    QSet<QString> m_skip;
    QHash<QString, Pending> m_pending;
    bool m_paused = false;
    int m_stableMs = 3000;
};
