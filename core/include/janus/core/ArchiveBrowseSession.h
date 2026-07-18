#pragma once

// F21 浏览器工作台 片1(设计 F21-archive-browser-ui.md §4.1):压缩包浏览会话
// ——文件浏览器工作台的归档数据源,与 viewer 的 navigator 会话物理隔离(双会话
// 取舍见设计 §3.1)。pimpl 封装 dll 私有 ArchiveExtractor。
//
// 后台任务所有权契约(设计一审高2/二审中1):每次 open() 创建 task-owned
// shared_ptr<TaskState>{临时目录, 取消令牌, epoch},worker 闭包捕获——close()/
// 析构/换档只「置取消 + epoch++ + 弃引用」,临时目录随最后一个引用(worker 退出)
// 析构删除;GUI 永不等 worker。删除失败(在飞句柄)登记进程级 deferred registry,
// 由后续任一会话 open()/析构或 retryDeferredCleanup() 重试;跨进程崩溃残留不在
// 本类范围。调用方 unique_ptr 持有(构造无 parent,结构性禁双重所有权)。

#include "janus/core/janus_core_export.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>

namespace janus::core {

// 跨 DLL 值类型:内部 ArchiveEntry 的浏览子集。displayPath 已在本导出边界
// 归一化分隔符(\ → /,设计 §3.5)。
struct ArchiveBrowseEntry {
    int     id = -1;          // 自然序索引(两会话间定位坐标,设计 §3.2)
    QString displayPath;      // 压缩包内相对路径(解码 + 归一化;显示/虚拟层级)
    QString tempFilePath;     // 物化临时文件绝对路径(缩略图/详情直接可加载)
    QString suffix;           // 小写扩展名
    quint64 bytes     = 0;    // 解压实际大小(actualSize 口径)
    qint64  mtimeSecs = 0;    // 原始条目 mtime(0 = 未知)
};

// 镜像 core 内部 ArchiveOpenStatus(数值一致,实现内 static_assert 锁定)。
enum class ArchiveBrowseStatus {
    Ok, Cancelled, NotAnArchive, Encrypted, Corrupt, Empty, NoImages,
    BudgetExceeded, DiskFull, IoError
};

class JANUS_CORE_API ArchiveBrowseSession : public QObject {
    Q_OBJECT
public:
    static bool        isArchivePath(const QString& path);   // 扩展名+魔数,不解压
    static QStringList archiveExtensions();                  // {zip,cbz,rar,cbr,7z,cb7}
    static void        retryDeferredCleanup();               // deferred 目录重试删除
    static void        registerDeferredCleanupForTest(const QString& dir);

    // imageExtensions:图片扩展名清单(小写不含点)——来源须为
    // IImageSourceRegistry::supportedExtensions()(registry 是唯一权威,勿硬编码)。
    explicit ArchiveBrowseSession(QStringList imageExtensions);
    ~ArchiveBrowseSession() override;

    void open(const QString& archivePath);   // 起后台单趟抽取;在飞时再调 = 换档 latest-wins
    void close();                            // 取消在飞 + 结果不可见;可再 open

    bool                isLoading() const;
    ArchiveBrowseStatus status() const;      // finished 前无意义(以 isLoading 区分)
    QString             archivePath() const;
    quint64             archiveFileBytes() const;            // 压缩包自身大小(压缩率分子)
    QVector<ArchiveBrowseEntry> entries() const;             // 自然序;loading/close 后为空

signals:
    void progress(int imagesSoFar);          // 已抽取图片数(queued 回 GUI 线程)
    void finished();                         // status()/entries() 就绪(含错误终态)

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

}  // namespace janus::core
