#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDirectoryNavigator.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QDockWidget>
#include <QImage>
#include <QListView>
#include <QRegularExpression>
#include <QStatusBar>
#include <QTemporaryDir>

using namespace janus;

namespace {

QString writeImage(const QDir& dir, const QString& name, QColor color = QColor(30, 120, 220)) {
    QImage image(160, 120, QImage::Format_RGB32);
    image.fill(color);
    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, "PNG")) {
        qFatal("failed to write test image: %s", qPrintable(path));
    }
    return path;
}

class FakeConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& defaultValue = {}) const override {
        return values.value(key, defaultValue);
    }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}

    QHash<QString, QVariant> values;
};

}  // namespace

class MainWindowSessionTest : public QObject {
    Q_OBJECT
private slots:
    void savesAndRestoresWindowLayout();
    void pluginMenuContainsManagerAction();
    void restoresLastDocumentOnStartup();
    void dropsMissingLastDocument();
    void savesViewStateOnClose();
    void restoresZoomAndRotation();
};

void MainWindowSessionTest::savesAndRestoresWindowLayout() {
    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    {
        ui::MainWindow window(&ctx);
        window.resize(910, 640);
        window.move(40, 40);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        auto* dock = window.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
        QVERIFY(dock);
        dock->hide();
        QTest::qWait(20);
        window.close();
    }

    QVERIFY(cfg.values.contains(QStringLiteral("ui/windowGeometry")));
    QVERIFY(cfg.values.contains(QStringLiteral("ui/windowState")));

    ui::MainWindow restored(&ctx);
    restored.show();
    QVERIFY(QTest::qWaitForWindowExposed(&restored));

    auto* restoredDock = restored.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
    QVERIFY(restoredDock);
    QVERIFY(!restoredDock->isVisible());
}

void MainWindowSessionTest::pluginMenuContainsManagerAction() {
    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);

    ui::MainWindow window(&ctx);

    bool found = false;
    for (QAction* action : window.findChildren<QAction*>()) {
        if (action->text().contains(QStringLiteral("插件管理"))) {
            found = true;
            break;
        }
    }
    QVERIFY(found);
}

void MainWindowSessionTest::restoresLastDocumentOnStartup() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString path = writeImage(dir, QStringLiteral("last.png"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    {
        ui::MainWindow window(&ctx);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(ctx.navigator()->setCurrent(path));
        QVERIFY(ctx.document()->open(path));
        QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), path, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(
            cfg.get(QStringLiteral("session/lastDocument")).toString(), path, 5000);
        window.close();
        ctx.document()->close();
    }

    ui::MainWindow restored(&ctx);
    restored.show();
    QVERIFY(QTest::qWaitForWindowExposed(&restored));
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), path, 5000);
}

void MainWindowSessionTest::dropsMissingLastDocument() {
    FakeConfig cfg;
    const QString missing = QDir::temp().absoluteFilePath(QStringLiteral("janus-missing-session.png"));
    cfg.set(QStringLiteral("session/lastDocument"), missing);

    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QTest::qWait(50);

    QVERIFY(!ctx.document()->isOpen());
    QVERIFY(cfg.get(QStringLiteral("session/lastDocument")).toString().isEmpty());
}

void MainWindowSessionTest::savesViewStateOnClose() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString path = writeImage(dir, QStringLiteral("view.png"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(path));
    QVERIFY(ctx.document()->open(path));
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), path, 5000);

    // 触发缩放/旋转：通过菜单动作驱动（ImageView 未导出，走公共面板）。
    QAction* zoomInAct = nullptr;
    QAction* rotRightAct = nullptr;
    for (QAction* a : window.findChildren<QAction*>()) {
        if (a->text() == QStringLiteral("放大")) zoomInAct = a;
        else if (a->text().contains(QStringLiteral("向右旋转"))) rotRightAct = a;
    }
    QVERIFY(zoomInAct);
    QVERIFY(rotRightAct);
    zoomInAct->trigger();
    rotRightAct->trigger();

    window.close();   // closeEvent -> saveWindowSession -> saveCurrentViewState

    QVERIFY(cfg.values.contains(QStringLiteral("session/lastZoom")));
    QVERIFY(cfg.get(QStringLiteral("session/lastZoom")).toReal() > 0.0);
    QCOMPARE(cfg.get(QStringLiteral("session/lastRotation")).toInt(), 90);
}

void MainWindowSessionTest::restoresZoomAndRotation() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString path = writeImage(dir, QStringLiteral("restore.png"));

    FakeConfig cfg;
    cfg.set(QStringLiteral("session/lastDocument"), path);
    cfg.set(QStringLiteral("session/lastZoom"), 2.0);
    cfg.set(QStringLiteral("session/lastRotation"), 90);
    cfg.set(QStringLiteral("session/lastFlipH"), false);
    cfg.set(QStringLiteral("session/lastFlipV"), false);

    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    // 恢复在 kDocumentOpened 中施加 setZoom(2.0) -> zoomChanged -> 状态栏末尾百分比为 200。
    // 提取尾部数字而非匹配字面量 "200%"，与显示格式（分隔符/文件名/尺寸）解耦。
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), path, 5000);
    const QRegularExpression pctRe(QStringLiteral("(\\d+)%\\s*$"));
    QTRY_VERIFY_WITH_TIMEOUT(
        pctRe.match(window.statusBar()->currentMessage()).hasMatch(), 5000);
    const auto m = pctRe.match(window.statusBar()->currentMessage());
    QCOMPARE(m.captured(1).toInt(), 200);
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    MainWindowSessionTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "MainWindowSessionTest.moc"
