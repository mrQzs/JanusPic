// 设计稿 B2-04 菜单栏 / B2-05 查找文件名栏:菜单次序与子菜单、菜单栏不画图标、
// 插件命令的落点、主题子菜单;查找栏浮在画布顶上(不改画布尺寸)、上一个 / 下一个。

#include "MenuBarMenu.h"

#include "janus/ui/MainWindow.h"
#include "janus/plugin/ThemeTypes.h"
#include <QHash>
#include "janus/ui/ThemeService.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"

#include <QtTest>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QFrame>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QPushButton>
#include <QScopeGuard>
#include <QStyleHints>
#include <QTemporaryDir>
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

QString writeImage(const QDir& dir, const QString& name, QColor color = QColor(40, 100, 180)) {
    QImage image(320, 240, QImage::Format_RGB32);
    image.fill(color);
    const QString path = dir.filePath(name);
    return image.save(path) ? path : QString();
}

QString plain(QString text) { return text.remove(QLatin1Char('&')); }

// 菜单栏上标题(去掉助记符)以 title 开头的顶层菜单。
QMenu* topMenu(ui::MainWindow& window, const QString& title) {
    for (QAction* action : window.menuBar()->actions())
        if (plain(action->text()).startsWith(title)) return action->menu();
    return nullptr;
}

QMenu* submenu(QMenu* menu, const QString& title) {
    for (QAction* action : menu->actions())
        if (action->menu() && plain(action->text()).startsWith(title)) return action->menu();
    return nullptr;
}

QAction* actionByText(QMenu* menu, const QString& title) {
    for (QAction* action : menu->actions())
        if (plain(action->text()).startsWith(title)) return action;
    return nullptr;
}

QStringList objectNames(QMenu* menu) {
    QStringList names;
    for (QAction* action : menu->actions())
        names << (action->isSeparator() ? QStringLiteral("|") : action->objectName());
    return names;
}

void collectMenus(QMenu* menu, QList<QMenu*>& out) {
    out << menu;
    for (QAction* action : menu->actions())
        if (action->menu()) collectMenus(action->menu(), out);
}

QAction* windowAction(ui::MainWindow& window, const QString& objectName) {
    return window.findChild<QAction*>(objectName);
}

// 窗口截图上叠画弹出菜单(弹出菜单是独立顶层窗口,window.grab() 不含它)。
QImage composeWithPopup(QWidget& window, QWidget* popup) {
    QImage image = window.grab().toImage();
    if (popup && popup->isVisible()) {
        QPainter painter(&image);
        painter.drawPixmap(popup->mapToGlobal(QPoint()) - window.mapToGlobal(QPoint()),
                           popup->grab());
    }
    return image;
}

QString currentName(core::CoreContext& ctx) {
    return QFileInfo(ctx.document()->currentPath()).fileName();
}
}  // namespace

class MainWindowMenuBarTest : public QObject {
    Q_OBJECT
private slots:
    void menuBarFollowsTheDesign();
    void menuBarMenusDrawNoIcons();
    void pluginFileCommandsSitBeforeRename();
    void themeMenuSwitchesThemeAndFollowSystem();
    void findBarFloatsOverTheCanvas();
    void findStepsThroughMatches();
    void snapshotMenusAndFindBar();
    void snapshotMenusWithPlugins();
};

void MainWindowMenuBarTest::menuBarFollowsTheDesign() {
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);

    QStringList titles;
    for (QAction* action : window.menuBar()->actions()) titles << plain(action->text());
    QCOMPARE(titles, QStringList({QStringLiteral("文件(F)"), QStringLiteral("编辑(E)"),
                                  QStringLiteral("视图(V)"), QStringLiteral("插件(P)"),
                                  QStringLiteral("设置(S)"), QStringLiteral("帮助(H)")}));

    // 视图:缩放四项在前,旋转翻转与导航翻页收进子菜单,主题是三选一子菜单。
    QMenu* view = topMenu(window, QStringLiteral("视图"));
    QVERIFY(view);
    QCOMPARE(objectNames(view).mid(0, 4),
             QStringList({QStringLiteral("daily.zoomIn"), QStringLiteral("daily.zoomOut"),
                          QStringLiteral("daily.fit"), QStringLiteral("daily.actual")}));
    QMenu* turn = submenu(view, QStringLiteral("旋转与翻转"));
    QVERIFY(turn);
    QCOMPARE(turn->actions().size(), 4);
    QCOMPARE(objectNames(turn).mid(0, 2),
             QStringList({QStringLiteral("daily.rotateRight"), QStringLiteral("daily.rotateLeft")}));
    QMenu* nav = submenu(view, QStringLiteral("导航与翻页"));
    QVERIFY(nav);
    QCOMPARE(objectNames(nav),
             QStringList({QStringLiteral("daily.prev"), QStringLiteral("daily.next"),
                          QStringLiteral("daily.first"), QStringLiteral("daily.last"),
                          QStringLiteral("|"), QStringLiteral("actPrevPage"),
                          QStringLiteral("actNextPage")}));
    QMenu* theme = submenu(view, QStringLiteral("主题"));
    QVERIFY(theme);
    QCOMPARE(objectNames(theme),
             QStringList({QStringLiteral("actThemeMode"), QStringLiteral("actThemeLight"),
                          QStringLiteral("actThemeDark"), QStringLiteral("actThemeSystem")}));
    for (QAction* action : theme->actions()) {
        QVERIFY(action->isCheckable());
        QVERIFY(action->actionGroup() && action->actionGroup()->isExclusive());
    }
    QVERIFY(actionByText(view, QStringLiteral("信息浮层")));    // 与「属性」对话框区分
    QVERIFY(!actionByText(view, QStringLiteral("图像信息")));
    QVERIFY(!actionByText(view, QStringLiteral("切换深/浅主题")));   // 菜单栏用「主题」子菜单
    QVERIFY(actionByText(view, QStringLiteral("前后对比")));    // 设计稿未列,命令不丢

    // 文件:重命名 / 复制到 / 移动到 / 删除 排在壁纸之后,最后是「退出」(无快捷键读数)。
    QMenu* file = topMenu(window, QStringLiteral("文件"));
    QVERIFY(file);
    const auto actions = file->actions();
    const auto indexOf = [&](const std::function<bool(QAction*)>& match) {
        for (int i = 0; i < actions.size(); ++i)
            if (match(actions[i])) return i;
        return -1;
    };
    const int wallpaper = indexOf([](QAction* a) {
        return a->menu() && a->menu()->objectName() == QStringLiteral("menuFileWallpaper");
    });
    const int rename = indexOf([](QAction* a) { return a->objectName() == QStringLiteral("actFileRename"); });
    const int copyTo = indexOf([](QAction* a) { return a->objectName() == QStringLiteral("actFileCopyTo"); });
    const int moveTo = indexOf([](QAction* a) { return a->objectName() == QStringLiteral("actFileMoveTo"); });
    const int remove = indexOf([](QAction* a) { return a->shortcut() == QKeySequence(QKeySequence::Delete); });
    QVERIFY(wallpaper >= 0);
    QVERIFY(wallpaper < rename);
    QCOMPARE(copyTo, rename + 1);
    QCOMPARE(moveTo, rename + 2);
    QCOMPARE(remove, rename + 3);
    QVERIFY(actions.at(actions.size() - 2)->isSeparator());
    QCOMPARE(plain(actions.last()->text()), QStringLiteral("退出(X)"));
    QVERIFY(actions.last()->shortcut().isEmpty());

    // 帮助:设为默认看图器… · 版本与打开路径诊断…(B11-T1) | 关于 JanusPic
    QMenu* help = topMenu(window, QStringLiteral("帮助"));
    QVERIFY(help);
    const auto helpActions = help->actions();
    QCOMPARE(helpActions.size(), 4);
    QCOMPARE(helpActions.at(1)->objectName(), QStringLiteral("actDiagnostics"));
    QVERIFY(helpActions.at(2)->isSeparator());
    QCOMPARE(helpActions.last()->text(), QStringLiteral("关于 JanusPic"));
}

void MainWindowMenuBarTest::menuBarMenusDrawNoIcons() {
    // 本类:动作带图标(工具栏共用),交给样式的选项里没有图标;子菜单同类。
    ui::MenuBarMenu menu(QStringLiteral("x"));
    QPixmap pixmap(16, 16);
    pixmap.fill(Qt::red);
    QAction* action = menu.addAction(QIcon(pixmap), QStringLiteral("打开"));
    QVERIFY(!action->icon().isNull());
    QVERIFY(menu.itemOption(action).icon.isNull());
    QCOMPARE(QByteArray(menu.addSubmenu(QStringLiteral("y"))->metaObject()->className()),
             QByteArray("janus::ui::MenuBarMenu"));

    // 主窗口:菜单栏下所有菜单(含子菜单)都用本类;工具栏动作确实带图标。
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(!windowAction(window, QStringLiteral("daily.open"))->icon().isNull());
    QList<QMenu*> menus;
    for (QAction* top : window.menuBar()->actions())
        if (top->menu()) collectMenus(top->menu(), menus);
    QVERIFY(menus.size() > 10);
    for (QMenu* m : menus)
        QVERIFY2(QByteArray(m->metaObject()->className()) == "janus::ui::MenuBarMenu",
                 qPrintable(m->title()));
}

void MainWindowMenuBarTest::pluginFileCommandsSitBeforeRename() {
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    plugin::Command favorite;
    favorite.id = QStringLiteral("com.janus.favorites.toggle");
    favorite.title = QStringLiteral("收藏 / 取消收藏");
    favorite.anchor = QStringLiteral("main_menu/file");
    favorite.trigger = [] {};
    QVERIFY(ctx.commands()->registerCommand(favorite));
    QMenu* file = topMenu(window, QStringLiteral("文件"));
    QVERIFY(file);
    QTRY_VERIFY_WITH_TIMEOUT(actionByText(file, QStringLiteral("收藏 / 取消收藏")), 2000);
    const auto actions = file->actions();
    const qsizetype fav = actions.indexOf(actionByText(file, QStringLiteral("收藏 / 取消收藏")));
    const qsizetype rename = actions.indexOf(windowAction(window, QStringLiteral("actFileRename")));
    const qsizetype wallpaper = actions.indexOf(file->findChild<QMenu*>(
        QStringLiteral("menuFileWallpaper"))->menuAction());
    QVERIFY(wallpaper < fav);
    QVERIFY(fav < rename);
    QVERIFY(actions.at(fav - 1)->isSeparator());
    QVERIFY(actions.at(fav + 1)->isSeparator());
}

void MainWindowMenuBarTest::themeMenuSwitchesThemeAndFollowSystem() {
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
    ui::MainWindow window(&ctx);
    QAction* light = windowAction(window, QStringLiteral("actThemeLight"));
    QAction* dark = windowAction(window, QStringLiteral("actThemeDark"));
    QAction* system = windowAction(window, QStringLiteral("actThemeSystem"));
    QAction* byMode = windowAction(window, QStringLiteral("actThemeMode"));
    QVERIFY(light && dark && system && byMode);
    const QString follow = QStringLiteral("ui/theme/followSystem");
    const QString followMode = QStringLiteral("ui/theme/followMode");
    QVERIFY(byMode->isChecked());   // 默认跟随使用模式(日常看图 → 绿白)
    QCOMPARE(theme.mode(), plugin::ThemeMode::Light);

    cfg.set(follow, true);
    dark->trigger();
    QCOMPARE(theme.mode(), plugin::ThemeMode::Dark);
    QCOMPARE(cfg.get(follow, true).toBool(), false);   // 手选颜色 = 退出跟随系统
    QCOMPARE(cfg.get(followMode, true).toBool(), false);   // ……也退出跟随模式
    QVERIFY(dark->isChecked());

    system->trigger();
    QCOMPARE(cfg.get(follow, false).toBool(), true);
    QVERIFY(system->isChecked());
    const auto systemMode = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark
        ? plugin::ThemeMode::Dark : plugin::ThemeMode::Light;
    QCOMPARE(theme.mode(), systemMode);

    light->trigger();
    QCOMPARE(theme.mode(), plugin::ThemeMode::Light);
    QCOMPARE(cfg.get(follow, true).toBool(), false);

    // 别处(设置窗)改了主题:展开子菜单时勾选跟上。
    theme.setMode(plugin::ThemeMode::Dark);
    QMenu* menu = window.findChild<QMenu*>(QStringLiteral("menuViewTheme"));
    QVERIFY(menu);
    QVERIFY(QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection));
    QVERIFY(dark->isChecked());

    // 「切换深/浅主题」(更多菜单)同样退出跟随系统。
    cfg.set(follow, true);
    QAction* toggle = nullptr;
    for (QAction* action : window.findChildren<QAction*>())
        if (plain(action->text()) == QStringLiteral("切换深/浅主题")) toggle = action;
    QVERIFY(toggle);
    toggle->trigger();
    QCOMPARE(theme.mode(), plugin::ThemeMode::Light);
    QCOMPARE(cfg.get(follow, true).toBool(), false);
}

void MainWindowMenuBarTest::findBarFloatsOverTheCanvas() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QDir dir(tmp.path());
    const QString first = writeImage(dir, QStringLiteral("cat-1.png"));
    writeImage(dir, QStringLiteral("cat-2.png"));
    writeImage(dir, QStringLiteral("dog-1.png"));
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    ctx.navigator()->setCurrent(first);
    QVERIFY(ctx.document()->open(first));
    QWidget* canvas = window.centralWidget();
    actionByText(topMenu(window, QStringLiteral("视图")), QStringLiteral("信息浮层"))->trigger();
    auto* hud = window.findChild<QLabel*>(QStringLiteral("hudLabel"));
    QVERIFY(hud);
    QTRY_VERIFY(hud->isVisible());
    const int hudTop = hud->mapTo(&window, QPoint()).y();
    const QRect before = canvas->geometry();

    windowAction(window, QStringLiteral("daily.find"))->trigger();
    auto* bar = window.findChild<QFrame*>(QStringLiteral("findBar"));
    auto* edit = window.findChild<QLineEdit*>(QStringLiteral("findEdit"));
    QVERIFY(bar && edit);
    QVERIFY(bar->isVisible());
    QCOMPARE(bar->accessibleName(), QStringLiteral("查找文件名"));
    QTRY_VERIFY(edit->hasFocus());
    QVERIFY(window.findChild<QFrame*>(QStringLiteral("findField"))->property("janusFocused").toBool());
    QCOMPARE(bar->geometry().topLeft(), canvas->geometry().topLeft());
    QCOMPARE(bar->width(), canvas->width());
    QTest::qWait(50);
    QCOMPARE(canvas->geometry(), before);   // 浮在画布上:画布不缩、图片不重新适应
    QVERIFY(hud->mapTo(&window, QPoint()).y() > bar->geometry().bottom());   // 信息浮层让到栏下

    // 工具栏换了(切模式)或窗口改尺寸:仍贴着画布顶边、与之同宽。
    windowAction(window, QStringLiteral("usageMode.office"))->trigger();
    QTRY_COMPARE(bar->geometry().topLeft(), canvas->geometry().topLeft());
    window.resize(1200, 760);
    QTRY_COMPARE(bar->width(), canvas->width());
    QCOMPARE(bar->geometry().topLeft(), canvas->geometry().topLeft());

    // 窄窗口:输入框先缩、再收起匹配方式分段;栏内控件不重叠、不出界。
    auto* modes = window.findChild<QWidget*>(QStringLiteral("findModeSeg"));
    QVERIFY(modes && modes->isVisible());
    const auto laidOut = [bar] {
        QList<QRect> boxes;
        for (QWidget* child : bar->findChildren<QWidget*>(Qt::FindDirectChildrenOnly))
            if (child->isVisible()) boxes << child->geometry();
        std::sort(boxes.begin(), boxes.end(),
                  [](const QRect& a, const QRect& b) { return a.left() < b.left(); });
        for (int i = 0; i < boxes.size(); ++i) {
            if (!bar->contentsRect().contains(boxes[i])) return false;
            if (i > 0 && boxes[i].left() <= boxes[i - 1].right()) return false;
        }
        return !boxes.isEmpty();
    };
    QVERIFY(laidOut());
    window.resize(window.minimumSizeHint().width(), 600);
    QTRY_COMPARE(bar->width(), canvas->width());
    QVERIFY(!modes->isVisible());
    QVERIFY(laidOut());
    window.resize(1200, 760);
    QTRY_VERIFY(modes->isVisible());
    QVERIFY(laidOut());

    edit->setText(QStringLiteral("cat"));
    QCOMPARE(ctx.navigator()->count(), 2);
    QTest::keyClick(edit, Qt::Key_Escape);
    QVERIFY(!bar->isVisible());
    QCOMPARE(ctx.navigator()->count(), 3);   // 关闭即清过滤
    QCOMPARE(hud->mapTo(&window, QPoint()).y() - canvas->geometry().top(),
             hudTop - before.top());         // 信息浮层回到原位
}

void MainWindowMenuBarTest::findStepsThroughMatches() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QDir dir(tmp.path());
    writeImage(dir, QStringLiteral("cat-1.png"));
    writeImage(dir, QStringLiteral("cat-2.png"));
    const QString dog = writeImage(dir, QStringLiteral("dog-1.png"));
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    ctx.navigator()->setCurrent(dog);
    QVERIFY(ctx.document()->open(dog));

    windowAction(window, QStringLiteral("daily.find"))->trigger();
    auto* edit = window.findChild<QLineEdit*>(QStringLiteral("findEdit"));
    auto* count = window.findChild<QLabel*>(QStringLiteral("findCountLabel"));
    auto* prev = window.findChild<QToolButton*>(QStringLiteral("findPrevButton"));
    auto* next = window.findChild<QToolButton*>(QStringLiteral("findNextButton"));
    QVERIFY(edit && count && prev && next);
    QCOMPARE(prev->accessibleName(), QStringLiteral("上一个"));
    QCOMPARE(next->accessibleName(), QStringLiteral("下一个"));
    edit->setText(QStringLiteral("cat"));   // 目录可能还在后台扫描:计数随扫描完成更新
    QTRY_COMPARE(count->text(), QStringLiteral("2 / 3"));
    QVERIFY(!count->property("janusRole").isValid());

    // 先打开当前匹配,再在匹配间前后跳(首尾环绕)。
    QTest::keyClick(edit, Qt::Key_Return);
    QTRY_COMPARE(currentName(ctx), QStringLiteral("cat-1.png"));
    QTest::keyClick(edit, Qt::Key_Return);
    QTRY_COMPARE(currentName(ctx), QStringLiteral("cat-2.png"));
    QTest::keyClick(edit, Qt::Key_Return, Qt::ShiftModifier);
    QTRY_COMPARE(currentName(ctx), QStringLiteral("cat-1.png"));
    prev->click();
    QTRY_COMPARE(currentName(ctx), QStringLiteral("cat-2.png"));
    next->click();
    QTRY_COMPARE(currentName(ctx), QStringLiteral("cat-1.png"));
    QVERIFY(edit->isVisible());   // 翻匹配不关栏

    edit->setText(QStringLiteral("bird"));
    QCOMPARE(count->text(), QStringLiteral("无匹配"));
    QCOMPARE(count->property("janusRole").toString(), QStringLiteral("warning"));
    auto* modes = window.findChild<QWidget*>(QStringLiteral("findModeSeg"));
    QVERIFY(modes);
    QCOMPARE(modes->accessibleName(), QStringLiteral("匹配方式"));
    modes->findChildren<QPushButton*>().at(2)->click();   // 正则
    edit->setText(QStringLiteral("cat("));
    QCOMPARE(count->text(), QStringLiteral("无效正则"));
    QCOMPARE(count->property("janusRole").toString(), QStringLiteral("danger"));
}

// 对稿用:设 JANUS_SNAP_DIR 时按两套主题截六个菜单、主题子菜单与查找栏(未设则跳过)。
void MainWindowMenuBarTest::snapshotMenusAndFindBar() {
    const QString out = qEnvironmentVariable("JANUS_SNAP_DIR");
    if (out.isEmpty()) QSKIP("JANUS_SNAP_DIR 未设置");
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QDir dir(tmp.path());
    QString first;
    for (int i = 1; i <= 12; ++i) {
        const QString path = writeImage(dir, QStringLiteral("IMG_20261012_%1.png").arg(i, 2, 10, QLatin1Char('0')),
                                        QColor(30 + i * 12, 90, 160));
        if (first.isEmpty()) first = path;
    }
    for (int i = 1; i <= 4; ++i)
        writeImage(dir, QStringLiteral("DSC_%1.png").arg(i), QColor(160, 90, 40 + i * 20));

    Config cfg;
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
    const struct { const char* key; const char* title; } menus[] = {
        {"file", "文件"}, {"edit", "编辑"}, {"view", "视图"},
        {"plugin", "插件"}, {"settings", "设置"}, {"help", "帮助"},
    };
    cfg.set(QStringLiteral("ui/theme/followMode"), false);   // 两套主题各看一遍
    for (plugin::ThemeMode themeMode : {plugin::ThemeMode::Light, plugin::ThemeMode::Dark}) {
        theme.setMode(themeMode);
        theme.apply();
        const QString suffix = themeMode == plugin::ThemeMode::Light ? QStringLiteral("light")
                                                                     : QStringLiteral("dark");
        ui::MainWindow window(&ctx);
        window.resize(1440, 900);
        window.show();
        window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        ctx.navigator()->setCurrent(first);
        QVERIFY(ctx.document()->open(first));
        QTest::qWait(200);

        for (const auto& m : menus) {
            QMenu* menu = topMenu(window, QString::fromUtf8(m.title));
            QVERIFY2(menu, m.key);
            window.menuBar()->setActiveAction(menu->menuAction());
            QTRY_VERIFY(menu->isVisible());
            composeWithPopup(window, menu).save(
                out + QStringLiteral("/menubar-%1-%2.png").arg(QLatin1String(m.key), suffix));
            menu->close();
            QTRY_VERIFY(!menu->isVisible());
        }
        if (QMenu* themeMenu = window.findChild<QMenu*>(QStringLiteral("menuViewTheme"))) {
            themeMenu->popup(window.mapToGlobal(QPoint(300, 120)));
            QTRY_VERIFY(themeMenu->isVisible());
            themeMenu->grab().save(out + QStringLiteral("/menu-theme-%1.png").arg(suffix));
            themeMenu->close();
        }

        window.activateWindow();   // 上面的弹出菜单开合后窗口可能没回到激活态
        QVERIFY(QTest::qWaitForWindowActive(&window));
        windowAction(window, QStringLiteral("daily.find"))->trigger();
        auto* edit = window.findChild<QLineEdit*>(QStringLiteral("findEdit"));
        QVERIFY(edit && edit->isVisible());
        edit->setText(QStringLiteral("IMG_2026"));
        QTRY_VERIFY(window.findChild<QFrame*>(QStringLiteral("findField"))->property("janusFocused").toBool());
        QTest::qWait(100);
        window.findChild<QFrame*>(QStringLiteral("findBar"))->grab().save(
            out + QStringLiteral("/find-focused-%1.png").arg(suffix));
        window.grab().save(out + QStringLiteral("/find-hit-%1.png").arg(suffix));
        edit->setText(QStringLiteral("老照片_2003"));
        QTest::qWait(100);
        window.grab().save(out + QStringLiteral("/find-none-%1.png").arg(suffix));
        window.resize(window.minimumSizeHint().width(), 900);
        QTest::qWait(100);
        window.findChild<QFrame*>(QStringLiteral("findBar"))->grab().save(
            out + QStringLiteral("/find-narrow-%1.png").arg(suffix));
        window.resize(1440, 900);
        QTest::qWait(100);
        // 信息浮层开着时查找栏压住画布左上角的读数:核对遮挡可否接受。
        edit->setText(QStringLiteral("IMG_2026"));
        QMenu* view = topMenu(window, QStringLiteral("视图"));
        actionByText(view, QStringLiteral("信息浮层"))->trigger();
        QTest::qWait(100);
        window.grab().save(out + QStringLiteral("/find-hud-%1.png").arg(suffix));
    }
}

// 对稿用:装上真实插件后的「文件」「插件」菜单(收藏两项的落点、插件子菜单不画图标)。
void MainWindowMenuBarTest::snapshotMenusWithPlugins() {
    const QString out = qEnvironmentVariable("JANUS_SNAP_DIR");
    if (out.isEmpty()) QSKIP("JANUS_SNAP_DIR 未设置");
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QDir dir(tmp.path());
    const QString first = writeImage(dir, QStringLiteral("IMG_0001.png"));
    Config cfg;
    cfg.set(QStringLiteral("plugins/favorites/dbPath"), dir.absoluteFilePath(QStringLiteral("fav.db")));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1440, 900);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    ctx.navigator()->setCurrent(first);
    QVERIFY(ctx.document()->open(first));
    QMenu* file = topMenu(window, QStringLiteral("文件"));
    QTRY_VERIFY_WITH_TIMEOUT(actionByText(file, QStringLiteral("收藏夹")), 5000);
    QTest::qWait(200);
    const auto actions = file->actions();
    QVERIFY(actions.indexOf(actionByText(file, QStringLiteral("收藏夹")))
            < actions.indexOf(windowAction(window, QStringLiteral("actFileRename"))));
    for (const auto& m : {std::pair{"file", "文件"}, std::pair{"plugin", "插件"}}) {
        QMenu* menu = topMenu(window, QString::fromUtf8(m.second));
        window.menuBar()->setActiveAction(menu->menuAction());
        QTRY_VERIFY(menu->isVisible());
        if (QString::fromLatin1(m.first) == QLatin1String("plugin")) {
            // 展开第一个插件分组子菜单一起截。
            QMenu* group = submenu(menu, QStringLiteral("调整增强"));
            QVERIFY(group);
            menu->setActiveAction(group->menuAction());
            group->popup(menu->mapToGlobal(menu->actionGeometry(group->menuAction()).topRight()));
            QTRY_VERIFY(group->isVisible());
            QImage image = composeWithPopup(window, menu);
            QPainter painter(&image);
            painter.drawPixmap(group->mapToGlobal(QPoint()) - window.mapToGlobal(QPoint()), group->grab());
            painter.end();
            image.save(out + QStringLiteral("/plugins-plugin-menu.png"));
            group->close();
        } else {
            composeWithPopup(window, menu).save(out + QStringLiteral("/plugins-file-menu.png"));
        }
        menu->close();
        QTRY_VERIFY(!menu->isVisible());
    }
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowMenuBar, MainWindowMenuBarTest)
#include "MainWindowMenuBarTest.moc"
