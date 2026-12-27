#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "DocumentSession.h"   // R1/T1.1:直测具体类统计(源已编入本目标)
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/EventBus.h"

#include <QtTest>
#include <QColorSpace>
#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QScopeGuard>
#include <QStringList>
#include <QTemporaryDir>
#include <QThread>
#include <QVariantMap>

#include <stdexcept>
#include <utility>

using namespace janus;

namespace {
QString makePng(const QDir& dir, const QString& name) {
    QImage src(120, 80, QImage::Format_RGB32);
    src.fill(Qt::darkCyan);
    const QString p = dir.absoluteFilePath(name);
    src.save(p, "PNG");
    return p;
}

QString makeDeepPng(const QDir& dir, const QString& name) {
    QImage src(120, 80, QImage::Format_RGBX64);
    src.fill(Qt::black);
    reinterpret_cast<QRgba64*>(src.scanLine(3))[5] = qRgba64(51400, 1000, 65534, 65535);
    const QString p = dir.absoluteFilePath(name);
    src.save(p, "PNG");
    return p;
}

// R1/T1.1:可控延迟假源——稳定制造「解码在飞时 invalidate」的陈旧丢弃时序,
// 不依赖真实 PNG 解码速度(几 ms,竞态不稳)。
class SlowStubStream : public core::IImageStream {
public:
    explicit SlowStubStream(int delayMs) : m_delayMs(delayMs) {}
    QSize  size() const noexcept override { return {8, 8}; }
    QImage readFrame(int) override {
        QThread::msleep(ulong(m_delayMs));
        QImage img(8, 8, QImage::Format_RGB32);
        img.fill(Qt::green);
        return img;
    }
private:
    int m_delayMs;
};

class SlowStubRegistry : public core::IImageSourceRegistry {
public:
    explicit SlowStubRegistry(int delayMs) : m_delayMs(delayMs) {}
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString& path) override {
        {   // R1/T3.2:记录解码开跑顺序(worker 线程调用,mutex 保护)——
            // 优先级断言用「顺序」而非「时刻」,不受 GUI 观察延迟影响。
            QMutexLocker lock(&m_mutex);
            m_openOrder << path;
        }
        // R1/T4.1:路径含 "bad" 的桩模拟解码失败(readFrame 出空帧)。
        if (path.contains(QStringLiteral("bad"))) return nullptr;
        return std::make_unique<SlowStubStream>(m_delayMs);
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("png")}; }
    QStringList sourceNames() const override { return {QStringLiteral("slow-stub")}; }
    QStringList openOrder() const {
        QMutexLocker lock(&m_mutex);
        return m_openOrder;
    }
private:
    int m_delayMs;
    mutable QMutex m_mutex;
    QStringList m_openOrder;
};

struct DecodeGate {
    std::atomic_bool holdOpen{false}, holdRead{false}, timedOut{false};
    std::atomic_int opens{0}, reads{0}, liveImages{0};
};

bool waitForGate(const std::atomic_bool& held, DecodeGate& state) {
    QElapsedTimer timer; timer.start();
    while (held.load()) {
        if (timer.elapsed() > 10000) { state.timedOut.store(true); return false; }
        QThread::msleep(1);
    }
    return true;
}

class GatedStream final : public core::IImageStream {
public:
    explicit GatedStream(std::shared_ptr<DecodeGate> state) : m_state(std::move(state)) {}
    QSize size() const noexcept override { return {8, 8}; }
    int frameCount() const noexcept override { return 3; }
    QImage readFrame(int page) override {
        ++m_state->reads;
        if (!waitForGate(m_state->holdRead, *m_state)) return {};
        struct Pixels { std::shared_ptr<DecodeGate> state; uchar data[8 * 8 * 8]; };
        auto* pixels = new Pixels{m_state, {}};
        ++m_state->liveImages;
        QImage image(pixels->data, 8, 8, 8 * 8, QImage::Format_RGBA64, [](void* value) {
            auto* pixels = static_cast<Pixels*>(value);
            --pixels->state->liveImages;
            delete pixels;
        }, pixels);
        image.fill(QColor(20 + page, 40, 60, 81));
        image.setColorSpace(QColorSpace(QColorSpace::SRgb));
        return image;
    }
private:
    std::shared_ptr<DecodeGate> m_state;
};

class GatedRegistry final : public core::IImageSourceRegistry {
public:
    std::shared_ptr<DecodeGate> state(const QString& path) {
        QMutexLocker lock(&m_mutex);
        auto& state = m_states[path];
        if (!state) state = std::make_shared<DecodeGate>();
        return state;
    }
    void releaseAll() {
        QMutexLocker lock(&m_mutex);
        for (const auto& state : std::as_const(m_states)) {
            state->holdOpen.store(false);
            state->holdRead.store(false);
        }
    }
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString& path) override {
        const auto gate = state(path);
        ++gate->opens;
        if (!waitForGate(gate->holdOpen, *gate)) return {};
        return std::make_unique<GatedStream>(gate);
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("png")}; }
    QStringList sourceNames() const override { return {QStringLiteral("gated")}; }
private:
    QMutex m_mutex;
    QHash<QString, std::shared_ptr<DecodeGate>> m_states;
};
}  // namespace

class DocumentSessionTest : public QObject {
    Q_OBJECT
private slots:
    void stateRevisionCoversIntentCommitsAndSamePathReopen() {
        SlowStubRegistry registry(10);
        plugin::EventBus bus;
        core::DocumentSession session(&registry, &bus, &base::Logger::instance());
        quint64 eventRevision = 0;
        bus.subscribe(QString::fromUtf8(core::topics::kDocumentOpened),
                      [&](const QVariantMap& payload) {
            eventRevision = payload.value(QStringLiteral("revision")).toULongLong();
        });
        const auto initial = session.stateRevision();
        QVERIFY(session.open(QStringLiteral("stub://revision")));
        const auto intent = session.stateRevision();
        QVERIFY(intent > initial);
        QTRY_VERIFY(!session.currentImage().isNull());
        QCOMPARE(eventRevision, session.stateRevision());
        QVERIFY(eventRevision > intent);
        const auto frame = session.currentImage();
        const auto committed = session.stateRevision();
        QVERIFY(session.open(QStringLiteral("stub://revision")));
        QCOMPARE(session.currentImage().cacheKey(), frame.cacheKey());
        QVERIFY(session.stateRevision() > committed);
        QCOMPARE(eventRevision, session.stateRevision());
        const auto reopened = session.stateRevision();
        session.close();
        QVERIFY(session.stateRevision() > reopened);
    }

    void lateAsyncFullResolutionDoesNotReplaceSynchronousUpgrade() {
        SlowStubRegistry registry(30);
        plugin::EventBus bus;
        core::DocumentSession session(&registry, &bus, &base::Logger::instance());
        session.setViewportHint(QSize(1, 1));
        QVERIFY(session.open(QStringLiteral("stub://full-upgrade")));
        QTRY_VERIFY(session.currentIsDownscaled());
        session.requestFullResolution();
        const auto full = session.decodeCurrentFullSync();
        QVERIFY(!full.isNull());
        const auto upgraded = session.stateRevision();
        QTest::qWait(150);
        QCOMPARE(session.stateRevision(), upgraded);
        QCOMPARE(session.currentImage().cacheKey(), full.cacheKey());
    }

    void asyncOpenEmitsLoadingThenOpened();
    void prefetchedOpenHitsCacheNoLoading();
    void invalidateDropsStaleFrameAfterFileRewrite();
    void invalidateDropsInFlightDecode();
    void setDecodeThreadsExtremesKeepDecoding();   // A6:极值钳制不瘫痪
    void deepFrameFlowsThroughSession();           // 16d:高位深帧透传固化
    void precisionEscapeHatchDowngrades();         // 16d:逃生舱关=全链降 8(D2)
    void statsTrackHitMissDecodeAndStale();        // R1/T1.1:统计计数器
    void currentDecodePreemptsPrefetchQueue();     // R1/T3.2:优先级插队
    void burstOpensSkipStaleDecodes();             // R1/T3.2:软取消收敛
    void burstKeepsOnlyLatestUnsubmittedCurrent();
    void repeatedPendingPathReusesActiveDecode();
    void repeatedPendingPageReusesActiveDecode();
    void repeatedPendingPathAfterInvalidateUsesNewGeneration();
    void cancelledSourceOpenDoesNotReadFrame();
    void closeDropsQueuedCurrentAndReleasesDelivery();
    void skipInFlightThenReopenRecovers();         // R1/T3.2:skip 补提竞态钉
    void staleSkipDoesNotEvictNewInFlight();       // R1/T3.2 复核:skip 回投 token 校验
    void failureNegativeCacheAvoidsRedecode();     // R1/T4.1:失败负缓存
    void prefetchSkipsNegativeCachedFailure();     // R1/T4.1 复核:预读不打坏文件
    void failCachePrunesExpiredOnInsert();         // R1/T4.1 复核:机会性 GC
    void dropsFrameWhenFileChangesMidDecode();     // R1/T4.3:stamp 双取
    void cachedHitRevalidatesStampInBackground();  // R1/T4.3:命中后台复核
    void viewportHintDownscalesLargeFrame();       // R1/T2.3:降采样接线
    void rejectsOverHardMaxWithMessage();          // R1/T2.3:巨图拒绝
    void requestFullResolutionRestores();          // R1/T2.3:全尺寸通道
    void fullResFailureKeepsDownscaledFrame();     // R1/T2.3 复核(高):失败静默
    // --- T8.1:多页会话页态(设计 T8 §5,四审过门)---
    void multiPageOpenAndFlipSwitchesFrames();     // ①②:pageCount/翻页/事件payload
    void pageFlipBackHitsCache();                  // ③:翻回零解码
    void pageClampAndSinglePageNoop();             // ④⑥:钳制/单页拒绝
    void invalidateDropsAllPages();                // ⑤:removeByPrefix 全页失效
    void downscaledPagingAndFullSyncCurrentPage(); // ⑦:hint 翻页/全尺寸当前页
    void rapidPageFlipsConvergeToLast();           // ⑧:连发终态一致(×10)
    void prefetchThenOpenRestoresPageCount();      // ⑨:cache-hit 恢复页数
    void pendingContractAndPageErrorKeepsOld();    // ⑩:pending 契约/页失败停旧页
    void pageFlipHitRevalidatesStamp();            // 复核修正(中1):翻页hit补文件级复核
    void invalidateDuringPendingFlipReissues();    // T8.2复核修正(中1):invalidate不吞pending
    // --- T7.1:ICC→sRGB worker 归一(设计 T7 §5,四审过门;stub 注入主锚)---
    void adobeRgbFrameNormalizedToSrgb();          // ①转换发生且像素==独立参照
    void srgbAndUntaggedFramesUntouched();         // ②零成本路径逐位不变
    void deepAdobeRgbKeepsRgba64();                // ③16-bit 保位深(A1 语义)
    void grayscaleProfileSkipped();                // ④灰度跳过(非目标锁定)
    void fullSyncNormalizesSameAsAsync();          // ⑤同步全解同真值
    void adobeRgbPngEndToEnd();                    // E2E:真文件真 registry 全链
    void decodeIsolatesThrowingStream();           // 审查 H4 片3:解码异常边界
    void decodeIsolatesOpenThrowAndNonStd();       // 复审片3:open 抛/非 std 抛
    void precomputesAndCachesCurrentHasNonOpaqueAlpha();
};

namespace {
// T7.1:色彩桩——readFrame 返回指定格式+colorSpace 的已知色帧(内存注入,
// 零编解码器依赖,设计门低1主锚)。
class ColorStubStream : public core::IImageStream {
public:
    ColorStubStream(QImage::Format fmt, QColorSpace cs) : m_fmt(fmt), m_cs(cs) {}
    QSize  size() const noexcept override { return {8, 8}; }
    QImage readFrame(int) override {
        QImage img(8, 8, m_fmt);
        if (m_fmt == QImage::Format_Grayscale16) {
            img.fill(40000);
        } else if (m_fmt == QImage::Format_RGBA64) {
            img.fill(QColor::fromRgba64(52000, 20000, 8000, 65535));
        } else {
            img.fill(QColor(200, 80, 30));
        }
        if (m_cs.isValid()) img.setColorSpace(m_cs);
        return img;
    }
private:
    QImage::Format m_fmt;
    QColorSpace    m_cs;
};

class ColorStubRegistry : public core::IImageSourceRegistry {
public:
    ColorStubRegistry(QImage::Format fmt, QColorSpace cs) : m_fmt(fmt), m_cs(cs) {}
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        return std::make_unique<ColorStubStream>(m_fmt, m_cs);
    }
    QStringList supportedExtensions() const override { return {}; }
    QStringList sourceNames() const override { return {QStringLiteral("color-stub")}; }
private:
    QImage::Format m_fmt;
    QColorSpace    m_cs;
};

// 独立参照:与产品同一 Qt 通道换算期望值(锁「转换发生且正确」)。
QImage srgbReference(QImage src) {
    src.convertToColorSpace(QColorSpace(QColorSpace::SRgb));
    return src;
}
}  // namespace

// ① AdobeRGB 打标帧:归一后 colorSpace==sRGB 且像素与独立参照逐位一致。
void DocumentSessionTest::adobeRgbFrameNormalizedToSrgb() {
    ColorStubRegistry reg(QImage::Format_RGB32, QColorSpace(QColorSpace::AdobeRgb));
    plugin::EventBus bus;
    core::DocumentSession s(&reg, &bus, nullptr);
    QVERIFY(s.open(QStringLiteral("stub://argb.png")));
    QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 5000);

    const QImage got = s.currentImage();
    QCOMPARE(got.colorSpace(), QColorSpace(QColorSpace::SRgb));
    const QImage want = srgbReference(
        ColorStubStream(QImage::Format_RGB32, QColorSpace(QColorSpace::AdobeRgb)).readFrame(0));
    QCOMPARE(got.pixel(3, 3), want.pixel(3, 3));
    QVERIFY(got.pixel(3, 3) != qRgb(200, 80, 30));   // 像素确实变换了
}

// ② sRGB 打标 / 无 profile:像素逐位不变(零成本路径;无 profile 帧按
//    sRGB 语义消费,元数据可为空——G1 不变量)。
void DocumentSessionTest::srgbAndUntaggedFramesUntouched() {
    for (const QColorSpace cs :
         {QColorSpace(QColorSpace::SRgb), QColorSpace()}) {
        ColorStubRegistry reg(QImage::Format_RGB32, cs);
        plugin::EventBus bus;
        core::DocumentSession s(&reg, &bus, nullptr);
        QVERIFY(s.open(QStringLiteral("stub://plain.png")));
        QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 5000);
        QCOMPARE(s.currentImage().pixel(3, 3), qRgb(200, 80, 30));
    }
}

// ③ RGBA64 AdobeRGB:归一保位深(A1 16-bit 语义零触碰)且空间已归一。
void DocumentSessionTest::deepAdobeRgbKeepsRgba64() {
    ColorStubRegistry reg(QImage::Format_RGBA64, QColorSpace(QColorSpace::AdobeRgb));
    plugin::EventBus bus;
    core::DocumentSession s(&reg, &bus, nullptr);
    QVERIFY(s.open(QStringLiteral("stub://argb16.png")));
    QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 5000);

    const QImage got = s.currentImage();
    QCOMPARE(got.format(), QImage::Format_RGBA64);
    QCOMPARE(got.colorSpace(), QColorSpace(QColorSpace::SRgb));
    const QImage want = srgbReference(
        ColorStubStream(QImage::Format_RGBA64, QColorSpace(QColorSpace::AdobeRgb)).readFrame(0));
    QCOMPARE(reinterpret_cast<const QRgba64*>(got.constScanLine(3))[3],
             reinterpret_cast<const QRgba64*>(want.constScanLine(3))[3]);
}

// ④ 灰度带 profile:跳过归一,像素不变(非目标锁定,格式白名单)。
// 复核修正(实现门低1):RGB 空间设不进 Grayscale16(Qt 拒绝,原 stub
// 实为无 profile 帧假覆盖)——改用灰度构造(D65 白点+gamma 2.2)的
// 合法灰度空间,并前置断言 stub 帧确实带 profile。
void DocumentSessionTest::grayscaleProfileSkipped() {
    const QColorSpace grayCs(QPointF(0.3127, 0.3290),
                             QColorSpace::TransferFunction::Gamma, 2.2f);
    {   // stub 前置自检:该空间确实能设进灰度帧(否则测试退化为假覆盖)。
        const QImage probe =
            ColorStubStream(QImage::Format_Grayscale16, grayCs).readFrame(0);
        QVERIFY2(probe.colorSpace().isValid(),
                 "灰度 stub 必须真带 profile,否则测不到白名单跳过路径");
    }
    ColorStubRegistry reg(QImage::Format_Grayscale16, grayCs);
    plugin::EventBus bus;
    core::DocumentSession s(&reg, &bus, nullptr);
    QVERIFY(s.open(QStringLiteral("stub://gray16.png")));
    QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 5000);

    const QImage got = s.currentImage();
    QCOMPARE(got.format(), QImage::Format_Grayscale16);
    QCOMPARE(reinterpret_cast<const quint16*>(got.constScanLine(3))[3], quint16(40000));
    QCOMPARE(got.colorSpace(), grayCs);   // 元数据原样保留(未被归一触碰)
}

// E2E 可用性:AdobeRGB PNG 经真实 registry 全链归一。Qt PNG writer 若不
// 嵌 ICC(回读 colorSpace 无效)则 QSKIP——文件锚由 T7.2 的 TIFF
// ICCPROFILE fixture 承接(设计 §5)。
void DocumentSessionTest::adobeRgbPngEndToEnd() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString path = QDir(tmp.path()).absoluteFilePath(QStringLiteral("argb.png"));
    QImage src(16, 16, QImage::Format_RGB32);
    src.fill(QColor(200, 80, 30));
    src.setColorSpace(QColorSpace(QColorSpace::AdobeRgb));
    QVERIFY(src.save(path, "PNG"));
    {   // 回读探测:writer 是否真嵌了 ICC。
        QImage probe(path);
        if (!probe.colorSpace().isValid())
            QSKIP("Qt PNG writer 未嵌 ICC——E2E 文件锚由 T7.2 TIFF fixture 承接");
    }

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DocIccPng"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* doc = ctx.document();
    QVERIFY(doc->open(path));
    QTRY_VERIFY_WITH_TIMEOUT(!doc->currentImage().isNull(), 5000);
    QCOMPARE(doc->currentImage().colorSpace(), QColorSpace(QColorSpace::SRgb));
    QCOMPARE(doc->currentImage().pixel(3, 3), srgbReference(src).pixel(3, 3));
}

// ⑤ decodeCurrentFullSync 与异步路径同真值(同一 decode() 通道)。
void DocumentSessionTest::fullSyncNormalizesSameAsAsync() {
    ColorStubRegistry reg(QImage::Format_RGB32, QColorSpace(QColorSpace::AdobeRgb));
    plugin::EventBus bus;
    core::DocumentSession s(&reg, &bus, nullptr);
    QVERIFY(s.open(QStringLiteral("stub://sync.png")));
    QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 5000);
    const QRgb asyncPixel = s.currentImage().pixel(3, 3);

    const QImage full = s.decodeCurrentFullSync();
    QVERIFY(!full.isNull());
    QCOMPARE(full.colorSpace(), QColorSpace(QColorSpace::SRgb));
    QCOMPARE(full.pixel(3, 3), asyncPixel);
}

namespace {
// T8.1:多页桩——页 i 纯色 (10+40i, 20, 30) 作像素锚点;delayMs 制造慢解码
// pending 窗口;failPage 指定页出空帧(页级失败语义)。
inline QRgb pageColor(int i) { return qRgb(10 + 40 * i, 20, 30); }

class MultiPageStubStream : public core::IImageStream {
public:
    MultiPageStubStream(int pages, int delayMs, int failPage, QSize size)
        : m_pages(pages), m_delayMs(delayMs), m_failPage(failPage), m_size(size) {}
    QSize  size() const noexcept override { return m_size; }
    int    frameCount() const noexcept override { return m_pages; }
    QImage readFrame(int index) override {
        if (m_delayMs > 0) QThread::msleep(ulong(m_delayMs));
        if (index == m_failPage) return {};
        QImage img(m_size, QImage::Format_RGB32);
        img.fill(pageColor(index));
        return img;
    }
private:
    int   m_pages;
    int   m_delayMs;
    int   m_failPage;
    QSize m_size;
};

class MultiPageStubRegistry : public core::IImageSourceRegistry {
public:
    explicit MultiPageStubRegistry(int pages, int delayMs = 0, int failPage = -1,
                                   QSize size = QSize(16, 16))
        : m_pages(pages), m_delayMs(delayMs), m_failPage(failPage), m_size(size) {}
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        return std::make_unique<MultiPageStubStream>(m_pages, m_delayMs, m_failPage, m_size);
    }
    QStringList supportedExtensions() const override { return {}; }
    QStringList sourceNames() const override { return {QStringLiteral("multipage-stub")}; }
private:
    int   m_pages;
    int   m_delayMs;
    int   m_failPage;
    QSize m_size;
};
}  // namespace

// ①② open 报页数;翻页换帧;opened payload 带 page/pageCount。
void DocumentSessionTest::multiPageOpenAndFlipSwitchesFrames() {
    MultiPageStubRegistry reg(3);
    plugin::EventBus bus;
    core::DocumentSession s(&reg, &bus, nullptr);
    QList<QVariantMap> opened;
    bus.subscribe(QStringLiteral("document.opened"),
                  [&](const QVariantMap& p) { opened << p; });

    QVERIFY(s.open(QStringLiteral("stub://mp.tif")));
    QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 5000);
    QCOMPARE(s.pageCount(), 3);
    QCOMPARE(s.currentPage(), 0);
    QCOMPARE(s.currentImage().pixel(2, 2), pageColor(0));
    QCOMPARE(opened.size(), 1);
    QCOMPARE(opened.last().value(QStringLiteral("page")).toInt(), 0);
    QCOMPARE(opened.last().value(QStringLiteral("pageCount")).toInt(), 3);

    s.setCurrentPage(1);
    QTRY_COMPARE_WITH_TIMEOUT(s.currentPage(), 1, 5000);
    QCOMPARE(s.currentImage().pixel(2, 2), pageColor(1));
    QCOMPARE(opened.size(), 2);
    QCOMPARE(opened.last().value(QStringLiteral("page")).toInt(), 1);
    QCOMPARE(opened.last().value(QStringLiteral("path")).toString(),
             QStringLiteral("stub://mp.tif"));
}

// ③ 翻回已看过的页零解码(缓存命中)。
void DocumentSessionTest::pageFlipBackHitsCache() {
    MultiPageStubRegistry reg(2);
    plugin::EventBus bus;
    core::DocumentSession s(&reg, &bus, nullptr);
    QVERIFY(s.open(QStringLiteral("stub://back.tif")));
    QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 5000);
    s.setCurrentPage(1);
    QTRY_COMPARE_WITH_TIMEOUT(s.currentPage(), 1, 5000);

    const auto before = s.statsForTest();
    s.setCurrentPage(0);
    QTRY_COMPARE_WITH_TIMEOUT(s.currentPage(), 0, 5000);
    QCOMPARE(s.currentImage().pixel(2, 2), pageColor(0));
    const auto after = s.statsForTest();
    QCOMPARE(after.decodeStarted, before.decodeStarted);   // 零新解码
    QVERIFY(after.cacheHit > before.cacheHit);
}

// ④⑥ 越界钳制;单页文档 setCurrentPage 拒绝(无事件无解码)。
void DocumentSessionTest::pageClampAndSinglePageNoop() {
    {   // 单页:翻页请求静默拒绝
        MultiPageStubRegistry reg(1);
        plugin::EventBus bus;
        core::DocumentSession s(&reg, &bus, nullptr);
        int openedCount = 0;
        bus.subscribe(QStringLiteral("document.opened"),
                      [&](const QVariantMap&) { ++openedCount; });
        QVERIFY(s.open(QStringLiteral("stub://single.png")));
        QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 5000);
        QCOMPARE(s.pageCount(), 1);
        const auto before = s.statsForTest();
        s.setCurrentPage(1);
        QTest::qWait(80);
        QCOMPARE(s.currentPage(), 0);
        QCOMPARE(openedCount, 1);   // 仅 open 的一次
        QCOMPARE(s.statsForTest().decodeStarted, before.decodeStarted);
    }
    {   // 双页:越界钳到边界页
        MultiPageStubRegistry reg(2);
        plugin::EventBus bus;
        core::DocumentSession s(&reg, &bus, nullptr);
        QVERIFY(s.open(QStringLiteral("stub://clamp.tif")));
        QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 5000);
        s.setCurrentPage(99);
        QTRY_COMPARE_WITH_TIMEOUT(s.currentPage(), 1, 5000);   // 钳到末页
        s.setCurrentPage(-5);
        QTRY_COMPARE_WITH_TIMEOUT(s.currentPage(), 0, 5000);   // 钳到首页
    }
}

// ⑤ invalidate 清全页(removeByPrefix):两页均须重解码。
void DocumentSessionTest::invalidateDropsAllPages() {
    MultiPageStubRegistry reg(2);
    plugin::EventBus bus;
    core::DocumentSession s(&reg, &bus, nullptr);
    const QString path = QStringLiteral("stub://inv.tif");
    QVERIFY(s.open(path));
    QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 5000);
    s.setCurrentPage(1);
    QTRY_COMPARE_WITH_TIMEOUT(s.currentPage(), 1, 5000);

    s.invalidate(path);
    s.close();
    const auto before = s.statsForTest();
    QVERIFY(s.open(path));   // 页 0 重解码
    QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 5000);
    s.setCurrentPage(1);     // 页 1 重解码
    QTRY_COMPARE_WITH_TIMEOUT(s.currentPage(), 1, 5000);
    const auto after = s.statsForTest();
    QCOMPARE(after.decodeStarted, before.decodeStarted + 2);
}

// ⑦ hint 下翻页帧降采样真值;decodeCurrentFullSync 取当前页全尺寸。
void DocumentSessionTest::downscaledPagingAndFullSyncCurrentPage() {
    MultiPageStubRegistry reg(2, 0, -1, QSize(1600, 1200));
    plugin::EventBus bus;
    core::DocumentSession s(&reg, &bus, nullptr);
    s.setViewportHint(QSize(200, 150));
    QVERIFY(s.open(QStringLiteral("stub://big.tif")));
    QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 5000);
    QVERIFY(s.currentIsDownscaled());

    s.setCurrentPage(1);
    QTRY_COMPARE_WITH_TIMEOUT(s.currentPage(), 1, 5000);
    QVERIFY(s.currentIsDownscaled());
    QVERIFY(s.currentImage().width() < 1600);
    QCOMPARE(s.currentImage().pixel(2, 2), pageColor(1));

    const QImage full = s.decodeCurrentFullSync();
    QCOMPARE(full.size(), QSize(1600, 1200));
    QCOMPARE(full.pixel(2, 2), pageColor(1));   // 全尺寸取的是当前页
    QVERIFY(!s.currentIsDownscaled());
}

// ⑧ 连发 setCurrentPage(1)/(0):终态=最后请求页,晚到页 1 只入缓存不发布(×10)。
void DocumentSessionTest::rapidPageFlipsConvergeToLast() {
    for (int round = 0; round < 10; ++round) {
        MultiPageStubRegistry reg(2, 60);   // 慢解码:页 1 必然晚到
        plugin::EventBus bus;
        core::DocumentSession s(&reg, &bus, nullptr);
        QList<int> openedPages;
        bus.subscribe(QStringLiteral("document.opened"), [&](const QVariantMap& p) {
            openedPages << p.value(QStringLiteral("page"), -1).toInt();
        });
        const QString path = QStringLiteral("stub://race%1.tif").arg(round);
        QVERIFY(s.open(path));
        QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 5000);
        const auto base = s.statsForTest();

        s.setCurrentPage(1);                 // miss,慢解码在飞
        s.setCurrentPage(0);                 // 页 0 已缓存:同步命中发布
        QCOMPARE(s.currentPage(), 0);
        // 复核修正(实现门低1):固定 qWait 可 false-green——须确证页 1
        // 任务已了结再断言。合法终态两种:已开跑→解完(decodeFinished 增,
        // 结果被 pending 口径吞)/未开跑→软取消(skipped 增,回退自增的
        // navGen 使然),都不得发布页 1。
        QTRY_VERIFY_WITH_TIMEOUT(
            (s.statsForTest().decodeFinished + s.statsForTest().skipped) >=
                (base.decodeFinished + base.skipped + 1), 5000);
        QTest::qWait(50);                    // 排空 queued 回投
        QCOMPARE(s.currentPage(), 0);
        QCOMPARE(s.currentImage().pixel(2, 2), pageColor(0));
        QVERIFY2(openedPages.isEmpty() || openedPages.last() == 0,
                 "晚到的页 1 结果不得覆盖终态发布");
        QVERIFY(!openedPages.contains(1));
    }
}

// ⑨ prefetch→open 命中缓存仍恢复 pageCount(FrameEntry 携带);close→reopen 同。
void DocumentSessionTest::prefetchThenOpenRestoresPageCount() {
    MultiPageStubRegistry reg(2);
    plugin::EventBus bus;
    core::DocumentSession s(&reg, &bus, nullptr);
    const QString path = QStringLiteral("stub://pf.tif");
    s.prefetch({path});
    QTRY_VERIFY_WITH_TIMEOUT(s.statsForTest().decodeFinished >= 1, 5000);
    QTest::qWait(30);   // 回投落缓存

    int loadingCount = 0;
    bus.subscribe(QStringLiteral("document.loading"),
                  [&](const QVariantMap&) { ++loadingCount; });
    const auto before = s.statsForTest();
    QVERIFY(s.open(path));
    QCOMPARE(loadingCount, 0);                            // 命中无 loading
    QCOMPARE(s.statsForTest().decodeStarted, before.decodeStarted);
    QVERIFY(!s.currentImage().isNull());
    QCOMPARE(s.pageCount(), 2);                           // 关键:命中仍知多页

    s.setCurrentPage(1);                                  // 翻页能力可达
    QTRY_COMPARE_WITH_TIMEOUT(s.currentPage(), 1, 5000);

    s.close();
    QVERIFY(s.open(path));                                // 重开同 truth
    QCOMPARE(s.pageCount(), 2);
    QCOMPARE(s.currentPage(), 0);
}

// T8.2 复核修正(中1):verifier stale→invalidate 清掉 pending 翻页在飞
// 任务(gen++ 回投丢弃)后必须补提——否则不发 opened 也不发 error,
// pendingPage 永不复位(UI 动作长期禁用)。未修正:QTRY 超时死等。
void DocumentSessionTest::invalidateDuringPendingFlipReissues() {
    MultiPageStubRegistry reg(2, /*delayMs=*/150);   // 慢解码:invalidate 必然打在飞行中
    plugin::EventBus bus;
    core::DocumentSession s(&reg, &bus, nullptr);
    const QString path = QStringLiteral("stub://invpend.tif");
    QVERIFY(s.open(path));
    QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 5000);

    s.setCurrentPage(1);            // miss,150ms 在飞,pending=1
    QCOMPARE(s.currentPage(), 0);
    s.invalidate(path);             // 模拟 stamp 复核 stale(gen++ 清在飞)
    // 修正后:invalidate 内补提 → 新代际任务解码 → 正常发布落定。
    QTRY_COMPARE_WITH_TIMEOUT(s.currentPage(), 1, 5000);
    QCOMPARE(s.currentImage().pixel(2, 2), pageColor(1));
}

// 复核修正(实现门中1):翻页 cache-hit 自增 navGen 会让 open 发起的
// stamp verifier 在 worker 守卫处早退;翻页 hit 必须补发文件级复核,
// 否则外部改写后连续 hit 可永久展示旧缓存。真实文件路径配 stub 注册表
// (stamp 走真文件,解码走可控桩)。未修正时:复核缺席→invalidate 不
// 触发→翻回页 0 命中旧缓存(decodeStarted 不增)→断言红。
void DocumentSessionTest::pageFlipHitRevalidatesStamp() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString path = QDir(tmp.path()).absoluteFilePath(QStringLiteral("mp.bin"));
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("v1");
    }
    MultiPageStubRegistry reg(2);
    plugin::EventBus bus;
    core::DocumentSession s(&reg, &bus, nullptr);

    QVERIFY(s.open(path));
    QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 5000);
    s.setCurrentPage(1);
    QTRY_COMPARE_WITH_TIMEOUT(s.currentPage(), 1, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(s.verifyInFlightForTest(), 0, 5000);   // 首轮复核清账

    {   // 外部改写(size 变保证 stamp 必变,不赌 mtime 粒度)。
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("v2-rewritten");
    }

    s.close();
    QVERIFY(s.open(path));                       // hit 页 0,发起复核
    s.setCurrentPage(1);                          // hit 页 1:自增 navGen 杀旧
                                                  // verifier,修正后补发自己的
    QCOMPARE(s.currentPage(), 1);                 // 同步命中(旧缓存仍在)
    QTRY_COMPARE_WITH_TIMEOUT(s.verifyInFlightForTest(), 0, 5000);   // 复核落定
    QTest::qWait(30);                             // 排空 invalidate 的 queued 回投

    const auto before = s.statsForTest().decodeStarted;
    s.setCurrentPage(0);                          // 复核已 invalidate 全页 → miss 重解
    QTRY_COMPARE_WITH_TIMEOUT(s.currentPage(), 0, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(s.statsForTest().decodeStarted >= before + 1, 5000);
}

// ⑩ pending 契约:loading(带 page)期 currentPage/currentImage 报旧页;
//    页失败:error 带 page,停留旧页,现态不动。
void DocumentSessionTest::pendingContractAndPageErrorKeepsOld() {
    {   // pending 窗口:慢解码期间旧页一致可见
        MultiPageStubRegistry reg(2, 120);
        plugin::EventBus bus;
        core::DocumentSession s(&reg, &bus, nullptr);
        QList<QVariantMap> loadings;
        bus.subscribe(QStringLiteral("document.loading"),
                      [&](const QVariantMap& p) { loadings << p; });
        QVERIFY(s.open(QStringLiteral("stub://pend.tif")));
        QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 5000);
        QCOMPARE(loadings.size(), 1);   // 开图 loading(无 page 字段)
        QVERIFY(!loadings.last().contains(QStringLiteral("page")));

        s.setCurrentPage(1);
        QCOMPARE(loadings.size(), 2);   // 翻页 loading 带 page
        QCOMPARE(loadings.last().value(QStringLiteral("page")).toInt(), 1);
        QCOMPARE(s.currentPage(), 0);                       // 成功才提交
        QCOMPARE(s.currentImage().pixel(2, 2), pageColor(0));
        QTRY_COMPARE_WITH_TIMEOUT(s.currentPage(), 1, 5000); // 落定原子切换
        QCOMPARE(s.currentImage().pixel(2, 2), pageColor(1));
    }
    {   // 页级失败:error 带 page,停留旧页
        MultiPageStubRegistry reg(2, 0, /*failPage=*/1);
        plugin::EventBus bus;
        core::DocumentSession s(&reg, &bus, nullptr);
        QList<QVariantMap> errors;
        bus.subscribe(QStringLiteral("document.error"),
                      [&](const QVariantMap& p) { errors << p; });
        QVERIFY(s.open(QStringLiteral("stub://pfail.tif")));
        QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 5000);

        s.setCurrentPage(1);
        QTRY_COMPARE_WITH_TIMEOUT(errors.size(), 1, 5000);
        QCOMPARE(errors.last().value(QStringLiteral("page")).toInt(), 1);
        QCOMPARE(s.currentPage(), 0);                       // 停留旧页
        QCOMPARE(s.currentImage().pixel(2, 2), pageColor(0));
        QVERIFY(!s.currentImage().isNull());

        s.setCurrentPage(1);                                // 页失败不进负缓存:可重试
        QTRY_COMPARE_WITH_TIMEOUT(errors.size(), 2, 5000);  // 再次真实解码再次报错
    }
}

// R1/T2.3 Codex 复核(高):放大回清晰失败(文件此刻不可解)不得把「能看
// 降采样」退化为错误态——缓存条目保留、不入负缓存、不发 error、当前帧不动。
void DocumentSessionTest::fullResFailureKeepsDownscaledFrame() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString big = dir.absoluteFilePath(QStringLiteral("fr.png"));
    {
        QImage img(1600, 1200, QImage::Format_RGB32);
        img.fill(Qt::darkCyan);
        QVERIFY(img.save(big, "PNG"));
    }
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DocFullFail"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* doc = ctx.document();
    int errors = 0;
    ctx.eventBus()->subscribe(QStringLiteral("document.error"),
                              [&](const QVariantMap&) { ++errors; });

    doc->setViewportHint(QSize(200, 150));
    QVERIFY(doc->open(big));
    QTRY_VERIFY_WITH_TIMEOUT(doc->currentImage().size() == QSize(400, 300), 5000);

    {   // 损毁源文件:全尺寸重解必败
        QFile f(big);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("broken");
    }
    doc->requestFullResolution();
    QTest::qWait(500);                                   // 让 forceFull 任务落定
    QCOMPARE(doc->currentImage().size(), QSize(400, 300)); // 现帧不动
    QVERIFY(doc->currentIsDownscaled());
    QCOMPARE(errors, 0);                                  // 不发 error 不清画布
}

// R1/T2.3:喂视口提示后,大图按 ≥2× 视口逐级 /2 解码;帧缓存条目携带
// downscaled/fullSize;不喂 hint 行为向后兼容(全尺寸)。
void DocumentSessionTest::viewportHintDownscalesLargeFrame() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString big = dir.absoluteFilePath(QStringLiteral("big.png"));
    {
        QImage img(1600, 1200, QImage::Format_RGB32);
        img.fill(Qt::darkYellow);
        QVERIFY(img.save(big, "PNG"));
    }
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DocHint"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* doc = ctx.document();

    // 未喂 hint:全尺寸(向后兼容)
    QVERIFY(doc->open(big));
    QTRY_VERIFY_WITH_TIMEOUT(!doc->currentImage().isNull(), 5000);
    QCOMPARE(doc->currentImage().size(), QSize(1600, 1200));
    QVERIFY(!doc->currentIsDownscaled());

    // 喂 200×150:1600×1200 → /2 →800×600(两维仍 >2×)→ /2 →400×300(贴合)
    doc->setViewportHint(QSize(200, 150));
    doc->invalidate(big);
    doc->close();
    QVERIFY(doc->open(big));
    QTRY_VERIFY_WITH_TIMEOUT(!doc->currentImage().isNull(), 5000);
    QCOMPARE(doc->currentImage().size(), QSize(400, 300));
    QVERIFY(doc->currentIsDownscaled());
}

// R1/T2.3:读头声明尺寸超硬上限 → 不解码,错误消息定性「image too large」。
void DocumentSessionTest::rejectsOverHardMaxWithMessage() {
    class HugeStubStream : public core::IImageStream {
    public:
        QSize  size() const noexcept override { return {100000, 100000}; }   // 1e10 px
        QImage readFrame(int) override { qFatal("超限图不得进入解码"); return {}; }
    };
    class HugeStubRegistry : public core::IImageSourceRegistry {
    public:
        void registerSource(std::shared_ptr<core::IImageSource>) override {}
        std::unique_ptr<core::IImageStream> open(const QString&) override {
            return std::make_unique<HugeStubStream>();
        }
        QStringList supportedExtensions() const override { return {}; }
        QStringList sourceNames() const override { return {}; }
    };
    HugeStubRegistry reg;
    janus::plugin::EventBus bus;
    core::DocumentSession s(&reg, &bus, nullptr);
    QString message;
    bus.subscribe(QStringLiteral("document.error"), [&](const QVariantMap& p) {
        message = p.value(QStringLiteral("message")).toString();
    });
    QVERIFY(s.open(QStringLiteral("stub://huge")));
    QTRY_COMPARE_WITH_TIMEOUT(message, QStringLiteral("image too large"), 5000);
    QVERIFY(s.currentImage().isNull());
}

// R1/T2.3:requestFullResolution——降采样帧经 Current 通道全尺寸重解,
// opened 替换且缓存覆盖(downscaled 归 false)。
void DocumentSessionTest::requestFullResolutionRestores() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString big = dir.absoluteFilePath(QStringLiteral("full.png"));
    {
        QImage img(1600, 1200, QImage::Format_RGB32);
        img.fill(Qt::darkMagenta);
        QVERIFY(img.save(big, "PNG"));
    }
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DocFullRes"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* doc = ctx.document();

    doc->setViewportHint(QSize(200, 150));
    QVERIFY(doc->open(big));
    QTRY_VERIFY_WITH_TIMEOUT(!doc->currentImage().isNull(), 5000);
    QVERIFY(doc->currentIsDownscaled());

    doc->requestFullResolution();
    QTRY_VERIFY_WITH_TIMEOUT(doc->currentImage().size() == QSize(1600, 1200), 5000);
    QVERIFY(!doc->currentIsDownscaled());   // 缓存覆盖为全尺寸条目
}

// R1/T4.3:解码期间文件被改写——解码前后 stamp(mtime/size)不一致时
// 结果整体丢弃(旧字节配新戳会让后台复核误判新鲜),发「文件已变化」
// 错误且**不登记负缓存**(文件并非坏,watcher/重开可解)。
void DocumentSessionTest::dropsFrameWhenFileChangesMidDecode() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString path = makePng(dir, QStringLiteral("mid.png"));   // 真文件供 stat

    SlowStubRegistry reg(150);   // 解码窗口 150ms,期间改写文件
    janus::plugin::EventBus bus;
    core::DocumentSession s(&reg, &bus, nullptr);
    int errors = 0;
    bus.subscribe(QStringLiteral("document.error"),
                  [&](const QVariantMap&) { ++errors; });

    QVERIFY(s.open(path));
    QTest::qWait(40);                    // 解码已开跑(stamp1 已取)
    {                                    // 改写:mtime/size 变化
        QImage other(64, 48, QImage::Format_RGB32);
        other.fill(Qt::magenta);
        QVERIFY(other.save(path, "PNG"));
    }
    QTRY_COMPARE_WITH_TIMEOUT(errors, 1, 5000);
    QVERIFY(s.currentImage().isNull());              // 帧被弃
    QCOMPARE(s.failCacheSizeForTest(), 0);           // 不登记负缓存
}

// R1/T4.3(Codex 复核高级项收敛):命中立即显示(快路径不变),后台复核
// stamp 不符→**只作废缓存**(不自动重开:重开走完整导航路径会异步清撤销/
// 覆盖编辑)。断言:复核后重开不再命中旧帧,解出新帧。
void DocumentSessionTest::cachedHitRevalidatesStampInBackground() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    QString path;
    {
        QImage red(16, 16, QImage::Format_RGB32);
        red.fill(QColor(200, 0, 0));
        path = dir.absoluteFilePath(QStringLiteral("swap.png"));
        QVERIFY(red.save(path, "PNG"));
    }

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DocStamp"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* doc = ctx.document();

    QVERIFY(doc->open(path));
    QTRY_VERIFY_WITH_TIMEOUT(!doc->currentImage().isNull(), 5000);
    QCOMPARE(doc->currentImage().pixelColor(4, 4), QColor(200, 0, 0));

    QTest::qWait(20);   // 保证新写入的 mtime 与旧值可区分(文件系统粒度)
    {                    // 外部改写(无 invalidate/watcher 参与)
        QImage blue(16, 16, QImage::Format_RGB32);
        blue.fill(QColor(0, 0, 200));
        QVERIFY(blue.save(path, "PNG"));
    }
    doc->close();
    QVERIFY(doc->open(path));            // 命中旧帧:立即显示(快路径)
    QVERIFY(!doc->currentImage().isNull());
    QCOMPARE(doc->currentImage().pixelColor(4, 4), QColor(200, 0, 0));   // 旧帧

    // 后台复核发现 stamp 不符 → 作废缓存(当前显示不受打扰);
    // 下次重开走 miss 解出新帧(不再命中旧缓存)。
    QTest::qWait(300);                   // 让低优先复核任务落定
    QCOMPARE(doc->currentImage().pixelColor(4, 4), QColor(200, 0, 0));   // 未被打扰
    doc->close();
    QVERIFY(doc->open(path));
    QTRY_VERIFY_WITH_TIMEOUT(
        doc->currentImage().pixelColor(4, 4) == QColor(0, 0, 200), 5000);
}

// R1/T4.1 Codex 复核(中):好/坏混排目录中,邻居预读会对 TTL 内已知
// 坏文件反复重走解码链——prefetch 路径必须同样查负缓存(静默跳过,
// 不发事件;Current 仍由 open() 同步发 error)。
void DocumentSessionTest::prefetchSkipsNegativeCachedFailure() {
    SlowStubRegistry reg(10);
    core::DocumentSession s(&reg, nullptr, nullptr);

    QVERIFY(s.open(QStringLiteral("stub://bad1")));
    QTRY_COMPARE_WITH_TIMEOUT(s.statsForTest().decodeStarted, qint64(1), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(s.failCacheSizeForTest(), 1, 5000);   // 已登记

    s.prefetch({QStringLiteral("stub://bad1")});    // TTL 内预读:静默跳过
    QTest::qWait(100);                              // 若误提交,10ms 桩早已开跑
    QCOMPARE(s.statsForTest().decodeStarted, qint64(1));
}

// R1/T4.1 Codex 复核(低):负缓存登记时机会性清过期项+容量上限——
// 扫大量唯一坏文件不无界驻留。
void DocumentSessionTest::failCachePrunesExpiredOnInsert() {
    SlowStubRegistry reg(10);
    core::DocumentSession s(&reg, nullptr, nullptr);
    s.setFailureTtlForTest(50);

    QVERIFY(s.open(QStringLiteral("stub://bad1")));
    QTRY_COMPARE_WITH_TIMEOUT(s.failCacheSizeForTest(), 1, 5000);
    QTest::qWait(80);                               // bad1 条目过期

    s.close();
    QVERIFY(s.open(QStringLiteral("stub://bad2"))); // 登记 bad2 时顺手 GC bad1
    QTRY_COMPARE_WITH_TIMEOUT(s.failCacheSizeForTest(), 1, 5000);
}

// R1/T4.1:坏文件解码失败入负缓存——TTL 内重开同路径不再触发解码,
// 同步发 document.error(payload 带 cached=true);invalidate 清除立即
// 可重试;TTL 过期自动重试。红:无负缓存时每次 open 都重走解码。
void DocumentSessionTest::failureNegativeCacheAvoidsRedecode() {
    SlowStubRegistry reg(10);
    janus::plugin::EventBus bus;
    core::DocumentSession s(&reg, &bus, nullptr);

    int errors = 0, cachedErrors = 0;
    bus.subscribe(QStringLiteral("document.error"), [&](const QVariantMap& p) {
        ++errors;
        if (p.value(QStringLiteral("cached")).toBool()) ++cachedErrors;
    });

    // 首次:异步解码失败 → error(非 cached)
    QVERIFY(s.open(QStringLiteral("stub://bad1")));
    QTRY_COMPARE_WITH_TIMEOUT(errors, 1, 5000);
    QCOMPARE(cachedErrors, 0);
    QCOMPARE(s.statsForTest().decodeStarted, qint64(1));

    // TTL 内重开:同步 error(cached=true),不再解码
    s.close();
    QVERIFY(s.open(QStringLiteral("stub://bad1")));
    QCOMPARE(errors, 2);                            // 同步路径,无需泵
    QCOMPARE(cachedErrors, 1);
    QCOMPARE(s.statsForTest().decodeStarted, qint64(1));

    // invalidate 清负缓存:立即可重试(再次真解码)
    s.invalidate(QStringLiteral("stub://bad1"));
    QVERIFY(s.open(QStringLiteral("stub://bad1")));
    QTRY_COMPARE_WITH_TIMEOUT(errors, 3, 5000);
    QCOMPARE(s.statsForTest().decodeStarted, qint64(2));
    QCOMPARE(cachedErrors, 1);

    // TTL 过期自动重试
    s.setFailureTtlForTest(50);
    s.close();
    QVERIFY(s.open(QStringLiteral("stub://bad2")));
    QTRY_COMPARE_WITH_TIMEOUT(errors, 4, 5000);     // bad2 首败
    QTest::qWait(80);                               // 越过 50ms TTL
    s.close();
    QVERIFY(s.open(QStringLiteral("stub://bad2")));
    QTRY_COMPARE_WITH_TIMEOUT(errors, 5, 5000);
    QCOMPARE(s.statsForTest().decodeStarted, qint64(4));   // bad2 解了两次
}

// R1/T3.2 Codex 复核(中):旧代 skip 回投若无条件 remove(path),会误删
// invalidate 后重开的同路径新一代 in-flight 条目并重复补提——同路径双解码
// 双 opened。序列:open(P)旧代排队→open(Q)使其过期→invalidate(P)清旧
// 条目→open(P)建新条目→旧 P 开跑 skip 回投:必须按 navGen 匹配才清理。
void DocumentSessionTest::staleSkipDoesNotEvictNewInFlight() {
    SlowStubRegistry reg(60);
    core::DocumentSession s(&reg, nullptr, nullptr);
    s.setDecodeThreads(1);

    s.prefetch({QStringLiteral("stub://hold")});    // 占住唯一线程
    QVERIFY(s.open(QStringLiteral("stub://P")));    // 旧代 Current,排队
    QVERIFY(s.open(QStringLiteral("stub://Q")));    // P 过期
    s.invalidate(QStringLiteral("stub://P"));       // 清旧 in-flight[P]
    QVERIFY(s.open(QStringLiteral("stub://P")));    // 新一代 in-flight[P]

    QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 8000);
    QCOMPARE(s.currentPath(), QStringLiteral("stub://P"));
    // 泵空尾部任务后精确对账:实际解码仅 hold+新P(旧P/Q 均 skip);
    // 误删+重复补提会多解一次(decodeStarted==3)且再发一次 opened。
    QTest::qWait(300);
    const auto st = s.statsForTest();
    QCOMPARE(st.decodeStarted, qint64(2));
    QCOMPARE(st.skipped, qint64(2));
}

// R1/T3.2:单线程池下,排队中的 Current 必须插到排队中的 Prefetch 之前
// (QThreadPool priority)。红:FIFO 无优先级时 p3 要等 p2 解完才开跑。
void DocumentSessionTest::currentDecodePreemptsPrefetchQueue() {
    SlowStubRegistry reg(60);
    core::DocumentSession s(&reg, nullptr, nullptr);
    s.setDecodeThreads(1);

    s.prefetch({QStringLiteral("stub://p1")});   // 立即占住唯一线程
    s.prefetch({QStringLiteral("stub://p2")});   // 排队(Prefetch,低优先)
    QVERIFY(s.open(QStringLiteral("stub://p3"))); // 排队(Current,高优先)

    QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 5000);
    // 尾账:泵到 3 次解码全落地后,断言开跑顺序 p1→p3→p2(Current 插队;
    // 顺序不受 GUI 回投观察延迟影响,慢机稳定)。
    QTRY_COMPARE_WITH_TIMEOUT(s.statsForTest().decodeFinished, qint64(3), 5000);
    QCOMPARE(reg.openOrder(),
             (QStringList{QStringLiteral("stub://p1"), QStringLiteral("stub://p3"),
                          QStringLiteral("stub://p2")}));
}

void DocumentSessionTest::burstKeepsOnlyLatestUnsubmittedCurrent() {
    GatedRegistry registry;
    const auto hold = registry.state(QStringLiteral("stub://hold"));
    hold->holdRead.store(true);
    core::DocumentSession session(&registry, nullptr, nullptr);
    const auto release = qScopeGuard([&] { registry.releaseAll(); });
    session.setDecodeThreads(1);
    session.prefetch({QStringLiteral("stub://hold")});
    QTRY_COMPARE(hold->reads.load(), 1);
    for (int i = 0; i < 1000; ++i) {
        QVERIFY(session.open(QStringLiteral("stub://burst-%1").arg(i)));
        QCOMPARE(session.queuedDecodesForTest(), 1);
        QCOMPARE(session.submittedDecodesForTest(), 1);
    }
    QCOMPARE(session.statsForTest().skipped, qint64(999));
    QCOMPARE(session.statsForTest().decodeStarted, qint64(1));
    hold->holdRead.store(false);
    QTRY_VERIFY(session.idleForDiagnostics());
    QCOMPARE(session.currentPath(), QStringLiteral("stub://burst-999"));
    QVERIFY(!session.currentImage().isNull());
    QCOMPARE(session.statsForTest().decodeStarted, qint64(2));
    QCOMPARE(session.statsForTest().decodeFinished, qint64(2));
    QCOMPARE(registry.state(QStringLiteral("stub://burst-0"))->opens.load(), 0);
    QCOMPARE(registry.state(QStringLiteral("stub://burst-999"))->opens.load(), 1);
    QVERIFY(!hold->timedOut.load());
}

void DocumentSessionTest::repeatedPendingPathReusesActiveDecode() {
    GatedRegistry registry;
    const auto gate = registry.state(QStringLiteral("stub://same"));
    gate->holdRead.store(true);
    plugin::EventBus bus;
    int opened = 0;
    bus.subscribe(QString::fromUtf8(core::topics::kDocumentOpened), [&](const QVariantMap&) { ++opened; });
    core::DocumentSession session(&registry, &bus, nullptr);
    const auto release = qScopeGuard([&] { registry.releaseAll(); });
    QVERIFY(session.open(QStringLiteral("stub://same")));
    QTRY_COMPARE(gate->reads.load(), 1);
    const auto revision = session.stateRevision();
    for (int i = 0; i < 50; ++i) QVERIFY(session.open(QStringLiteral("stub://same")));
    QVERIFY(session.stateRevision() > revision);
    QCOMPARE(session.queuedDecodesForTest(), 0);
    QCOMPARE(session.submittedDecodesForTest(), 1);
    gate->holdRead.store(false);
    QTRY_VERIFY(session.idleForDiagnostics());
    QCOMPARE(opened, 1);
    QCOMPARE(gate->opens.load(), 1);
    QCOMPARE(gate->reads.load(), 1);
    QCOMPARE(session.statsForTest().decodeStarted, qint64(1));
    QCOMPARE(session.currentImage().format(), QImage::Format_RGBA64);
    QCOMPARE(session.currentImage().pixelColor(0, 0), QColor(20, 40, 60, 81));
    QCOMPARE(session.currentImage().colorSpace(), QColorSpace(QColorSpace::SRgb));
    QVERIFY(!gate->timedOut.load());
}

void DocumentSessionTest::repeatedPendingPageReusesActiveDecode() {
    GatedRegistry registry;
    const auto gate = registry.state(QStringLiteral("stub://pages"));
    core::DocumentSession session(&registry, nullptr, nullptr);
    const auto release = qScopeGuard([&] { registry.releaseAll(); });
    QVERIFY(session.open(QStringLiteral("stub://pages")));
    QTRY_VERIFY(session.idleForDiagnostics());
    QCOMPARE(session.pageCount(), 3);
    gate->holdRead.store(true);
    session.setCurrentPage(1);
    QTRY_COMPARE(gate->reads.load(), 2);
    for (int i = 0; i < 50; ++i) session.setCurrentPage(1);
    QCOMPARE(session.currentPage(), 0); // Commit remains atomic until completion.
    gate->holdRead.store(false);
    QTRY_VERIFY(session.idleForDiagnostics());
    QCOMPARE(gate->reads.load(), 2);
    QCOMPARE(session.currentPage(), 1);
    QCOMPARE(session.currentImage().pixelColor(0, 0), QColor(21, 40, 60, 81));
    QVERIFY(!gate->timedOut.load());
}

void DocumentSessionTest::repeatedPendingPathAfterInvalidateUsesNewGeneration() {
    GatedRegistry registry;
    const auto gate = registry.state(QStringLiteral("stub://changed"));
    gate->holdRead.store(true);
    plugin::EventBus bus;
    int opened = 0;
    bus.subscribe(QString::fromUtf8(core::topics::kDocumentOpened), [&](const QVariantMap&) { ++opened; });
    core::DocumentSession session(&registry, &bus, nullptr);
    const auto release = qScopeGuard([&] { registry.releaseAll(); });
    session.setDecodeThreads(1);
    QVERIFY(session.open(QStringLiteral("stub://changed")));
    QTRY_COMPARE(gate->reads.load(), 1);
    session.invalidate(QStringLiteral("stub://changed"));
    QVERIFY(session.open(QStringLiteral("stub://changed")));
    QCOMPARE(session.queuedDecodesForTest(), 1);
    gate->holdRead.store(false);
    QTRY_VERIFY(session.idleForDiagnostics());
    QCOMPARE(gate->opens.load(), 2);
    QCOMPARE(gate->reads.load(), 2);
    QCOMPARE(opened, 1);
    QCOMPARE(session.statsForTest().staleDropped, qint64(1));
    QVERIFY(!session.currentImage().isNull());
    QVERIFY(!gate->timedOut.load());
}

void DocumentSessionTest::cancelledSourceOpenDoesNotReadFrame() {
    GatedRegistry registry;
    const auto old = registry.state(QStringLiteral("stub://slow-open"));
    old->holdOpen.store(true);
    core::DocumentSession session(&registry, nullptr, nullptr);
    const auto release = qScopeGuard([&] { registry.releaseAll(); });
    session.setDecodeThreads(2);
    QVERIFY(session.open(QStringLiteral("stub://slow-open")));
    QTRY_COMPARE(old->opens.load(), 1);
    QVERIFY(session.open(QStringLiteral("stub://current")));
    old->holdOpen.store(false);
    QTRY_VERIFY(session.idleForDiagnostics());
    QCOMPARE(old->reads.load(), 0);
    QCOMPARE(registry.state(QStringLiteral("stub://current"))->reads.load(), 1);
    QCOMPARE(session.currentPath(), QStringLiteral("stub://current"));
    QVERIFY(!session.currentImage().isNull());
    QVERIFY(!old->timedOut.load());
}

void DocumentSessionTest::closeDropsQueuedCurrentAndReleasesDelivery() {
    GatedRegistry registry;
    const auto old = registry.state(QStringLiteral("stub://closing"));
    old->holdRead.store(true);
    plugin::EventBus bus;
    int opened = 0;
    bus.subscribe(QString::fromUtf8(core::topics::kDocumentOpened), [&](const QVariantMap&) { ++opened; });
    core::DocumentSession session(&registry, &bus, nullptr);
    const auto release = qScopeGuard([&] { registry.releaseAll(); });
    session.setDecodeThreads(1);
    session.setCacheBudget(0, 0);
    QVERIFY(session.open(QStringLiteral("stub://closing")));
    QTRY_COMPARE(old->reads.load(), 1);
    QVERIFY(session.open(QStringLiteral("stub://never-started")));
    QCOMPARE(session.queuedDecodesForTest(), 1);
    session.close();
    QCOMPARE(session.queuedDecodesForTest(), 0);
    QVERIFY(!session.idleForDiagnostics());
    old->holdRead.store(false);
    QTRY_VERIFY(session.idleForDiagnostics());
    QCOMPARE(registry.state(QStringLiteral("stub://never-started"))->opens.load(), 0);
    QCOMPARE(old->liveImages.load(), 0);
    QCOMPARE(opened, 0);
    QVERIFY(session.currentImage().isNull());
    QVERIFY(!old->timedOut.load());
}

// R1/T3.2:快速连按 5 张(不等 opened)——开跑即过期的任务直接放弃
// (skipped 计数),不白跑解码;末图正确显示。每任务恰记一账:
// skipped + decodeStarted == 5。红:无软取消时 skipped 恒 0、全解。
void DocumentSessionTest::burstOpensSkipStaleDecodes() {
    SlowStubRegistry reg(60);
    core::DocumentSession s(&reg, nullptr, nullptr);
    s.setDecodeThreads(1);

    for (int i = 1; i <= 5; ++i)
        QVERIFY(s.open(QStringLiteral("stub://b%1").arg(i)));

    QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 8000);
    QCOMPARE(s.currentPath(), QStringLiteral("stub://b5"));
    const auto st = s.statsForTest();
    QCOMPARE(st.skipped + st.decodeStarted, qint64(5));   // 每 open 恰一账
    QVERIFY2(st.skipped >= 3,                              // b2..b4 必过期
             qPrintable(QStringLiteral("skipped=%1").arg(st.skipped)));
}

// R1/T3.2 竞态钉(设计门中级项):旧代任务 skip 回投在途时,同路径已被
// in-flight 去重拒绝重新提交——onFrameSkipped 清条目后若该路径仍是当前图,
// 必须立即补提 Current,否则无人解码(死等)。
void DocumentSessionTest::skipInFlightThenReopenRecovers() {
    SlowStubRegistry reg(60);
    core::DocumentSession s(&reg, nullptr, nullptr);
    s.setDecodeThreads(1);

    s.prefetch({QStringLiteral("stub://hold")});     // 占住唯一线程 60ms
    QVERIFY(s.open(QStringLiteral("stub://x")));     // gen=G,排队
    QVERIFY(s.open(QStringLiteral("stub://y")));     // gen=G+1:x 的任务将过期
    QVERIFY(s.open(QStringLiteral("stub://x")));     // 回到 x:in-flight 命中被去重

    // x 的旧代任务开跑→skip→补提新代 Current→解码→显示 x。
    QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 8000);
    QCOMPARE(s.currentPath(), QStringLiteral("stub://x"));
    QVERIFY(s.statsForTest().skipped >= 1);          // 旧代确实被跳过
}

// R1/T1.1:SessionStats 计数——未命中/命中/解码起止耗时/陈旧丢弃各就各位;
// skipped 字段本片仅建位(T3.2 软取消启用)。
void DocumentSessionTest::statsTrackHitMissDecodeAndStale() {
    SlowStubRegistry reg(60);   // 60ms:足以让 invalidate 稳定跑在解码完成前
    core::DocumentSession s(&reg, /*bus=*/nullptr, /*logger=*/nullptr);

    const auto st0 = s.statsForTest();
    QCOMPARE(st0.cacheMiss, qint64(0));
    QCOMPARE(st0.cacheHit, qint64(0));
    QCOMPARE(st0.decodeStarted, qint64(0));
    QCOMPARE(st0.decodeFinished, qint64(0));
    QCOMPARE(st0.staleDropped, qint64(0));
    QCOMPARE(st0.skipped, qint64(0));
    QVERIFY(st0.decodeMsLast < 0);   // 尚无解码:哨兵 -1
    QVERIFY(st0.decodeMsMax < 0);

    // 未命中 → 异步解码一次
    QVERIFY(s.open(QStringLiteral("stub://a")));
    QCOMPARE(s.statsForTest().cacheMiss, qint64(1));
    QTRY_VERIFY_WITH_TIMEOUT(!s.currentImage().isNull(), 5000);
    const auto st1 = s.statsForTest();
    QCOMPARE(st1.decodeStarted, qint64(1));
    QCOMPARE(st1.decodeFinished, qint64(1));
    QVERIFY(st1.decodeMsLast >= 0);
    QVERIFY(st1.decodeMsMax >= st1.decodeMsLast);
    QCOMPARE(st1.staleDropped, qint64(0));

    // 重开同路径 → 命中,同步返回,不再解码
    s.close();
    QVERIFY(s.open(QStringLiteral("stub://a")));
    QVERIFY(!s.currentImage().isNull());        // 命中即同步可用
    const auto st2 = s.statsForTest();
    QCOMPARE(st2.cacheHit, qint64(1));
    QCOMPARE(st2.cacheMiss, qint64(1));                 // 未新增
    QCOMPARE(st2.decodeStarted, qint64(1));             // 未新增解码

    // 在飞时 invalidate → 代际不符,结果整体丢弃并计数
    QVERIFY(s.open(QStringLiteral("stub://b")));
    QCOMPARE(s.statsForTest().cacheMiss, qint64(2));
    s.invalidate(QStringLiteral("stub://b"));   // 解码仍在 60ms 睡眠中
    QTRY_COMPARE_WITH_TIMEOUT(s.statsForTest().staleDropped, qint64(1), 5000);
    QCOMPARE(s.statsForTest().skipped, qint64(0));      // T3.2 前恒 0
}

void DocumentSessionTest::asyncOpenEmitsLoadingThenOpened() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString png = makePng(dir, QStringLiteral("a.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DocTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    int loading = 0, opened = 0;
    ctx.eventBus()->subscribe(QStringLiteral("document.loading"), [&](const QVariantMap&) { ++loading; });
    ctx.eventBus()->subscribe(QStringLiteral("document.opened"),  [&](const QVariantMap&) { ++opened; });

    QVERIFY(ctx.document()->open(png));
    QCOMPARE(loading, 1);                                  // open() 同步先发 loading
    QVERIFY(ctx.document()->currentImage().isNull());      // 解码尚未完成
    QTRY_VERIFY_WITH_TIMEOUT(opened == 1, 5000);           // 异步解码完成 -> opened
    QVERIFY(!ctx.document()->currentImage().isNull());
}

// A6:解码线程数极值(负/超大)被钳制,调整前后解码链路都保持可用。
void DocumentSessionTest::setDecodeThreadsExtremesKeepDecoding() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString a = makePng(dir, QStringLiteral("t1.png"));
    const QString b = makePng(dir, QStringLiteral("t2.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DocThreads"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ctx.document()->setDecodeThreads(-3);   // 钳 1:仍能解码
    QVERIFY(ctx.document()->open(a));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    ctx.document()->setDecodeThreads(999);  // 钳 16:仍能解码
    ctx.document()->close();
    QVERIFY(ctx.document()->open(b));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);
}

// 16-bit 源经会话透传不降位深(D2 默认开):16b/16c 已保源头,此处固化
// 会话段。janus::core::isDeepColor 不直接链入本测试,按格式白名单断言。
void DocumentSessionTest::deepFrameFlowsThroughSession() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString png = makeDeepPng(dir, QStringLiteral("deep.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DocDeep"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    QVERIFY(ctx.document()->open(png));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);
    const QImage frame = ctx.document()->currentImage();
    QVERIFY(frame.format() == QImage::Format_RGBX64 ||
            frame.format() == QImage::Format_RGBA64 ||
            frame.format() == QImage::Format_RGBA64_Premultiplied);
    const QImage cmp = frame.convertToFormat(QImage::Format_RGBA64);
    QCOMPARE(reinterpret_cast<const QRgba64*>(cmp.constScanLine(3))[5].red(),
             quint16(51400));
}

void DocumentSessionTest::precisionEscapeHatchDowngrades() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString png = makeDeepPng(dir, QStringLiteral("deep2.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DocHatch"));
    cfg.set(QStringLiteral("edit/precisionPipeline"), false);   // 构造前写定(重启生效语义)
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    QVERIFY(ctx.document()->open(png));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);
    QCOMPARE(ctx.document()->currentImage().format(), QImage::Format_ARGB32);
}

void DocumentSessionTest::prefetchedOpenHitsCacheNoLoading() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString png = makePng(dir, QStringLiteral("b.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DocTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ctx.document()->prefetch({png});
    QTest::qWait(800);   // 让预读后台解码完成（小 PNG，足够）

    int loading = 0, opened = 0;
    ctx.eventBus()->subscribe(QStringLiteral("document.loading"), [&](const QVariantMap&) { ++loading; });
    ctx.eventBus()->subscribe(QStringLiteral("document.opened"),  [&](const QVariantMap&) { ++opened; });

    QVERIFY(ctx.document()->open(png));
    QCOMPARE(opened, 1);     // 命中缓存：同步即 opened
    QCOMPARE(loading, 0);    // 不发 loading
    QVERIFY(!ctx.document()->currentImage().isNull());
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(DocumentSession) {
    QCoreApplication app(argc, argv);
    DocumentSessionTest tc;
    return QTest::qExec(&tc, argc, argv);
}
// P11 切片 4 回归：文件被外部/工具重写后，invalidate 必须丢弃陈旧缓存帧，
// close+open 后解码出新像素（FrameCache 仅按路径作键）。
void DocumentSessionTest::invalidateDropsStaleFrameAfterFileRewrite() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString path = dir.absoluteFilePath(QStringLiteral("c.png"));
    {
        QImage red(8, 8, QImage::Format_RGB32);
        red.fill(QColor(200, 0, 0));
        QVERIFY(red.save(path, "PNG"));
    }

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DocTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* doc = ctx.document();

    QVERIFY(doc->open(path));
    QTRY_VERIFY_WITH_TIMEOUT(!doc->currentImage().isNull(), 5000);
    QCOMPARE(doc->currentImage().pixelColor(4, 4), QColor(200, 0, 0));

    // 文件被重写为蓝色。
    {
        QImage blue(8, 8, QImage::Format_RGB32);
        blue.fill(QColor(0, 0, 200));
        QVERIFY(blue.save(path, "PNG"));
    }

    doc->invalidate(path);
    doc->close();
    QVERIFY(doc->open(path));
    QTRY_VERIFY_WITH_TIMEOUT(!doc->currentImage().isNull(), 5000);
    QCOMPARE(doc->currentImage().pixelColor(4, 4), QColor(0, 0, 200));
}

// 回归（Codex review P2）：解码仍在飞行时 invalidate——旧字节解出的结果必须
// 按代丢弃，不得回填缓存或覆盖重读后的新帧。
void DocumentSessionTest::invalidateDropsInFlightDecode() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString path = dir.absoluteFilePath(QStringLiteral("race.png"));
    {
        QImage red(64, 64, QImage::Format_RGB32);
        red.fill(QColor(200, 0, 0));
        QVERIFY(red.save(path, "PNG"));
    }

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DocTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* doc = ctx.document();

    // 发起解码后立刻重写文件并 invalidate + 重开：飞行中的旧解码（可能读到
    // 红色旧字节）必须被丢弃，最终帧只能是蓝色。
    QVERIFY(doc->open(path));
    {
        QImage blue(64, 64, QImage::Format_RGB32);
        blue.fill(QColor(0, 0, 200));
        QVERIFY(blue.save(path, "PNG"));
    }
    doc->invalidate(path);
    doc->close();
    QVERIFY(doc->open(path));

    QTRY_VERIFY_WITH_TIMEOUT(!doc->currentImage().isNull(), 5000);
    QCOMPARE(doc->currentImage().pixelColor(32, 32), QColor(0, 0, 200));
    // 静置片刻：若旧飞行结果迟到且未被代际丢弃，会把当前帧改回红色。
    QTest::qWait(300);
    QCOMPARE(doc->currentImage().pixelColor(32, 32), QColor(0, 0, 200));
}

namespace {
// 审查 H4 片3:readFrame 抛异常的桩——验证 decode 的异常边界不 terminate。
class ThrowingStubStream : public core::IImageStream {
public:
    QSize  size() const noexcept override { return {8, 8}; }
    QImage readFrame(int) override { throw std::runtime_error("decode boom"); }
};
class ThrowingStubRegistry : public core::IImageSourceRegistry {
public:
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        return std::make_unique<ThrowingStubStream>();
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("png")}; }
    QStringList sourceNames() const override { return {QStringLiteral("throwing-stub")}; }
};
// 复审片3:registry->open 直接抛异常(decode 首步即抛)。
class OpenThrowsRegistry : public core::IImageSourceRegistry {
public:
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        throw std::runtime_error("open boom");
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("png")}; }
    QStringList sourceNames() const override { return {QStringLiteral("open-throw")}; }
};
// 复审片3 P3-5:readFrame 抛**非 std::exception**——验证 decode 的 catch(...) 兜底。
class NonStdThrowStream : public core::IImageStream {
public:
    QSize  size() const noexcept override { return {8, 8}; }
    QImage readFrame(int) override { throw 42; }
};
class NonStdThrowRegistry : public core::IImageSourceRegistry {
public:
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        return std::make_unique<NonStdThrowStream>();
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("png")}; }
    QStringList sourceNames() const override { return {QStringLiteral("nonstd-throw")}; }
};
}  // namespace

// 审查 H4 片3:解码在 worker/sync 触碰第三方 stream 方法抛异常——被 decode 的异常
// 边界捕获→空帧,不穿透 worker(否则 std::terminate)。进程存活+空帧即证隔离。
void DocumentSessionTest::decodeIsolatesThrowingStream() {
    ThrowingStubRegistry reg;
    plugin::EventBus bus;
    core::DocumentSession s(&reg, &bus, nullptr);
    QVERIFY(s.open(QStringLiteral("stub://throw.png")));
    const auto intentRevision = s.stateRevision();
    QTRY_VERIFY_WITH_TIMEOUT(s.stateRevision() > intentRevision, 5000);
    // 同步 decode:抛异常流被隔离→空帧(确定性,若未捕获则 propagate→测试崩)。
    QVERIFY(s.decodeCurrentFullSync().isNull());
    // 异步 worker:等 decodeFinished 递增证 worker 确已跑完 decode(复审 P3-5:不再
    // 用固定等待,避免 worker 未跑也「成立」);跑完后当前帧仍空即证异常被隔离。
    QTRY_VERIFY_WITH_TIMEOUT(s.statsForTest().decodeFinished >= 1, 5000);
    QVERIFY(s.currentImage().isNull());
}

// 复审片3:registry->open 抛异常(decode 首步)、以及 readFrame 抛非 std::exception
// (catch(...) 兜底)——均被 decode 异常边界隔离→空帧,不穿透。
void DocumentSessionTest::decodeIsolatesOpenThrowAndNonStd() {
    plugin::EventBus bus;
    {
        OpenThrowsRegistry reg;
        core::DocumentSession s(&reg, &bus, nullptr);
        QVERIFY(s.open(QStringLiteral("stub://openthrow.png")));
        const auto intentRevision = s.stateRevision();
        QTRY_VERIFY_WITH_TIMEOUT(s.stateRevision() > intentRevision, 5000);
        QVERIFY(s.decodeCurrentFullSync().isNull());
        QTRY_VERIFY_WITH_TIMEOUT(s.statsForTest().decodeFinished >= 1, 5000);
        QVERIFY(s.currentImage().isNull());
    }
    {
        NonStdThrowRegistry reg;
        core::DocumentSession s(&reg, &bus, nullptr);
        QVERIFY(s.open(QStringLiteral("stub://nonstd.png")));
        const auto intentRevision = s.stateRevision();
        QTRY_VERIFY_WITH_TIMEOUT(s.stateRevision() > intentRevision, 5000);
        QVERIFY(s.decodeCurrentFullSync().isNull());   // catch(...) 兜底非 std 抛出
        QTRY_VERIFY_WITH_TIMEOUT(s.statsForTest().decodeFinished >= 1, 5000);
        QVERIFY(s.currentImage().isNull());
    }
}

void DocumentSessionTest::precomputesAndCachesCurrentHasNonOpaqueAlpha() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QDir dir(tmp.path());

    const QString opaquePath = dir.absoluteFilePath(QStringLiteral("opaque.png"));
    {
        QImage opaque(16, 12, QImage::Format_ARGB32);
        opaque.fill(QColor(40, 80, 120, 255));
        QVERIFY(opaque.save(opaquePath, "PNG"));
    }
    const QString alphaPath = dir.absoluteFilePath(QStringLiteral("translucent.png"));
    {
        QImage translucent(16, 12, QImage::Format_ARGB32);
        translucent.fill(QColor(40, 80, 120, 255));
        translucent.setPixelColor(15, 11, QColor(40, 80, 120, 128));
        QVERIFY(translucent.save(alphaPath, "PNG"));
    }

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("DocumentSessionPrecomputedAlpha"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* doc = ctx.document();
    QVERIFY(doc != nullptr);
    QVERIFY(!doc->currentHasNonOpaqueAlpha().has_value());

    // Async worker decode of opaque PNG -> cached verdict false.
    QVERIFY(doc->open(opaquePath));
    QTRY_VERIFY_WITH_TIMEOUT(!doc->currentImage().isNull(), 5000);
    QCOMPARE(doc->currentHasNonOpaqueAlpha(), std::optional<bool>(false));

    // Async worker decode of translucent PNG -> cached verdict true.
    QVERIFY(doc->open(alphaPath));
    QTRY_VERIFY_WITH_TIMEOUT(
        doc->currentHasNonOpaqueAlpha() == std::optional<bool>(true), 5000);
    QVERIFY(!doc->currentImage().isNull());

    // Re-open opaquePath hits FrameCache synchronously with precomputed verdict preserved.
    QVERIFY(doc->open(opaquePath));
    QVERIFY(!doc->currentImage().isNull());
    QCOMPARE(doc->currentHasNonOpaqueAlpha(), std::optional<bool>(false));

    // Close resets verdict to nullopt.
    doc->close();
    QVERIFY(!doc->currentHasNonOpaqueAlpha().has_value());

    // Failed decode (negative path) leaves verdict at nullopt.
    SlowStubRegistry badReg(1);
    plugin::EventBus bus;
    core::DocumentSession badSession(&badReg, &bus, nullptr);
    QVERIFY(badSession.open(QStringLiteral("stub://bad.png")));
    QTRY_VERIFY_WITH_TIMEOUT(badSession.statsForTest().decodeFinished >= 1, 5000);
    QVERIFY(badSession.currentImage().isNull());
    QVERIFY(!badSession.currentHasNonOpaqueAlpha().has_value());
}

#include "DocumentSessionTest.moc"
