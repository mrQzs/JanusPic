#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/EventBus.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QStringList>
#include <QTemporaryDir>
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
};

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
