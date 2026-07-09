#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "DocumentSession.h"   // R1/T1.1:直测具体类统计(源已编入本目标)
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/EventBus.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QStringList>
#include <QTemporaryDir>
#include <QThread>
#include <QVariantMap>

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
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        return std::make_unique<SlowStubStream>(m_delayMs);
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("png")}; }
    QStringList sourceNames() const override { return {QStringLiteral("slow-stub")}; }
private:
    int m_delayMs;
};
}  // namespace

class DocumentSessionTest : public QObject {
    Q_OBJECT
private slots:
    void asyncOpenEmitsLoadingThenOpened();
    void prefetchedOpenHitsCacheNoLoading();
    void invalidateDropsStaleFrameAfterFileRewrite();
    void invalidateDropsInFlightDecode();
    void setDecodeThreadsExtremesKeepDecoding();   // A6:极值钳制不瘫痪
    void deepFrameFlowsThroughSession();           // 16d:高位深帧透传固化
    void precisionEscapeHatchDowngrades();         // 16d:逃生舱关=全链降 8(D2)
    void statsTrackHitMissDecodeAndStale();        // R1/T1.1:统计计数器
};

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

int main(int argc, char** argv) {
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

#include "DocumentSessionTest.moc"
