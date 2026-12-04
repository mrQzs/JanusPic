#pragma once

#include "janus/core/IDirectoryNavigator.h"

#include <QObject>
#include <QStringList>
#include <QThreadPool>
#include <QVector>

#include <atomic>
#include <functional>
#include <memory>

#if JANUS_HAS_LIBARCHIVE
#include "ArchiveSession.h"
#endif

namespace janus::plugin { class IEventBus; }

namespace janus::core {

class IImageSourceRegistry;

// T9.2:setCurrent 的目录扫描后台化(QObject 化供 queued 回投)。
// refresh() 恒同步(v2 收窄:删除/移动最近邻与 watcher 链零改动)。
class JANUS_CORE_API DirectoryNavigator final : public QObject, public IDirectoryNavigator {
    Q_OBJECT
public:
    explicit DirectoryNavigator(IImageSourceRegistry* registry,
                                janus::plugin::IEventBus* bus = nullptr);
    ~DirectoryNavigator() override;

    bool    setCurrent(const QString& seedPath) override;
    QString next()        override;
    QString previous()    override;
    QString first()       override;
    QString last()        override;
    QString currentPath() const override;
    int     index()       const override { return m_index; }
    int     count()       const override { return int(m_entries.size()); }
    QStringList entries() const override { return m_entries; }
    bool    refresh()     override;
    void    setSortMode(const QString& mode, bool descending) override;
    QString sortMode() const override { return m_sortMode; }
    bool    sortDescending() const override { return m_sortDescending; }
    void    setNameFilter(const QString& text) override;
    void    setNameFilter(const QString& text, NameFilterMode mode) override;
    NameFilterMode nameFilterMode() const override { return m_nameFilterMode; }
    QString nameFilter() const override { return m_nameFilter; }
    int     unfilteredCount() const override { return int(m_allEntries.size()); }
    bool    isScanning() const override { return m_scanning; }
    void    reset() override;   // 七轮确认:清上下文+代际推进(在飞扫描不发布)

    // F21 压缩包直读探针(ABI append)。libarchive 缺席时恒非 archive。
#if JANUS_HAS_LIBARCHIVE
    bool    isArchiveContext() const override { return m_archiveSession != nullptr; }
    QString archiveDisplayName() const override {
        return m_archiveSession ? m_archiveSession->displayName() : QString();
    }
    std::shared_ptr<void> archiveSessionHandle() const override { return m_archiveSession; }
    // F21 浏览器片1:id+displayPath 双凭原子定位(接口注释见 IDirectoryNavigator)。
    bool setCurrentArchiveEntry(int id, const QString& expectedDisplayPath) override;
#else
    bool    isArchiveContext() const override { return false; }
    QString archiveDisplayName() const override { return {}; }
    std::shared_ptr<void> archiveSessionHandle() const override { return {}; }
#endif

    // T9.2 测试注入(设计门一审中5):替换扫描任务执行体——测试可持有
    // 任务、按序放行,代际/排水矩阵不赌 sleep 时序。不进公共接口。
    // **契约(实现门低1)**:任务捕获 this,析构的 waitForDone 只覆盖默认
    // 池——注入方持有的任务不得在 navigator 析构后执行(测试 harness 中
    // executor 先于 navigator 析构、未放行任务随之丢弃即满足)。
    using ScanExecutor = std::function<void(std::function<void()>)>;
    void setScanExecutorForTest(ScanExecutor exec) { m_scanExecutor = std::move(exec); }

private:
    // T9.1:排序键预取——rescan 一次遍历把 entryInfoList 已填充的 stat
    // 结果收进条目(此前丢弃只留 path,mtime/size 排序时 comparePath 每次
    // 比较重新构造 QFileInfo = O(n·log n) 次文件系统 stat,万张网络盘
    // 灾难级)。applyView 过滤/排序自此纯内存。
    struct Entry {
        QString path;
        QString fileName;
        qint64  mtimeMs = -1;
        qint64  size    = -1;
        // F21(片2复审中5):过滤用名。目录为空(回退 fileName);archive 置为**逻辑
        // 显示基名**(如 001.jpg)——否则通配/正则整名匹配对上带索引前缀的临时名
        //(00000_001.jpg)会失配。排序仍用 fileName(临时名索引=自然序)。
        QString filterName;
    };

    QStringList extensionFilters() const;
    static QVector<Entry> scanDirectory(const QString& dirPath,
                                        const QStringList& filters);   // worker 安全
    void rescan(const QString& dirPath);           // 同步(refresh 用)
    void startScan(const QString& preferredPath, bool seedWasDirectory);

#if JANUS_HAS_LIBARCHIVE
    // F21 archive 分支(目录路径零改动;全 #if 门控)。setCurrent 检测到压缩包
    // 时走此:建会话、后台单趟抽取(复用 m_scanPool/代际/executor)、完成后
    // 从会话条目建 m_allEntries(设计 §3.2)。
    bool setCurrentArchive(const QString& archivePath);
    void startArchiveScan();
    void onArchiveScanReady(quint64 gen, std::shared_ptr<ArchiveSession> session,
                            ArchiveScanSummary summary,
                            QVector<ArchiveEntry> entries, ArchiveOpenStatus status);
    void rebuildEntriesFromArchive();   // 会话条目 → m_allEntries(临时路径投影)
#endif
    // S-SETTINGS 片2 复核修正(低3):dirAccessible=扫描时目录仍存在——
    // 空条目集须区分「真空目录」与「目录已失效/不可达」(payload 附加键,
    // 消费端据此分流空态/错误态;QVariantMap 附加不破 ABI)。
    void onScanReady(quint64 gen, QVector<Entry> found,
                     const QString& preferredPath, bool seedWasDirectory,
                     bool dirAccessible);
    void publishScanCompleted(bool currentStillExists, bool seedWasDirectory,
                              bool dirAccessible);
    void applyView(const QString& preferredPath = {}, int fallbackIndex = 0);
    void locatePreferred(const QString& preferredPath, int fallbackIndex);

    IImageSourceRegistry*      m_registry = nullptr;
    janus::plugin::IEventBus*  m_bus      = nullptr;
    QString               m_dirPath;
    QVector<Entry>        m_allEntries;
    QStringList           m_entries;   // 已排序的绝对路径(对外投影,接口不变)
    QString               m_sortMode = QStringLiteral("name");
    QString               m_nameFilter;
    NameFilterMode        m_nameFilterMode = NameFilterMode::Substring;
    bool                  m_sortDescending = false;
    int                   m_index = -1;

    // T9.2:扫描态(m_scanning/m_pendingSeedWasDirectory 仅 GUI 线程;
    // 代际 atomic 供 worker 早退观察——与 DocumentSession 同规)。
    QThreadPool           m_scanPool;
    std::atomic<quint64>  m_scanGeneration{0};
    bool                  m_scanning = false;
    bool                  m_pendingSeedWasDirectory = false;
    ScanExecutor          m_scanExecutor;

#if JANUS_HAS_LIBARCHIVE
    // 活跃压缩包会话(shared_ptr:片3 窗口可持 lease 令临时目录存活)。
    // 新 setCurrent 到目录/别的压缩包即 reset(无 lease 则临时清理)。
    std::shared_ptr<ArchiveSession> m_archiveSession;
#endif
};

}  // namespace janus::core
