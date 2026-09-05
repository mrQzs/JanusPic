#include "DocumentSession.h"

#include <algorithm>

#include "janus/base/Logger.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/DecodePolicy.h"
#include "janus/core/Precision.h"
#include "janus/plugin/EventBus.h"

#include <QColorSpace>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QVariantMap>

namespace {
// R1/T4.3:文件戳(mtime/size)。worker 线程安全(QFileInfo 无共享态)。
struct FileStamp {
    qint64 mtimeMs = -1;
    qint64 size    = -1;
    bool operator==(const FileStamp& o) const { return mtimeMs == o.mtimeMs && size == o.size; }
};
FileStamp statStamp(const QString& path) {
    const QFileInfo fi(path);
    if (!fi.exists()) return {};
    return {fi.lastModified().toMSecsSinceEpoch(), fi.size()};
}
}  // namespace

namespace janus::core {

namespace { constexpr auto kLogCat = "janus.core.document"; }

DocumentSession::DocumentSession(IImageSourceRegistry*     registry,
                                 janus::plugin::IEventBus* bus,
                                 janus::base::ILogger*     logger,
                                 bool                      precisionPipeline)
    : m_registry(registry), m_bus(bus), m_logger(logger),
      m_precisionPipeline(precisionPipeline) {
    m_pool.setMaxThreadCount(2);   // 当前图 + 预读
}

DocumentSession::~DocumentSession() {
    m_pool.clear();
    m_pool.waitForDone();
}

DocumentSession::DecodeResult DocumentSession::decode(const QString& path,
                                                      int page, bool forceFull) const {
    DecodeResult r;
    if (!m_registry) return r;
    // 审查 H4 片3:解码在 worker 线程(QThreadPool)执行,**可抛**的 stream 操作
    // (registry->open、readFrame/readFrameScaled、QImage 颜色转换)抛异常穿透即
    // std::terminate。包异常边界→置 error 空帧,走既有「发起即必完成」通道(worker
    // 恒经 onFrameReady 投递 r;sync decodeCurrentFullSync 判 r.image.isNull() 空返)。
    // 注:size()/frameCount() 声明 noexcept——插件从中抛异常在其函数内即 terminate
    // (C++ noexcept 语义),本边界无法也不应捕获;属元数据访问器契约(复审 P3-1)。
    try {
    janus::base::HeavyWorkPermit permit;
    auto stream = m_registry->open(path);
    if (!stream) return r;
    // T8.1:页数顺手取(零额外 I/O);钳 ≥1 防实现报 0。
    r.pageCount = std::max(1, stream->frameCount());

    // R1/T2.3:读头→决策→按需降采样。hint 空/forceFull → 全尺寸(向后
    // 兼容+ensure-full 通道);读头无尺寸(个别格式)→ FullSize 直解。
    const QSize full = stream->size();
    r.fullSize = full;
    const QSize hint = forceFull
        ? QSize{}
        : QSize{m_hintW.load(std::memory_order_relaxed),
                m_hintH.load(std::memory_order_relaxed)};
    const DecodeDecision d = chooseTarget(full, hint);
    if (d.action == DecodeDecision::Reject) {
        r.error = QStringLiteral("image too large");
        return r;
    }
    QImage img = (d.action == DecodeDecision::Scaled)
        ? stream->readFrameScaled(page, d.target)
        : stream->readFrame(page);
    r.downscaled = (d.action == DecodeDecision::Scaled) && !img.isNull();
    if (r.fullSize.isEmpty()) r.fullSize = img.size();
    // 16d 逃生舱(设计 D2):edit/precisionPipeline=false 时全链降 8——
    // 高位深帧在会话出口即钳回现状路径。构造时一次读定(A6 先例:
    // IConfigStore 跨解码线程读不安全),重启生效;m_precisionPipeline
    // 构造后只读,worker 线程访问安全。
    if (!m_precisionPipeline && isDeepColor(img))
        img = img.convertToFormat(QImage::Format_ARGB32);
    // T7:色彩归一(设计四审过门)——RGB 系帧的有效非 sRGB profile 统一
    // 转 sRGB。不变量:目标 RGB 帧归一后 colorSpace==sRGB;无 profile 帧
    // 按 sRGB 语义消费(元数据可为空,不硬打标)。灰度按**格式白名单**
    // 跳过(QImage::isGrayscale() 遍历像素,昂贵且语义不同;灰度 profile
    // 主要是 gamma 差异,非目标);32F 科研帧不带 colorSpace(FloatNormalize
    // 值域拉伸无色彩管理语义)。转换未达成(Qt 对该 profile/格式组合
    // no-op/部分变更)则恢复原帧并日志——禁止「标记 sRGB 像素半变换」的
    // 假承诺。RGBA64 系保位深(A1 语义零触碰)。工作真值 = sRGB 为产品
    // 定案:广色域→sRGB 单向归一,导出四空间是输出标定(设计 T7 §1)。
    if (!img.isNull()) {
        const QImage::Format fmt = img.format();
        const bool grayish = fmt == QImage::Format_Grayscale8 ||
                             fmt == QImage::Format_Grayscale16 ||
                             fmt == QImage::Format_Alpha8 ||
                             fmt == QImage::Format_Mono ||
                             fmt == QImage::Format_MonoLSB;
        const QColorSpace srgb(QColorSpace::SRgb);
        const QColorSpace cs = img.colorSpace();
        if (!grayish && cs.isValid() && cs != srgb) {
            const QImage original = img;   // 隐式共享,快照零拷贝
            img.convertToColorSpace(srgb);
            if (img.colorSpace() != srgb) {
                img = original;
                if (m_logger)
                    m_logger->warn(kLogCat,
                                   QStringLiteral("ICC normalize no-op: %1").arg(path));
            }
        }
    }
    r.image = img;
    } catch (const std::exception& ex) {
        // 复审片3(中 P3-3):错误串构造(.arg/fromUtf8)会分配、可再抛(尤其 OOM/巨图
        // ——恰是最需隔离处);再抛不落兄弟 catch 而穿透 worker→terminate。故内层 try
        // + 静态回退(QStringLiteral 赋值 O(1) 共享静态数据,不分配、不抛)。
        r.image = QImage();
        try {
            r.error = QStringLiteral("decode threw: %1").arg(QString::fromUtf8(ex.what()));
        } catch (...) {
            r.error = QStringLiteral("decode threw");
        }
    } catch (...) {
        r.image = QImage();
        r.error = QStringLiteral("decode threw unknown exception");
    }
    return r;
}

void DocumentSession::requestDecode(const QString& path, int page, DecodeClass cls,
                                    bool forceFull) {
    if (path.isEmpty()) return;
    // 在飞去重:Prefetch 在飞时 Current 到达沿用共享解码(结果回投走当前
    // 路径分支正常发 opened,实测无双解码);运行中任务无法升优先级,队列
    // 短(≤reach+1)可接受——设计 R1 §4 取舍。T8.1:key 带页。
    const QString key = frameKey(path, page);
    if ((!forceFull && m_cache.contains(key)) || m_inFlight.contains(key)) return;
    // R1/T4.1 复核(中):预读同样尊重负缓存——好/坏混排目录中邻居预读
    // 不反复重走已知坏文件的解码链(静默跳过,不发事件;Current 类由
    // open() 负责同步发 error,不会走到这里)。负缓存按 path(页 0 打开
    // 失败=文件级坏;Prefetch 恒页 0)。
    if (cls == DecodeClass::Prefetch) {
        if (const auto it = m_failCache.constFind(path);
            it != m_failCache.constEnd() && !it->ttl.hasExpired() &&
            it->gen == m_generation.value(path, 0))
            return;
    }
    const quint64 navGen = m_navGeneration.load(std::memory_order_relaxed);
    m_inFlight.insert(key, {cls, navGen, forceFull});
    const QString p = path;
    const int gen = m_generation.value(path, 0);
    m_pool.start([this, p, page, gen, navGen, cls, forceFull]() {
        // R1/T3.2 软取消:仅 Current 检查导航代际——开跑时用户已切走则整体
        // 放弃(不白跑解码);in-flight 是 GUI 线程数据,经回投清理。
        if (cls == DecodeClass::Current &&
            navGen != m_navGeneration.load(std::memory_order_relaxed)) {
            m_stats.skipped.fetch_add(1, std::memory_order_relaxed);
            QMetaObject::invokeMethod(this,
                [this, p, page, navGen]() { onFrameSkipped(p, page, navGen); },
                Qt::QueuedConnection);
            return;
        }
        m_stats.decodeStarted.fetch_add(1, std::memory_order_relaxed);
        QElapsedTimer timer;
        timer.start();
        // R1/T4.3:stamp 双取——解码前后各取一次,期间文件被改写则结果
        // 整体丢弃(旧字节配新戳会让后台复核误判新鲜,Codex 设计门中级项)。
        const FileStamp before = statStamp(p);
        DecodeResult r = decode(p, page, forceFull);
        r.forcedFull = forceFull;
        const FileStamp after = statStamp(p);
        if (!r.image.isNull() && !(before == after)) {
            r.image = QImage();
            r.fileChanged = true;
        }
        r.mtimeMs = after.mtimeMs;
        r.fileSize = after.size;
        const qint64 ms = timer.elapsed();
        m_stats.decodeFinished.fetch_add(1, std::memory_order_relaxed);
        m_stats.decodeMsLast.store(ms, std::memory_order_relaxed);
        // CAS 循环:并发 worker 下 max 不丢更新。
        qint64 prevMax = m_stats.decodeMsMax.load(std::memory_order_relaxed);
        while (ms > prevMax &&
               !m_stats.decodeMsMax.compare_exchange_weak(prevMax, ms, std::memory_order_relaxed)) {}
        QMetaObject::invokeMethod(
            this, [this, p, page, gen, navGen, r]() { onFrameReady(p, page, gen, navGen, r); },
            Qt::QueuedConnection);
    }, cls == DecodeClass::Current ? 1 : 0);   // Current 插队(QThreadPool priority)
}

// R1/T4.3(Codex 复核高级项收敛):文件戳不符只**作废缓存**,不自动重开
// ——重开走完整导航路径(loading→动作禁用→撤销清空→150ms 清画布→opened
// 重置基态),后台复核触发它会异步打断正在编辑的用户并覆盖编辑帧。
// 保守语义:缓存不脏即达兜底目标;当前显示不受打扰,用户下次导航/重开
// 或 watcher(可用时)自然拿到新帧。「脏态感知的静默刷新」需跨层编辑态
// 查询,记设计遗留(§5)。
void DocumentSession::onStampVerified(const QString& path, bool stale) {
    m_verifyInFlight.remove(path);
    if (stale) invalidate(path);
}

// R1/T4.3 共享复核入口:每路径同时只一个,**发起即必完成**——T8.1 复核
// 修正(实现门中1)取消原 worker 的 navGen 早退守卫:翻页/导航都会自增
// 代际,守卫使「open-hit 发起的文件级复核」被随后的翻页杀死,且补发会
// 被 verifyInFlight 去重挡住(在飞标记未清),外部改写后连续 hit 可永久
// 展示旧缓存。守卫的原收益(切走后省一次 stat/防无谓 invalidate)本就
// 微弱:单 stat 轻量、每路径去重已防堆积、对已切走文件 invalidate 只清
// 缓存(下次 open 更新鲜),无害。
void DocumentSession::scheduleStampVerify(const QString& path,
                                          qint64 mtimeMs, qint64 fileSize) {
    if (mtimeMs < 0 || m_verifyInFlight.contains(path)) return;
    m_verifyInFlight.insert(path);
    const QString p = path;
    m_pool.start([this, p, mtimeMs, fileSize]() {
        const FileStamp now = statStamp(p);
        const bool stale = !(now == FileStamp{mtimeMs, fileSize});
        QMetaObject::invokeMethod(
            this, [this, p, stale]() { onStampVerified(p, stale); },
            Qt::QueuedConnection);
    }, 0);   // Prefetch 级低优先
}

// R1/T3.2:软取消回投——按 navGen 匹配才清飞行标记(Codex 复核中级项:
// 无条件 remove 会误删「invalidate 后同路径重开」的新一代条目并重复补提,
// 造成双解码双 opened);匹配后若该路径恰是当前图(skip 在途时用户切回,
// 同路径新 open 已被去重拒绝),立即补提 Current,堵死「无人解码」死等。
// T8.1:key 带页;补提条件 = 该页仍是 pending 目标(翻页连发时旧页 skip
// 不补,新目标自有任务/命中)。
void DocumentSession::onFrameSkipped(const QString& path, int page, quint64 navGen) {
    const QString key = frameKey(path, page);
    const auto it = m_inFlight.constFind(key);
    if (it == m_inFlight.constEnd() || it->navGen != navGen) return;   // 陈旧回投:丢弃
    const bool wasForceFull = it->forceFull;
    m_inFlight.erase(it);
    if (path != m_currentPath) return;
    if (page == m_pendingPage && !m_cache.contains(key)) {
        requestDecode(path, page, DecodeClass::Current);
    } else if (wasForceFull && page == m_currentPage && currentIsDownscaled()) {
        // R1 终审(低):排队中的放大回清晰被导航代际吞(缓存有降采样帧,
        // 上面分支不补)——按原意图重提 full-res,清晰化不必等下次 zoom。
        requestDecode(path, page, DecodeClass::Current, /*forceFull=*/true);
    }
}

void DocumentSession::onFrameReady(const QString& path, int page, int generation,
                                   quint64 navGen, const DecodeResult& r) {
    // T8.1 发布口径:path==current 且 page==m_pendingPage 且 gen 匹配才发布,
    // 否则只入缓存——同文件异页 path 相同,仅 path 校验会让晚到旧页覆盖终态
    // (设计门一审高1)。**有意不校验 navGen**(设计 v2 原文提议,实现推演
    // 证伪):①prefetch 在飞时 open 共享解码(R1 §4 既有取舍),预读任务
    // 捕获的是 open 前的旧代,校验则吞结果死等 loading;②连发同页时旧任务
    // 若已越过开跑软取消,其结果与新任务同 gen 同像素,发布等价且 pending
    // 单次复位保证不双发——校验反而制造「吞正确结果+in-flight 已清→无人
    // 在解」死等。navGen 的职责止于 worker 开跑软取消与 skip 回投匹配。
    Q_UNUSED(navGen);
    const QImage& img = r.image;
    // 文件在解码期间被 invalidate（重写）：本结果是旧字节解出的陈旧帧，
    // 整体丢弃，且不得清掉新一代飞行标记。
    if (generation != m_generation.value(path, 0)) {
        m_stats.staleDropped.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    m_inFlight.remove(frameKey(path, page));
    if (!img.isNull()) {
        m_cache.put(frameKey(path, page),
                    FrameEntry{img, r.mtimeMs, r.fileSize, r.fullSize, r.downscaled,
                               r.pageCount});
    } else if (r.forcedFull) {
        // R1 复核(高):放大回清晰失败=维持降采样现状,不入负缓存(降采样
        // 可解≠文件坏,登记会让 30s 内普通 open 直接报错)、不发 error
        // (error 会清画布,把「能看」变错误态)。仅日志。
        if (m_logger)
            m_logger->warn(kLogCat,
                           QStringLiteral("full-res redecode failed, keep downscaled: %1").arg(path));
        return;
    } else if (!r.fileChanged && page == 0) {
        // R1/T4.1:失败登记(预读失败同样登记——翻到坏图时同步报错不重解)。
        // 复核(低):登记时机会性清过期项 + 容量上限 256——扫大量唯一坏
        // 文件不无界驻留;满则不插(退化为重解,由 TTL 自然腾位)。
        // R1/T4.3:解码期间文件被改写(fileChanged)不登记——文件并非坏,
        // watcher/重开即可解。
        // T8.1:仅页 0 失败登记——页级失败(页 3 损坏)不代表文件坏,登记
        // 会让 TTL 内整个文件拒读(设计 §2.2);页级失败走 error 事件即可。
        for (auto it = m_failCache.begin(); it != m_failCache.end();)
            it = it->ttl.hasExpired() ? m_failCache.erase(it) : std::next(it);
        if (m_failCache.size() < 256)
            m_failCache.insert(path, {generation, QDeadlineTimer(m_failTtlMs)});
    }

    if (path != m_currentPath) return;   // 预读 / 陈旧结果：静默
    // T8.1 发布资格:①pending 目标页(open/翻页);②无 pending 时当前页的
    // forceFull 成功刷新(requestFullResolution 清晰化——页前行为即发布,
    // 无此分支则 full 结果只入缓存,currentImage 停降采样,zoomSharpen 断链)。
    const bool pendingMatch = (page == m_pendingPage);
    const bool fullRefresh  = (m_pendingPage < 0 && m_currentDownscaled && page == m_currentPage &&
                               r.forcedFull && !img.isNull());
    if (!pendingMatch && !fullRefresh) return;   // 晚到旧页/预读同页:只入缓存

    ++m_stateRevision;

    if (img.isNull()) {
        const QString message = !r.error.isEmpty() ? r.error
                              : r.fileChanged      ? QStringLiteral("file changed during decode")
                                                   : QStringLiteral("decode failed");
        if (m_logger)
            m_logger->warn(kLogCat, QStringLiteral("decode failed: %1 (%2)").arg(path, message));
        // T8.1:页级失败(page>0)停留旧页——pending 复位,现态不动,error
        // 带 page 供 UI 走轻量分支(仅提示不清画布,设计 §2.4)。
        m_pendingPage = -1;
        QVariantMap payload{{QStringLiteral("path"), path},
                            {QStringLiteral("message"), message}};
        if (page > 0) payload.insert(QStringLiteral("page"), page);
        publishState(topics::kDocumentError, payload);
        return;
    }
    m_currentImage = img;
    m_currentDownscaled = r.downscaled;   // R1 复核(高):真值不依赖缓存条目
    m_currentPage = page;                 // T8.1:成功才提交(设计 §2.1)
    m_pageCount   = r.pageCount;
    m_pendingPage = -1;
    if (m_logger) m_logger->info(kLogCat, QStringLiteral("opened %1").arg(path));
    if (m_bus)
        publishState(topics::kDocumentOpened,
                       {{QStringLiteral("path"), path},
                        {QStringLiteral("page"), page},
                        {QStringLiteral("pageCount"), m_pageCount}});
}

bool DocumentSession::open(const QString& filePath) {
    if (filePath.isEmpty() || !m_registry) return false;
    ++m_stateRevision;
    // R1/T3.2:每次用户导航推进代际——排队/在跑的旧 Current 任务开跑即放弃。
    m_navGeneration.fetch_add(1, std::memory_order_relaxed);
    m_currentPath = filePath;
    // T8.1:新文档页态复位(页语义随文档,不跨文件)。
    m_currentPage = 0;
    m_pageCount   = 1;
    m_pendingPage = -1;

    if (const FrameEntry cached = m_cache.entry(filePath); !cached.image.isNull()) {
        m_stats.cacheHit.fetch_add(1, std::memory_order_relaxed);
        m_currentImage = cached.image;
        m_currentDownscaled = cached.downscaled;
        // T8.1:命中不经 worker,页数从条目恢复(设计门二审高2:否则
        // prefetch→open/重开后多页翻页 UI 恒禁用)。
        m_pageCount = std::max(1, cached.pageCount);
        if (m_bus)
            publishState(topics::kDocumentOpened,
                           {{QStringLiteral("path"), filePath},
                            {QStringLiteral("page"), 0},
                            {QStringLiteral("pageCount"), m_pageCount}});
        // R1/T4.3:命中立即显示(快路径零 stat),随后低优先后台复核文件戳
        // ——外部改写且 watcher 未覆盖(网络盘)时自动换新帧。
        scheduleStampVerify(filePath, cached.mtimeMs, cached.fileSize);
        return true;
    }

    // R1/T4.1:负缓存命中——TTL 内且文件代际一致的已知坏文件,同步报错
    // 不再触发解码(payload 带 cached=true 供测试/诊断区分);过期/失效
    // 条目顺手清除,走正常解码重试。
    if (const auto it = m_failCache.constFind(filePath); it != m_failCache.constEnd()) {
        if (!it->ttl.hasExpired() && it->gen == m_generation.value(filePath, 0)) {
            m_currentImage = QImage();
            if (m_bus)
                publishState(topics::kDocumentError,
                               {{QStringLiteral("path"), filePath},
                                {QStringLiteral("message"), QStringLiteral("decode failed")},
                                {QStringLiteral("cached"), true}});
            return true;
        }
        m_failCache.erase(it);
    }

    m_stats.cacheMiss.fetch_add(1, std::memory_order_relaxed);
    m_currentImage = QImage();
    m_currentDownscaled = false;
    m_pendingPage = 0;   // T8.1:开图=等页 0(回投发布口径统一走 pending 匹配)
    publishState(topics::kDocumentLoading, {{QStringLiteral("path"), filePath}});
    requestDecode(filePath, 0, DecodeClass::Current);
    return true;
}

// T8.1:翻页——契约见 IDocumentSession.h(钳制/成功才提交/pending 期
// no-op 规则/页失败停旧页,设计 T8 §2.1 四审过门)。
void DocumentSession::setCurrentPage(int page) {
    if (m_currentPath.isEmpty()) return;
    const int pc = std::max(1, m_pageCount);
    page = std::clamp(page, 0, pc - 1);
    const bool hasPending = (m_pendingPage >= 0);
    // 唯一合法 no-op:无 pending 且目标==已提交页。存在 pending 时任何调用
    // (含翻回已提交页)都是新导航——否则 `if(page==current) return` 会让
    // 连发回退不推进代际,晚到旧页照常发布(设计门二审中1)。
    if (!hasPending && page == m_currentPage) return;
    ++m_stateRevision;
    m_navGeneration.fetch_add(1, std::memory_order_relaxed);

    const QString key = frameKey(m_currentPath, page);
    if (const FrameEntry cached = m_cache.entry(key); !cached.image.isNull()) {
        m_stats.cacheHit.fetch_add(1, std::memory_order_relaxed);
        m_currentImage      = cached.image;
        m_currentDownscaled = cached.downscaled;
        m_currentPage       = page;
        if (cached.pageCount > 0) m_pageCount = cached.pageCount;
        m_pendingPage = -1;   // 同步完成,顺带取消在飞翻页的发布资格
        if (m_bus)
            publishState(topics::kDocumentOpened,
                           {{QStringLiteral("path"), m_currentPath},
                            {QStringLiteral("page"), page},
                            {QStringLiteral("pageCount"), m_pageCount}});
        // 复核修正(实现门中1):翻页自增 navGen 会让 open 发起的 verifier
        // 在 worker 守卫处提前弃——此处必须补发文件级复核,否则外部改写
        // 后连续 hit 翻页可永久展示旧缓存(原「翻页不复核」取简作废)。
        scheduleStampVerify(m_currentPath, cached.mtimeMs, cached.fileSize);
        return;
    }

    m_stats.cacheMiss.fetch_add(1, std::memory_order_relaxed);
    m_pendingPage = page;
    // page-aware loading:UI 走轻量分支(不清旧画面仅禁危险动作,设计 §2.4);
    // 现态(currentImage/currentPage)保持旧页——成功才提交。
    if (m_bus)
        publishState(topics::kDocumentLoading,
                       {{QStringLiteral("path"), m_currentPath},
                        {QStringLiteral("page"), page}});
    requestDecode(m_currentPath, page, DecodeClass::Current);
}

void DocumentSession::invalidate(const QString& filePath) {
    if (filePath.isEmpty()) return;
    ++m_generation[filePath];        // 飞行中的旧解码按代丢弃
    // T8.1:在飞标记清全页(key 带页;\n 前缀匹配与 FrameCache 同规)。
    const QString pagePrefix = filePath + QLatin1String("\n#page:");
    for (auto it = m_inFlight.begin(); it != m_inFlight.end();) {
        if (it.key() == filePath || it.key().startsWith(pagePrefix))
            it = m_inFlight.erase(it);
        else
            ++it;
    }
    m_cache.removeByPrefix(filePath);   // T8.1:文件级失效清全页
    m_failCache.remove(filePath);    // R1/T4.1:文件已变,失败结论作废
    // T8.2 复核修正(中1):invalidate(典型:stamp 复核判 stale)会清掉
    // pending 翻页的在飞任务(gen++ 使其回投按代丢弃)——若该文件正是
    // 当前文档且有 pending 页,必须补提 Current(新代际解新字节,恰是
    // 用户想要的新鲜帧),否则 m_pendingPage 永不复位:不发 opened 也
    // 不发 error,UI 危险动作长期禁用、翻页 loading 无收口。
    if (filePath == m_currentPath && m_pendingPage >= 0)
        requestDecode(filePath, m_pendingPage, DecodeClass::Current);
}

void DocumentSession::prefetch(const QStringList& paths) {
    for (const QString& p : paths) requestDecode(p, 0, DecodeClass::Prefetch);
}

void DocumentSession::setDecodeThreads(int n) {
    // A6:1..16 防误配(0/负值会瘫痪解码,过大无益)。运行中调整仅
    // 影响后续任务的并发上限,在飞任务不受影响。
    m_pool.setMaxThreadCount(std::clamp(n, 1, 16));
}

void DocumentSession::setCacheBudget(qint64 maxBytes, qint64 maxEntryBytes) {
    m_cache.setBudget(maxBytes, maxEntryBytes);
}

// --- R1/T2.3 ---
void DocumentSession::setViewportHint(const QSize& physicalPx) {
    m_hintW.store(qMax(0, physicalPx.width()), std::memory_order_relaxed);
    m_hintH.store(qMax(0, physicalPx.height()), std::memory_order_relaxed);
}

bool DocumentSession::currentIsDownscaled() const {
    if (m_currentPath.isEmpty() || m_currentImage.isNull()) return false;
    return m_currentDownscaled;   // R1 复核(高):缓存条目可被预算拒收/LRU 淘汰
}

QImage DocumentSession::decodeCurrentFullSync() {
    if (m_currentPath.isEmpty() || m_pendingPage >= 0) return {};
    // R1 复核(中):同步路径同样 stamp 双取——期间文件改写则弃(否则旧
    // 字节配新戳,后台复核误判新鲜)。T8.1:取当前已提交页。
    const QString key = frameKey(m_currentPath, m_currentPage);
    const FileStamp before = statStamp(m_currentPath);
    const DecodeResult r = decode(m_currentPath, m_currentPage, /*forceFull=*/true);
    const FileStamp after = statStamp(m_currentPath);
    if (r.image.isNull() || !(before == after)) return {};
    // 覆盖缓存;超单帧预算被拒收时**移除旧降采样条目**(防后续命中旧帧
    // 与真值矛盾;下次 open 走 miss 重解,正确性优先)。
    m_cache.put(key,
                FrameEntry{r.image, after.mtimeMs, after.size, r.fullSize, false,
                           r.pageCount});
    if (m_cache.entry(key).downscaled) m_cache.remove(key);
    m_currentImage = r.image;
    m_currentDownscaled = false;   // R1 复核(高):数据丢失链的钉子
    ++m_stateRevision;
    return r.image;
}

void DocumentSession::requestFullResolution() {
    if (m_currentPath.isEmpty() || !currentIsDownscaled()) return;
    // 全尺寸重解走既有 Current 通道(优先级/软取消/stamp 双取全部复用),
    // 成功经 onFrameReady put 覆盖同 key 条目。R1 复核(高):**不预删缓存**
    // ——失败链会把「能看降采样」退化成错误态(条目没了+失败入负缓存+
    // error 清画布);forceFull 在 requestDecode 内绕过 cache 去重。
    // T8.1:清晰化当前已提交页;成功回投经 onFrameReady 的 fullRefresh
    // 分支发布(保持页前「full 结果覆盖当前帧」语义)。
    requestDecode(m_currentPath, m_currentPage, DecodeClass::Current, /*forceFull=*/true);
}

void DocumentSession::close() {
    if (!isOpen()) return;
    ++m_stateRevision;
    m_currentPath.clear();
    m_currentImage = QImage();
    m_currentDownscaled = false;
    // T8.1:页态复位。
    m_currentPage = 0;
    m_pageCount   = 1;
    m_pendingPage = -1;
    publishState(topics::kDocumentClosed, {});
}

void DocumentSession::publishState(const char* topic, QVariantMap payload) {
    payload.insert(QStringLiteral("revision"), QVariant::fromValue(m_stateRevision));
    if (m_bus) m_bus->publish(QString::fromUtf8(topic), payload);
}

}  // namespace janus::core
