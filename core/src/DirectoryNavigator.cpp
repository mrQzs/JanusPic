#include "DirectoryNavigator.h"
#include "CodecFileAdapters.h"
#include "janus/base/PathSemantics.h"
#include "janus/core/IDocumentSession.h"   // topics::kDirectoryScanCompleted
#include "janus/core/IImageSource.h"
#include "janus/plugin/EventBus.h"

#if JANUS_HAS_LIBARCHIVE
#include "ArchiveExtractor.h"
#include "ArchiveSession.h"
#include "ZipCentralDirectory.h"
#endif

#include <QAbstractEventDispatcher>
#include <QCollator>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFileInfoList>
#include <QImage>
#include <QRegularExpression>
#include <QVariantMap>
#include <algorithm>
#include <limits>

namespace janus::core {

#if !JANUS_HAS_LIBARCHIVE
class ArchiveSession {};
struct ArchiveEntry {};
struct ArchiveScanSummary {};
enum class ArchiveOpenStatus { Ok };
#endif

namespace {

bool samePath(const QString& a, const QString& b) {
    return janus::base::PathSemantics::samePath(a, b);
}

}  // namespace

DirectoryNavigator::DirectoryNavigator(IImageSourceRegistry* registry,
                                       janus::plugin::IEventBus* bus)
    : m_registry(registry), m_bus(bus) {
    // 独立单线程池:扫描不与解码抢槽,也不会被解码任务饿死(设计 §2.2)。
    m_scanPool.setMaxThreadCount(1);
}

DirectoryNavigator::~DirectoryNavigator() {
    // 代际哨兵:在飞任务回投时被丢弃;waitForDone 保证 worker 不再触碰 this。
    m_scanGeneration.fetch_add(1, std::memory_order_relaxed);
    m_scanPool.clear();
    m_scanPool.waitForDone();
}

QStringList DirectoryNavigator::extensionFilters() const {
    const QStringList exts = m_registry ? m_registry->supportedExtensions() : QStringList{};
    QStringList filters;
    for (const QString& e : exts) {
        const QString pat = QStringLiteral("*.") + e.toLower();
        if (!filters.contains(pat)) filters << pat;
    }
    return filters;
}

// worker 安全:只碰入参与局部,不读成员(GUI 侧把 filters 拿好值传入)。
QVector<DirectoryNavigator::Entry> DirectoryNavigator::scanDirectory(
    const QString& dirPath, const QStringList& filters) {
    QVector<Entry> out;
    if (filters.isEmpty()) return out;
    const QFileInfoList files =
        QDir(dirPath).entryInfoList(filters, QDir::Files, QDir::NoSort);
    // T9.1:entryInfoList 产出的 QFileInfo stat 已填充——此处取值零额外
    // I/O;排序/过滤自此不再重新 stat。invalid mtime(特殊/网络文件系统)
    // 映射 LLONG_MIN——保持 QDateTime「invalid 小于一切 valid」的原比较
    // 语义(invalid 调 toMSecsSinceEpoch 非有效契约,T9.1 实现门低1)。
    out.reserve(files.size());
    for (const QFileInfo& fi : files) {
        const QDateTime mt = fi.lastModified();
        out.append(Entry{fi.absoluteFilePath(), fi.fileName(),
                         mt.isValid() ? mt.toMSecsSinceEpoch()
                                      : std::numeric_limits<qint64>::min(),
                         fi.size()});
    }
    return out;
}

bool DirectoryNavigator::setCurrent(const QString& seedPath) {
#if JANUS_HAS_LIBARCHIVE
    // F21:已在 archive 模式且 seed 是本会话已抽取的条目(缩略图点击回传的是临时页
    // 路径)→ 定位到该页、**保持 archive 模式**,不退出/不重扫/不销毁会话。否则会
    // 把临时页当普通文件、退出 archive→销毁会话→删临时目录→缩略图全消失+切图报错
    // (手测发现的主 bug)。
    if (m_archiveSession) {
        for (int i = 0; i < m_entries.size(); ++i) {
            if (samePath(m_entries.at(i), seedPath)) { m_index = i; return true; }
        }
    }
    // seed 为压缩包文件 → archive 模式(目录路径零改动,下同)。
    if (QFileInfo(seedPath).isFile() && ArchiveExtractor::looksLikeArchive(seedPath))
        return setCurrentArchive(seedPath);
    m_archiveSession.reset();   // 切到目录/普通文件:退出 archive 模式(释放旧会话引用)
#endif
    const QFileInfo info(seedPath);
    QString dirPath;
    QString targetFile;
    bool seedWasDirectory = false;
    if (info.isDir()) {
        dirPath = info.absoluteFilePath();
        seedWasDirectory = true;
    } else {
        dirPath    = info.absolutePath();
        targetFile = info.absoluteFilePath();
    }
    if (dirPath.isEmpty()) return false;

    m_dirPath = dirPath;
    m_allEntries.clear();
    m_entries.clear();
    m_index = -1;

    // T9.2 同步阶段:仅「存在的受支持图片文件」进单条视图(设计门一审
    // 中4:missing/unsupported seed 不入 entries,空视图受理扫描,完成
    // 事件后 locatePreferred 回退首图——旧语义异步达成)。
    bool seedUsable = false;
    if (!targetFile.isEmpty() && info.exists() && info.isFile()) {
        const QStringList exts =
            m_registry ? m_registry->supportedExtensions() : QStringList{};
        if (exts.contains(info.suffix().toLower())) {
            m_allEntries.append(Entry{targetFile, info.fileName(),
                                      info.lastModified().toMSecsSinceEpoch(),
                                      info.size()});
            applyView(targetFile, 0);   // 过滤语义照常(不匹配则空视图)
            seedUsable = (m_index >= 0);
        }
    }

    startScan(targetFile, seedWasDirectory);
    // 返回「seed 立即可用或扫描已受理」(契约修订,设计 §2.2)。
    return seedUsable || !dirPath.isEmpty();
}

void DirectoryNavigator::startScan(const QString& preferredPath, bool seedWasDirectory) {
    const quint64 gen = m_scanGeneration.fetch_add(1, std::memory_order_relaxed) + 1;
    m_scanning = true;
    m_pendingSeedWasDirectory = seedWasDirectory;
    const QString dirPath = m_dirPath;
    const QStringList filters = extensionFilters();
    if (!m_scanExecutor && (!QCoreApplication::instance() || !QAbstractEventDispatcher::instance())) {
        if (gen != m_scanGeneration.load(std::memory_order_relaxed)) return;
        QVector<Entry> found = scanDirectory(dirPath, filters);
        const bool accessible = !found.isEmpty()
            || [&dirPath]() {
                   const QDir d(dirPath);
                   return d.exists() && d.isReadable();
               }();
        onScanReady(gen, std::move(found), preferredPath, seedWasDirectory, accessible);
        return;
    }
    auto task = [this, gen, dirPath, filters, preferredPath, seedWasDirectory]() {
        // 开跑软取消:代际已推进(新 setCurrent/refresh 排水/析构)则不白扫。
        if (gen != m_scanGeneration.load(std::memory_order_relaxed)) return;
        QVector<Entry> found = scanDirectory(dirPath, filters);
        // 复核修正(低3/确认轮):空结果时补验目录仍在且可读——setCurrent
        // 校验后目录可能被删除/卸载/收权,枚举静默返回空,不可与真空目录
        // 混为一谈。isReadable 在 Windows ACL 下是尽力而为(QFileInfo 契约),
        // 至少覆盖删除/断连/POSIX 权限三类。非空结果目录显然可达,免 stat。
        const bool accessible = !found.isEmpty()
            || [&dirPath]() {
                   const QDir d(dirPath);
                   return d.exists() && d.isReadable();
               }();
        QMetaObject::invokeMethod(
            this,
            [this, gen, found = std::move(found), preferredPath, seedWasDirectory,
             accessible]() mutable {
                onScanReady(gen, std::move(found), preferredPath,
                            seedWasDirectory, accessible);
            },
            Qt::QueuedConnection);
    };
    if (m_scanExecutor)
        m_scanExecutor(std::move(task));
    else
        m_scanPool.start(std::move(task));
}

void DirectoryNavigator::onScanReady(quint64 gen, QVector<Entry> found,
                                     const QString& preferredPath,
                                     bool seedWasDirectory,
                                     bool dirAccessible) {
    // 陈旧扫描(其间有新 setCurrent / refresh 排水 / 析构哨兵):丢弃。
    if (gen != m_scanGeneration.load(std::memory_order_relaxed)) return;
    m_scanning = false;
    m_allEntries = std::move(found);
    // 定位优先级:当前已看路径(seed 单条期用户未动即 seed)> preferred
    // > 首图(目录/非法 seed 的旧语义回归点)。
    const QString keep = !currentPath().isEmpty() ? currentPath() : preferredPath;
    applyView(keep, 0);
    const bool stillThere = !keep.isEmpty() && samePath(currentPath(), keep);
    publishScanCompleted(stillThere, seedWasDirectory, dirAccessible);
}

void DirectoryNavigator::publishScanCompleted(bool currentStillExists,
                                              bool seedWasDirectory,
                                              bool dirAccessible) {
    if (!m_bus) return;
    QVariantMap payload{
        {QStringLiteral("dirPath"), m_dirPath},
        {QStringLiteral("generation"),
         quint64(m_scanGeneration.load(std::memory_order_relaxed))},
        {QStringLiteral("currentStillExists"), currentStillExists},
        {QStringLiteral("seedWasDirectory"), seedWasDirectory},
        {QStringLiteral("dirAccessible"), dirAccessible}};   // 复核修正 低3
#if JANUS_HAS_LIBARCHIVE
    // archive 模式:附带状态供 MainWindow(片3)判是否报错(Encrypted/Corrupt 等)。
    if (m_archiveSession) {
        payload.insert(QStringLiteral("archive"), true);
        payload.insert(QStringLiteral("archiveStatus"),
                       int(m_archiveSession->status()));
        payload.insert(QStringLiteral("archiveDisplayName"),
                       m_archiveSession->displayName());
        // B8-04 错误页细节(读到第几个条目坏的、除图片外还有多少文件 / 文件夹)。
        const ArchiveScanSummary& sum = m_archiveSession->summary();
        payload.insert(QStringLiteral("archiveBrokenAt"), sum.brokenAt);
        payload.insert(QStringLiteral("archiveOtherFiles"), sum.otherFiles);
        payload.insert(QStringLiteral("archiveFolders"), sum.folders);
    }
#endif
    m_bus->publish(topics::kDirectoryScanCompleted, payload);
}

// 七轮确认(S-SETTINGS):清空导航上下文——seed 复验失败且无文档可回时,
// 不留隐藏的父目录上下文(方向键不得意外开图);代际推进令在飞扫描的
// 完成事件在 onScanReady 处按 stale 丢弃,不发布。
void DirectoryNavigator::reset() {
    m_scanGeneration.fetch_add(1, std::memory_order_relaxed);
    m_scanning = false;
#if JANUS_HAS_LIBARCHIVE
    m_archiveSession.reset();
#endif
    m_allEntries.clear();
    m_entries.clear();
    m_index   = -1;
    m_dirPath.clear();
}

// 同步重扫(refresh 专用,v2 收窄:同步语义保留)。
void DirectoryNavigator::rescan(const QString& dirPath) {
    m_dirPath = dirPath;
    m_allEntries = scanDirectory(dirPath, extensionFilters());
    m_entries.clear();
    m_index = -1;
}

void DirectoryNavigator::applyView(const QString& preferredPath, int fallbackIndex) {
    m_entries.clear();
    m_index = -1;

    // T9.1:过滤/排序全程用预取键(Entry.fileName/mtimeMs/size),
    // 零 QFileInfo 构造零 stat——万张 mtime/size 排序从 O(n·log n) 次
    // 文件系统 stat 降为纯内存比较。
    QVector<const Entry*> view;
    view.reserve(m_allEntries.size());

    // F21(片2复审中5):过滤用 filterName(archive 为逻辑基名),空则回退 fileName
    //(目录模式行为不变)。
    const auto filterKey = [](const Entry& e) -> const QString& {
        return e.filterName.isEmpty() ? e.fileName : e.filterName;
    };
    const QString needle = m_nameFilter.trimmed();
    if (needle.isEmpty()) {
        for (const Entry& e : m_allEntries) view.append(&e);
    } else if (m_nameFilterMode == NameFilterMode::Substring) {
        for (const Entry& e : m_allEntries) {
            if (detail::containsIgnoreCase(filterKey(e), needle)) view.append(&e);
        }
    } else {
        // 通配符整名匹配，正则按部分匹配（搜索语义）。编译一次复用于全部条目。
        const QString pattern = (m_nameFilterMode == NameFilterMode::Wildcard)
            ? QRegularExpression::wildcardToRegularExpression(needle)
            : needle;
        const QRegularExpression re(pattern, QRegularExpression::CaseInsensitiveOption);
        // 无效模式（用户输错正则）→ 不匹配任何项，m_entries 保持空，由 UI 提示。
        if (re.isValid()) {
            for (const Entry& e : m_allEntries) {
                if (re.match(filterKey(e)).hasMatch()) view.append(&e);
            }
        }
    }

    const QCollator collator = detail::makeNaturalCollator();
    const auto compareEntry = [this, &collator](const Entry* a, const Entry* b) {
        int cmp = 0;
        if (m_sortMode == QStringLiteral("mtime")) {
            cmp = (a->mtimeMs < b->mtimeMs) ? -1 : (a->mtimeMs > b->mtimeMs) ? 1 : 0;
        } else if (m_sortMode == QStringLiteral("size")) {
            cmp = (a->size < b->size) ? -1 : (a->size > b->size) ? 1 : 0;
        } else if (m_sortMode == QStringLiteral("type")) {
            cmp = collator.compare(QFileInfo(a->fileName).suffix(),
                                   QFileInfo(b->fileName).suffix());
        }
        if (cmp == 0) cmp = collator.compare(a->fileName, b->fileName);
        return m_sortDescending ? cmp > 0 : cmp < 0;
    };
    std::sort(view.begin(), view.end(), compareEntry);

    m_entries.reserve(view.size());
    for (const Entry* e : view) m_entries << e->path;

    locatePreferred(preferredPath, fallbackIndex);
}

void DirectoryNavigator::locatePreferred(const QString& preferredPath, int fallbackIndex) {
    if (m_entries.isEmpty()) { m_index = -1; return; }

    if (!preferredPath.isEmpty()) {
        for (int i = 0; i < m_entries.size(); ++i) {
            if (samePath(m_entries.at(i), preferredPath)) {
                m_index = i;
                return;
            }
        }
    }
    m_index = std::clamp(fallbackIndex, 0, int(m_entries.size()) - 1);
}

QString DirectoryNavigator::currentPath() const {
    if (m_index < 0 || m_index >= int(m_entries.size())) return {};
    return m_entries.at(m_index);
}

QString DirectoryNavigator::next() {
    if (m_entries.isEmpty()) return {};
    m_index = (m_index + 1) % int(m_entries.size());
    return currentPath();
}

QString DirectoryNavigator::previous() {
    if (m_entries.isEmpty()) return {};
    const int n = int(m_entries.size());
    m_index = (m_index - 1 + n) % n;
    return currentPath();
}

QString DirectoryNavigator::first() {
    if (m_entries.isEmpty()) return {};
    m_index = 0;
    return currentPath();
}

QString DirectoryNavigator::last() {
    if (m_entries.isEmpty()) return {};
    m_index = int(m_entries.size()) - 1;
    return currentPath();
}

bool DirectoryNavigator::refresh() {
    const QString oldPath = currentPath();
    const int oldIdx = m_index;

#if JANUS_HAS_LIBARCHIVE
    // archive 内容会话内不变(设计 §3.2):仅重建视图 + 按路径保位,不重抽、不释放
    // 临时目录。作废在飞抽取并同步排水(同目录 refresh 语义)。
    if (m_archiveSession) {
        // 抽取在飞:压缩包内容不变,refresh **不打断抽取**(否则永久取消致空,
        // 片2复审高1)——等 scanCompleted 自然生效。
        if (m_scanning) return !currentPath().isEmpty();
        // 抽取已完成:仅重建视图 + 按路径保位,不重抽、不释放临时目录。
        rebuildEntriesFromArchive();
        applyView(oldPath, oldIdx);
        if (m_entries.isEmpty()) { m_index = -1; return false; }
        return !oldPath.isEmpty() && samePath(currentPath(), oldPath);
    }
#endif

    if (m_dirPath.isEmpty()) return false;
    rescan(m_dirPath);
    applyView(oldPath, oldIdx);

    // T9.2(设计门二审中1):同步 refresh 达成最新真值——作废在飞扫描
    // (代际推进,回投丢弃)并**同步发布同一完成事件**排水:pending 多图
    // 动作/邻居预读等着的 scanCompleted 否则永不到来。
    if (m_scanning) {
        m_scanGeneration.fetch_add(1, std::memory_order_relaxed);
        m_scanning = false;
        const bool stillThere =
            !oldPath.isEmpty() && samePath(currentPath(), oldPath);
        // 同步 refresh 刚 rescan 过本目录:空结果补验存在+可读(低3 同口径)。
        publishScanCompleted(stillThere, m_pendingSeedWasDirectory,
                             !m_allEntries.isEmpty()
                                 || (QDir(m_dirPath).exists()
                                     && QDir(m_dirPath).isReadable()));
    }

    if (m_entries.isEmpty()) { m_index = -1; return false; }
    return !oldPath.isEmpty() && samePath(currentPath(), oldPath);
}

void DirectoryNavigator::setSortMode(const QString& mode, bool descending) {
    const QString normalized =
        (mode == QStringLiteral("mtime") || mode == QStringLiteral("size")
         || mode == QStringLiteral("type"))
            ? mode : QStringLiteral("name");
    if (m_sortMode == normalized && m_sortDescending == descending) return;

    const QString oldPath = currentPath();
    m_sortMode = normalized;
    m_sortDescending = descending;
    applyView(oldPath, 0);
}

void DirectoryNavigator::setNameFilter(const QString& text) {
    // 单参版固定为子串模式，保持既有插件/调用方行为不变。
    setNameFilter(text, NameFilterMode::Substring);
}

void DirectoryNavigator::setNameFilter(const QString& text, NameFilterMode mode) {
    const QString normalized = text.trimmed();
    if (m_nameFilter == normalized && m_nameFilterMode == mode) return;

    const QString oldPath = currentPath();
    m_nameFilter = normalized;
    m_nameFilterMode = mode;
    applyView(oldPath, 0);
}

#if JANUS_HAS_LIBARCHIVE
// -------- F21 archive 分支(全 #if 门控;复用 m_scanPool/代际/executor/事件)--------
bool DirectoryNavigator::setCurrentArchive(const QString& archivePath) {
    auto session = std::make_shared<ArchiveSession>(archivePath);
    m_allEntries.clear();
    m_entries.clear();
    m_index = -1;
    if (!session->isValid()) {           // 临时目录建不出 → 不进 archive 模式
        // 作废任何在飞扫描(否则旧目录/archive 回投可能回灌或永停 scanning,
        // 片2复审中3),收敛状态。
        m_scanGeneration.fetch_add(1, std::memory_order_relaxed);
        m_scanning = false;
        m_archiveSession.reset();
        m_dirPath.clear();
        return false;
    }
    m_archiveSession = std::move(session);
    m_dirPath = m_archiveSession->tempDirPath();
    startArchiveScan();
    return true;                         // 受理(异步抽取,完成经 scanCompleted 生效)
}

void DirectoryNavigator::startArchiveScan() {
    const quint64 gen = m_scanGeneration.fetch_add(1, std::memory_order_relaxed) + 1;
    m_scanning = true;
    m_pendingSeedWasDirectory = false;
    auto session = m_archiveSession;     // 捕获 shared_ptr 令会话在 worker 存活
    const QStringList imageExts =
        m_registry ? m_registry->supportedExtensions() : QStringList{};
    if (!m_scanExecutor && (!QCoreApplication::instance() || !QAbstractEventDispatcher::instance())) {
        if (gen != m_scanGeneration.load(std::memory_order_relaxed)) return;
        ArchiveExtractor ex(imageExts, {});
        ExtractHooks hooks;
        hooks.shouldCancel = [this, gen]() {
            return gen != m_scanGeneration.load(std::memory_order_relaxed);
        };
        QVector<ArchiveEntry> entries;
        const ArchiveOpenStatus st =
            ex.extractAll(session->archivePath(), session->tempDirPath(), hooks, entries);
        if (st == ArchiveOpenStatus::Ok) ArchiveExtractor::finalizeNaturalOrder(entries);
        const ArchiveScanSummary summary = ex.lastSummary();
        onArchiveScanReady(gen, session, summary, std::move(entries), st);
        return;
    }
    auto task = [this, gen, session, imageExts]() {
        // 开跑软取消:代际已进(新 setCurrent/refresh/析构)则不白抽。
        if (gen != m_scanGeneration.load(std::memory_order_relaxed)) return;

        // F-B6: Zero-disk EOCD fast path — decode natural Page 0 from mmap in < 5 ms
        // and publish kArchiveFirstPageReady immediately before full 300-page extraction.
        if (m_bus) {
            const QString ext = QFileInfo(session->archivePath()).suffix().toLower();
            if (ext == QLatin1String("cbz") || ext == QLatin1String("zip")) {
                QStringList lowerExts;
                lowerExts.reserve(imageExts.size());
                for (const QString& e : imageExts) lowerExts.append(e.toLower());
                QByteArray firstBytes;
                QString firstDisplayPath;
                int totalImages = 0;
                if (ZipCentralDirectory::extractSinglePageBytes(
                        session->archivePath(), lowerExts, 0, firstBytes,
                        &firstDisplayPath, &totalImages) == ArchiveOpenStatus::Ok
                    && !firstBytes.isEmpty()
                    && gen == m_scanGeneration.load(std::memory_order_relaxed)) {
                    QImage firstImg = QImage::fromData(firstBytes);
                    if (!firstImg.isNull()) {
                        QMetaObject::invokeMethod(
                            this,
                            [this, gen, session, firstImg = std::move(firstImg),
                             firstDisplayPath = std::move(firstDisplayPath), totalImages]() {
                                if (gen != m_scanGeneration.load(std::memory_order_relaxed)) return;
                                if (session != m_archiveSession || !m_scanning || !m_bus) return;
                                QVariantMap payload;
                                payload.insert(QStringLiteral("archivePath"), session->archivePath());
                                payload.insert(QStringLiteral("archiveDisplayName"), session->displayName());
                                payload.insert(QStringLiteral("displayPath"), firstDisplayPath);
                                payload.insert(QStringLiteral("totalImages"), totalImages);
                                payload.insert(QStringLiteral("image"), QVariant::fromValue(firstImg));
                                m_bus->publish(QString::fromUtf8(topics::kArchiveFirstPageReady), payload);
                            },
                            Qt::QueuedConnection);
                    }
                }
            }
        }

        ArchiveExtractor ex(imageExts, {});
        ExtractHooks hooks;
        hooks.shouldCancel = [this, gen]() {
            return gen != m_scanGeneration.load(std::memory_order_relaxed);
        };
        QVector<ArchiveEntry> entries;
        const ArchiveOpenStatus st =
            ex.extractAll(session->archivePath(), session->tempDirPath(), hooks, entries);
        if (st == ArchiveOpenStatus::Ok) ArchiveExtractor::finalizeNaturalOrder(entries);
        const ArchiveScanSummary summary = ex.lastSummary();
        QMetaObject::invokeMethod(
            this,
            [this, gen, session, summary, entries = std::move(entries), st]() mutable {
                onArchiveScanReady(gen, session, summary, std::move(entries), st);
            },
            Qt::QueuedConnection);
    };
    if (m_scanExecutor) m_scanExecutor(std::move(task));
    else                m_scanPool.start(std::move(task));
}

void DirectoryNavigator::onArchiveScanReady(quint64 gen,
                                            std::shared_ptr<ArchiveSession> session,
                                            ArchiveScanSummary summary,
                                            QVector<ArchiveEntry> entries,
                                            ArchiveOpenStatus status) {
    // 陈旧(其间新 setCurrent/refresh 排水/析构)或会话已切换 → 丢弃。
    if (gen != m_scanGeneration.load(std::memory_order_relaxed)) return;
    if (session != m_archiveSession) return;
    m_scanning = false;
    session->setEntries(std::move(entries));
    session->setStatus(status);
    session->setSummary(summary);
    rebuildEntriesFromArchive();
    // archive 无 seed 文件:保持已看路径(用户在扫描窗口不会动),否则回退首图。
    const QString keep = currentPath();
    applyView(keep, 0);
    // archive 通道:可达性由 archiveStatus 表达,此处恒 true(消费端不分流)。
    publishScanCompleted(!m_entries.isEmpty(), /*seedWasDirectory=*/false,
                         /*dirAccessible=*/true);
}

void DirectoryNavigator::rebuildEntriesFromArchive() {
    m_allEntries.clear();
    if (!m_archiveSession) return;
    const QVector<ArchiveEntry>& es = m_archiveSession->entries();
    m_allEntries.reserve(es.size());
    for (const ArchiveEntry& e : es) {
        // 排序键取逻辑元数据(设计 §3.2):fileName = 临时基名(<id>_<安全基名>,
        // 名序=自然序);size = 声明大小;mtime = 0(mtime 排序回退自然名序,
        // 不用临时写入时间)。path = 真实临时文件,下游解码零改动。filterName =
        // 逻辑显示基名(片2复审中5:通配/正则整名匹配用之,非临时名)。
        Entry ne{e.tempFilePath, QFileInfo(e.tempFilePath).fileName(), 0,
                 qint64(e.declaredSize)};
        ne.filterName = QFileInfo(e.displayPath).fileName();
        m_allEntries.append(ne);
    }
}

// F21 浏览器片1:id+displayPath 双凭原子定位(设计 §3.2)。不得走「取路径再
// setCurrent」——setCurrent 在过滤后投影认领,目标被过滤排除时会释放会话按
// 普通图处理(设计二审高1)。
bool DirectoryNavigator::setCurrentArchiveEntry(int id,
                                                const QString& expectedDisplayPath) {
    if (!m_archiveSession || m_scanning) return false;
    const QVector<ArchiveEntry>& es = m_archiveSession->entries();
    const ArchiveEntry* hit = nullptr;
    for (const ArchiveEntry& e : es)
        if (e.id == id) { hit = &e; break; }
    if (!hit || hit->tempFilePath.isEmpty()) return false;
    if (!expectedDisplayPath.isEmpty()) {
        // 两侧归一化比较(§3.5:工作台侧已归一,本侧存引擎原样值)。
        QString a = hit->displayPath;
        QString b = expectedDisplayPath;
        a.replace(QLatin1Char('\\'), QLatin1Char('/'));
        b.replace(QLatin1Char('\\'), QLatin1Char('/'));
        if (a != b) return false;
    }
    for (int i = 0; i < m_entries.size(); ++i)
        if (samePath(m_entries.at(i), hit->tempFilePath)) { m_index = i; return true; }
    // 目标被名称过滤排除:清过滤重建视图(用户显式跳转意图优先,契约见接口注释)。
    m_nameFilter.clear();
    m_nameFilterMode = NameFilterMode::Substring;
    applyView(hit->tempFilePath, 0);
    for (int i = 0; i < m_entries.size(); ++i)
        if (samePath(m_entries.at(i), hit->tempFilePath)) { m_index = i; return true; }
    return false;   // 兜底(重建后仍不可达=会话态异常)
}

bool DirectoryNavigator::isArchiveContext() const { return m_archiveSession != nullptr; }
QString DirectoryNavigator::archiveDisplayName() const {
    return m_archiveSession ? m_archiveSession->displayName() : QString();
}
std::shared_ptr<void> DirectoryNavigator::archiveSessionHandle() const { return m_archiveSession; }
#else
bool DirectoryNavigator::isArchiveContext() const { return false; }
QString DirectoryNavigator::archiveDisplayName() const { return {}; }
std::shared_ptr<void> DirectoryNavigator::archiveSessionHandle() const { return {}; }
bool DirectoryNavigator::setCurrentArchiveEntry(int, const QString&) { return false; }
bool DirectoryNavigator::setCurrentArchive(const QString&) { return false; }
void DirectoryNavigator::startArchiveScan() {}
void DirectoryNavigator::onArchiveScanReady(quint64, std::shared_ptr<ArchiveSession>,
                                            ArchiveScanSummary, QVector<ArchiveEntry>,
                                            ArchiveOpenStatus) {}
void DirectoryNavigator::rebuildEntriesFromArchive() {}
#endif  // JANUS_HAS_LIBARCHIVE

}  // namespace janus::core
