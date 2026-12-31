#include "janus/ui/MainWindow.h"
#include "janus/plugin/ThemeTypes.h"
#include <QHash>
#include "janus/ui/UsageModes.h"
#include "janus/ui/DailyToolbarLayout.h"
#include "janus/ui/ThemeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/PluginManager.h"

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
#include <QDir>
#include <QScopeGuard>
#include <QMenu>
#include <QMenuBar>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QToolBar>
#include <QDialog>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTimer>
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

// 与 MainWindow 同一口径:默认工具在前,备选默认隐藏。
ui::ToolbarCatalog catalogFor(ui::UsageMode mode) {
    ui::ToolbarCatalog catalog;
    for (const auto& tool : ui::modeTools(mode)) catalog.known << QLatin1String(tool.id);
    for (const auto& tool : ui::modeExtraTools(mode)) {
        catalog.known << QLatin1String(tool.id);
        catalog.defaultHidden << QLatin1String(tool.id);
    }
    return catalog;
}

QVariantMap storedLayout(ui::UsageMode mode, const QList<QStringList>& positions,
                         const QStringList& hidden = {}) {
    ui::DailyToolbarLayout layout;
    layout.positions = positions;
    layout.hidden = hidden;
    return ui::DailyToolbarLayoutModel::toVariant(layout, catalogFor(mode));
}

void registerCommand(core::CoreContext& ctx, const char* id, int* counter = nullptr) {
    plugin::Command command;
    command.id = QLatin1String(id);
    command.title = QLatin1String(id);
    command.trigger = [counter] { if (counter) ++*counter; };
    QVERIFY(ctx.commands()->registerCommand(command));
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
    void launchHintRecommendsWithoutSwitching();
    void persistedModeRestoresAndUnknownFallsBack();
    void modeToolsBindLatePluginCommands();
    void narrowWindowFoldsModeToolsIntoMore();
    void contextMenuAddsModeActions();
    void restoreDailyLayoutReturnsToDaily();
    void switchToastUndoesQuietly();
    void viewingModesLightEditingModesDark();
    void readerToolsDriveDualPageSettings();
    void goToPageJumpsWithinTheFolder();
    void ratingStarsWriteTheSharedCullStore();
    void modeLayoutGroupsHidesAndAddsTools();
    void groupPrimaryCanBeCheckableOrDropdown();
    void modeEditorSavesOnlyThatModesLayout();
    void groupFoldsIntoMoreAsOneSubmenu();
    void customModeCopyEditPersistRenameDeleteAndUndo();
    void customModeRejectsInvalidInputsAndCorruptConfig();
    void officeScreenshotButtonIsSplitPrimaryWithDropdownMenu();
    void screenshotLibraryPromotedToOfficeToolbarAndReachableAcrossModes();
    void snapshotEachModeToolbar();
    void snapshotEditorWithPlugins();
};

// 用户 2026-10-29:看图的三种模式用绿白,修图的三种模式用红黑(默认跟随);
// 手选主题后切模式不再改主题,选回「跟随使用模式」又按当前模式换。
void MainWindowUsageModeTest::viewingModesLightEditingModesDark() {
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
    cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("create"));
    theme.setMode(plugin::ThemeMode::Light);
    ui::MainWindow window(&ctx);
    QCOMPARE(theme.mode(), plugin::ThemeMode::Dark);   // 启动即按上次的模式

    for (const auto& info : ui::usageModes()) {
        modeAction(window, info.configId)->trigger();
        QCOMPARE(theme.mode(), info.viewing ? plugin::ThemeMode::Light : plugin::ThemeMode::Dark);
    }

    window.findChild<QAction*>(QStringLiteral("actThemeLight"))->trigger();
    modeAction(window, "office")->trigger();
    QCOMPARE(theme.mode(), plugin::ThemeMode::Light);   // 手选过:不跟模式
    QCOMPARE(cfg.get(QStringLiteral("ui/theme/followMode"), true).toBool(), false);

    auto* follow = window.findChild<QAction*>(QStringLiteral("actThemeMode"));
    QVERIFY(follow);
    follow->trigger();
    QCOMPARE(theme.mode(), plugin::ThemeMode::Dark);    // 截图与办公属于修图组
    QVERIFY(follow->isChecked());
}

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
    // B2-10:切换反馈是画布底部的提示,不再在状态栏重复一遍。
    // 画布上有三个同名提示(模式 / 截图 / 编辑反馈,共用 #canvasToast 样式);raise() 会改子部件
    // 次序,按名字取第一个不一定是模式提示——取正显示的那个。
    QFrame* toast = nullptr;
    for (auto* t : window.findChildren<QFrame*>(QStringLiteral("canvasToast")))
        if (t->isVisible()) toast = t;
    QVERIFY(toast && toast->isVisible());
    QCOMPARE(toast->accessibleName(), QStringLiteral("已切换到「截图与办公」"));
    QVERIFY(!window.statusBar()->currentMessage().contains(QStringLiteral("已切换到")));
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

// B12 / U02:带路径启动、还没选过模式 → 图片照常打开,模式切换器下出不挡操作的提示;
// 文件夹推荐「整理与选片」但不自动切;点推荐才切。选过模式的用户不再看到。
void MainWindowUsageModeTest::launchHintRecommendsWithoutSwitching() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString path = writeImage(temp, QStringLiteral("launch.png"));
    QVERIFY(!path.isEmpty());
    {
        Config cfg;
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::MainWindow window(&ctx);
        window.resize(1400, 900);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.noteLaunchPaths({temp.path()});
        window.openImage(path);
        QFrame* hint = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            (hint = window.findChild<QFrame*>(QStringLiteral("launchModeHint"))) && hint->isVisible(), 5000);
        QCOMPARE(window.usageModeForTest(), ui::UsageMode::Daily);   // 只推荐,不自动切
        auto* title = hint->findChild<QLabel*>(QStringLiteral("launchModeHintTitle"));
        QVERIFY(title && title->text().contains(QStringLiteral("整理与选片")));
        auto* primary = hint->findChild<QPushButton*>(QStringLiteral("launchModeHintPrimary"));
        QVERIFY(primary);
        primary->click();
        QCOMPARE(window.usageModeForTest(), ui::UsageMode::Organize);
        QVERIFY(!hint->isVisible());
        QVERIFY(cfg.get(QStringLiteral("ui/usageModeOnboardingDone")).toBool());
    }
    {
        Config cfg;
        cfg.set(QStringLiteral("ui/usageModeOnboardingDone"), true);
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::MainWindow window(&ctx);
        window.resize(1400, 900);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.noteLaunchPaths({path});
        window.openImage(path);
        QTest::qWait(1200);
        auto* hint = window.findChild<QFrame*>(QStringLiteral("launchModeHint"));
        QVERIFY(!hint || !hint->isVisible());   // 选过模式:不打扰
    }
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
        QVERIFY(customize && customize->isEnabled());   // B2-06:每个模式都能自定义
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

// 设计稿 B2-10:用户切换后画布底部「已切换到…  撤销」。撤销静默切回最近一次切换前的
// 模式并写回配置;别的途径(恢复日常看图布局)切换时收起旧提示;约 4 秒自己收起。
void MainWindowUsageModeTest::switchToastUndoesQuietly() {
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* toast = window.findChild<QFrame*>(QStringLiteral("canvasToast"));
    QVERIFY(toast && !toast->isVisible());
    auto* undo = toast->findChild<QToolButton*>(QStringLiteral("canvasToastAction"));
    QVERIFY(undo);

    modeAction(window, "office")->trigger();
    QVERIFY(toast->isVisible());
    QWidget* canvas = toast->parentWidget();
    QVERIFY(std::abs(toast->x() - (canvas->width() - toast->width()) / 2) <= 1);
    const int gap = canvas->height() - toast->geometry().bottom() - 1;
    QVERIFY2(gap >= 12 && gap <= 40, qPrintable(QString::number(gap)));
    QCOMPARE(toast->focusPolicy(), Qt::NoFocus);   // 不抢画布焦点,撤销不占 Ctrl+Z
    QCOMPARE(undo->focusPolicy(), Qt::NoFocus);
    QVERIFY(undo->shortcut().isEmpty());
    QCOMPARE(undo->text(), QStringLiteral("撤销"));

    modeAction(window, "organize")->trigger();
    QCOMPARE(toast->accessibleName(), QStringLiteral("已切换到「整理与选片」"));
    undo->click();
    QCOMPARE(window.usageModeForTest(), ui::UsageMode::Office);   // 回到最近一次切换之前
    QCOMPARE(cfg.get(QStringLiteral("ui/usageMode")).toString(), QStringLiteral("office"));
    QVERIFY(!toast->isVisible());                                 // 撤销不再弹提示
    QVERIFY(modeAction(window, "office")->isChecked());

    modeAction(window, "batch")->trigger();
    QVERIFY(toast->isVisible());
    window.findChild<QAction*>(QStringLiteral("actRestoreDailyLayout"))->trigger();
    QCOMPARE(window.usageModeForTest(), ui::UsageMode::Daily);
    QVERIFY(!toast->isVisible());

    modeAction(window, "create")->trigger();
    QVERIFY(toast->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(!toast->isVisible(), 7000);
    QCOMPARE(window.usageModeForTest(), ui::UsageMode::Create);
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

// 设计稿 B2-06 / B2-07:每个模式有自己的布局(ui/modeToolbarLayout/<模式>)。隐藏的
// 默认工具不上工具栏,显示出来的备选上;成组的工具合成一个组按钮,主按钮是组内最下方
// 的可用工具,插件命令后到时跟着换;单击 = 主按钮,右键 / Alt+↓ 展开。读布局不回写。
void MainWindowUsageModeTest::modeLayoutGroupsHidesAndAddsTools() {
    Config cfg;
    cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("create"));
    const QString key = QStringLiteral("ui/modeToolbarLayout/create");
    const QVariantMap stored = storedLayout(ui::UsageMode::Create,
        {{"filters", "adjust"}, {"ai"}, {"beforeAfter"}, {"undo"}, {"redo"}, {"redeye"}}, {"save"});
    cfg.set(key, stored);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    window.resize(1600, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(!tool(window, QStringLiteral("qbTool_save")));
    QVERIFY(tool(window, QStringLiteral("qbTool_redeye")));    // 备选显示出来了
    QVERIFY(!tool(window, QStringLiteral("qbTool_frame")));    // 其余备选仍隐藏
    QVERIFY(!tool(window, QStringLiteral("qbTool_adjust")));
    auto* group = tool(window, QStringLiteral("qbModeGroup_0"));
    QVERIFY(group && group->menu());
    QCOMPARE(group->popupMode(), QToolButton::DelayedPopup);
    QVERIFY(group->property("janusToolGroup").toBool());
    QStringList members;
    for (QAction* action : group->menu()->actions()) members << action->objectName();
    QCOMPARE(members, (QStringList{QStringLiteral("modeTool.adjust"),
                                   QStringLiteral("modeTool.filters")}));
    QVERIFY(!group->isEnabled());   // 两个插件命令都还没注册

    int adjusted = 0;
    registerCommand(ctx, "com.janus.filters.dialog");
    QTRY_VERIFY_WITH_TIMEOUT(group->isEnabled(), 2000);
    QCOMPARE(group->defaultAction()->objectName(), QStringLiteral("modeTool.filters"));
    registerCommand(ctx, "com.janus.color-adjust.dialog", &adjusted);
    QTRY_COMPARE_WITH_TIMEOUT(group->defaultAction()->objectName(),
                              QStringLiteral("modeTool.adjust"), 2000);
    QCOMPARE(group->popupMode(), QToolButton::DelayedPopup);   // 换了主按钮仍是组按钮
    QCOMPARE(group->menu()->objectName(), QStringLiteral("modeToolGroupMenu.0"));
    QVERIFY(group->accessibleName().contains(QStringLiteral("工具组")));
    QTest::mouseClick(group, Qt::LeftButton, Qt::NoModifier, QPoint(8, group->height() / 2));
    QTRY_COMPARE(adjusted, 1);

    bool opened = false;
    QTimer::singleShot(0, &window, [&] {
        auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        opened = popup && popup == group->menu();
        if (popup) popup->close();
    });
    QTimer timeout;
    timeout.setSingleShot(true);
    connect(&timeout, &QTimer::timeout, &window, [] {
        if (auto* popup = QApplication::activePopupWidget()) popup->close();
    });
    timeout.start(3000);
    emit group->customContextMenuRequested(QPoint(4, 4));   // 右键
    timeout.stop();
    QVERIFY(opened);

    QCOMPARE(cfg.get(key).toMap(), stored);   // 只读不回写
    modeAction(window, "office")->trigger();
    QVERIFY(!cfg.values.contains(QStringLiteral("ui/modeToolbarLayout/office")));
}

// 组的主按钮沿用成员自己的代理:可勾选的(封面单页)照样切换;主按钮是下拉工具
// (AI 修图)时,单击展开它的成员。
void MainWindowUsageModeTest::groupPrimaryCanBeCheckableOrDropdown() {
    {
        Config cfg;
        cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("reader"));
        cfg.set(QStringLiteral("ui/modeToolbarLayout/reader"),
                storedLayout(ui::UsageMode::Reader, {{"dualPage", "coverAlone"}}));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ui::MainWindow window(&ctx);
        window.resize(1600, 900);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto* group = tool(window, QStringLiteral("qbModeGroup_0"));
        QVERIFY(group && group->defaultAction());
        QAction* cover = group->defaultAction();
        QCOMPARE(cover->objectName(), QStringLiteral("modeTool.coverAlone"));
        QVERIFY(cover->isCheckable() && cover->isChecked());
        QVERIFY(tool(window, QStringLiteral("qbTool_openBook")));   // 布局里没写的工具补在后面
        // 用户点的是组按钮:QToolButton 先翻转勾选再触发,走 triggerModeTool 的先记后刷。
        QTest::mouseClick(group, Qt::LeftButton, Qt::NoModifier, QPoint(8, group->height() / 2));
        QTRY_COMPARE(cfg.get(QStringLiteral("dualPage/coverAlone"), true).toBool(), false);
        QTRY_VERIFY(!cover->isChecked());
        QTest::mouseClick(group, Qt::LeftButton, Qt::NoModifier, QPoint(8, group->height() / 2));
        QTRY_COMPARE(cfg.get(QStringLiteral("dualPage/coverAlone"), false).toBool(), true);
        QTRY_VERIFY(cover->isChecked());
    }
    Config cfg;
    cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("create"));
    cfg.set(QStringLiteral("ui/modeToolbarLayout/create"),
            storedLayout(ui::UsageMode::Create, {{"adjust", "ai"}}));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    window.resize(1600, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* group = tool(window, QStringLiteral("qbModeGroup_0"));
    QVERIFY(group);
    registerCommand(ctx, "com.janus.ai-matting.remove-background");
    QTRY_VERIFY_WITH_TIMEOUT(group->isEnabled(), 2000);
    QVERIFY(group->defaultAction()->menu());
    QCOMPARE(group->menu()->objectName(), QStringLiteral("modeToolGroupMenu.0"));
    QTest::mouseClick(group, Qt::LeftButton, Qt::NoModifier, QPoint(8, group->height() / 2));
    QTRY_VERIFY(QApplication::activePopupWidget());
    QCOMPARE(QApplication::activePopupWidget()->objectName(), QStringLiteral("modeToolMenu.ai"));
    QApplication::activePopupWidget()->close();
}

// 自定义工具栏编辑的是当前模式:修图与创作里把「红眼消除」显示出来并保存,只写
// ui/modeToolbarLayout/create,工具栏随即出现该按钮;取消不写任何键。
void MainWindowUsageModeTest::modeEditorSavesOnlyThatModesLayout() {
    Config cfg;
    cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("create"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(!tool(window, QStringLiteral("qbTool_redeye")));
    window.findChild<QAction*>(QStringLiteral("actCustomizeDailyToolbar"))->trigger();
    auto* dialog = window.findChild<QDialog*>(QStringLiteral("dailyToolbarLayoutDialog"));
    QVERIFY(dialog);
    QVERIFY(dialog->windowTitle().contains(QStringLiteral("修图与创作")));
    auto* hidden = dialog->findChild<QListWidget*>(QStringLiteral("dailyToolbarHiddenList"));
    QVERIFY(hidden);
    QStringList hiddenIds;
    for (int row = 0; row < hidden->count(); ++row)
        hiddenIds << hidden->item(row)->data(Qt::UserRole).toString();
    QCOMPARE(hiddenIds, (QStringList{QStringLiteral("autoEnhance"), QStringLiteral("redeye"),
                                     QStringLiteral("frame"), QStringLiteral("watermark"),
                                     QStringLiteral("collage"), QStringLiteral("palette")}));
    // 没装插件:备选都标「插件未加载」。
    QVERIFY(hidden->item(1)->data(Qt::AccessibleTextRole).toString().contains(QStringLiteral("插件未加载")));
    hidden->setCurrentRow(1);
    dialog->findChild<QPushButton*>(QStringLiteral("dailyToolbarShowButton"))->click();
    dialog->findChild<QPushButton*>(QStringLiteral("dailyToolbarSaveButton"))->click();
    QTRY_VERIFY(tool(window, QStringLiteral("qbTool_redeye")));
    const auto stored = ui::DailyToolbarLayoutModel::fromVariant(
        cfg.get(QStringLiteral("ui/modeToolbarLayout/create")).toMap(),
        catalogFor(ui::UsageMode::Create));
    QCOMPARE(stored.positions.last(), QStringList{QStringLiteral("redeye")});
    QVERIFY(!cfg.values.contains(QStringLiteral("ui/dailyToolbarLayout")));
    QTRY_VERIFY(!window.findChild<QDialog*>(QStringLiteral("dailyToolbarLayoutDialog")));

    modeAction(window, "office")->trigger();
    window.findChild<QAction*>(QStringLiteral("actCustomizeDailyToolbar"))->trigger();
    QTRY_VERIFY(window.findChild<QDialog*>(QStringLiteral("dailyToolbarLayoutDialog")));
    dialog = window.findChild<QDialog*>(QStringLiteral("dailyToolbarLayoutDialog"));
    QVERIFY(dialog->windowTitle().contains(QStringLiteral("截图与办公")));
    dialog->findChild<QPushButton*>(QStringLiteral("dailyToolbarCancelButton"))->click();
    QVERIFY(!cfg.values.contains(QStringLiteral("ui/modeToolbarLayout/office")));
}

// 窄窗口收进「更多」时,一个工具组整组收成一个子菜单(成员是组菜单里的同一批动作)。
void MainWindowUsageModeTest::groupFoldsIntoMoreAsOneSubmenu() {
    Config cfg;
    cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("create"));
    cfg.set(QStringLiteral("ui/modeToolbarLayout/create"),
            storedLayout(ui::UsageMode::Create,
                         {{"ai"}, {"beforeAfter"}, {"undo"}, {"redo"}, {"save"}, {"filters", "adjust"}}));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    window.resize(820, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* group = tool(window, QStringLiteral("qbModeGroup_5"));
    auto* more = tool(window, QStringLiteral("qbMore"));
    QVERIFY(group && more && more->menu());
    QTRY_VERIFY_WITH_TIMEOUT(!group->isVisible(), 2000);   // 最后一个位置最先收
    QList<QMenu*> groups;
    for (QAction* action : more->menu()->actions())
        if (action->menu() && action->menu()->objectName().startsWith(QStringLiteral("modeToolGroupMenu.")))
            groups << action->menu();
    QCOMPARE(groups.size(), 1);
    QCOMPARE(groups.first(), group->menu());
    QVERIFY(groups.first()->title().startsWith(QStringLiteral("工具组：")));
    QStringList members;
    for (QAction* action : groups.first()->actions()) members << action->objectName();
    QCOMPARE(members, (QStringList{QStringLiteral("modeTool.adjust"), QStringLiteral("modeTool.filters")}));

    window.resize(2200, 700);
    QTRY_VERIFY_WITH_TIMEOUT(group->isVisible(), 2000);
    for (QAction* action : more->menu()->actions())
        QVERIFY(!action->menu() || action->menu() != group->menu());
}

void MainWindowUsageModeTest::customModeCopyEditPersistRenameDeleteAndUndo() {
    Config cfg;
    cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("office"));
    const auto oldPalette = qApp->palette();
    const auto oldStyle = qApp->styleSheet();
    const auto restore = qScopeGuard([&] {
        qApp->setStyleSheet(oldStyle);
        qApp->setPalette(oldPalette);
    });
    QString officeCustomId;
    QString dailyCustomId;
    {
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ui::ThemeService theme(&cfg, ctx.eventBus());
        ctx.services()->registerService<plugin::IThemeService>(&theme);
        const auto unreg = qScopeGuard([&] {
            ctx.services()->unregisterService<plugin::IThemeService>();
        });
        ui::MainWindow window(&ctx);
        window.resize(1600, 900);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QCOMPARE(window.usageModeForTest(), ui::UsageMode::Office);
        QCOMPARE(theme.mode(), plugin::ThemeMode::Dark);

        // 复制「截图与办公」为个人模式：切到个人模式，沿用深色主题，内置模式取消勾选。
        officeCustomId = window.createCustomUsageMode(QStringLiteral("办公精简"));
        QVERIFY(ui::CustomUsageModeStore::isValidId(officeCustomId));
        QCOMPARE(window.customUsageModeIdForTest(), officeCustomId);
        QCOMPARE(window.usageModeForTest(), ui::UsageMode::Office);
        QCOMPARE(cfg.get(QStringLiteral("ui/usageMode")).toString(), officeCustomId);
        QCOMPARE(theme.mode(), plugin::ThemeMode::Dark);
        QCOMPARE(tool(window, QStringLiteral("qbMode"))->text(), QStringLiteral("办公精简"));
        QVERIFY(!modeAction(window, "office")->isChecked());
        auto* customAct = window.findChild<QAction*>(QStringLiteral("usageMode.") + officeCustomId);
        QVERIFY(customAct && customAct->isChecked());
        QVERIFY(customAct->toolTip().contains(QStringLiteral("截图与办公")));
        QVERIFY(window.findChild<QAction*>(QStringLiteral("actRenameCustomMode")));
        QVERIFY(window.findChild<QAction*>(QStringLiteral("actDeleteCustomMode")));

        // 切换提示条点「撤销」静默回到内置「截图与办公」。
        QFrame* toast = nullptr;
        for (auto* t : window.findChildren<QFrame*>(QStringLiteral("canvasToast")))
            if (t->isVisible()) toast = t;
        QVERIFY(toast);
        auto* undoBtn = toast->findChild<QToolButton*>(QStringLiteral("canvasToastAction"));
        QVERIFY(undoBtn);
        undoBtn->click();
        QCOMPARE(window.usageModeForTest(), ui::UsageMode::Office);
        QVERIFY(window.customUsageModeIdForTest().isEmpty());

        // 从菜单切回个人模式，在工具栏编辑器中添加跨模式工具「对比选片」。
        customAct = window.findChild<QAction*>(QStringLiteral("usageMode.") + officeCustomId);
        QVERIFY(customAct);
        customAct->trigger();
        QCOMPARE(window.customUsageModeIdForTest(), officeCustomId);

        window.findChild<QAction*>(QStringLiteral("actCustomizeDailyToolbar"))->trigger();
        auto* dialog = window.findChild<QDialog*>(QStringLiteral("dailyToolbarLayoutDialog"));
        QVERIFY(dialog);
        QVERIFY(dialog->windowTitle().contains(QStringLiteral("办公精简")));
        auto* hidden = dialog->findChild<QListWidget*>(QStringLiteral("dailyToolbarHiddenList"));
        QVERIFY(hidden);
        int compareRow = -1;
        for (int row = 0; row < hidden->count(); ++row) {
            if (hidden->item(row)->data(Qt::UserRole).toString() == QStringLiteral("compare")) {
                compareRow = row;
                break;
            }
        }
        QVERIFY2(compareRow >= 0, "Custom Office mode must expose cross-mode tools like compare");
        hidden->setCurrentRow(compareRow);
        dialog->findChild<QPushButton*>(QStringLiteral("dailyToolbarShowButton"))->click();
        dialog->findChild<QPushButton*>(QStringLiteral("dailyToolbarSaveButton"))->click();
        QTRY_VERIFY(!window.findChild<QDialog*>(QStringLiteral("dailyToolbarLayoutDialog")));
        QVERIFY(tool(window, QStringLiteral("qbTool_compare")));
        QVERIFY(!cfg.values.contains(QStringLiteral("ui/modeToolbarLayout/office")));

        // 切回内置日常看图，通过菜单对话框「复制当前模式…」创建日常个人模式，并添加「向左旋转 90°」。
        modeAction(window, "daily")->trigger();
        QVERIFY(window.customUsageModeIdForTest().isEmpty());
        QCOMPARE(theme.mode(), plugin::ThemeMode::Light);
        window.findChild<QAction*>(QStringLiteral("actCopyCurrentMode"))->trigger();
        auto* nameDlg = window.findChild<QDialog*>(QStringLiteral("customModeNameDialog"));
        QVERIFY(nameDlg);
        auto* nameEdit = nameDlg->findChild<QLineEdit*>(QStringLiteral("customModeNameEdit"));
        auto* okBtn = nameDlg->findChild<QPushButton*>(QStringLiteral("customModeNameConfirm"));
        QVERIFY(nameEdit && okBtn);
        nameEdit->setText(QStringLiteral("   "));
        QVERIFY(!okBtn->isEnabled());
        nameEdit->setText(QStringLiteral("快捷看图"));
        QVERIFY(okBtn->isEnabled());
        okBtn->click();
        QTRY_VERIFY(!window.findChild<QDialog*>(QStringLiteral("customModeNameDialog")));
        dailyCustomId = window.customUsageModeIdForTest();
        QVERIFY(ui::CustomUsageModeStore::isValidId(dailyCustomId));
        QVERIFY(dailyCustomId != officeCustomId);
        QCOMPARE(tool(window, QStringLiteral("qbMode"))->text(), QStringLiteral("快捷看图"));

        window.findChild<QAction*>(QStringLiteral("actCustomizeDailyToolbar"))->trigger();
        dialog = window.findChild<QDialog*>(QStringLiteral("dailyToolbarLayoutDialog"));
        QVERIFY(dialog);
        hidden = dialog->findChild<QListWidget*>(QStringLiteral("dailyToolbarHiddenList"));
        QVERIFY(hidden);
        int rotRow = -1;
        for (int row = 0; row < hidden->count(); ++row) {
            if (hidden->item(row)->data(Qt::UserRole).toString() == QStringLiteral("rotateLeft")) {
                rotRow = row;
                break;
            }
        }
        QVERIFY2(rotRow >= 0, "Custom Daily mode must expose extra daily tools like rotateLeft");
        hidden->setCurrentRow(rotRow);
        dialog->findChild<QPushButton*>(QStringLiteral("dailyToolbarShowButton"))->click();
        dialog->findChild<QPushButton*>(QStringLiteral("dailyToolbarSaveButton"))->click();
        QTRY_VERIFY(!window.findChild<QDialog*>(QStringLiteral("dailyToolbarLayoutDialog")));
        QVERIFY(tool(window, QStringLiteral("qbRotateLeft")));
        QVERIFY(!cfg.values.contains(QStringLiteral("ui/dailyToolbarLayout")));
    }

    // 重启窗口：恢复「快捷看图」与自定义工具，支持重命名和删除回退到基底模式。
    {
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ui::MainWindow window(&ctx);
        window.resize(1600, 900);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QCOMPARE(window.customUsageModeIdForTest(), dailyCustomId);
        QCOMPARE(window.usageModeForTest(), ui::UsageMode::Daily);
        QCOMPARE(tool(window, QStringLiteral("qbMode"))->text(), QStringLiteral("快捷看图"));
        QVERIFY(tool(window, QStringLiteral("qbRotateLeft")));

        QVERIFY(window.renameCustomUsageMode(dailyCustomId, QStringLiteral("极简看图")));
        QCOMPARE(tool(window, QStringLiteral("qbMode"))->text(), QStringLiteral("极简看图"));

        auto* delAct = window.findChild<QAction*>(QStringLiteral("actDeleteCustomMode"));
        QVERIFY(delAct);
        delAct->trigger();
        QVERIFY(window.customUsageModeIdForTest().isEmpty());
        QCOMPARE(window.usageModeForTest(), ui::UsageMode::Daily);
        QCOMPARE(cfg.get(QStringLiteral("ui/usageMode")).toString(), QStringLiteral("daily"));
        QVERIFY(!tool(window, QStringLiteral("qbRotateLeft")));
        QVERIFY(!window.findChild<QAction*>(QStringLiteral("usageMode.") + dailyCustomId));
        QVERIFY(window.findChild<QAction*>(QStringLiteral("usageMode.") + officeCustomId));
    }
}

void MainWindowUsageModeTest::customModeRejectsInvalidInputsAndCorruptConfig() {
    // 1. Corrupt config entries are ignored while valid ones survive.
    QVariantList mixed;
    mixed.append(QStringLiteral("not-a-map"));
    mixed.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("daily")},
                             {QStringLiteral("name"), QStringLiteral("bad-prefix")},
                             {QStringLiteral("baseMode"), QStringLiteral("daily")}});
    mixed.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("custom.bad id")},
                             {QStringLiteral("name"), QStringLiteral("bad-chars")},
                             {QStringLiteral("baseMode"), QStringLiteral("daily")}});
    mixed.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("custom.1")},
                             {QStringLiteral("name"), QStringLiteral("   ")},
                             {QStringLiteral("baseMode"), QStringLiteral("daily")}});
    mixed.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("custom.2")},
                             {QStringLiteral("name"), QStringLiteral("unknown-base")},
                             {QStringLiteral("baseMode"), QStringLiteral("future")}});
    mixed.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("custom.ok")},
                             {QStringLiteral("name"), QStringLiteral("保留项")},
                             {QStringLiteral("baseMode"), QStringLiteral("create")}});
    mixed.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("custom.ok")},
                             {QStringLiteral("name"), QStringLiteral("重复项")},
                             {QStringLiteral("baseMode"), QStringLiteral("office")}});
    const auto parsed = ui::CustomUsageModeStore::fromVariant(mixed);
    QCOMPARE(parsed.size(), 1);
    QCOMPARE(parsed.first().id, QStringLiteral("custom.ok"));
    QCOMPARE(parsed.first().name, QStringLiteral("保留项"));
    QCOMPARE(parsed.first().baseMode, ui::UsageMode::Create);

    // 2. Startup with a removed custom mode id displays Daily without clobbering config.
    Config cfg;
    cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("custom.deleted"));
    cfg.set(QStringLiteral("ui/customUsageModes"), mixed);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    QCOMPARE(window.usageModeForTest(), ui::UsageMode::Daily);
    QVERIFY(window.customUsageModeIdForTest().isEmpty());
    QCOMPARE(cfg.get(QStringLiteral("ui/usageMode")).toString(), QStringLiteral("custom.deleted"));

    // 3. Invalid create/rename/delete inputs return failure cleanly.
    QVERIFY(window.createCustomUsageMode(QStringLiteral("   ")).isEmpty());
    QVERIFY(!window.renameCustomUsageMode(QStringLiteral("custom.ok"), QStringLiteral("  ")));
    QVERIFY(!window.renameCustomUsageMode(QStringLiteral("custom.nope"), QStringLiteral("新名字")));
    QVERIFY(!window.renameCustomUsageMode(QStringLiteral("daily"), QStringLiteral("新名字")));
    QVERIFY(!window.deleteCustomUsageMode(QStringLiteral("custom.nope")));
    QVERIFY(!window.deleteCustomUsageMode(QStringLiteral("daily")));

    // 4. Cap at kMaxModes (32) disables further creation.
    for (int i = 1; i < ui::CustomUsageModeStore::kMaxModes; ++i)
        QVERIFY(!window.createCustomUsageMode(QStringLiteral("模式 %1").arg(i)).isEmpty());
    QVERIFY(window.createCustomUsageMode(QStringLiteral("超出上限")).isEmpty());
    auto* copyAct = window.findChild<QAction*>(QStringLiteral("actCopyCurrentMode"));
    QVERIFY(copyAct && !copyAct->isEnabled());
}

void MainWindowUsageModeTest::officeScreenshotButtonIsSplitPrimaryWithDropdownMenu() {
    Config cfg;
    cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("office"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    window.resize(1600, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* shotBtn = tool(window, QStringLiteral("qbTool_screenshot"));
    QVERIFY(shotBtn && shotBtn->defaultAction() && shotBtn->menu());
    QCOMPARE(shotBtn->popupMode(), QToolButton::MenuButtonPopup);
    QVERIFY(shotBtn->property("janusSplitMenu").toBool());
    QVERIFY(!shotBtn->defaultAction()->isEnabled());

    // Dropdown menu contains Scroll Capture, FullScreen Capture, separator, and Screenshot Library;
    // NO "区域截图" / "窗口截图" two-choice split!
    QStringList dropdownItems;
    for (QAction* act : shotBtn->menu()->actions()) {
        if (act->isSeparator()) {
            dropdownItems << QStringLiteral("|");
            continue;
        }
        const QString baseTitle = act->property("modeTitle").toString();
        dropdownItems << (baseTitle.isEmpty() ? act->text() : baseTitle);
    }
    QCOMPARE(dropdownItems, (QStringList{
        QStringLiteral("滚动长截图"),
        QStringLiteral("全屏截图"),
        QStringLiteral("|"),
        QStringLiteral("截屏专栏…"),
    }));

    int regionTriggered = 0;
    int scrollTriggered = 0;
    int fullTriggered = 0;
    int windowAliasTriggered = 0;

    const auto regShotCmd = [&](const char* id, const QString& title, const QString& anchor, int* count) {
        plugin::Command cmd;
        cmd.id = QLatin1String(id);
        cmd.title = title;
        cmd.anchor = anchor;
        cmd.trigger = [count] { ++(*count); };
        QVERIFY(ctx.commands()->registerCommand(cmd));
    };
    regShotCmd("com.janus.screenshot.capture-region", QStringLiteral("截图"),
               QStringLiteral("main_menu/plugins/tools"), &regionTriggered);
    regShotCmd("com.janus.screenshot.capture-window", QStringLiteral("截图"),
               QStringLiteral("internal/compat"), &windowAliasTriggered);
    regShotCmd("com.janus.screenshot.capture-region-instant", QStringLiteral("截图"),
               QStringLiteral("internal/instant"), &regionTriggered);
    regShotCmd("com.janus.screenshot.capture-scroll", QStringLiteral("滚动长截图"),
               QStringLiteral("main_menu/plugins/tools"), &scrollTriggered);
    regShotCmd("com.janus.screenshot.capture-fullscreen", QStringLiteral("全屏截图"),
               QStringLiteral("main_menu/plugins/tools"), &fullTriggered);

    QTRY_VERIFY_WITH_TIMEOUT(shotBtn->defaultAction()->isEnabled(), 2000);
    QVERIFY(shotBtn->isEnabled());

    // Single-clicking the left primary body of qbTool_screenshot directly launches unified screenshot!
    QTest::mouseClick(shotBtn, Qt::LeftButton, Qt::NoModifier, QPoint(10, shotBtn->height() / 2));
    QTRY_COMPARE(regionTriggered, 1);
    QVERIFY(!QApplication::activePopupWidget());

    // Clicking the right ::menu-button arrow zone opens shotBtn->menu() without firing primary capture!
    bool splitPopupOpened = false;
    QTimer::singleShot(0, &window, [&] {
        auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        splitPopupOpened = (popup && popup == shotBtn->menu());
        if (popup) popup->close();
    });
    QTimer popupGuard;
    popupGuard.setSingleShot(true);
    connect(&popupGuard, &QTimer::timeout, &window, [] {
        if (auto* popup = QApplication::activePopupWidget()) popup->close();
    });
    popupGuard.start(3000);
    QTest::mouseClick(shotBtn, Qt::LeftButton, Qt::NoModifier,
                      QPoint(shotBtn->width() - 6, shotBtn->height() / 2));
    popupGuard.stop();
    QVERIFY(splitPopupOpened);
    QCOMPARE(regionTriggered, 1);

    // Dropdown actions trigger scroll capture and fullscreen capture respectively.
    shotBtn->menu()->actions().at(0)->trigger();
    QTRY_COMPARE(scrollTriggered, 1);
    shotBtn->menu()->actions().at(1)->trigger();
    QTRY_COMPARE(fullTriggered, 1);

    // Internal compatibility/instant commands must NOT leak into the Plugins -> Tools menu!
    auto* toolsMenu = window.findChild<QMenu*>(QStringLiteral("pluginGroupTools"));
    QVERIFY(toolsMenu);
    QStringList menuTexts;
    for (QAction* act : toolsMenu->actions()) {
        if (!act->isSeparator())
            menuTexts << act->text();
    }
    QCOMPARE(menuTexts.count(QStringLiteral("截图")), 1);
    QVERIFY(!menuTexts.contains(QStringLiteral("区域截图")));
    QVERIFY(!menuTexts.contains(QStringLiteral("窗口截图")));
    QVERIFY(!menuTexts.contains(QStringLiteral("快速区域截图")));

    // Narrow window overflow into "更多" preserves both direct "截图" action and submenu!
    window.resize(420, 700);
    QTRY_VERIFY_WITH_TIMEOUT(!shotBtn->isVisible(), 2000);
    auto* more = tool(window, QStringLiteral("qbMore"));
    QVERIFY(more && more->menu());
    bool foundDirectProxy = false;
    bool foundDropdownSubmenu = false;
    for (QAction* act : more->menu()->actions()) {
        if (act == shotBtn->defaultAction())
            foundDirectProxy = true;
        if (act->menu() == shotBtn->menu())
            foundDropdownSubmenu = true;
    }
    QVERIFY(foundDirectProxy);
    QVERIFY(foundDropdownSubmenu);
}

void MainWindowUsageModeTest::screenshotLibraryPromotedToOfficeToolbarAndReachableAcrossModes() {
    Config cfg;
    cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("office"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    window.resize(1600, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* officeLibBtn = tool(window, QStringLiteral("qbTool_screenshotLibrary"));
    QVERIFY(officeLibBtn && officeLibBtn->defaultAction());
    QTRY_VERIFY_WITH_TIMEOUT(officeLibBtn->isVisible(), 2000);
    QCOMPARE(officeLibBtn->toolButtonStyle(), Qt::ToolButtonTextBesideIcon);
    QVERIFY(officeLibBtn->defaultAction()->isEnabled());
    QVERIFY(!tool(window, QStringLiteral("qbScreenshotLib")));

    // In other non-Daily modes (e.g. Create), compact qbScreenshotLib sits beside qbFull
    // and narrow 820px folding still avoids Qt's overflow extension button.
    modeAction(window, "create")->trigger();
    QCOMPARE(window.usageModeForTest(), ui::UsageMode::Create);
    auto* compactLibBtn = tool(window, QStringLiteral("qbScreenshotLib"));
    QVERIFY(compactLibBtn);
    QTRY_VERIFY_WITH_TIMEOUT(compactLibBtn->isVisible(), 2000);
    QCOMPARE(compactLibBtn->toolButtonStyle(), Qt::ToolButtonIconOnly);

    window.resize(820, 700);
    QCoreApplication::processEvents();
    auto* extension = quickBar(window)->findChild<QToolButton*>(QStringLiteral("qt_toolbar_ext_button"));
    QVERIFY(!extension || !extension->isVisible());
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
    cfg.set(QStringLiteral("ui/theme/followMode"), false);   // 对稿要两套主题各截一遍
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
        // B2-10:切换后画布底部的「已切换到…  撤销」(最后一次切到的是批量处理与输出)。
        if (auto* toast = window.findChild<QFrame*>(QStringLiteral("canvasToast"));
            toast && toast->isVisible()) {
            const QRect area = toast->geometry().adjusted(-60, -40, 60, 20)
                                   .intersected(toast->parentWidget()->rect());
            toast->parentWidget()->grab(area).save(dir + (themeMode == plugin::ThemeMode::Light
                ? QStringLiteral("/mode-toast-light.png") : QStringLiteral("/mode-toast-dark.png")));
        }
        if (auto* mode = tool(window, QStringLiteral("qbMode"))) {
            mode->menu()->popup(mode->mapToGlobal(QPoint(0, mode->height())));
            QCoreApplication::processEvents();
            mode->menu()->grab().save(dir + (themeMode == plugin::ThemeMode::Light
                ? QStringLiteral("/mode-menu-light.png") : QStringLiteral("/mode-menu-dark.png")));
            mode->menu()->close();
        }
        // B2-07:截图与办公里把「标注」「马赛克」并成一组(组按钮 + 展开的组菜单)。
        const QString suffix = themeMode == plugin::ThemeMode::Light ? QStringLiteral("light")
                                                                     : QStringLiteral("dark");
        cfg.set(QStringLiteral("ui/modeToolbarLayout/office"),
                storedLayout(ui::UsageMode::Office,
                             {{"screenshot"}, {"paste"}, {"mosaic", "annotate"}, {"ocr"}, {"output"}}));
        modeAction(window, "daily")->trigger();
        modeAction(window, "office")->trigger();
        QTest::qWait(50);
        quickBar(window)->grab().save(dir + QStringLiteral("/mode-office-group-%1.png").arg(suffix));
        if (auto* group = tool(window, QStringLiteral("qbModeGroup_2"))) {
            group->menu()->popup(group->mapToGlobal(QPoint(0, group->height())));
            QCoreApplication::processEvents();
            group->menu()->grab().save(dir + QStringLiteral("/group-menu-%1.png").arg(suffix));
            group->menu()->close();
        }
        // B2-06 编辑器:日常看图、截图与办公(含工具组)、修图与创作。
        cfg.set(QStringLiteral("ui/modeToolbarLayout/create"),
                storedLayout(ui::UsageMode::Create,
                             {{"filters", "adjust"}, {"ai"}, {"beforeAfter"}, {"undo"}, {"redo"}, {"save"}}));
        for (const char* configId : {"office", "create", "daily"}) {
            modeAction(window, configId)->trigger();
            QTest::qWait(30);
            window.findChild<QAction*>(QStringLiteral("actCustomizeDailyToolbar"))->trigger();
            auto* dialog = window.findChild<QDialog*>(QStringLiteral("dailyToolbarLayoutDialog"));
            if (!dialog) continue;
            QTest::qWait(50);
            dialog->grab().save(dir + QStringLiteral("/editor-%1-%2.png")
                                          .arg(QLatin1String(configId), suffix));
            dialog->reject();
            QCoreApplication::processEvents();
        }
        cfg.remove(QStringLiteral("ui/modeToolbarLayout/create"));
        cfg.remove(QStringLiteral("ui/modeToolbarLayout/office"));
    }
}

// 对稿用:装上真实插件后,修图与创作的工具组按钮(可用态的角标)与编辑器(备选不再
// 标「插件未加载」)。
void MainWindowUsageModeTest::snapshotEditorWithPlugins() {
    const QString dir = qEnvironmentVariable("JANUS_SNAP_DIR");
    if (dir.isEmpty()) QSKIP("JANUS_SNAP_DIR 未设置");
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString path = writeImage(temp, QStringLiteral("plugins.png"));
    Config cfg;
    cfg.set(QStringLiteral("ui/usageMode"), QStringLiteral("create"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"), temp.filePath(QStringLiteral("fav.db")));
    cfg.set(QStringLiteral("ui/modeToolbarLayout/create"),
            storedLayout(ui::UsageMode::Create,
                         {{"filters", "adjust"}, {"ai"}, {"beforeAfter"}, {"undo"}, {"redo"}, {"save"}}));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    const auto oldPalette = qApp->palette();
    const auto oldStyle = qApp->styleSheet();
    ui::ThemeService theme(&cfg, ctx.eventBus());
    ctx.services()->registerService<plugin::IThemeService>(&theme);
    const auto restore = qScopeGuard([&] {
        ctx.services()->unregisterService<plugin::IThemeService>();
        qApp->setStyleSheet(oldStyle);
        qApp->setPalette(oldPalette);
    });
    theme.setMode(plugin::ThemeMode::Light);
    theme.apply();
    ui::MainWindow window(&ctx);
    window.resize(1440, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    window.openImage(path);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), path, 5000);
    auto* group = tool(window, QStringLiteral("qbModeGroup_0"));
    QVERIFY(group);
    QTRY_VERIFY_WITH_TIMEOUT(group->isEnabled(), 5000);
    QTest::qWait(100);
    quickBar(window)->grab().save(dir + QStringLiteral("/mode-create-plugins.png"));
    window.findChild<QAction*>(QStringLiteral("actCustomizeDailyToolbar"))->trigger();
    auto* dialog = window.findChild<QDialog*>(QStringLiteral("dailyToolbarLayoutDialog"));
    QVERIFY(dialog);
    QTest::qWait(100);
    dialog->grab().save(dir + QStringLiteral("/editor-create-plugins.png"));
    dialog->reject();
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowUsageMode, MainWindowUsageModeTest)
#include "MainWindowUsageModeTest.moc"
