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
}  // namespace

class DocumentSessionTest : public QObject {
    Q_OBJECT
private slots:
    void asyncOpenEmitsLoadingThenOpened();
    void prefetchedOpenHitsCacheNoLoading();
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
#include "DocumentSessionTest.moc"
