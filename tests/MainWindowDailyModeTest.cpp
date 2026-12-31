#include "janus/ui/MainWindow.h"
#include "janus/plugin/ThemeTypes.h"
#include <QHash>
#include "janus/uikit/IImageEditUiService.h"
#include "janus/ui/ThemeService.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/ServiceLocator.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QDockWidget>
#include <QDir>
#include <QDialog>
#include <QDialogButtonBox>
#include <QImage>
#include <QLineEdit>
#include <QLabel>
#include <QListWidget>
#include <QTreeWidget>
#include <janus/ui/DailyToolbarLayout.h>
#include <QMenu>
#include <QMenuBar>
#include <QTemporaryDir>
#include <QScopeGuard>
#include <QPushButton>
#include <QTimer>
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

bool menuContains(const QList<QAction*>& actions, const QAction* expected) {
    for (auto* action : actions) {
        if (action == expected) return true;
        if (action->menu() && menuContains(action->menu()->actions(), expected)) return true;
    }
    return false;
}

bool menuHasLabel(const QMenu* menu, const QString& label) {
    for (auto* action : menu->actions())
        if (action->text().contains(label)) return true;
    return false;
}

QAction* hudAction(ui::MainWindow& window) {
#ifdef Q_OS_MACOS
    const QKeySequence expected(Qt::CTRL | Qt::Key_I);
#else
    const QKeySequence expected(Qt::CTRL | Qt::Key_H);
#endif
    for (auto* action : window.findChildren<QAction*>())
        if (action->shortcut() == expected) return action;
    return nullptr;
}

void captureDailyWindow(ui::MainWindow& window, core::CoreContext& ctx,
                        Config& cfg, const QString& name) {
    const QString directory = qEnvironmentVariable("JANUS_DAILY_CAPTURE_DIR");
    if (directory.isEmpty()) return;
    QVERIFY(QDir().mkpath(directory));
    const auto oldPalette = qApp->palette();
    const auto oldFont = qApp->font();
    const auto oldStyle = qApp->styleSheet();
    const auto oldMode = cfg.get(QStringLiteral("theme/mode"));
    ui::ThemeService theme(&cfg, ctx.eventBus());
    ctx.services()->registerService<plugin::IThemeService>(&theme);
    const auto restore = qScopeGuard([&] {
        ctx.services()->unregisterService<plugin::IThemeService>();
        qApp->setStyleSheet(oldStyle);
        qApp->setPalette(oldPalette);
        qApp->setFont(oldFont);
        if (oldMode.isValid()) cfg.set(QStringLiteral("theme/mode"), oldMode);
        else cfg.remove(QStringLiteral("theme/mode"));
    });
    for (auto mode : {plugin::ThemeMode::Light, plugin::ThemeMode::Dark}) {
        theme.setMode(mode);
        theme.apply();
        QCoreApplication::processEvents();
        const QString suffix = mode == plugin::ThemeMode::Light
            ? QStringLiteral("-light.png") : QStringLiteral("-dark.png");
        QVERIFY(window.grab().save(QDir(directory).filePath(name + suffix)));
        if (mode == plugin::ThemeMode::Dark && name == QStringLiteral("daily-grouped")) {
            window.findChild<QAction*>(QStringLiteral("actCustomizeDailyToolbar"))->trigger();
            auto* dialog = window.findChild<QDialog*>(QStringLiteral("dailyToolbarLayoutDialog"));
            QVERIFY(dialog);
            QCoreApplication::processEvents();
            QVERIFY(dialog->grab().save(QDir(directory).filePath(QStringLiteral("daily-grouped-layout-dark.png"))));
            dialog->reject();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        }
    }
}

const QStringList actionButtons{
    QStringLiteral("qbOpen"), QStringLiteral("qbBrowse"),
    QStringLiteral("qbPrev"), QStringLiteral("qbNext"),
    QStringLiteral("qbFit"), QStringLiteral("qbActual"),
    QStringLiteral("qbZoomOut"), QStringLiteral("qbZoomIn"),
    QStringLiteral("qbProperties"), QStringLiteral("qbFull")};
}

class MainWindowDailyModeTest final : public QObject {
    Q_OBJECT
private slots:
    void defaultLayoutAndSharedActions();
    void dailyModePromptPersistsSelection();
    void narrowWindowKeepsToolbarReachable();
    void moreMenuKeepsOccasionalTools();
    void shellActionsExistAndTrackDocumentState();
    void toolbarLayoutEditorPersistsAndKeepsRequiredActions();
    void groupedToolbarSharesActionsAndTracksAvailability();
    void groupedToolbarOverflowAndCancelledDraft();
    void futureToolbarSchemaStartsWithDefaultsWithoutOverwriting();
    void canvasContextMenuReusesDailyViewActions();
    void restoreLayoutPreservesPreferencesAndEdits();
    void paletteEditingFollowsImageReadiness();
    void screenshotLibraryShortcutButtonVisibleOnQuickBar();
};

void MainWindowDailyModeTest::defaultLayoutAndSharedActions() {
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1400, 850);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* toolbar = window.findChild<QToolBar*>(QStringLiteral("quickBar"));
    QVERIFY(toolbar);
    QCOMPARE(window.toolBarArea(toolbar), Qt::TopToolBarArea);
    QVERIFY(toolbar->isVisible());
    const QRect menuRect(window.menuBar()->mapTo(&window, QPoint()), window.menuBar()->size());
    const QRect toolbarRect(toolbar->mapTo(&window, QPoint()), toolbar->size());
    QVERIFY(toolbarRect.top() > menuRect.bottom());
    QVERIFY(!toolbar->isMovable());

    auto* mode = toolbar->findChild<QToolButton*>(QStringLiteral("qbMode"));
    QVERIFY(mode && mode->menu());
    QVERIFY(mode->text().contains(QStringLiteral("日常看图")));
    QCOMPARE(mode->menu()->objectName(), QStringLiteral("dailyModeMenu"));
    auto* restore = window.findChild<QAction*>(QStringLiteral("actRestoreDailyLayout"));
    QVERIFY(restore && mode->menu()->actions().contains(restore));

    for (const auto& name : actionButtons) {
        auto* button = toolbar->findChild<QToolButton*>(name);
        QVERIFY2(button, qPrintable(name));
        QVERIFY2(button->defaultAction(), qPrintable(name + QStringLiteral(" must reuse an action")));
        QVERIFY2(menuContains(window.menuBar()->actions(), button->defaultAction()), qPrintable(name));
    }
    auto* edit = toolbar->findChild<QToolButton*>(QStringLiteral("qbEdit"));
    QVERIFY(edit && edit->menu());
    QCOMPARE(edit->toolButtonStyle(), Qt::ToolButtonTextBesideIcon);
    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
    QVERIFY(dock && dock->isVisible());
    QCOMPARE(window.dockWidgetArea(dock), Qt::BottomDockWidgetArea);
    auto* hud = hudAction(window);
    QVERIFY(hud && hud->isCheckable());
    QVERIFY(!hud->isChecked());
    captureDailyWindow(window, ctx, cfg, QStringLiteral("daily-wide"));
}

void MainWindowDailyModeTest::dailyModePromptPersistsSelection() {
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(900, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* prompt = window.findChild<QWidget*>(QStringLiteral("stateDailyModePrompt"));
    auto* start = window.findChild<QPushButton*>(QStringLiteral("stateDailyModeStart"));
    QTRY_VERIFY_WITH_TIMEOUT(prompt && prompt->isVisible(), 2000);
    QVERIFY(start);
    QTest::mouseClick(start, Qt::LeftButton);
    QCOMPARE(cfg.get(QStringLiteral("ui/usageMode")).toString(),
             QStringLiteral("daily"));
    QVERIFY(cfg.get(QStringLiteral("ui/usageModeOnboardingDone")).toBool());
    QVERIFY(!prompt->isVisible());
}

void MainWindowDailyModeTest::narrowWindowKeepsToolbarReachable() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    QImage source(64, 48, QImage::Format_RGB32);
    source.fill(QColor(40, 100, 180));
    const QString path = temp.filePath(QStringLiteral("daily-narrow.png"));
    QVERIFY(source.save(path));
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    plugin::Command crop;
    crop.id = QStringLiteral("com.janus.geometry.crop-rotate");
    crop.title = QStringLiteral("裁剪");
    crop.trigger = [] {};
    ui::MainWindow window(&ctx);
    QVERIFY(ctx.commands()->registerCommand(crop));
    window.resize(520, 540);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.openImage(path);
    auto* editButton = window.findChild<QToolButton*>(QStringLiteral("qbEdit"));
    QVERIFY(editButton);
    QTRY_VERIFY_WITH_TIMEOUT(editButton->menu()->actions().first()->isEnabled(), 5000);

    auto* toolbar = window.findChild<QToolBar*>(QStringLiteral("quickBar"));
    QVERIFY(toolbar);
    QVERIFY(toolbar->width() <= window.width());
    const auto menuBottom = window.menuBar()->mapTo(&window, window.menuBar()->rect().bottomLeft()).y();
    QVERIFY(toolbar->mapTo(&window, QPoint()).y() > menuBottom);

    QList<QRect> visibleRects;
    QList<QMenu*> hiddenMenus;
    QList<QToolButton*> hiddenButtons;
    QList<QToolButton*> hiddenMenuButtons;
    bool hiddenButton = false;
    QStringList names = actionButtons;
    names << QStringLiteral("qbMode") << QStringLiteral("qbEdit") << QStringLiteral("qbMore");
    for (const auto& name : names) {
        auto* button = toolbar->findChild<QToolButton*>(name);
        QVERIFY2(button, qPrintable(name));
        if (!button->isVisible()) {
            hiddenButton = true;
            hiddenButtons.append(button);
            if (button->menu()) {
                hiddenMenus.append(button->menu());
                hiddenMenuButtons.append(button);
            }
            continue;
        }
        const QRect rect(button->mapTo(toolbar, QPoint()), button->size());
        QVERIFY2(toolbar->rect().contains(rect), qPrintable(name));
        for (const auto& other : visibleRects) QVERIFY(!rect.intersects(other));
        visibleRects.append(rect);
    }
    if (hiddenButton) {
        auto* extension = toolbar->findChild<QToolButton*>(QStringLiteral("qt_toolbar_ext_button"));
        QVERIFY2(extension && extension->isVisible(), "Hidden daily tools need the toolbar overflow button");
        QTimer popupTimeout;
        popupTimeout.setSingleShot(true);
        popupTimeout.setInterval(3000);
        connect(&popupTimeout, &QTimer::timeout, &window, [] {
            if (auto* popup = QApplication::activePopupWidget()) popup->close();
        });
        if (extension->menu() && !hiddenMenus.isEmpty()) {
            bool inspected = false;
            bool menusReachable = false;
            QTimer::singleShot(0, &window, [&] {
                auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
                inspected = popup != nullptr;
                if (!popup) return;
                menusReachable = true;
                for (auto* hiddenMenu : hiddenMenus) {
                    bool reachable = menuContains(popup->actions(), hiddenMenu->menuAction());
                    for (auto* action : popup->actions())
                        reachable |= action->menu() == hiddenMenu;
                    // QWidgetAction is also acceptable when it really supplies
                    // a visible menu button to the overflow popup.
                    for (auto* button : popup->findChildren<QToolButton*>())
                        reachable |= button->isVisible() && button->menu() == hiddenMenu;
                    menusReachable &= reachable;
                }
                popup->close();
            });
            popupTimeout.start();
            QTest::mouseClick(extension, Qt::LeftButton);
            popupTimeout.stop();
            QCoreApplication::processEvents();
            QVERIFY(inspected);
            QVERIFY2(menusReachable, "Overflow must keep Edit / More popup tools reachable");
        } else if (!extension->menu()) {
            // Docked QMainWindow toolbars normally expand into multiple rows.
            // showMenu() is a no-op in that mode: exercise the actual button.
            QTest::mouseClick(extension, Qt::LeftButton);
            for (auto* button : hiddenButtons)
                QTRY_VERIFY2(button->isVisible(), qPrintable(button->objectName()));
            for (auto* button : hiddenMenuButtons) {
                if (!button->isVisible()) {
                    QTest::mouseClick(extension, Qt::LeftButton);
                    QTRY_VERIFY(button->isVisible());
                }
                QVERIFY2(button->isEnabled(), qPrintable(button->objectName()));
                bool opened = false;
                QTimer::singleShot(0, &window, [&] {
                    auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
                    opened = popup && popup == button->menu();
                    if (popup) popup->close();
                });
                popupTimeout.start();
                QTest::mouseClick(button, Qt::LeftButton);
                popupTimeout.stop();
                QCoreApplication::processEvents();
                QVERIFY2(opened, qPrintable(button->objectName() + QStringLiteral(" menu must open")));
            }
            if (extension->isChecked()) QTest::mouseClick(extension, Qt::LeftButton);
            QTRY_VERIFY(!extension->isChecked());
        }
    }
    captureDailyWindow(window, ctx, cfg, QStringLiteral("daily-narrow"));
}

void MainWindowDailyModeTest::moreMenuKeepsOccasionalTools() {
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    auto* more = window.findChild<QToolButton*>(QStringLiteral("qbMore"));
    QVERIFY(more && more->menu());
    QCOMPARE(more->menu()->objectName(), QStringLiteral("dailyMoreMenu"));
    QStringList occasionalLabels{QStringLiteral("幻灯片"), QStringLiteral("打印"),
                                 QStringLiteral("壁纸"), QStringLiteral("复制文件"),
                                 QStringLiteral("全部功能")};
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    occasionalLabels.insert(4, QStringLiteral("分享"));
    occasionalLabels.insert(5, QStringLiteral("用其他程序打开"));
    occasionalLabels.insert(6, QStringLiteral("在资源管理器中显示"));
#endif
    for (const auto& label : occasionalLabels)
        QVERIFY2(menuHasLabel(more->menu(), label), qPrintable(label));

    auto* copyFile = window.findChild<QAction*>(QStringLiteral("actEditCopyFile"));
    QVERIFY(copyFile && menuContains(more->menu()->actions(), copyFile));
    QVERIFY(!copyFile->isEnabled());
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    auto* share = window.findChild<QAction*>(QStringLiteral("actFileShare"));
    QVERIFY(share && menuContains(more->menu()->actions(), share));
    QVERIFY(!share->isEnabled());
    auto* openWith = window.findChild<QAction*>(QStringLiteral("actFileOpenWith"));
    auto* reveal = window.findChild<QAction*>(QStringLiteral("actFileRevealInExplorer"));
    QVERIFY(openWith && reveal);
    QVERIFY(menuContains(more->menu()->actions(), openWith));
    QVERIFY(menuContains(more->menu()->actions(), reveal));
    QVERIFY(!openWith->isEnabled());
    QVERIFY(!reveal->isEnabled());
#else
    QVERIFY(!window.findChild<QAction*>(QStringLiteral("actFileShare")));
#endif
}

void MainWindowDailyModeTest::shellActionsExistAndTrackDocumentState() {
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    auto* openWith = window.findChild<QAction*>(QStringLiteral("actFileOpenWith"));
    auto* reveal = window.findChild<QAction*>(QStringLiteral("actFileRevealInExplorer"));
    QVERIFY(openWith && reveal);
    QVERIFY(!openWith->isEnabled());
    QVERIFY(!reveal->isEnabled());

    auto* canvas = window.findChild<QWidget*>(QStringLiteral("imageCanvas"));
    QVERIFY(canvas);
    bool inspected = false;
    bool present = false;
    QTimer::singleShot(0, &window, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        QVERIFY(menu);
        present = menu->actions().contains(openWith) && menu->actions().contains(reveal)
            && !openWith->isEnabled() && !reveal->isEnabled();
        inspected = true;
        menu->close();
    });
    QVERIFY(QMetaObject::invokeMethod(canvas, "customContextMenuRequested",
                                      Qt::DirectConnection,
                                      Q_ARG(QPoint, QPoint(4, 4))));
    QVERIFY(inspected);
    QVERIFY(present);

    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    QImage source(32, 24, QImage::Format_RGB32);
    source.fill(Qt::blue);
    const QString path = temp.filePath(QStringLiteral("shell-actions.png"));
    QVERIFY(source.save(path));
    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    window.openImage(path);
    QTRY_VERIFY_WITH_TIMEOUT(edit->captureSnapshot().isValid(), 5000);
    QVERIFY(openWith->isEnabled());
    QVERIFY(reveal->isEnabled());
#else
    QVERIFY(!window.findChild<QAction*>(QStringLiteral("actFileOpenWith")));
    QVERIFY(!window.findChild<QAction*>(QStringLiteral("actFileRevealInExplorer")));
#endif
}

void MainWindowDailyModeTest::toolbarLayoutEditorPersistsAndKeepsRequiredActions() {
    Config cfg;
    cfg.set(QStringLiteral("ui/dailyToolbarLayout"), QVariantMap{
        {QStringLiteral("visible"), QStringList{QStringLiteral("open"), QStringLiteral("zoomIn")}},
        {QStringLiteral("hidden"), QStringList{QStringLiteral("browse")}}
    });
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* toolbar = window.findChild<QToolBar*>(QStringLiteral("quickBar"));
    QVERIFY(toolbar);
    QVERIFY(!toolbar->findChild<QToolButton*>(QStringLiteral("qbBrowse")));
    auto* mode = toolbar->findChild<QToolButton*>(QStringLiteral("qbMode"));
    auto* edit = toolbar->findChild<QToolButton*>(QStringLiteral("qbEdit"));
    auto* more = toolbar->findChild<QToolButton*>(QStringLiteral("qbMore"));
    QVERIFY(mode && edit && more);
    auto* customize = window.findChild<QAction*>(QStringLiteral("actCustomizeDailyToolbar"));
    QVERIFY(customize && mode->menu()->actions().contains(customize));
    customize->trigger();
    auto* dialog = window.findChild<QDialog*>(QStringLiteral("dailyToolbarLayoutDialog"));
    QVERIFY(dialog);
    auto* hidden = dialog->findChild<QListWidget*>(QStringLiteral("dailyToolbarHiddenList"));
    auto* visible = dialog->findChild<QTreeWidget*>(QStringLiteral("dailyToolbarVisibleList"));
    QVERIFY(hidden && visible);
    const auto hiddenBrowse = hidden->findItems(QStringLiteral("浏览"), Qt::MatchContains);
    QVERIFY(!hiddenBrowse.isEmpty());
    hidden->setCurrentItem(hiddenBrowse.first());
    dialog->findChild<QPushButton*>(QStringLiteral("dailyToolbarShowButton"))->click();
    const auto shownBrowse = visible->findItems(QStringLiteral("浏览"), Qt::MatchContains);
    QVERIFY(!shownBrowse.isEmpty());
    visible->setCurrentItem(shownBrowse.first());
    dialog->findChild<QPushButton*>(QStringLiteral("dailyToolbarUpButton"))->click();
    dialog->findChild<QPushButton*>(QStringLiteral("dailyToolbarSaveButton"))->click();
    QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QToolButton*>(QStringLiteral("qbBrowse")), 1000);
    QVERIFY(ui::DailyToolbarLayoutModel::visibleIds(ui::DailyToolbarLayoutModel::fromVariant(
                cfg.get(QStringLiteral("ui/dailyToolbarLayout")).toMap()))
                .contains(QStringLiteral("browse")));
    QVERIFY(!cfg.get(QStringLiteral("ui/dailyToolbarLayout")).toMap()
                 .value(QStringLiteral("hidden")).toStringList()
                 .contains(QStringLiteral("browse")));
    QVERIFY(window.findChild<QToolButton*>(QStringLiteral("qbMode")));
    QVERIFY(window.findChild<QToolButton*>(QStringLiteral("qbEdit")));
    QVERIFY(window.findChild<QToolButton*>(QStringLiteral("qbMore")));
}

void MainWindowDailyModeTest::groupedToolbarSharesActionsAndTracksAvailability() {
    QTemporaryDir temp;
    QImage source(64, 48, QImage::Format_RGB32);
    source.fill(Qt::blue);
    const QString path = temp.filePath(QStringLiteral("group.png"));
    QVERIFY(source.save(path));
    Config cfg;
    ui::DailyToolbarLayout layout;
    layout.positions = {{QStringLiteral("open"), QStringLiteral("fit"), QStringLiteral("actual")}};
    cfg.set(QStringLiteral("ui/dailyToolbarLayout"), ui::DailyToolbarLayoutModel::toVariant(layout));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1400, 850);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* group = window.findChild<QToolButton*>(QStringLiteral("qbGroup_0"));
    auto* open = window.findChild<QAction*>(QStringLiteral("daily.open"));
    auto* fit = window.findChild<QAction*>(QStringLiteral("daily.fit"));
    auto* actual = window.findChild<QAction*>(QStringLiteral("daily.actual"));
    QVERIFY(group && open && fit && actual && group->menu());
    QCOMPARE(group->defaultAction(), open);
    QCOMPARE(group->menu()->actions(), (QList<QAction*>{actual, fit, open}));
    QCOMPARE(group->focusPolicy(), Qt::StrongFocus);
    window.openImage(path);
    QTRY_COMPARE(group->defaultAction(), actual);
    auto* editing = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(editing);
    QImage changed = source;
    changed.fill(Qt::red);
    QVERIFY(editing->applyImage(changed, editing->captureSnapshot().version));
    const auto edited = editing->captureSnapshot();
    QSignalSpy actualSpy(actual, &QAction::triggered);
    QSignalSpy fitSpy(fit, &QAction::triggered);
    QTest::mouseClick(group, Qt::LeftButton, Qt::NoModifier, QPoint(8, group->height() / 2));
    QCOMPARE(actualSpy.count(), 1);
    auto* menu = group->menu();
    bool keyboardOpened = false;
    QTimer chooseFromMenu;
    chooseFromMenu.setInterval(10);
    connect(&chooseFromMenu, &QTimer::timeout, &window, [&] {
        auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (popup != menu) return;
        keyboardOpened = true;
        chooseFromMenu.stop();
        popup->setActiveAction(fit);
        QTest::keyClick(popup, Qt::Key_Return);
    });
    QTimer popupTimeout;
    popupTimeout.setSingleShot(true);
    connect(&popupTimeout, &QTimer::timeout, &window, [] {
        if (auto* popup = QApplication::activePopupWidget()) popup->close();
    });
    chooseFromMenu.start();
    popupTimeout.start(3000);
    group->setFocus(Qt::TabFocusReason);
    QTest::keyClick(group, Qt::Key_Down, Qt::AltModifier);
    QTRY_VERIFY_WITH_TIMEOUT(keyboardOpened, 3000);
    popupTimeout.stop();
    QCOMPARE(fitSpy.count(), 1);
    QCOMPARE(group->defaultAction(), actual); // no recent-used override
    actual->setEnabled(false);
    QCOMPARE(group->defaultAction(), fit);
    fit->setEnabled(false);
    QCOMPARE(group->defaultAction(), open);
    open->setEnabled(false);
    QVERIFY(!group->isEnabled());
    QVERIFY(!menu->menuAction()->isEnabled());
    open->setEnabled(true);
    actual->setEnabled(true);
    QCOMPARE(group->defaultAction(), actual);
    QCOMPARE(group->popupMode(), QToolButton::DelayedPopup);   // B2-07:换主按钮后仍是组按钮
    QVERIFY(group->property("janusToolGroup").toBool());
    QVERIFY(group->isEnabled() && menu->menuAction()->isEnabled());
    const auto after = editing->captureSnapshot();
    QVERIFY(after.version == edited.version);
    QCOMPARE(after.image, edited.image);
    auto* editButton = window.findChild<QToolButton*>(QStringLiteral("qbEdit"));
    QVERIFY(editButton && editButton->text().contains(QStringLiteral("未保存")));
    captureDailyWindow(window, ctx, cfg, QStringLiteral("daily-grouped"));
    QVERIFY(editing->undo());
    QCOMPARE(editing->currentImage(), source);
}

void MainWindowDailyModeTest::groupedToolbarOverflowAndCancelledDraft() {
    Config cfg;
    ui::DailyToolbarLayout layout = ui::DailyToolbarLayoutModel::defaults();
    layout = ui::DailyToolbarLayoutModel::stackInPosition(layout, QStringLiteral("browse"), 0, 1);
    layout = ui::DailyToolbarLayoutModel::movePosition(layout, 0, layout.positions.size());
    const auto stored = ui::DailyToolbarLayoutModel::toVariant(layout);
    cfg.set(QStringLiteral("ui/dailyToolbarLayout"), stored);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(520, 540);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* toolbar = window.findChild<QToolBar*>(QStringLiteral("quickBar"));
    auto* group = toolbar->findChild<QToolButton*>(QStringLiteral("qbGroup_8"));
    QVERIFY(group && group->menu());
    // Constrain the toolbar itself: platform fonts and MainWindow minimum
    // sizes otherwise make a fixed window width an unreliable overflow test.
    toolbar->setMaximumWidth(240);
    QTRY_VERIFY(!group->isVisible());
    auto* extension = toolbar->findChild<QToolButton*>(QStringLiteral("qt_toolbar_ext_button"));
    QVERIFY(extension && extension->isVisible());
    if (extension->menu()) {
        bool reachable = false;
        QTimer::singleShot(0, &window, [&] {
            auto* popup = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            reachable = popup && menuContains(popup->actions(), group->menu()->menuAction());
            if (popup) popup->close();
        });
        QTest::mouseClick(extension, Qt::LeftButton);
        QVERIFY(reachable);
    } else {
        QTest::mouseClick(extension, Qt::LeftButton);
        QTRY_VERIFY(group->isVisible());
        bool reached = false;
        QTimer::singleShot(0, &window, [&] {
            reached = QApplication::activePopupWidget() == group->menu();
            if (auto* popup = QApplication::activePopupWidget()) popup->close();
        });
        group->showMenu();
        QVERIFY(reached);
    }
    window.findChild<QAction*>(QStringLiteral("actCustomizeDailyToolbar"))->trigger();
    auto* dialog = window.findChild<QDialog*>(QStringLiteral("dailyToolbarLayoutDialog"));
    QVERIFY(dialog);
    dialog->findChild<QPushButton*>(QStringLiteral("dailyToolbarResetButton"))->click();
    dialog->reject();
    QCOMPARE(cfg.get(QStringLiteral("ui/dailyToolbarLayout")).toMap(), stored);
    QVERIFY(window.findChild<QToolButton*>(QStringLiteral("qbGroup_8")));
    // Unknown future data stays untouched until the user explicitly accepts.
    const QVariantMap future{{QStringLiteral("schemaVersion"), 99}, {QStringLiteral("future"), "opaque"}};
    cfg.set(QStringLiteral("ui/dailyToolbarLayout"), future);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    window.findChild<QAction*>(QStringLiteral("actCustomizeDailyToolbar"))->trigger();
    dialog = window.findChild<QDialog*>(QStringLiteral("dailyToolbarLayoutDialog"));
    QVERIFY(dialog && dialog->findChild<QLabel*>(QStringLiteral("dailyToolbarSchemaNotice")));
    dialog->reject();
    QCOMPARE(cfg.get(QStringLiteral("ui/dailyToolbarLayout")).toMap(), future);
}

void MainWindowDailyModeTest::futureToolbarSchemaStartsWithDefaultsWithoutOverwriting() {
    Config cfg;
    const QVariantMap future{{QStringLiteral("schemaVersion"), 99},
                             {QStringLiteral("positions"), QStringLiteral("future-payload")}};
    cfg.set(QStringLiteral("ui/dailyToolbarLayout"), future);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    for (const auto& name : actionButtons)
        QVERIFY2(window.findChild<QToolButton*>(name), qPrintable(name));
    QCOMPARE(cfg.get(QStringLiteral("ui/dailyToolbarLayout")).toMap(), future);
    window.findChild<QAction*>(QStringLiteral("actCustomizeDailyToolbar"))->trigger();
    auto* dialog = window.findChild<QDialog*>(QStringLiteral("dailyToolbarLayoutDialog"));
    QVERIFY(dialog && dialog->findChild<QLabel*>(QStringLiteral("dailyToolbarSchemaNotice")));
    dialog->reject();
    QCOMPARE(cfg.get(QStringLiteral("ui/dailyToolbarLayout")).toMap(), future);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    window.findChild<QAction*>(QStringLiteral("actCustomizeDailyToolbar"))->trigger();
    dialog = window.findChild<QDialog*>(QStringLiteral("dailyToolbarLayoutDialog"));
    QVERIFY(dialog);
    dialog->accept();
    QCOMPARE(cfg.get(QStringLiteral("ui/dailyToolbarLayout")).toMap(),
             ui::DailyToolbarLayoutModel::toVariant(ui::DailyToolbarLayoutModel::defaults()));
}

void MainWindowDailyModeTest::canvasContextMenuReusesDailyViewActions() {
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    auto* canvas = window.findChild<QWidget*>(QStringLiteral("imageCanvas"));
    auto* fit = window.findChild<QAction*>(QStringLiteral("daily.fit"));
    auto* actual = window.findChild<QAction*>(QStringLiteral("daily.actual"));
    auto* zoomIn = window.findChild<QAction*>(QStringLiteral("daily.zoomIn"));
    auto* zoomOut = window.findChild<QAction*>(QStringLiteral("daily.zoomOut"));
    QVERIFY(canvas && fit && actual && zoomIn && zoomOut);
    QVERIFY(!fit->isEnabled());
    QVERIFY(!actual->isEnabled());
    QVERIFY(!zoomIn->isEnabled());
    QVERIFY(!zoomOut->isEnabled());

    bool inspected = false;
    bool shared = false;
    QTimer::singleShot(0, &window, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        QVERIFY(menu);
        const auto actions = menu->actions();
        shared = actions.contains(fit) && actions.contains(actual)
            && actions.contains(zoomIn) && actions.contains(zoomOut)
            && !fit->isEnabled() && !actual->isEnabled()
            && !zoomIn->isEnabled() && !zoomOut->isEnabled();
        inspected = true;
        menu->close();
    });
    QVERIFY(QMetaObject::invokeMethod(canvas, "customContextMenuRequested",
                                      Qt::DirectConnection,
                                      Q_ARG(QPoint, QPoint(4, 4))));
    QVERIFY(inspected);
    QVERIFY2(shared, "canvas view actions must be the same actions as the daily toolbar");
}

void MainWindowDailyModeTest::restoreLayoutPreservesPreferencesAndEdits() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    QImage source(64, 48, QImage::Format_ARGB32);
    source.fill(Qt::blue);
    const QString path = temp.filePath(QStringLiteral("daily.png"));
    QVERIFY(source.save(path));
    Config cfg;
    cfg.set(QStringLiteral("ui/thumbStripVisible"), false);
    cfg.set(QStringLiteral("ui/thumbStripArea"), QStringLiteral("top"));
    cfg.set(QStringLiteral("ui/hudEnabled"), true);
    cfg.set(QStringLiteral("ui/general/language"), QStringLiteral("en_US"));
    cfg.set(QStringLiteral("theme/mode"), 1);
    cfg.set(QStringLiteral("ui/appearance/checkerboard"), true);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    plugin::Command crop;
    crop.id = QStringLiteral("com.janus.geometry.crop-rotate");
    crop.title = QStringLiteral("裁剪");
    crop.trigger = [] {};
    ui::MainWindow window(&ctx);
    QVERIFY(ctx.commands()->registerCommand(crop));
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    window.openImage(path);
    QTRY_VERIFY_WITH_TIMEOUT(edit->captureSnapshot().isValid(), 5000);
    const auto original = edit->captureSnapshot();
    QImage changed = source;
    changed.fill(Qt::red);
    QVERIFY(edit->applyImage(changed, edit->captureSnapshot().version));
    const auto edited = edit->captureSnapshot();
    auto* editButton = window.findChild<QToolButton*>(QStringLiteral("qbEdit"));
    QVERIFY(editButton && editButton->isEnabled());
    QVERIFY(editButton->text().contains(QStringLiteral("未保存")));
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    auto* share = window.findChild<QAction*>(QStringLiteral("actFileShare"));
    QVERIFY(share && share->isEnabled());
#endif
    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
    QVERIFY(dock && !dock->isVisible());
    QCOMPARE(window.dockWidgetArea(dock), Qt::TopDockWidgetArea);
    auto* hud = hudAction(window);
    QVERIFY(hud && hud->isChecked());

    auto* restore = window.findChild<QAction*>(QStringLiteral("actRestoreDailyLayout"));
    QVERIFY(restore);
    restore->trigger();
    QVERIFY(dock->isVisible());
    QCOMPARE(window.dockWidgetArea(dock), Qt::BottomDockWidgetArea);
    QVERIFY(!hud->isChecked());
    QVERIFY(cfg.get(QStringLiteral("ui/thumbStripVisible")).toBool());
    QCOMPARE(cfg.get(QStringLiteral("ui/thumbStripArea")).toString(), QStringLiteral("bottom"));
    QVERIFY(!cfg.get(QStringLiteral("ui/hudEnabled")).toBool());
    QCOMPARE(cfg.get(QStringLiteral("ui/general/language")).toString(), QStringLiteral("en_US"));
    QCOMPARE(cfg.get(QStringLiteral("theme/mode")).toInt(), 1);
    QVERIFY(cfg.get(QStringLiteral("ui/appearance/checkerboard")).toBool());
    editButton = window.findChild<QToolButton*>(QStringLiteral("qbEdit"));
    QVERIFY(editButton && editButton->isEnabled());
    const auto after = edit->captureSnapshot();
    QVERIFY(after.version == edited.version);
    QCOMPARE(after.image, edited.image);
    QCOMPARE(after.path, edited.path);
    QVERIFY(editButton->text().contains(QStringLiteral("未保存")));
    captureDailyWindow(window, ctx, cfg, QStringLiteral("daily-edited"));
    QVERIFY(editButton->text().contains(QStringLiteral("未保存")));
    QVERIFY(edit->undo());
    QCOMPARE(edit->currentImage(), original.image);
    QVERIFY(!editButton->text().contains(QStringLiteral("未保存")));
}

void MainWindowDailyModeTest::paletteEditingFollowsImageReadiness() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    QImage source(64, 48, QImage::Format_RGB32);
    source.fill(Qt::blue);
    const QString path = temp.filePath(QStringLiteral("daily-palette.png"));
    QVERIFY(source.save(path));
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    int executions = 0;
    ui::MainWindow window(&ctx);
    plugin::Command crop;
    crop.id = QStringLiteral("com.janus.geometry.crop-rotate");
    crop.title = QStringLiteral("DailyCropProbeUnique");
    crop.trigger = [&] { ++executions; };
    QVERIFY(ctx.commands()->registerCommand(crop));
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    const auto registeredAction = [&]() -> QAction* {
        for (auto* action : window.findChildren<QAction*>())
            if (action->text() == crop.title) return action;
        return nullptr;
    };
    QTRY_VERIFY(registeredAction());
    QVERIFY(registeredAction()->isEnabled());
    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    auto* editButton = window.findChild<QToolButton*>(QStringLiteral("qbEdit"));
    QVERIFY(edit && editButton);
    QVERIFY(editButton->isEnabled()); // Tool management remains reachable without an image.

    QVERIFY(QMetaObject::invokeMethod(&window, "onCommandPalette", Qt::DirectConnection));
    auto* palette = window.findChild<QWidget*>(QStringLiteral("commandPalette"));
    auto* search = window.findChild<QLineEdit*>(QStringLiteral("cmdPaletteSearch"));
    auto* list = window.findChild<QListWidget*>(QStringLiteral("cmdPaletteList"));
    QVERIFY(palette && search && list);
    const auto executableRows = [&] {
        int count = 0;
        for (int row = 0; row < list->count(); ++row)
            if (list->item(row)->flags() & Qt::ItemIsSelectable) ++count;
        return count;
    };
    search->setText(crop.title);
    QCOMPARE(executableRows(), 0);
    QTest::keyClick(search, Qt::Key_Return);
    QCOMPARE(executions, 0);
    QVERIFY(palette->isVisible());
    QVERIFY(cfg.get(QStringLiteral("ui/palette/recentIds")).toStringList().isEmpty());

    window.openImage(path);
    QTRY_VERIFY_WITH_TIMEOUT(edit->captureSnapshot().isValid(), 5000);
    QTRY_VERIFY(editButton->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(&window, "onCommandPalette", Qt::DirectConnection));
    search->setText(crop.title);
    QCOMPARE(executableRows(), 1);
    QTest::keyClick(search, Qt::Key_Return);
    QCOMPARE(executions, 1);
    QVERIFY(!palette->isVisible());
    QCOMPARE(cfg.get(QStringLiteral("ui/palette/recentIds")).toStringList(), QStringList{crop.id});

    // A visible result must also lose its enabled state when the image closes.
    QVERIFY(QMetaObject::invokeMethod(&window, "onCommandPalette", Qt::DirectConnection));
    search->setText(crop.title);
    QCOMPARE(executableRows(), 1);
    ctx.document()->close();
    QTRY_VERIFY(!editButton->menu()->actions().first()->isEnabled());
    QVERIFY(editButton->isEnabled());
    QTRY_COMPARE(executableRows(), 0);
    QTest::keyClick(search, Qt::Key_Return);
    QCOMPARE(executions, 1);
    QVERIFY(registeredAction()->isEnabled());
}

void MainWindowDailyModeTest::screenshotLibraryShortcutButtonVisibleOnQuickBar() {
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1400, 850);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* toolbar = window.findChild<QToolBar*>(QStringLiteral("quickBar"));
    QVERIFY(toolbar);
    auto* shotLibBtn = toolbar->findChild<QToolButton*>(QStringLiteral("qbScreenshotLib"));
    auto* shotLibAct = window.findChild<QAction*>(QStringLiteral("actScreenshotLibrary"));
    QVERIFY(shotLibBtn && shotLibAct);
    QVERIFY(shotLibBtn->isVisible());
    QCOMPARE(shotLibBtn->defaultAction(), shotLibAct);
    QCOMPARE(shotLibBtn->toolButtonStyle(), Qt::ToolButtonTextBesideIcon);
    QCOMPARE(shotLibAct->iconText(), QStringLiteral("截屏专栏"));
    QVERIFY(!shotLibBtn->accessibleName().isEmpty());
    QVERIFY(!shotLibAct->toolTip().isEmpty());

    auto* more = toolbar->findChild<QToolButton*>(QStringLiteral("qbMore"));
    QVERIFY(more && more->menu());
    QVERIFY(menuContains(more->menu()->actions(), shotLibAct));
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowDailyMode, MainWindowDailyModeTest)
#include "MainWindowDailyModeTest.moc"
