#include "janus/ui/MainWindow.h"
#include "janus/ui/UsageModes.h"
#include "janus/ui/ThemeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"

#include <QtTest>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QImage>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QScopeGuard>
#include <QMenu>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QToolBar>
#include <QToolButton>

using namespace janus;

namespace {
class Config final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& fallback = {}) const override {
        return values.value(key, fallback);
    }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

QToolBar* quickBar(ui::MainWindow& window) {
    return window.findChild<QToolBar*>(QStringLiteral("quickBar"));
}

QToolButton* tool(ui::MainWindow& window, const QString& name) {
    auto* bar = quickBar(window);
    return bar ? bar->findChild<QToolButton*>(name) : nullptr;
}

QAction* modeAction(ui::MainWindow& window, const char* configId) {
    auto* mode = tool(window, QStringLiteral("qbMode"));
    if (!mode || !mode->menu()) return nullptr;
    for (QAction* action : mode->menu()->actions())
        if (action->objectName() == QStringLiteral("usageMode.") + QLatin1String(configId))
            return action;
    return nullptr;
}

QString writeImage(QTemporaryDir& dir, const QString& name) {
    QImage image(64, 48, QImage::Format_RGB32);
    image.fill(QColor(40, 100, 180));
    const QString path = dir.filePath(name);
    return image.save(path) ? path : QString();
}
}  // namespace

// 设计稿 B2-01 / B2-03 / B2-09 / B2-10:六种使用模式。切换只换主工具栏的专属工具段
// 与画布右键的模式动作;M1 的可自定义日常布局保持原样。
class MainWindowUsageModeTest : public QObject {
    Q_OBJECT
private slots:
    void modeMenuOffersSixModesInTwoGroups();
    void switchingSwapsOnlyTheModeSegment();
    void persistedModeRestoresAndUnknownFallsBack();
    void modeToolsBindLatePluginCommands();
    void narrowWindowFoldsModeToolsIntoMore();
    void contextMenuAddsModeActions();
    void restoreDailyLayoutReturnsToDaily();
    void readerToolsDriveDualPageSettings();
    void goToPageJumpsWithinTheFolder();
    void ratingStarsWriteTheSharedCullStore();
    void snapshotEachModeToolbar();
};

void MainWindowUsageModeTest::modeMenuOffersSixModesInTwoGroups() {
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    QCOMPARE(window.usageModeForTest(), ui::UsageMode::Daily);
    auto* mode = tool(window, QStringLiteral("qbMode"));
    QVERIFY(mode && mode->menu());
    QVERIFY(mode->text().contains(QStringLiteral("日常看图")));
    QCOMPARE(mode->toolButtonStyle(), Qt::ToolButtonTextBesideIcon);

    // 看图组 M1 / M3 / M5,分隔线,动手组 M2 / M4 / M6;互斥勾选,只勾当前模式。
    QStringList order;
    int checked = 0;
    for (QAction* action : mode->menu()->actions()) {
        if (action->isSeparator()) {
            if (!order.isEmpty() && order.last() != QStringLiteral("|")) order << QStringLiteral("|");
            continue;
        }
        if (!action->objectName().startsWith(QStringLiteral("usageMode."))) continue;
        order << action->objectName().mid(10);
        QVERIFY(action->isCheckable());
        QVERIFY(action->actionGroup() && action->actionGroup()->isExclusive());
        if (action->isChecked()) ++checked;
        // 模式说明只进提示(AGENTS.md 规则 6),菜单行只显示模式名。
        QVERIFY(!action->toolTip().isEmpty());
        QVERIFY(!action->text().contains(action->toolTip()));
    }
    while (!order.isEmpty() && order.last() == QStringLiteral("|")) order.removeLast();
    QCOMPARE(order, (QStringList{QStringLiteral("daily"), QStringLiteral("organize"),
                                 QStringLiteral("reader"), QStringLiteral("|"),
                                 QStringLiteral("office"), QStringLiteral("create"),
                                 QStringLiteral("batch")}));
    QCOMPARE(checked, 1);
    QVERIFY(modeAction(window, "daily")->isChecked());
}

void MainWindowUsageModeTest::switchingSwapsOnlyTheModeSegment() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString path = writeImage(temp, QStringLiteral("mode-switch.png"));
    QVERIFY(!path.isEmpty());
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1600, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openImage(path);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), path, 5000);
    const auto revision = ctx.document()->stateRevision();

    modeAction(window, "office")->trigger();
    QCOMPARE(window.usageModeForTest(), ui::UsageMode::Office);
    QCOMPARE(cfg.get(QStringLiteral("ui/usageMode")).toString(), QStringLiteral("office"));
    QVERIFY(cfg.get(QStringLiteral("ui/usageModeOnboardingDone")).toBool());
    QVERIFY(!cfg.values.contains(QStringLiteral("ui/dailyToolbarLayout")));   // M1 布局不受影响
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("截图与办公")));
    QVERIFY(tool(window, QStringLiteral("qbMode"))->text().contains(QStringLiteral("截图与办公")));
    for (const char* name : {"qbTool_screenshot", "qbTool_paste", "qbTool_annotate",
                             "qbTool_mosaic", "qbTool_ocr", "qbTool_output", "qbOpen", "qbPrev",
                             "qbNext", "qbFit", "qbActual", "qbZoomOut", "qbZoomIn", "qbEdit",
                             "qbFull", "qbMore"})
        QVERIFY2(tool(window, QLatin1String(name)), name);
    QVERIFY(tool(window, QStringLiteral("qbTool_screenshot"))->menu());
    // 1600 宽放得下全部专属工具:切换后不应被收进「更多」。
    for (const char* name : {"qbTool_screenshot", "qbTool_paste", "qbTool_annotate",
                             "qbTool_mosaic", "qbTool_ocr", "qbTool_output"})
        QTRY_VERIFY2_WITH_TIMEOUT(tool(window, QLatin1String(name))->isVisible(), name, 2000);
    QVERIFY(tool(window, QStringLiteral("qbTool_output"))->menu());
    // 专属工具复用既有动作:代理不带快捷键,不制造二义快捷键。
    for (QToolButton* button : quickBar(window)->findChildren<QToolButton*>()) {
        if (!button->objectName().startsWith(QStringLiteral("qbTool_"))) continue;
        QVERIFY2(button->defaultAction()->shortcut().isEmpty(), qPrintable(button->objectName()));
    }
    // 切换不重开图片、不动文档。
    QCOMPARE(window.shownPathForTest(), path);
    QVERIFY(ctx.document()->isOpen());
    QCOMPARE(ctx.document()->stateRevision(), revision);

    modeAction(window, "daily")->trigger();
    QCOMPARE(window.usageModeForTest(), ui::UsageMode::Daily);
    QVERIFY(!tool(window, QStringLiteral("qbTool_paste")));
    QVERIFY(tool(window, QStringLiteral("qbOpen")));
    QVERIFY(tool(window, QStringLiteral("qbProperties")));   // 日常布局默认项
    QCOMPARE(window.shownPathForTest(), path);
}

void MainWindowUsageModeTest::persistedModeRestoresAndUnknownFallsBack() {
    {
        Config cfg;
        cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("organize"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ui::MainWindow window(&ctx);
        QCOMPARE(window.usageModeForTest(), ui::UsageMode::Organize);
        QVERIFY(modeAction(window, "organize")->isChecked());
        for (const char* name : {"qbTool_browse", "qbTool_compare", "qbTool_favorite",
                                 "qbTool_favorites"})
            QVERIFY2(tool(window, QLatin1String(name)), name);
        auto* customize = window.findChild<QAction*>(QStringLiteral("actCustomizeDailyToolbar"));
        QVERIFY(customize && !customize->isEnabled());   // 其它模式是固定预设
    }
    {
        // 更新版本写入的未知模式:按 M1 显示,但不回写覆盖。
        Config cfg;
        cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("future-mode"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ui::MainWindow window(&ctx);
        QCOMPARE(window.usageModeForTest(), ui::UsageMode::Daily);
        QVERIFY(tool(window, QStringLiteral("qbMode"))->text().contains(QStringLiteral("日常看图")));
        QCOMPARE(cfg.get(QStringLiteral("ui/usageMode")).toString(), QStringLiteral("future-mode"));
    }
}

void MainWindowUsageModeTest::modeToolsBindLatePluginCommands() {
    Config cfg;
    cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("office"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    auto* annotate = tool(window, QStringLiteral("qbTool_annotate"));
    QVERIFY(annotate && annotate->defaultAction());
    QAction* proxy = annotate->defaultAction();
    QVERIFY(!proxy->isEnabled());   // 插件命令尚未注册
    QVERIFY(proxy->toolTip().contains(QStringLiteral("插件未加载")));

    int triggered = 0;
    plugin::Command command;
    command.id = QStringLiteral("com.janus.annotation.workbench");
    command.title = QStringLiteral("标注");
    command.trigger = [&triggered] { ++triggered; };
    QVERIFY(ctx.commands()->registerCommand(command));
    QTRY_VERIFY_WITH_TIMEOUT(proxy->isEnabled(), 2000);
    proxy->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(triggered, 1, 2000);

    QVERIFY(ctx.commands()->unregisterCommand(command.id));
    QTRY_VERIFY_WITH_TIMEOUT(!proxy->isEnabled(), 2000);
    proxy->trigger();
    QTest::qWait(50);
    QCOMPARE(triggered, 1);   // 卸载后不再打到已移除的命令
}

void MainWindowUsageModeTest::narrowWindowFoldsModeToolsIntoMore() {
    Config cfg;
    cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("create"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    window.resize(820, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* bar = quickBar(window);
    QVERIFY(bar);
    auto* more = tool(window, QStringLiteral("qbMore"));
    auto* edit = tool(window, QStringLiteral("qbEdit"));
    QVERIFY(more && edit && more->menu());

    // 文档 03 §5.1:空间不足时专属工具从后往前收进「更多」,编辑、更多始终可见。
    const auto foldedTools = [&] {
        QStringList folded;
        for (QToolButton* button : bar->findChildren<QToolButton*>())
            if (button->objectName().startsWith(QStringLiteral("qbTool_")) && !button->isVisible())
                folded << button->objectName();
        return folded;
    };
    QTRY_VERIFY_WITH_TIMEOUT(!foldedTools().isEmpty(), 2000);
    QVERIFY(edit->isVisible() && more->isVisible());
    QVERIFY(bar->rect().contains(QRect(more->mapTo(bar, QPoint()), more->size())));
    auto* extension = bar->findChild<QToolButton*>(QStringLiteral("qt_toolbar_ext_button"));
    QVERIFY2(!extension || !extension->isVisible(), "通用项不应被 Qt 溢出按钮截掉");
    // 收进来的工具排在「更多」顶部,与工具栏同一个代理动作。
    const QStringList folded = foldedTools();
    QAction* first = more->menu()->actions().value(0);
    QVERIFY(first);
    QVERIFY(first->objectName().startsWith(QStringLiteral("modeTool."))
            || (first->menu() && first->menu()->objectName().startsWith(QStringLiteral("modeToolMenu."))));
    // 收放保持顺序:最后一个工具最先收。
    QVERIFY(folded.contains(QStringLiteral("qbTool_save")));

    window.resize(2200, 700);
    QTRY_VERIFY_WITH_TIMEOUT(foldedTools().isEmpty(), 2000);
    for (QAction* action : more->menu()->actions())
        QVERIFY(!action->objectName().startsWith(QStringLiteral("modeTool.")));
}

void MainWindowUsageModeTest::contextMenuAddsModeActions() {
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    QVERIFY(window.modeContextActionsForTest().isEmpty());   // 日常看图没有模式动作

    modeAction(window, "organize")->trigger();
    QStringList names;
    for (QAction* action : window.modeContextActionsForTest()) names << action->objectName();
    QVERIFY2(names.contains(QStringLiteral("actCompare")), qPrintable(names.join(u',')));
    QVERIFY(names.contains(QStringLiteral("daily.browse")));
    const int before = names.size();
    plugin::Command favorite;
    favorite.id = QStringLiteral("com.janus.favorites.toggle");
    favorite.title = QStringLiteral("收藏 / 取消收藏");
    favorite.trigger = [] {};
    QVERIFY(ctx.commands()->registerCommand(favorite));
    QTRY_COMPARE_WITH_TIMEOUT(window.modeContextActionsForTest().size(), before + 1, 2000);
    QVERIFY(window.modeContextActionsForTest().size() <= 3);   // 设计稿:每模式至多 3 项
}

void MainWindowUsageModeTest::restoreDailyLayoutReturnsToDaily() {
    Config cfg;
    cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("batch"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    QVERIFY(tool(window, QStringLiteral("qbTool_batch")));
    window.findChild<QAction*>(QStringLiteral("actRestoreDailyLayout"))->trigger();
    QCOMPARE(window.usageModeForTest(), ui::UsageMode::Daily);
    QCOMPARE(cfg.get(QStringLiteral("ui/usageMode")).toString(), QStringLiteral("daily"));
    QVERIFY(!tool(window, QStringLiteral("qbTool_batch")));
    QVERIFY(modeAction(window, "daily")->isChecked());
}

// 漫画与长图(B2 切片 B):阅读方向按钮文字跟随当前方向,封面单页是开关;两者写
// 双页阅读窗读取的同一组配置键。
void MainWindowUsageModeTest::readerToolsDriveDualPageSettings() {
    Config cfg;
    cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("reader"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    for (const char* name : {"qbTool_openBook", "qbTool_dualPage", "qbTool_readDir",
                             "qbTool_coverAlone", "qbTool_goToPage"})
        QVERIFY2(tool(window, QLatin1String(name)), name);
    QVERIFY(tool(window, QStringLiteral("qbTool_openBook"))->defaultAction()->isEnabled());

    QAction* dir = tool(window, QStringLiteral("qbTool_readDir"))->defaultAction();
    QCOMPARE(dir->text(), QStringLiteral("左 → 右"));   // 默认 ltr
    dir->trigger();
    QCOMPARE(cfg.get(QStringLiteral("dualPage/direction")).toString(), QStringLiteral("rtl"));
    QTRY_COMPARE(dir->text(), QStringLiteral("右 → 左"));
    dir->trigger();
    QCOMPARE(cfg.get(QStringLiteral("dualPage/direction")).toString(), QStringLiteral("ltr"));

    QAction* cover = tool(window, QStringLiteral("qbTool_coverAlone"))->defaultAction();
    QVERIFY(cover->isCheckable() && cover->isChecked());   // 默认封面单页
    cover->trigger();
    QCOMPARE(cfg.get(QStringLiteral("dualPage/coverAlone"), true).toBool(), false);   // 缺省值是 true:防空过
    QTRY_VERIFY(!cover->isChecked());
    cover->trigger();
    QCOMPARE(cfg.get(QStringLiteral("dualPage/coverAlone")).toBool(), true);
    QTRY_VERIFY(cover->isChecked());
}

void MainWindowUsageModeTest::goToPageJumpsWithinTheFolder() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    QStringList paths;
    for (int i = 1; i <= 5; ++i) paths << writeImage(temp, QStringLiteral("p%1.png").arg(i));
    Config cfg;
    cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("reader"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1600, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openImage(paths.first());
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), paths.first(), 5000);
    QAction* page = tool(window, QStringLiteral("qbTool_goToPage"))->defaultAction();
    QTRY_COMPARE_WITH_TIMEOUT(page->text(), QStringLiteral("1 / 5"), 5000);   // 扫描完成后
    QVERIFY(page->isEnabled());

    auto* poll = new QTimer(&window);
    poll->setInterval(10);
    connect(poll, &QTimer::timeout, poll, [poll] {
        auto* dialog = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
        if (!dialog) return;
        dialog->setIntValue(4);
        dialog->accept();
        poll->deleteLater();
    });
    poll->start();
    page->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), paths.at(3), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(page->text(), QStringLiteral("4 / 5"), 5000);
}

// 整理与选片:5 颗星写的是对比选片窗 / 浏览窗共用的评分库(配置键 compareCull)。
void MainWindowUsageModeTest::ratingStarsWriteTheSharedCullStore() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString path = writeImage(temp, QStringLiteral("rate.png"));
    Config cfg;
    cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("organize"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1600, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* stars = quickBar(window)->findChild<QWidget*>(QStringLiteral("qbTool_rating"));
    QVERIFY(stars);
    QVERIFY(!stars->isEnabled());   // 无图不可评
    window.openImage(path);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), path, 5000);
    QTRY_VERIFY(stars->isEnabled());

    const auto storedRating = [&cfg, &path] {
        const QJsonObject all = QJsonDocument::fromJson(
            cfg.get(QStringLiteral("compareCull")).toString().toUtf8()).object();
        const QJsonArray record = all.value(path).toArray();
        return record.isEmpty() ? 0 : record.at(0).toInt();
    };
    // 点第 4 颗星 → 4 星;再点第 4 颗 → 清除(与对比选片窗同语义)。
    // 星位与 RatingStars 一致:左内边距 6、星 15、间距 1。
    const auto clickStar = [stars](int star) {
        const int x = 6 + (star - 1) * 16 + 7;
        QTest::mouseClick(stars, Qt::LeftButton, {}, QPoint(x, stars->height() / 2));
    };
    clickStar(4);
    QCOMPARE(storedRating(), 4);
    QVERIFY(window.findChild<QAction*>(QStringLiteral("actRate4"))->isChecked());
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("4")));
    clickStar(4);
    QCOMPARE(storedRating(), 0);
    window.findChild<QAction*>(QStringLiteral("actRate2"))->trigger();
    QCOMPARE(storedRating(), 2);
    QVERIFY(stars->accessibleName().contains(QStringLiteral("2")));
}

// 对稿用:设 JANUS_SNAP_DIR 时按两套主题截每种模式的主工具栏(未设则跳过)。
void MainWindowUsageModeTest::snapshotEachModeToolbar() {
    const QString dir = qEnvironmentVariable("JANUS_SNAP_DIR");
    if (dir.isEmpty()) QSKIP("JANUS_SNAP_DIR 未设置");
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    const auto oldPalette = qApp->palette();
    const auto oldStyle = qApp->styleSheet();
    ui::ThemeService theme(&cfg, ctx.eventBus());
    ctx.services()->registerService<plugin::IThemeService>(&theme);
    const auto restore = qScopeGuard([&] {
        ctx.services()->unregisterService<plugin::IThemeService>();
        qApp->setStyleSheet(oldStyle);
        qApp->setPalette(oldPalette);
    });
    for (plugin::ThemeMode themeMode : {plugin::ThemeMode::Light, plugin::ThemeMode::Dark}) {
        theme.setMode(themeMode);
        theme.apply();
        ui::MainWindow window(&ctx);
        window.resize(1440, 600);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        for (const auto& info : ui::usageModes()) {
            modeAction(window, info.configId)->trigger();
            QTest::qWait(50);
            const QString name = QStringLiteral("/mode-%1-%2.png")
                .arg(QLatin1String(info.configId),
                     themeMode == plugin::ThemeMode::Light ? QStringLiteral("light")
                                                           : QStringLiteral("dark"));
            quickBar(window)->grab().save(dir + name);
        }
        if (auto* mode = tool(window, QStringLiteral("qbMode"))) {
            mode->menu()->popup(mode->mapToGlobal(QPoint(0, mode->height())));
            QCoreApplication::processEvents();
            mode->menu()->grab().save(dir + (themeMode == plugin::ThemeMode::Light
                ? QStringLiteral("/mode-menu-light.png") : QStringLiteral("/mode-menu-dark.png")));
            mode->menu()->close();
        }
    }
}

QTEST_MAIN(MainWindowUsageModeTest)
#include "MainWindowUsageModeTest.moc"
