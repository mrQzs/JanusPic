// F21 浏览器工作台 片1:ArchiveBrowseSession 实现(设计 §4.1)。
// 后台执行走 QtConcurrent + QPromise(进度)+ QFutureWatcher(GUI 回投,parent=
// session,亡即自动断——BrowseModel 先例);任务所有权走 task-owned
// shared_ptr<TaskState>(worker 持股临时目录,close/析构永不抢删)。

#include "janus/core/ArchiveBrowseSession.h"
#include "janus/base/PathSemantics.h"

#include <QDir>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QUuid>

#ifdef JANUS_HAS_LIBARCHIVE
#include "ArchiveExtractor.h"

#include <QFutureWatcher>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

#include <atomic>
#endif

namespace janus::core {

namespace {

// 会话临时目录统一父根(测试以差集观察目录生灭;设计 §4.1)。
QString browseRootPath() {
    return QDir(QDir::tempPath()).absoluteFilePath(
        QStringLiteral("JanusPic/browse"));
}

// 进程级 deferred 清理登记(二审中1:TaskState 可晚于 session 释放,登记点
// 必须进程级线程安全;重试点=任一会话 open()/析构 + retryDeferredCleanup())。
// 片1 复核低2:registry 用 intentional-leak 存储——TaskState 可在退出期由尾部
// worker 最后释放并登记,普通静态对象的析构与之竞态是 UB;泄漏一个小对象换
// 「活到进程终止」(先例:引擎 CRC 表 magic-static 口径)。
struct DeferredRegistry {
    QMutex mutex;
    QStringList dirs;
};

DeferredRegistry& deferredRegistry() {
    static DeferredRegistry* r = new DeferredRegistry;   // 故意不析构
    return *r;
}

// 片1 复核中2:登记/删除仅接受 browse 根下路径——deferred 通道是递归删除
// 入口,任意路径登记(含测试缝误用)不得变成删除任意目录的把手。
bool isUnderBrowseRoot(const QString& dir) {
    const QString root = QDir::cleanPath(browseRootPath());
    const QString clean = QDir::cleanPath(dir);
    return janus::base::PathSemantics::isSubpathOrEqual(root, clean)
           && !janus::base::PathSemantics::samePath(root, clean);
}

void deferCleanup(const QString& dir) {
    if (!isUnderBrowseRoot(dir)) return;
    auto& reg = deferredRegistry();
    QMutexLocker lock(&reg.mutex);
    if (!reg.dirs.contains(dir)) reg.dirs.append(dir);
}

}  // namespace

void ArchiveBrowseSession::retryDeferredCleanup() {
    auto& reg = deferredRegistry();
    QStringList todo;
    {
        QMutexLocker lock(&reg.mutex);
        todo = std::exchange(reg.dirs, {});
    }
    QStringList still;
    for (const QString& dir : todo) {
        if (!isUnderBrowseRoot(dir)) continue;   // 纵深:删除前再验
        QDir d(dir);
        if (d.exists() && !d.removeRecursively()) still.append(dir);
    }
    if (!still.isEmpty()) {
        QMutexLocker lock(&reg.mutex);
        for (const QString& dir : still)
            if (!reg.dirs.contains(dir)) reg.dirs.append(dir);
    }
}

void ArchiveBrowseSession::registerDeferredCleanupForTest(const QString& dir) {
    deferCleanup(dir);
}

#ifdef JANUS_HAS_LIBARCHIVE

// 数值镜像锁定(设计 §4.1:跨 DLL 只传 int 语义等价)。
static_assert(int(ArchiveBrowseStatus::Ok) == int(ArchiveOpenStatus::Ok));
static_assert(int(ArchiveBrowseStatus::Cancelled) == int(ArchiveOpenStatus::Cancelled));
static_assert(int(ArchiveBrowseStatus::NotAnArchive) == int(ArchiveOpenStatus::NotAnArchive));
static_assert(int(ArchiveBrowseStatus::Encrypted) == int(ArchiveOpenStatus::Encrypted));
static_assert(int(ArchiveBrowseStatus::Corrupt) == int(ArchiveOpenStatus::Corrupt));
static_assert(int(ArchiveBrowseStatus::Empty) == int(ArchiveOpenStatus::Empty));
static_assert(int(ArchiveBrowseStatus::NoImages) == int(ArchiveOpenStatus::NoImages));
static_assert(int(ArchiveBrowseStatus::BudgetExceeded) == int(ArchiveOpenStatus::BudgetExceeded));
static_assert(int(ArchiveBrowseStatus::DiskFull) == int(ArchiveOpenStatus::DiskFull));
static_assert(int(ArchiveBrowseStatus::IoError) == int(ArchiveOpenStatus::IoError));

namespace {

// task-owned 共享态:worker 闭包与(安装后的)Impl 共同持股;最后一个引用
// 析构时删临时目录,失败登记 deferred(设计一审高2/二审中1)。
struct TaskState {
    QString tempDirPath;
    std::atomic<bool> cancel{false};
    std::atomic<int>  progressCount{0};   // 已物化图片数(GUI 定时轮询读)
    quint64 epoch = 0;

    ~TaskState() {
        if (tempDirPath.isEmpty()) return;
        QDir d(tempDirPath);
        if (d.exists() && !d.removeRecursively()) deferCleanup(tempDirPath);
    }
};

struct BrowseResult {
    ArchiveBrowseStatus status = ArchiveBrowseStatus::IoError;
    QVector<ArchiveBrowseEntry> entries;
    quint64 epoch = 0;
    quint64 fileBytes = 0;
    std::shared_ptr<TaskState> task;   // 安装后由 Impl 续持(目录存活)
};

QString normalizedDisplayPath(QString p) {
    p.replace(QLatin1Char('\\'), QLatin1Char('/'));
    return p;
}

}  // namespace

struct ArchiveBrowseSession::Impl {
    QStringList exts;
    quint64 epoch = 0;                    // 换档/close 即 ++,旧回投丢弃
    bool loading = false;
    ArchiveBrowseStatus status = ArchiveBrowseStatus::Ok;
    QString archivePath;
    quint64 fileBytes = 0;
    QVector<ArchiveBrowseEntry> entries;
    std::shared_ptr<TaskState> active;    // 在飞任务(close 置取消)
    std::shared_ptr<TaskState> installed; // 已安装结果的目录持有
    QFutureWatcher<BrowseResult>* watcher = nullptr;
    QTimer* pollTimer = nullptr;          // 进度轮询(50ms 读 atomic,天然节流;
    int lastProgress = 0;                 // QFutureWatcher 进度节流会吞值,不用)
};

ArchiveBrowseSession::ArchiveBrowseSession(QStringList imageExtensions)
    : d(std::make_unique<Impl>()) {
    d->exts = std::move(imageExtensions);
}

ArchiveBrowseSession::~ArchiveBrowseSession() {
    close();                    // 取消在飞 + 弃引用(worker 持股,GUI 不等)
    retryDeferredCleanup();     // 触发点之一(设计 §4.1)
}

bool ArchiveBrowseSession::isArchivePath(const QString& path) {
    return ArchiveExtractor::looksLikeArchive(path);
}

QStringList ArchiveBrowseSession::archiveExtensions() {
    return ArchiveExtractor::archiveExtensions();
}

void ArchiveBrowseSession::close() {
    ++d->epoch;
    if (d->active) d->active->cancel.store(true);
    d->active.reset();
    d->installed.reset();       // 目录随最后引用(可能在 worker 手里)释放
    if (d->watcher) {
        d->watcher->disconnect(this);
        d->watcher->deleteLater();
        d->watcher = nullptr;
    }
    if (d->pollTimer) d->pollTimer->stop();
    d->lastProgress = 0;
    d->loading = false;
    d->entries.clear();
    d->archivePath.clear();
    d->fileBytes = 0;
    d->status = ArchiveBrowseStatus::Ok;
}

void ArchiveBrowseSession::open(const QString& archivePath) {
    close();                    // latest-wins:旧任务取消、epoch 隔离
    retryDeferredCleanup();     // 触发点之一
    const quint64 myEpoch = d->epoch;
    d->loading = true;
    d->archivePath = archivePath;
    d->fileBytes = quint64(QFileInfo(archivePath).size());

    auto task = std::make_shared<TaskState>();
    task->epoch = myEpoch;
    d->active = task;
    d->lastProgress = 0;

    const QStringList exts = d->exts;   // 值快照下发 worker(BrowseModel 纪律)

    // 进度经 TaskState.atomic + GUI 50ms 轮询(QFutureWatcher 的进度通道有事件
    // 合并节流,快档会吞中间值乃至终值;轮询读 atomic 线程安全且天然节流)。
    if (!d->pollTimer) {
        d->pollTimer = new QTimer(this);
        d->pollTimer->setInterval(50);
        connect(d->pollTimer, &QTimer::timeout, this, [this]() {
            if (!d->active || !d->loading) return;
            const int n = d->active->progressCount.load(std::memory_order_relaxed);
            if (n > d->lastProgress) {
                d->lastProgress = n;
                emit progress(n);
            }
        });
    }
    d->pollTimer->start();

    d->watcher = new QFutureWatcher<BrowseResult>(this);
    connect(d->watcher, &QFutureWatcher<BrowseResult>::finished, this,
            [this, myEpoch]() {
                if (!d->watcher || myEpoch != d->epoch) return;   // 旧回投丢弃
                const BrowseResult r = d->watcher->future().takeResult();
                d->watcher->deleteLater();
                d->watcher = nullptr;
                if (d->pollTimer) d->pollTimer->stop();
                // 片1 复核中1:先完成全部状态提交、再发信号——progress 直连槽
                // 可 close()/open(B),若提交在 emit 之后,槽返回后旧回调会把
                // 已清的状态复活。终值取自 active(补发轮询没逮到的尾巴)。
                const int n = d->active
                    ? d->active->progressCount.load(std::memory_order_relaxed)
                    : 0;
                d->active.reset();
                d->loading = false;
                d->status = r.status;
                d->entries = r.entries;
                d->installed = r.task;    // 续持目录
                if (n > d->lastProgress) {
                    d->lastProgress = n;
                    emit progress(n);     // 直连槽可重入 close/open……
                }
                if (myEpoch != d->epoch) return;   // ……重入即本结果作废,不发 finished
                emit finished();
            });

    d->watcher->setFuture(QtConcurrent::run([task, exts, archivePath]() {
        BrowseResult out;
        out.epoch = task->epoch;
        out.task = task;

        // 唯一会话目录(统一父根;手动管理以支撑 deferred 登记)。
        const QString dir = QDir(browseRootPath()).absoluteFilePath(
            QUuid::createUuid().toString(QUuid::WithoutBraces));
        if (!QDir().mkpath(dir)) {
            out.status = ArchiveBrowseStatus::IoError;
            return out;
        }
        task->tempDirPath = dir;

        ExtractHooks hooks;
        hooks.shouldCancel = [task]() { return task->cancel.load(); };
        hooks.onEntryReady = [task](const ArchiveEntry&) {
            task->progressCount.fetch_add(1, std::memory_order_relaxed);
        };

        ArchiveExtractor extractor(exts, ArchiveBudget{});
        QVector<ArchiveEntry> raw;
        const ArchiveOpenStatus st =
            extractor.extractAll(archivePath, dir, hooks, raw);
        out.status = ArchiveBrowseStatus(int(st));
        if (st == ArchiveOpenStatus::Ok) {
            ArchiveExtractor::finalizeNaturalOrder(raw);
            out.entries.reserve(raw.size());
            for (const ArchiveEntry& e : raw) {
                ArchiveBrowseEntry b;
                b.id = e.id;
                b.displayPath = normalizedDisplayPath(e.displayPath);
                b.tempFilePath = e.tempFilePath;
                b.suffix = e.suffix;
                b.bytes = e.actualSize;
                b.mtimeSecs = e.mtimeSecs;
                out.entries.append(b);
            }
        }
        return out;
    }));
}

bool ArchiveBrowseSession::isLoading() const { return d->loading; }
ArchiveBrowseStatus ArchiveBrowseSession::status() const { return d->status; }
QString ArchiveBrowseSession::archivePath() const { return d->archivePath; }
quint64 ArchiveBrowseSession::archiveFileBytes() const { return d->fileBytes; }
QVector<ArchiveBrowseEntry> ArchiveBrowseSession::entries() const {
    return d->entries;
}

#else  // !JANUS_HAS_LIBARCHIVE — stub:构建未接 libarchive 时功能整体不可用。

struct ArchiveBrowseSession::Impl {
    QStringList exts;
    QString archivePath;
    quint64 epoch = 0;   // 片1 复核低1:stub 同守 close/latest-wins 语义
};

ArchiveBrowseSession::ArchiveBrowseSession(QStringList imageExtensions)
    : d(std::make_unique<Impl>()) {
    d->exts = std::move(imageExtensions);
}
ArchiveBrowseSession::~ArchiveBrowseSession() = default;

bool ArchiveBrowseSession::isArchivePath(const QString&) { return false; }
QStringList ArchiveBrowseSession::archiveExtensions() { return {}; }

void ArchiveBrowseSession::open(const QString& archivePath) {
    const quint64 myEpoch = ++d->epoch;
    d->archivePath = archivePath;
    QMetaObject::invokeMethod(this, [this, myEpoch]() {
        if (myEpoch == d->epoch) emit finished();
    }, Qt::QueuedConnection);
}
void ArchiveBrowseSession::close() { ++d->epoch; d->archivePath.clear(); }
bool ArchiveBrowseSession::isLoading() const { return false; }
ArchiveBrowseStatus ArchiveBrowseSession::status() const {
    return ArchiveBrowseStatus::IoError;
}
QString ArchiveBrowseSession::archivePath() const { return d->archivePath; }
quint64 ArchiveBrowseSession::archiveFileBytes() const { return 0; }
QVector<ArchiveBrowseEntry> ArchiveBrowseSession::entries() const { return {}; }

#endif  // JANUS_HAS_LIBARCHIVE

}  // namespace janus::core
