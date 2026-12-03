// 端到端：真实 MainWindow + ImageView，回归鸟瞰浮层的显隐 / 中心化 / 启用切换 / 持久化。
// 这些是切片 3c 的 §9 验收点，原本只能手动核对，这里用 offscreen QApplication 自动化。

#include "janus/ui/MainWindow.h"

#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QGraphicsView>
#include <QImage>
#include <QMenu>
#include <QMenuBar>
#include <QPixmap>
#include <QSettings>
#include <QTemporaryDir>
#include <QWidget>

using namespace janus;

namespace {

// 找到 MainWindow 里那只 AerialOverlay 实例（私有于 ui/src，按 objectName 之外的可观察属性识别）。
// AerialOverlay 是 QWidget；先取 ImageView 的 viewport，从其子 QWidget 中挑出尺寸非空、非
// QGraphicsView 自己的滚动条/视口本身的那只——简单做法：所有 isWidgetType 的“非滚动条”子项里，
// 找有自定义类名 'AerialOverlay' 的。
QWidget* findOverlay(QWidget* root) {
    const auto kids = root->findChildren<QWidget*>();
    for (QWidget* w : kids) {
        if (qstrcmp(w->metaObject()->className(), "janus::ui::AerialOverlay") == 0)
            return w;
    }
    return nullptr;
}

QString writeImage(const QDir& dir, const QString& name, int w, int h, QColor c) {
    QImage im(w, h, QImage::Format_RGB32);
    im.fill(c);
    const QString p = dir.absoluteFilePath(name);
    if (!im.save(p, "PNG")) {
        qFatal("failed to write test image: %s", qPrintable(p));
    }
    return p;
}

void resetTestSettings(const QString& application, bool overlayEnabled) {
    QSettings settings(QSettings::IniFormat,
                       QSettings::UserScope,
                       QStringLiteral("JanusPicTest"),
                       application);
    settings.clear();
    settings.setValue(QStringLiteral("ui/overlayEnabled"), overlayEnabled);
    settings.sync();
}

}  // namespace

class AerialOverlayE2ETest : public QObject {
    Q_OBJECT
private slots:
    void hidesOnFitShowsOnActualSize();
    void clickRecentersMainView();
    void disabledKeepsHiddenEvenWhenOverflow();
    void persistsAcrossWindows();
};

// 大图打开默认 fitToWindow → 全图可见 → 浮层隐藏；切到实际大小 → 图溢出 → 浮层出现。
void AerialOverlayE2ETest::hidesOnFitShowsOnActualSize() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString p = writeImage(dir, QStringLiteral("big.png"), 4000, 3000, QColor(80, 120, 200));

    resetTestSettings(QStringLiteral("OverlayHideShow"), true);
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("OverlayHideShow"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(800, 600);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* canvas = qobject_cast<QGraphicsView*>(window.centralWidget());
    QVERIFY(canvas);
    QWidget* overlay = findOverlay(window.centralWidget());
    QVERIFY2(overlay, "AerialOverlay 未挂到 ImageView 的 viewport");

    ctx.navigator()->setCurrent(p);
    QVERIFY(ctx.document()->open(p));
    // 异步解码 → opened 信号回到 GUI 线程后 setImage / fitToWindow / updateOverlay。
    QTRY_VERIFY_WITH_TIMEOUT(!canvas->sceneRect().isEmpty(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!overlay->isVisible(), 2000);

    // 切到实际大小：4000x3000 远大于 800x600 视口 → 浮层应显示
    QMetaObject::invokeMethod(canvas, "actualSize", Qt::DirectConnection);
    QTRY_VERIFY_WITH_TIMEOUT(overlay->isVisible(), 2000);
    QVERIFY(overlay->size().width()  > 0);
    QVERIFY(overlay->size().height() > 0);

    // 浮层贴右下角（容差 ~kOverlayMargin*2）
    const QRect vp = canvas->viewport()->rect();
    const QRect og = overlay->geometry();
    QVERIFY(og.right()  >= vp.right()  - 24);
    QVERIFY(og.bottom() >= vp.bottom() - 24);
}

// 点击浮层中心 → 主视图 centerOn 后 → 重新 updateOverlay 仍可见，且画的可见矩形位置变了。
void AerialOverlayE2ETest::clickRecentersMainView() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString p = writeImage(dir, QStringLiteral("big.png"), 4000, 3000, QColor(160, 80, 80));

    resetTestSettings(QStringLiteral("OverlayClick"), true);
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("OverlayClick"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(800, 600);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* canvas = qobject_cast<QGraphicsView*>(window.centralWidget());
    QVERIFY(canvas);
    QWidget* overlay = findOverlay(window.centralWidget());
    QVERIFY(overlay);

    ctx.navigator()->setCurrent(p);
    QVERIFY(ctx.document()->open(p));
    QTRY_VERIFY_WITH_TIMEOUT(!canvas->sceneRect().isEmpty(), 5000);
    QMetaObject::invokeMethod(canvas, "actualSize", Qt::DirectConnection);
    QTRY_VERIFY_WITH_TIMEOUT(overlay->isVisible(), 2000);

    const QPointF beforeCenter = canvas->mapToScene(canvas->viewport()->rect().center());

    // 点击浮层右下角 → 应映射到 image (~4000,~3000) 附近 → centerOn 把主视图中心拉到右下方
    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier,
                      QPoint(overlay->width() - 5, overlay->height() - 5));

    QPointF afterCenter = canvas->mapToScene(canvas->viewport()->rect().center());
    QTRY_VERIFY_WITH_TIMEOUT((afterCenter = canvas->mapToScene(canvas->viewport()->rect().center())).x() >
                             beforeCenter.x() + 100.0, 2000);
    QTRY_VERIFY_WITH_TIMEOUT((afterCenter = canvas->mapToScene(canvas->viewport()->rect().center())).y() >
                             beforeCenter.y() + 100.0, 2000);
    QVERIFY2(afterCenter.x() > beforeCenter.x() + 100.0, "centerOn 应把主视图中心向右移");
    QVERIFY2(afterCenter.y() > beforeCenter.y() + 100.0, "centerOn 应把主视图中心向下移");
}

// setOverlayEnabled(false) → 即使图溢出也不显示；动作槽路径。
void AerialOverlayE2ETest::disabledKeepsHiddenEvenWhenOverflow() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString p = writeImage(dir, QStringLiteral("big.png"), 4000, 3000, QColor(60, 180, 60));

    resetTestSettings(QStringLiteral("OverlayDisable"), true);
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("OverlayDisable"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(800, 600);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* canvas = qobject_cast<QGraphicsView*>(window.centralWidget());
    QVERIFY(canvas);
    QWidget* overlay = findOverlay(window.centralWidget());
    QVERIFY(overlay);

    ctx.navigator()->setCurrent(p);
    QVERIFY(ctx.document()->open(p));
    QTRY_VERIFY_WITH_TIMEOUT(!canvas->sceneRect().isEmpty(), 5000);
    QMetaObject::invokeMethod(canvas, "actualSize", Qt::DirectConnection);
    QTRY_VERIFY_WITH_TIMEOUT(overlay->isVisible(), 2000);

    // 关闭 → 必须立刻隐藏
    QAction* overlayAct = nullptr;
    for (QAction* a : window.findChildren<QAction*>()) {
        if (a->text().startsWith(QStringLiteral("鸟瞰图"))) { overlayAct = a; break; }
    }
    QVERIFY(overlayAct);
    QVERIFY(overlayAct->isCheckable());
    overlayAct->setChecked(false);
    QTRY_VERIFY_WITH_TIMEOUT(!overlay->isVisible(), 2000);

    // 重启用 → 应再次显示
    overlayAct->setChecked(true);
    QTRY_VERIFY_WITH_TIMEOUT(overlay->isVisible(), 2000);
}

// 持久化：写 config=false → 新 MainWindow 启动时菜单为未勾选 + ImageView overlayEnabled=false。
void AerialOverlayE2ETest::persistsAcrossWindows() {
    resetTestSettings(QStringLiteral("OverlayPersist"), false);
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("OverlayPersist"));

    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QAction* overlayAct = nullptr;
    for (QAction* a : window.findChildren<QAction*>()) {
        if (a->text().startsWith(QStringLiteral("鸟瞰图"))) { overlayAct = a; break; }
    }
    QVERIFY(overlayAct);
    QVERIFY2(!overlayAct->isChecked(), "config=false 时启动应为未勾选");

    // 切换 → 写回 config
    overlayAct->setChecked(true);
    QTest::qWait(20);
    QCOMPARE(cfg.get(QStringLiteral("ui/overlayEnabled"), false).toBool(), true);

    // 清理，避免污染其它测试
    cfg.set(QStringLiteral("ui/overlayEnabled"), true);
    cfg.sync();
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(AerialOverlayE2E) {
    QApplication app(argc, argv);
    AerialOverlayE2ETest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "AerialOverlayE2ETest.moc"
