// F35 片5 E2E:MainWindow 手势派发(快照校验/守卫/门控/refresh 真值)。
// simulateGestureForTest = 派发集成缝(设计 §5);事件链保真在组件级
// ImageViewGestureTest。
#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"

#include <QtTest>
#include <QApplication>
#include <QDir>
#include <QImage>
#include <QTemporaryDir>

#include <memory>

using namespace janus;

namespace {

QString writeImage(const QDir& dir, const QString& name, const QColor& color) {
    QImage image(64, 48, QImage::Format_RGB32);
    image.fill(color);
    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, "PNG")) qFatal("write %s failed", qPrintable(path));
    return path;
}

class FakeConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& def = {}) const override {
        return values.value(k, def);
    }
    void set(const QString& k, const QVariant& v) override { values.insert(k, v); }
    void remove(const QString& k) override { values.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

struct Env {
    FakeConfig cfg;
    std::unique_ptr<core::CoreContext> ctx;
    Env() {
        ctx = std::make_unique<core::CoreContext>(
            &base::Logger::instance(), &cfg);
        ctx->registerBuiltinImageSources();
    }
};

const QVector<QPoint> kStrokeR{{100, 100}, {150, 100}, {220, 100}};
const QVector<QPoint> kStrokeUD{{100, 200}, {100, 120}, {100, 220}};
const QVector<QPoint> kStrokeDR{{100, 100}, {100, 170}, {200, 170}};

}  // namespace

class MainWindowGestureTest : public QObject {
    Q_OBJECT
private slots:
    void gestureNextNavigates();
    void staleDocumentSnapshotDropsDelete();
    void closeGestureClosesWithoutCrash();
    void refreshReloadsChangedPixels();
    void disabledGestureDoesNothing();
    void deleteWithoutDocumentIsGatedNoop();
};

void MainWindowGestureTest::gestureNextNavigates() {
    QTemporaryDir dir;
    const QString a = writeImage(QDir(dir.path()), QStringLiteral("a.png"), Qt::red);
    writeImage(QDir(dir.path()), QStringLiteral("b.png"), Qt::blue);
    Env env;
    ui::MainWindow w(env.ctx.get());
    w.show();
    w.openImage(a);
    QTRY_COMPARE_WITH_TIMEOUT(w.shownPathForTest(), a, 5000);
    // 目录扫描就绪后 R=next 才有邻图可去。
    QTRY_VERIFY_WITH_TIMEOUT(
        env.ctx->navigator() && env.ctx->navigator()->entries().size() == 2,
        5000);
    // 经 ImageView 模拟缝(反射定位:类未导出,objectName+invokeMethod)。
    auto* view = w.findChild<QWidget*>(QStringLiteral("imageCanvas"));
    QVERIFY(view);
    QMetaObject::invokeMethod(view, "simulateGestureForTest",
                              Q_ARG(QVector<QPoint>, kStrokeR));
    QTRY_VERIFY_WITH_TIMEOUT(
        w.shownPathForTest().endsWith(QStringLiteral("b.png")), 5000);
}

void MainWindowGestureTest::staleDocumentSnapshotDropsDelete() {
    QTemporaryDir dir;
    const QString a = writeImage(QDir(dir.path()), QStringLiteral("a.png"), Qt::red);
    const QString b = writeImage(QDir(dir.path()), QStringLiteral("del_b.png"), Qt::blue);
    Env env;
    env.cfg.set(QStringLiteral("ui/gestures/initialized"), true);
    env.cfg.set(QStringLiteral("ui/gestures/mappings"),
                QStringList{QStringLiteral("R=delete")});
    ui::MainWindow w(env.ctx.get());
    w.show();
    w.openImage(a);
    QTRY_COMPARE_WITH_TIMEOUT(w.shownPathForTest(), a, 5000);
    auto* view = w.findChild<QWidget*>(QStringLiteral("imageCanvas"));
    QVERIFY(view);
    QMetaObject::invokeMethod(view, "simulateGestureForTest",
                              Q_ARG(QVector<QPoint>, kStrokeR));
    // 排队执行前文档层换图(设计 T6 场景:currentPath 先漂,旧帧仍显示)
    // ——双快照必须把 delete 丢弃,a 与 b 都不得被删。
    QVERIFY(env.ctx->document()->open(b));
    QTest::qWait(200);
    QVERIFY(QFile::exists(a));
    QVERIFY(QFile::exists(b));
}

void MainWindowGestureTest::closeGestureClosesWithoutCrash() {
    QTemporaryDir dir;
    const QString a = writeImage(QDir(dir.path()), QStringLiteral("a.png"), Qt::red);
    Env env;
    ui::MainWindow w(env.ctx.get());
    w.show();
    w.openImage(a);
    QTRY_COMPARE_WITH_TIMEOUT(w.shownPathForTest(), a, 5000);
    auto* view = w.findChild<QWidget*>(QStringLiteral("imageCanvas"));
    QMetaObject::invokeMethod(view, "simulateGestureForTest",
                              Q_ARG(QVector<QPoint>, kStrokeDR));   // DR=close
    QTRY_VERIFY_WITH_TIMEOUT(
        !env.ctx->document() || !env.ctx->document()->isOpen(), 5000);
    // 手势栈已收尾,排队执行关档,不崩即过(设计 T6 queued 语义)。
}

void MainWindowGestureTest::refreshReloadsChangedPixels() {
    QTemporaryDir dir;
    const QString a = writeImage(QDir(dir.path()), QStringLiteral("a.png"), Qt::red);
    Env env;
    ui::MainWindow w(env.ctx.get());
    w.show();
    w.openImage(a);
    QTRY_COMPARE_WITH_TIMEOUT(w.shownPathForTest(), a, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(
        env.ctx->document()->currentImage().pixelColor(5, 5) == QColor(Qt::red),
        5000);
    writeImage(QDir(dir.path()), QStringLiteral("a.png"), Qt::blue);   // 外部改写
    auto* view = w.findChild<QWidget*>(QStringLiteral("imageCanvas"));
    QMetaObject::invokeMethod(view, "simulateGestureForTest",
                              Q_ARG(QVector<QPoint>, kStrokeUD));   // UD=refresh
    // 二审中3 真值:不 invalidate 会命中帧缓存仍红;正规链后必须见蓝。
    QTRY_VERIFY_WITH_TIMEOUT(
        env.ctx->document()->isOpen()
            && env.ctx->document()->currentImage().pixelColor(5, 5)
                   == QColor(Qt::blue),
        5000);
}

void MainWindowGestureTest::disabledGestureDoesNothing() {
    QTemporaryDir dir;
    const QString a = writeImage(QDir(dir.path()), QStringLiteral("a.png"), Qt::red);
    writeImage(QDir(dir.path()), QStringLiteral("b.png"), Qt::blue);
    Env env;
    env.cfg.set(QStringLiteral("ui/gestures/enabled"), false);
    ui::MainWindow w(env.ctx.get());
    w.show();
    w.openImage(a);
    QTRY_COMPARE_WITH_TIMEOUT(w.shownPathForTest(), a, 5000);
    auto* view = w.findChild<QWidget*>(QStringLiteral("imageCanvas"));
    QMetaObject::invokeMethod(view, "simulateGestureForTest",
                              Q_ARG(QVector<QPoint>, kStrokeR));
    QTest::qWait(200);
    QCOMPARE(w.shownPathForTest(), a);   // 禁用:零动作
}

void MainWindowGestureTest::deleteWithoutDocumentIsGatedNoop() {
    Env env;
    env.cfg.set(QStringLiteral("ui/gestures/initialized"), true);
    env.cfg.set(QStringLiteral("ui/gestures/mappings"),
                QStringList{QStringLiteral("R=delete")});
    ui::MainWindow w(env.ctx.get());
    w.show();
    auto* view = w.findChild<QWidget*>(QStringLiteral("imageCanvas"));
    QVERIFY(view);
    QMetaObject::invokeMethod(view, "simulateGestureForTest",
                              Q_ARG(QVector<QPoint>, kStrokeR));
    QTest::qWait(150);   // QAction 门控:无文档时 m_deleteAct 禁用,no-op 不崩
    QVERIFY(true);
}

QTEST_MAIN(MainWindowGestureTest)
#include "MainWindowGestureTest.moc"
