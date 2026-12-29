#include "janus/ui/MainWindow.h"
#include <QHash>

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/ui/WindowGeometryPolicy.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QImage>
#include <QListView>
#include <QMenuBar>
#include <QRegularExpression>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QUrl>
#include <QJsonDocument>
#include <QScreen>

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
    void restoresOffscreenWindowGeometry();
    void restoresMaximizedNormalGeometry();
    void preservesFullscreenSession();
    void fallsBackToLegacyGeometry_data();
    void fallsBackToLegacyGeometry();
    void explicitFullscreenBeatsSavedNormalGeometry();
    void trayStartupKeepsUnshownWindowSession();
    void pluginMenuContainsManagerAction();
    void restoresLastDocumentOnStartup();
    void cliOpenBeatsSessionRestore();   // 片H1 顺修:CLI 开图压过会话恢复
    void dropsMissingLastDocument();
    // S-SETTINGS 片2:启动三选(restore/blank/folder + 旧档迁移)。
    void startupBlankModeSkipsRestore();
    void startupFolderModeSeedsDirectory();
    void startupFolderInvalidFallsBackToWelcome();
    void legacyRestoreOffMigratesToBlank();
    // 片2 复核修正:中3(CLI 异步 seed 让位)/ 中4(坞位置 config 真源)。
    void cliDirectorySeedBeatsStartupModes();
    void thumbAreaConfigWinsOverStaleWindowState();
    // 二轮确认修正(中):开图态开空目录——收口 closed 不盖扫描空态终态。
    void openEmptyDirectoryEndsInEmptyStateNotWelcome();
    // 四轮确认修正(低):同批「目录→文件→目录」两个 seed closed 均被计数
    // 消费,布尔令牌曾在第二个 closed 上翻车显示欢迎屏。
    void batchSeedClosesConsumeCountedTokens();
    void savesViewStateOnClose();
    void restoresZoomAndRotation();
    void navigationKeepsZoomWhenLockedByDefault();   // P13:锁定缩放默认开
    void navigationResetsZoomWhenLockDisabled();     // P13:关锁后回落默认策略
    void navigationKeepsZoomThroughLoadingClear();   // P13 复核修正:未预读路径
    void revisitRestoresPerImageState();             // P13d:每图记忆优先于锁定
    void perImageDisabledFollowsLock();              // P13d:关记忆后回落锁定语义
    void documentActionStateBinderTransitions();

    // 片3:启动时检查更新——配置关(默认)不建 checker;开则建且幂等,
    // 端点用 file:// 低版本清单(upToDate 静默,无模态框)。
    void launchUpdateCheckHonorsConfig() {
        QCoreApplication::setApplicationVersion(QStringLiteral("2.0.0"));
        FakeConfig cfg;
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::MainWindow window(&ctx);

        // 默认关:触发启动检查逻辑,不应创建 checker。
        QVERIFY(QMetaObject::invokeMethod(&window, "onLaunchUpdateCheck",
                                          Qt::DirectConnection));
        QVERIFY(!window.findChild<QObject*>(QStringLiteral("launchUpdateChecker")));

        // 开:file:// 端点(1.0.0 < 2.0.0 → upToDate,静默不弹框)。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString manifest = QDir(tmp.path()).filePath(QStringLiteral("m.json"));
        {
            QFile f(manifest);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("{\"version\":\"1.0.0\"}");
        }
        cfg.set(QStringLiteral("update/checkOnLaunch"), true);
        cfg.set(QStringLiteral("update/endpoint"),
                QUrl::fromLocalFile(manifest).toString());
        QVERIFY(QMetaObject::invokeMethod(&window, "onLaunchUpdateCheck",
                                          Qt::DirectConnection));
        auto* checker =
            window.findChild<QObject*>(QStringLiteral("launchUpdateChecker"));
        QVERIFY(checker);
        QVERIFY(QMetaObject::invokeMethod(&window, "onLaunchUpdateCheck",
                                          Qt::DirectConnection));   // 幂等
        QCOMPARE(window.findChildren<QObject*>(
                     QStringLiteral("launchUpdateChecker")).size(), 1);
        QTest::qWait(150);   // 让异步回调落地(静默路径无 UI 副作用)
    }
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
    QVERIFY(cfg.values.contains(QStringLiteral("ui/windowGeometryPolicy")));
    QVERIFY(cfg.values.contains(QStringLiteral("ui/windowState")));

    ui::MainWindow restored(&ctx);
    restored.show();
    QVERIFY(QTest::qWaitForWindowExposed(&restored));

    auto* restoredDock = restored.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
    QVERIFY(restoredDock);
    QVERIFY(!restoredDock->isVisible());
}

void MainWindowSessionTest::restoresOffscreenWindowGeometry() {
    FakeConfig cfg;
    cfg.set(QStringLiteral("ui/windowGeometryPolicy"),
            QJsonDocument(janus::ui::windowGeometryToJson(
                QRect(-4000, -3000, 640, 480), false))
                .toJson(QJsonDocument::Compact));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    const QScreen* primary = QGuiApplication::primaryScreen();
    QVERIFY(primary);
    QVERIFY(window.geometry().intersects(primary->availableGeometry()));
}

void MainWindowSessionTest::restoresMaximizedNormalGeometry() {
    FakeConfig cfg;
    const QRect expected(20, 30, 700, 500);
    cfg.set(QStringLiteral("ui/windowGeometryPolicy"),
            QJsonDocument(ui::windowGeometryToJson(expected, true))
                .toJson(QJsonDocument::Compact));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(window.isMaximized());
    if (QGuiApplication::platformName() == QLatin1String("offscreen"))
        QCOMPARE(window.normalGeometry(), expected);
    window.close();
    const auto maximized = ui::parseWindowGeometry(QJsonDocument::fromJson(
        cfg.get(QStringLiteral("ui/windowGeometryPolicy")).toByteArray()).object());
    QVERIFY(maximized);
    QCOMPARE(maximized->normalGeometry, expected);
    QVERIFY(maximized->maximized);
    ui::MainWindow reopened(&ctx);
    reopened.show();
    QVERIFY(QTest::qWaitForWindowExposed(&reopened));
    QVERIFY(reopened.isMaximized());
    reopened.showNormal();
    // Qt's offscreen platform restores its own stale 800x800 platform rect;
    // QWidget's normal rect above is correct. Verify actual restore natively.
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) return;
    QTRY_COMPARE_WITH_TIMEOUT(reopened.geometry(), expected, 2000);
    reopened.close();
    const auto saved = ui::parseWindowGeometry(QJsonDocument::fromJson(
        cfg.get(QStringLiteral("ui/windowGeometryPolicy")).toByteArray()).object());
    QVERIFY(saved);
    QCOMPARE(saved->normalGeometry, expected);
    QVERIFY(!saved->maximized);
}

void MainWindowSessionTest::preservesFullscreenSession() {
    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    {
        ui::MainWindow window(&ctx);
        window.setGeometry(20, 30, 700, 500);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.showFullScreen();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.close();
    }
    const auto saved = ui::parseWindowGeometry(QJsonDocument::fromJson(
        cfg.get(QStringLiteral("ui/windowGeometryPolicy")).toByteArray()).object());
    QVERIFY(saved);
    QCOMPARE(saved->normalGeometry.size(), QSize(700, 500));
    ui::MainWindow restored(&ctx);
    restored.show();
    QVERIFY(QTest::qWaitForWindowExposed(&restored));
    QVERIFY(restored.isFullScreen());
    if (QGuiApplication::platformName() == QLatin1String("offscreen"))
        QCOMPARE(restored.normalGeometry().size(), QSize(700, 500));
    QVERIFY(restored.menuBar()->isHidden());
    QVERIFY(restored.statusBar()->isHidden());
    QVERIFY(QMetaObject::invokeMethod(&restored, "onActionFullScreen", Qt::DirectConnection));
    if (QGuiApplication::platformName() != QLatin1String("offscreen"))
        QTRY_COMPARE_WITH_TIMEOUT(restored.size(), QSize(700, 500), 2000);
}

void MainWindowSessionTest::fallsBackToLegacyGeometry_data() {
    QTest::addColumn<QByteArray>("policy");
    QTest::newRow("absent") << QByteArray();
    QTest::newRow("bad-json") << QByteArray("{broken");
    QTest::newRow("bad-fields") << QByteArray("{\"normal\": {\"width\": 0}}");
}

void MainWindowSessionTest::fallsBackToLegacyGeometry() {
    QFETCH(QByteArray, policy);
    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    QSize legacyNormalSize;
    {
        ui::MainWindow window(&ctx);
        window.setGeometry(20, 30, 700, 500);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.showMaximized();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        legacyNormalSize = window.normalGeometry().size();
        cfg.set(QStringLiteral("ui/windowGeometry"), window.saveGeometry());
    }
    cfg.set(QStringLiteral("ui/windowGeometryPolicy"), policy);
    ui::MainWindow restored(&ctx);
    restored.show();
    QVERIFY(QTest::qWaitForWindowExposed(&restored));
    QVERIFY(restored.isMaximized());
    if (QGuiApplication::platformName() == QLatin1String("offscreen"))
        QCOMPARE(restored.normalGeometry().size(), legacyNormalSize);
    restored.showNormal();
    if (QGuiApplication::platformName() != QLatin1String("offscreen"))
        QTRY_COMPARE_WITH_TIMEOUT(restored.size(), legacyNormalSize, 2000);
}

void MainWindowSessionTest::explicitFullscreenBeatsSavedNormalGeometry() {
    FakeConfig cfg;
    cfg.set(QStringLiteral("ui/windowGeometryPolicy"),
            QJsonDocument(ui::windowGeometryToJson(QRect(20, 30, 700, 500), false))
                .toJson(QJsonDocument::Compact));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    window.showFullScreen(); // app/main.cpp --fullscreen entry point
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(window.isFullScreen());
    QVERIFY(window.menuBar()->isHidden());
    QVERIFY(window.statusBar()->isHidden());
}

void MainWindowSessionTest::trayStartupKeepsUnshownWindowSession() {
    FakeConfig cfg;
    const QByteArray policy = QJsonDocument(ui::windowGeometryToJson(
        QRect(20, 30, 700, 500), true)).toJson(QJsonDocument::Compact);
    cfg.set(QStringLiteral("ui/windowGeometryPolicy"), policy);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    {
        ui::MainWindow window(&ctx);
        window.setStartupIntent(ui::MainWindow::StartupIntent::TrayStart);
        window.startInTrayResidency();
        QVERIFY(!window.isVisible());
        window.close();
    }
    QCOMPARE(cfg.get(QStringLiteral("ui/windowGeometryPolicy")).toByteArray(), policy);
    ui::MainWindow restored(&ctx);
    restored.show();
    QVERIFY(QTest::qWaitForWindowExposed(&restored));
    QVERIFY(restored.isMaximized());
    restored.close();
    const auto saved = ui::parseWindowGeometry(QJsonDocument::fromJson(
        cfg.get(QStringLiteral("ui/windowGeometryPolicy")).toByteArray()).object());
    QVERIFY(saved);
    QCOMPARE(saved->normalGeometry, QRect(20, 30, 700, 500));
    QVERIFY(saved->maximized);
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

// 片H1 顺修:命令行带图冷启动必须压过会话恢复(main.cpp 同步 openImage
// 在先,restoreLastDocument 经 singleShot(0) 在后且此前无「已开文档」守卫,
// 上次会话会盖掉用户双击的文件——真机验证 HEIC 时暴露)。
void MainWindowSessionTest::cliOpenBeatsSessionRestore() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString last = writeImage(dir, QStringLiteral("last.png"));
    const QString cli  = writeImage(dir, QStringLiteral("cli.png"), QColor(200, 40, 40));

    FakeConfig cfg;
    cfg.set(QStringLiteral("session/lastDocument"), last);   // 上次会话在案
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.openImage(cli);            // 模拟 main.cpp:构造后、事件循环前
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    // singleShot(0) 的恢复路径在事件循环内执行;QTRY 泵事件条件等待即覆盖,
    // 不用固定 qWait(Codex 复核低级项:时间型等待慢 CI 欠稳)。
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), cli, 5000);
    QTest::qWait(100);                // 再放行一拍:恢复若误触发会在此改路径
    QCOMPARE(ctx.document()->currentPath(), cli);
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

// S-SETTINGS 片2:startupMode=blank 时上次会话在案也不恢复(空白起始页)。
void MainWindowSessionTest::startupBlankModeSkipsRestore() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString last = writeImage(dir, QStringLiteral("last.png"));

    FakeConfig cfg;
    cfg.set(QStringLiteral("session/lastDocument"), last);
    cfg.set(QStringLiteral("ui/general/startupMode"), QStringLiteral("blank"));

    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QTest::qWait(100);   // singleShot(0) 启动分支落地
    QVERIFY(!ctx.document()->isOpen());
    // 空白模式不消耗上次会话记录(切回恢复模式仍可用)。
    QCOMPARE(cfg.get(QStringLiteral("session/lastDocument")).toString(), last);
}

// S-SETTINGS 片2:startupMode=folder 走目录 seed(与「打开文件夹」同链),
// 扫描完成后开首图;上次会话记录不参与。
void MainWindowSessionTest::startupFolderModeSeedsDirectory() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString a = writeImage(dir, QStringLiteral("a.png"));
    writeImage(dir, QStringLiteral("b.png"), QColor(200, 40, 40));
    QTemporaryDir other; QVERIFY(other.isValid());
    const QString last =
        writeImage(QDir(other.path()), QStringLiteral("last.png"));

    FakeConfig cfg;
    cfg.set(QStringLiteral("session/lastDocument"), last);   // 应被忽略
    cfg.set(QStringLiteral("ui/general/startupMode"), QStringLiteral("folder"));
    cfg.set(QStringLiteral("ui/general/startupFolder"), tmp.path());

    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), a, 5000);
    QTest::qWait(100);   // 会话恢复若误触发会在此改路径
    QCOMPARE(ctx.document()->currentPath(), a);
}

// S-SETTINGS 片2:startupFolder 失效 → 空白起始页兜底,不误开上次会话。
void MainWindowSessionTest::startupFolderInvalidFallsBackToWelcome() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString last =
        writeImage(QDir(tmp.path()), QStringLiteral("last.png"));

    FakeConfig cfg;
    cfg.set(QStringLiteral("session/lastDocument"), last);
    cfg.set(QStringLiteral("ui/general/startupMode"), QStringLiteral("folder"));
    cfg.set(QStringLiteral("ui/general/startupFolder"),
            QDir::temp().absoluteFilePath(QStringLiteral("janus-no-such-dir")));

    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QTest::qWait(100);
    QVERIFY(!ctx.document()->isOpen());
}

// 片2 复核修正(中3):CLI 目标是异步 seed(目录/压缩包)时文档尚未打开,
// 启动分支不得靠 isOpen() 推断——restore 模式曾会作废扫描、恢复旧文档。
void MainWindowSessionTest::cliDirectorySeedBeatsStartupModes() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString a = writeImage(dir, QStringLiteral("a.png"));
    QTemporaryDir other; QVERIFY(other.isValid());
    const QString last =
        writeImage(QDir(other.path()), QStringLiteral("last.png"));

    FakeConfig cfg;
    cfg.set(QStringLiteral("session/lastDocument"), last);   // 恢复目标在案
    cfg.set(QStringLiteral("ui/general/startupMode"), QStringLiteral("restore"));

    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.openImage(tmp.path());     // 模拟 CLI 目录/压缩包:异步 seed,未即开
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), a, 5000);
    QTest::qWait(100);                // 恢复若误触发会在此改路径
    QCOMPARE(ctx.document()->currentPath(), a);
}

// 片2 复核修正(中4):ui/thumbStripArea 是位置真源——windowState 陈旧
// (仅正常关闭保存)时不得把 config 拖回旧位。
void MainWindowSessionTest::thumbAreaConfigWinsOverStaleWindowState() {
    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    {
        ui::MainWindow window(&ctx);   // 默认底置
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.close();                // windowState 记录「底置」
    }
    QVERIFY(cfg.values.contains(QStringLiteral("ui/windowState")));
    // 模拟:设置页把位置改顶置、条改隐藏后异常退出(config 已写、
    // windowState 未再保存,记录的还是「底置+可见」)。
    cfg.set(QStringLiteral("ui/thumbStripArea"), QStringLiteral("top"));
    cfg.set(QStringLiteral("ui/thumbStripVisible"), false);

    ui::MainWindow restored(&ctx);
    restored.show();
    QVERIFY(QTest::qWaitForWindowExposed(&restored));
    auto* dock =
        restored.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
    QVERIFY(dock);
    QCOMPARE(restored.dockWidgetArea(dock), Qt::TopDockWidgetArea);
    QCOMPARE(cfg.get(QStringLiteral("ui/thumbStripArea")).toString(),
             QStringLiteral("top"));   // 陈旧 state 不回写污染
    // 确认轮修正(中):可见性同为 config 真源——陈旧 state 的「可见」不得
    // 盖掉 config 的「隐藏」,config 也不被回写翻正。
    QVERIFY(!dock->isVisible());
    QCOMPARE(cfg.get(QStringLiteral("ui/thumbStripVisible"), true).toBool(),
             false);
}

// 二轮确认修正(中):开图状态下打开空目录——目录 seed 同步收口旧文档,
// queued closed(欢迎屏兜底)不得盖掉随后的扫描空态终态;目录也不得落入
// DocumentSession 被当图片解码。
void MainWindowSessionTest::openEmptyDirectoryEndsInEmptyStateNotWelcome() {
    QTemporaryDir imgDir; QVERIFY(imgDir.isValid());
    const QString a = writeImage(QDir(imgDir.path()), QStringLiteral("a.png"));
    QTemporaryDir emptyDir; QVERIFY(emptyDir.isValid());

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openImage(a);
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), a, 5000);

    window.openImage(emptyDir.path());   // 目录 seed(CLI/浏览同链)
    auto* state = window.findChild<QWidget*>(QStringLiteral("stateView"));
    QVERIFY(state);
    // 终态 = 空文件夹页(Kind::EmptyFolder == 4;枚举未导出,按稳定序数断言)。
    QTRY_COMPARE_WITH_TIMEOUT(state->property("kindForTest").toInt(), 4, 5000);
    QVERIFY(!ctx.document()->isOpen());
    QTest::qWait(150);   // 放行 queued closed:欢迎屏不得盖掉空态
    QCOMPARE(state->property("kindForTest").toInt(), 4);
}

// 四轮确认修正(低):同批多路径「目录→文件→目录」排入两个 seed closed,
// 待消费计数须逐一吸收——布尔令牌只吸得下一个,第二个曾被当普通关档
// 显示欢迎屏,盖住(或先于)扫描终态。
void MainWindowSessionTest::batchSeedClosesConsumeCountedTokens() {
    QTemporaryDir imgDir; QVERIFY(imgDir.isValid());
    const QString a = writeImage(QDir(imgDir.path()), QStringLiteral("a.png"));
    const QString b =
        writeImage(QDir(imgDir.path()), QStringLiteral("b.png"), QColor(200, 40, 40));
    QTemporaryDir d1; QVERIFY(d1.isValid());
    QTemporaryDir d2; QVERIFY(d2.isValid());

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openImage(a);
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), a, 5000);

    window.openImage(d1.path());   // seed closed #1(空目录)
    window.openImage(b);           // 文件穿插:重新开档
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), b, 5000);
    window.openImage(d2.path());   // seed closed #2

    auto* state = window.findChild<QWidget*>(QStringLiteral("stateView"));
    QVERIFY(state);
    // 判别力关键(五轮备忘):第二个 closed 此刻已在主窗队列,而 D2 的完成
    // 事件还要经 worker 回投两跳——先单独放行 closed,断言它没被当普通
    // 关档翻成欢迎屏(Kind::Welcome == 1;旧布尔实现在此翻车)。
    QCoreApplication::processEvents();
    QVERIFY2(state->property("kindForTest").toInt() != 1,
             "第二个 seed closed 不得显示欢迎屏");
    QTRY_COMPARE_WITH_TIMEOUT(state->property("kindForTest").toInt(), 4, 5000);
    QTest::qWait(200);   // 排空残余队列:终态保持
    QCOMPARE(state->property("kindForTest").toInt(), 4);   // EmptyFolder
    QVERIFY(!ctx.document()->isOpen());
}

// S-SETTINGS 片2 旧档迁移:无 startupMode 而 restoreSession=false 时按
// blank 处理(与设置页折算口径一致)。
void MainWindowSessionTest::legacyRestoreOffMigratesToBlank() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString last =
        writeImage(QDir(tmp.path()), QStringLiteral("last.png"));

    FakeConfig cfg;
    cfg.set(QStringLiteral("session/lastDocument"), last);
    cfg.set(QStringLiteral("ui/general/restoreSession"), false);

    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QTest::qWait(100);
    QVERIFY(!ctx.document()->isOpen());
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
    // 等到图像真正解码完成（currentImage 非空），而非仅 currentPath 就绪。
    // saveCurrentViewState 的 C2 守卫只在解码成功后才保存，过早关窗会被正确跳过。
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);
    QCOMPARE(ctx.document()->currentPath(), path);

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
    cfg.set(QStringLiteral("session/lastFlipH"), true);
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

    // 验证朝向也被恢复（而非只恢复缩放）：setImage 会先把 rotation/flip 复位为
    // 0/false，随后 kDocumentOpened 里的 saveCurrentViewState() 又把"当前视图"
    // 写回 config。因此若朝向确实被施加到视图，config 仍应保持 90/true；若恢复
    // 漏掉朝向，则会被回存的 0/false 覆盖。
    QCOMPARE(cfg.get(QStringLiteral("session/lastRotation")).toInt(), 90);
    QCOMPARE(cfg.get(QStringLiteral("session/lastFlipH")).toBool(), true);
    QCOMPARE(cfg.get(QStringLiteral("session/lastFlipV")).toBool(), false);
}

namespace {

// P13 公共装置:目录内 a/b 两图,打开 a 并放大一档到 125%,返回状态栏尾部百分比匹配器。
// 通过菜单动作驱动(ImageView 未导出)。
struct NavZoomRig {
    QAction* zoomInAct = nullptr;
    QAction* nextAct   = nullptr;
    QAction* prevAct   = nullptr;
    QString  pathA, pathB;
};

NavZoomRig setupNavZoom(janus::ui::MainWindow& window, janus::core::CoreContext& ctx,
                        QDir dir) {
    NavZoomRig rig;
    rig.pathA = dir.absoluteFilePath(QStringLiteral("a.png"));
    rig.pathB = dir.absoluteFilePath(QStringLiteral("b.png"));
    for (QAction* act : window.findChildren<QAction*>()) {
        if (act->text() == QStringLiteral("放大")) rig.zoomInAct = act;
        else if (act->text() == QStringLiteral("下一张")) rig.nextAct = act;
        else if (act->text() == QStringLiteral("上一张")) rig.prevAct = act;
    }
    if (!ctx.navigator()->setCurrent(rig.pathA)) rig.zoomInAct = nullptr;   // 触发用例失败
    if (!ctx.document()->open(rig.pathA)) rig.zoomInAct = nullptr;
    return rig;
}

int statusPct(janus::ui::MainWindow& window) {
    static const QRegularExpression pctRe(QStringLiteral("(\\d+)%\\s*$"));
    const auto m = pctRe.match(window.statusBar()->currentMessage());
    return m.hasMatch() ? m.captured(1).toInt() : -1;
}

}  // namespace

// P13:锁定缩放默认开启——翻页保持手动缩放倍率,不再每张重置。
void MainWindowSessionTest::navigationKeepsZoomWhenLockedByDefault() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    writeImage(dir, QStringLiteral("a.png"));
    writeImage(dir, QStringLiteral("b.png"), QColor(200, 60, 60));

    FakeConfig cfg;   // 不预置 ui/viewer/lockZoom → 验证默认值即锁定
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    const NavZoomRig rig = setupNavZoom(window, ctx, dir);
    QVERIFY(rig.zoomInAct); QVERIFY(rig.nextAct);
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    rig.zoomInAct->trigger();   // 160x120 小图默认 1:1,放大一档 → 125%
    QTRY_COMPARE_WITH_TIMEOUT(statusPct(window), 125, 5000);

    rig.nextAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), rig.pathB, 5000);
    // 等状态栏出现 b.png 的完整行(含缩放%)再断言——文件名锚定,消除翻页前
    // 残留 125% 造成的误通过(Codex 低级项);"正在加载: b.png" 行无 % 不会误配。
    QTRY_VERIFY_WITH_TIMEOUT(
        window.statusBar()->currentMessage().contains(QStringLiteral("b.png"))
            && statusPct(window) >= 0, 5000);
    QCOMPARE(statusPct(window), 125);   // 锁定生效:倍率保持
}

// P13:显式关闭锁定后,翻页回落默认策略(小图 → 1:1 = 100%)。
void MainWindowSessionTest::navigationResetsZoomWhenLockDisabled() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    writeImage(dir, QStringLiteral("a.png"));
    writeImage(dir, QStringLiteral("b.png"), QColor(200, 60, 60));

    FakeConfig cfg;
    cfg.set(QStringLiteral("ui/viewer/lockZoom"), false);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    const NavZoomRig rig = setupNavZoom(window, ctx, dir);
    QVERIFY(rig.zoomInAct); QVERIFY(rig.nextAct);
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    rig.zoomInAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(statusPct(window), 125, 5000);

    rig.nextAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), rig.pathB, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(
        window.statusBar()->currentMessage().contains(QStringLiteral("b.png"))
            && statusPct(window) >= 0, 5000);
    QCOMPARE(statusPct(window), 100);   // 重置为 1:1
}

// P13 复核修正回归(Codex 高级项):关闭预读(prefetch=0)强制走 kDocumentLoading
// 清屏路径——此前 clearImage() 丢失前态,锁定在未预读命中路径静默失效;
// 修正后 clearImageForReload() 暂存前态,倍率跨过加载间隙保持。
void MainWindowSessionTest::navigationKeepsZoomThroughLoadingClear() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    writeImage(dir, QStringLiteral("a.png"));
    writeImage(dir, QStringLiteral("b.png"), QColor(200, 60, 60));

    FakeConfig cfg;
    cfg.set(QStringLiteral("ui/perf/prefetchNeighbors"), 0);   // 强制未缓存路径
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    const NavZoomRig rig = setupNavZoom(window, ctx, dir);
    QVERIFY(rig.zoomInAct); QVERIFY(rig.nextAct);
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    rig.zoomInAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(statusPct(window), 125, 5000);

    rig.nextAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), rig.pathB, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(
        window.statusBar()->currentMessage().contains(QStringLiteral("b.png"))
            && statusPct(window) >= 0, 5000);
    QCOMPARE(statusPct(window), 125);
}

// P13d:离开 a 时记录其视图状态(125%);在 b 上再放大到 156% 后回看 a,
// 每图记忆应还原 125%,而非锁定沿用的 156%——记忆优先于锁定。
void MainWindowSessionTest::revisitRestoresPerImageState() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    writeImage(dir, QStringLiteral("a.png"));
    writeImage(dir, QStringLiteral("b.png"), QColor(200, 60, 60));

    FakeConfig cfg;   // 锁定与每图记忆均默认开
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    const NavZoomRig rig = setupNavZoom(window, ctx, dir);
    QVERIFY(rig.zoomInAct); QVERIFY(rig.nextAct); QVERIFY(rig.prevAct);
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    rig.zoomInAct->trigger();   // a → 125%
    QTRY_COMPARE_WITH_TIMEOUT(statusPct(window), 125, 5000);

    rig.nextAct->trigger();     // b:锁定沿用 125%
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), rig.pathB, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(
        window.statusBar()->currentMessage().contains(QStringLiteral("b.png"))
            && statusPct(window) >= 0, 5000);
    QCOMPARE(statusPct(window), 125);

    rig.zoomInAct->trigger();   // b → 156%(1.25²=1.5625)
    QTRY_COMPARE_WITH_TIMEOUT(statusPct(window), 156, 5000);

    rig.prevAct->trigger();     // 回看 a:每图记忆还原 125%
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), rig.pathA, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(
        window.statusBar()->currentMessage().contains(QStringLiteral("a.png"))
            && statusPct(window) >= 0, 5000);
    QCOMPARE(statusPct(window), 125);
}

// P13d:关闭每图记忆后,回看走锁定语义(沿用当前 156%),验证开关接线。
void MainWindowSessionTest::perImageDisabledFollowsLock() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    writeImage(dir, QStringLiteral("a.png"));
    writeImage(dir, QStringLiteral("b.png"), QColor(200, 60, 60));

    FakeConfig cfg;
    cfg.set(QStringLiteral("ui/viewer/perImageView"), false);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    const NavZoomRig rig = setupNavZoom(window, ctx, dir);
    QVERIFY(rig.zoomInAct); QVERIFY(rig.nextAct); QVERIFY(rig.prevAct);
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    rig.zoomInAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(statusPct(window), 125, 5000);
    rig.nextAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), rig.pathB, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(
        window.statusBar()->currentMessage().contains(QStringLiteral("b.png"))
            && statusPct(window) >= 0, 5000);
    rig.zoomInAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(statusPct(window), 156, 5000);

    rig.prevAct->trigger();     // 记忆关闭:锁定沿用 156%
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), rig.pathA, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(
        window.statusBar()->currentMessage().contains(QStringLiteral("a.png"))
            && statusPct(window) >= 0, 5000);
    QCOMPARE(statusPct(window), 156);
}

void MainWindowSessionTest::documentActionStateBinderTransitions() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QDir dir(tmp.path());

    QImage img(120, 80, QImage::Format_RGB32);
    img.fill(QColor(40, 120, 200));
    const QString jpgPath = dir.absoluteFilePath(QStringLiteral("photo.jpg"));
    QVERIFY(img.save(jpgPath, "JPEG"));
    const QString bmpPath = dir.absoluteFilePath(QStringLiteral("plain.bmp"));
    QVERIFY(img.save(bmpPath, "BMP"));
    const QString badPath = dir.absoluteFilePath(QStringLiteral("broken.jpg"));
    {
        QFile bad(badPath);
        QVERIFY(bad.open(QIODevice::WriteOnly));
        bad.write("not a valid image");
    }

    FakeConfig cfg;
    cfg.set(QStringLiteral("ui/general/startupMode"), QStringLiteral("blank"));
    cfg.set(QStringLiteral("ui/usageModeOnboardingDone"), true);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* saveCopy = window.findChild<QAction*>(QStringLiteral("daily.saveCopy"));
    auto* metaPrivacy = window.findChild<QAction*>(QStringLiteral("actMetadataPrivacy"));
    auto* shareAct = window.findChild<QAction*>(QStringLiteral("actFileShare"));
    auto* openWith = window.findChild<QAction*>(QStringLiteral("actFileOpenWith"));
    auto* reveal = window.findChild<QAction*>(QStringLiteral("actFileRevealInExplorer"));
    auto* lockScreen = window.findChild<QAction*>(QStringLiteral("actFileLockScreen"));
    auto* renameAct = window.findChild<QAction*>(QStringLiteral("actFileRename"));
    auto* copyTo = window.findChild<QAction*>(QStringLiteral("actFileCopyTo"));
    auto* moveTo = window.findChild<QAction*>(QStringLiteral("actFileMoveTo"));
    auto* copyImg = window.findChild<QAction*>(QStringLiteral("actEditCopyImage"));
    auto* copyFile = window.findChild<QAction*>(QStringLiteral("actEditCopyFile"));
    auto* wallpaperMenu = window.findChild<QMenu*>(QStringLiteral("menuFileWallpaper"));
#ifdef Q_OS_WIN
    QVERIFY(saveCopy && metaPrivacy && shareAct && openWith && reveal && lockScreen);
#elif defined(Q_OS_MACOS)
    QVERIFY(saveCopy && metaPrivacy && shareAct && openWith && reveal && !lockScreen);
#else
    QVERIFY(saveCopy && metaPrivacy);
#endif
    QVERIFY(renameAct && copyTo && moveTo && copyImg && copyFile && wallpaperMenu);

    const auto verifyAll = [&](bool active, bool metadata) {
        QCOMPARE(saveCopy->isEnabled(), active);
        QCOMPARE(metaPrivacy->isEnabled(), metadata);
#ifdef Q_OS_WIN
        QCOMPARE(shareAct->isEnabled(), active);
        QCOMPARE(openWith->isEnabled(), active);
        QCOMPARE(reveal->isEnabled(), active);
        QCOMPARE(lockScreen->isEnabled(), active);
#else
        if (shareAct) QCOMPARE(shareAct->isEnabled(), active);
        if (openWith) QCOMPARE(openWith->isEnabled(), active);
        if (reveal) QCOMPARE(reveal->isEnabled(), active);
        if (lockScreen) QCOMPARE(lockScreen->isEnabled(), active);
#endif
        QCOMPARE(renameAct->isEnabled(), active);
        QCOMPARE(copyTo->isEnabled(), active);
        QCOMPARE(moveTo->isEnabled(), active);
        QCOMPARE(copyImg->isEnabled(), active);
        QCOMPARE(copyFile->isEnabled(), active);
        QCOMPARE(wallpaperMenu->isEnabled(), active);
    };

    // 1. Blank startup (Closed)
    verifyAll(false, false);

    // 2. Opened JPEG -> active + lossless metadata enabled
    window.openImage(jpgPath);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), jpgPath, 5000);
    QCoreApplication::processEvents();
    verifyAll(true, true);

    // 3. Opened BMP -> active, but lossless metadata action disabled
    window.openImage(bmpPath);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), bmpPath, 5000);
    QCoreApplication::processEvents();
    verifyAll(true, false);

    // 4. Unreadable image error -> all actions disabled
    window.openImage(badPath);
    QTRY_VERIFY_WITH_TIMEOUT(!saveCopy->isEnabled(), 5000);
    QCoreApplication::processEvents();
    verifyAll(false, false);

    // 5. Reopen valid JPEG then close document -> all actions return to disabled
    window.openImage(jpgPath);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), jpgPath, 5000);
    verifyAll(true, true);
    ctx.document()->close();
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->isOpen(), 5000);
    QCoreApplication::processEvents();
    verifyAll(false, false);
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(MainWindowSession) {
    QApplication app(argc, argv);
    MainWindowSessionTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "MainWindowSessionTest.moc"
