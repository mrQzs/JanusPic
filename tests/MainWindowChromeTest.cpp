// 主界面集成:品牌徽标装入菜单栏左角(对齐设计稿 .brand),字标为 JanusPic;
// 插件菜单按功能分类子菜单收纳(降低顶层密度)。

#include "janus/ui/MainWindow.h"
#include "janus/plugin/ThemeTypes.h"
#include <QHash>
#include "janus/ui/ThemeService.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/IconRepository.h"
#include "janus/plugin/PluginManager.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/ScopedContextFactory.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/ServiceLocator.h"

#include <QtTest>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QColor>
#include <QDir>
#include <QIcon>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalSpy>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QWheelEvent>
#include <QWidget>

using namespace janus;

namespace {

// 按标题片段在菜单栏顶层找菜单(如「插件(&P)」)。
QMenu* findMenuByTitle(QMenuBar* bar, const QString& contains) {
    for (QAction* a : bar->actions())
        if (a->menu() && a->text().contains(contains)) return a->menu();
    return nullptr;
}

// 菜单顶层是否含指定标题的 action(不递归子菜单)。
bool topLevelContains(QMenu* menu, const QString& title) {
    for (QAction* a : menu->actions())
        if (a->text() == title) return true;
    return false;
}

class QuickEditPlugins final : public plugin::IPluginManager {
public:
    QList<plugin::PluginEntry> plugins;
    void scan(const QString&) override {}
    int loadAll() override { return 0; }
    void unloadAll() override {}
    QList<plugin::PluginEntry> entries() const override { return plugins; }
    void setPluginEnabled(const QString& id, bool enabled) override {
        for (auto& item : plugins) if (item.metadata.id == id) item.enabled = enabled;
    }
    bool isPluginEnabled(const QString& id) const override {
        for (const auto& item : plugins) if (item.metadata.id == id) return item.enabled;
        return false;
    }
};

}  // namespace

class MainWindowChromeTest : public QObject {
    Q_OBJECT
private slots:
    void brandBadgeInMenuBarLeftCorner();
    void quickBarBelowMenuBar();
    void moreMenuFindActionTogglesFindBar();
    void quickEditMenusShareCommandsAndShortcuts();
    void quickEditFollowsDocumentAndPluginLifecycle();
    void quickEditAvailabilityRoutesWithoutChangingHistory();
    void windowControlsInRightCluster();
    void maximizeButtonTogglesWindowState();
    void closeButtonClosesWindow();
    void pluginMenuHasCategoryGroups();
    void pluginCommandLandsInCategoryGroup();
    void unknownPluginCommandStaysTopLevel();
    void unregisterRemovesMenuActionAndReregisterNoDup();
    void fullScreenTogglesFloatingBar();
    void floatToolbarFollowsDocAndFullscreen();
    void rotateShortcutsBound();
    void commandPaletteDualShortcut();
    // F34 片4:帮助菜单默认查看器入口 + 首运行引导闸。
    void helpMenuHasSetDefaultViewerAction();
    void assocOnboardingHintGatesByConfig();
    void quickBarRerendersOnDprChange();
    void menuBarChromeFollowsMetalBar();
    void titleAndStatusBarsWearOppositeBrandMetals();
    void quickBarMenuButtonsStayFlatWithChevronRoom();
    void lazyOverlaysAndBatchedCommandFlushPreserveOrderAndToastPriority();
    void lazyPluginPreservesCustomAndUnboundShortcutsAcrossMaterialization();
    void wheelZoomLeadingEdgeAndBurstCoalesceStatusAndHud();
#if defined(Q_OS_LINUX) && !defined(JANUS_PLATFORM_HARMONY)
    void linuxCsdBorderResizeReachesThumbViewportAndStateScrollBar();
#endif
};

namespace {

// 一行像素的平均色(金属栏横向渐变 + 拉丝,取整行均值判色族)。
QColor rowAverage(const QImage& img, int y) {
    qint64 r = 0, g = 0, b = 0;
    const int w = img.width();
    for (int x = 0; x < w; ++x) {
        const QRgb px = img.pixel(x, y);
        r += qRed(px); g += qGreen(px); b += qBlue(px);
    }
    return w > 0 ? QColor(int(r / w), int(g / w), int(b / w)) : QColor();
}

// 金属青(#52E4FC→#20C1F6):蓝绿高、红低;金属绯(#9E0547→#B60651):红高、绿近零。
bool isCyanMetal(const QColor& c) {
    return c.blue() > 200 && c.green() > 170 && c.red() < 140;
}
bool isCrimsonMetal(const QColor& c) {
    return c.red() > 140 && c.green() < 50 && c.blue() > 50 && c.blue() < 120;
}

// 主工具栏下拉键像素检查。键身底色取左内边距处;中线 ±4px 内与底色灰度差 > 60
// 的列记为「墨」列,最右一段墨列即 chevron:须落在右侧 26px 预留区内,且与左侧
// 文字之间至少隔 3px 空列(原生绘制把箭头压在末字上)。flat 时键身底色须等于
// 工具栏 chrome(原生绘制在 chrome 底上露出一块白框)。返回空串表示通过。
QString menuButtonDefect(QToolBar* bar, QToolButton* button, const QColor& chrome, bool flat) {
    const QImage img = bar->grab().toImage().convertToFormat(QImage::Format_RGB32);
    const qreal dpr = img.devicePixelRatio();
    const QRect r(qRound(button->x() * dpr), qRound(button->y() * dpr),
                  qRound(button->width() * dpr), qRound(button->height() * dpr));
    const QString name = button->objectName();
    const int cy = r.center().y();
    const QColor bg = img.pixelColor(r.left() + qRound(3 * dpr), cy);
    if (flat && (qAbs(bg.red() - chrome.red()) > 6 || qAbs(bg.green() - chrome.green()) > 6
                 || qAbs(bg.blue() - chrome.blue()) > 6))
        return QStringLiteral("%1 键身 %2,应与工具栏 %3 一致").arg(name, bg.name(), chrome.name());
    const int bgGray = qGray(bg.rgb());
    const int reach = qRound(4 * dpr);
    QList<bool> inked;
    for (int x = r.left(); x <= r.right(); ++x) {
        bool any = false;
        for (int y = cy - reach; y <= cy + reach && !any; ++y)
            any = qAbs(qGray(img.pixel(x, y)) - bgGray) > 60;
        inked << any;
    }
    int end = int(inked.size()) - 1 - qRound(3 * dpr);   // 跳过右描边 / 焦点环
    while (end >= 0 && !inked[end]) --end;
    if (end < 0) return QStringLiteral("%1 找不到 chevron").arg(name);
    int start = end;
    while (start > 0 && inked[start - 1]) --start;
    const int fromRight = int(inked.size()) - start;
    if (fromRight > qRound(26 * dpr))
        return QStringLiteral("%1 最右墨段起于距右缘 %2px,chevron 不在右侧预留区")
            .arg(name).arg(fromRight);
    int gap = 0;
    int x = start - 1;
    for (; x >= 0 && !inked[x]; --x) ++gap;
    if (x < 0) return QStringLiteral("%1 chevron 左侧没有文字").arg(name);
    if (gap < qRound(3 * dpr))
        return QStringLiteral("%1 chevron 与文字只隔 %2px").arg(name).arg(gap);
    return {};
}

}  // namespace

namespace {

// 图标指定模式位图中是否存在满足判色谓词的描边像素。转非预乘格式判色
// (offscreen 下描边细,预乘 ARGB 会把半透明像素的 rgb 一并压低)。
template <typename Pred>
bool iconHasStroke(const QIcon& icon, const QSize& size, QIcon::Mode mode,
                   Pred pred) {
    const QImage img = icon.pixmap(size, mode).toImage()
                           .convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const QRgb px = img.pixel(x, y);
            if (qAlpha(px) > 120 && pred(px)) return true;
        }
    return false;
}

// 关闭圆钮的红色釉面。
bool isRedBallPx(QRgb px) {
    return qRed(px) > 150 && qGreen(px) < 120 && qBlue(px) < 120;
}

}  // namespace

// Daily tools live on the theme-aware toolbar; the window controls are the brand
// balls (yellow / green / red), the same in both themes, lit on hover.
void MainWindowChromeTest::menuBarChromeFollowsMetalBar() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("ChromeMetal"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    const auto originalPalette = qApp->palette();
    const QString originalStyle = qApp->styleSheet();
    ui::ThemeService theme(&cfg, ctx.eventBus());
    theme.setMode(plugin::ThemeMode::Light);
    ctx.services()->registerService<plugin::IThemeService>(&theme);
    const auto restore = qScopeGuard([&] {
        ctx.services()->unregisterService<plugin::IThemeService>();
        qApp->setStyleSheet(originalStyle);
        qApp->setPalette(originalPalette);
    });
    theme.apply();
    ui::MainWindow window(&ctx);

    auto* open = window.findChild<QToolButton*>(QStringLiteral("qbOpen"));
    QVERIFY(open);
    const QColor foreground = window.palette().color(QPalette::WindowText);
    QVERIFY2(iconHasStroke(open->icon(), open->iconSize(), QIcon::Normal,
                           [foreground](QRgb px) {
        return qAbs(qRed(px) - foreground.red()) <= 3
            && qAbs(qGreen(px) - foreground.green()) <= 3
            && qAbs(qBlue(px) - foreground.blue()) <= 3;
    }), "Daily toolbar icons must follow the theme foreground");
#ifdef Q_OS_WIN
    auto* close = window.findChild<QToolButton*>(QStringLiteral("winCloseBtn"));
    QVERIFY(close);
    const QImage lightBall = close->icon().pixmap(close->iconSize()).toImage();
    QVERIFY2(iconHasStroke(close->icon(), close->iconSize(), QIcon::Normal, isRedBallPx),
             "关闭键是红色圆钮");
    QVERIFY2(close->icon().pixmap(close->iconSize(), QIcon::Active).toImage() != lightBall,
             "悬停时圆钮提亮");

    theme.setMode(plugin::ThemeMode::Dark);
    QCoreApplication::processEvents();
    // 换主题时菜单栏高度可能变(圆钮边长随之变),所以和同尺寸的未着色母版比,不和换前的图比。
    const int ball = close->iconSize().width();
    QVERIFY2(close->icon().pixmap(close->iconSize()).toImage()
                 == uikit::IconRepository::windowControl(QStringLiteral("close"), ball).toImage(),
             "圆钮自带颜色,换主题不变");
#endif
}

// B1-01 规则 1:标题栏用本主题品牌色,状态栏用另一种品牌色——绿白青/绯、
// 红黑绯/青;切主题即时换材质。
void MainWindowChromeTest::titleAndStatusBarsWearOppositeBrandMetals() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("ChromeBars"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    const auto originalPalette = qApp->palette();
    const QString originalStyle = qApp->styleSheet();
    ui::ThemeService theme(&cfg, ctx.eventBus());
    theme.setMode(plugin::ThemeMode::Light);
    ctx.services()->registerService<plugin::IThemeService>(&theme);
    const auto restore = qScopeGuard([&] {
        ctx.services()->unregisterService<plugin::IThemeService>();
        qApp->setStyleSheet(originalStyle);
        qApp->setPalette(originalPalette);
    });
    theme.apply();
    ui::MainWindow window(&ctx);
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));   // 失焦会叠一层洗色
    window.statusBar()->showMessage(QString());

    const auto sample = [](QWidget* bar) {
        const QImage img = bar->grab().toImage().convertToFormat(QImage::Format_RGB32);
        return rowAverage(img, img.height() / 2);
    };
    QColor title = sample(window.menuBar());
    QColor status = sample(window.statusBar());
    QVERIFY2(isCyanMetal(title), qPrintable(QStringLiteral("绿白标题栏应为金属青,实为 %1")
                                                .arg(title.name())));
    QVERIFY2(isCrimsonMetal(status), qPrintable(QStringLiteral("绿白状态栏应为金属绯,实为 %1")
                                                    .arg(status.name())));
    const QByteArray snapDir = qgetenv("JANUS_SNAP_DIR");
    if (!snapDir.isEmpty())
        window.grab().save(QString::fromLocal8Bit(snapDir) + QStringLiteral("/metal-bars-light.png"));

    // 投影 / 光晕只落在界面框架上:收起主工具栏后标题栏下方是画布 → 不投;
    // 收起缩略图坞后状态栏上方是画布 → 不投(画布舞台无彩)。
    const auto castBelow = [&window](QWidget* bar, bool below) -> QWidget* {
        for (QWidget* w : window.findChildren<QWidget*>(QStringLiteral("metalBarCast"))) {
            const bool isBelow = w->geometry().top() > bar->geometry().top();
            if (isBelow == below) return w;
        }
        return nullptr;
    };
    QWidget* titleCast = castBelow(window.menuBar(), true);
    auto* quickBar = window.findChild<QToolBar*>(QStringLiteral("quickBar"));
    QVERIFY(titleCast && quickBar);
    QTRY_VERIFY2(titleCast->isVisible(), "标题栏下是主工具栏:投影");
    quickBar->hide();
    QTRY_VERIFY2(!titleCast->isVisible(), "标题栏下是画布:不投影");
    quickBar->show();
    QTRY_VERIFY(titleCast->isVisible());

    theme.setMode(plugin::ThemeMode::Dark);
    QCoreApplication::processEvents();
    title = sample(window.menuBar());
    status = sample(window.statusBar());
    QVERIFY2(isCrimsonMetal(title), qPrintable(QStringLiteral("红黑标题栏应为金属绯,实为 %1")
                                                   .arg(title.name())));
    QVERIFY2(isCyanMetal(status), qPrintable(QStringLiteral("红黑状态栏应为金属青,实为 %1")
                                                 .arg(status.name())));
    if (!snapDir.isEmpty())
        window.grab().save(QString::fromLocal8Bit(snapDir) + QStringLiteral("/metal-bars-dark.png"));

    // 窗口失焦(B2-12):两条栏叠一层(红黑黑 30%)——整体变暗但保留品牌色。
    QWidget other;
    other.resize(200, 120);
    other.show();
    other.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&other));
    QTRY_VERIFY(!window.isActiveWindow());
    QCoreApplication::processEvents();
    const QColor dimTitle = sample(window.menuBar());
    QVERIFY2(dimTitle.red() < title.red() && dimTitle.red() > dimTitle.green() * 3,
             qPrintable(QStringLiteral("失焦标题栏应变暗且仍为金属绯:%1 → %2")
                            .arg(title.name(), dimTitle.name())));
    if (!snapDir.isEmpty())
        window.grab().save(QString::fromLocal8Bit(snapDir) + QStringLiteral("/metal-bars-inactive.png"));
}

// 用户反馈(2026-10-22):「日常看图」「更多」下拉键箭头压住末字、底下一块白框。
// QSS 接管后两键无填充、chevron 垂直居中贴右并与文字留空;「编辑」的 chevron
// 同样从右下角移到右侧居中。绿白 / 红黑各验一遍(chevron 按主题换预着色资源)。
void MainWindowChromeTest::quickBarMenuButtonsStayFlatWithChevronRoom() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("ChromeMenuButtons"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    const auto originalPalette = qApp->palette();
    const QString originalStyle = qApp->styleSheet();
    ui::ThemeService theme(&cfg, ctx.eventBus());
    theme.setMode(plugin::ThemeMode::Light);
    ctx.services()->registerService<plugin::IThemeService>(&theme);
    const auto restore = qScopeGuard([&] {
        ctx.services()->unregisterService<plugin::IThemeService>();
        qApp->setStyleSheet(originalStyle);
        qApp->setPalette(originalPalette);
    });
    theme.apply();
    ui::MainWindow window(&ctx);
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* bar = window.findChild<QToolBar*>(QStringLiteral("quickBar"));
    QVERIFY(bar);

    for (plugin::ThemeMode mode : {plugin::ThemeMode::Light, plugin::ThemeMode::Dark}) {
        theme.setMode(mode);
        QCoreApplication::processEvents();
        const QColor chrome = uikit::chromeColor(uikit::ChromeToken::Chrome, mode);
#ifdef Q_OS_WIN
        // 用户反馈(2026-10-22):窗控比标题栏矮 2px、与菜单文字不在同一中线。QMenuBar
        // 不垂直居中菜单项(从顶边起排,栏高 = 项高 + 底部 1px),窗控须与菜单项同顶同高。
        {
            auto* mb = window.menuBar();
            auto* closeBtn = window.findChild<QToolButton*>(QStringLiteral("winCloseBtn"));
            QVERIFY(closeBtn);
            QRect item;
            for (QAction* act : mb->actions())
                if (!(item = mb->actionGeometry(act)).isEmpty()) break;
            QVERIFY(!item.isEmpty());
            QTRY_COMPARE(closeBtn->height(), item.height());
            QTRY_COMPARE(closeBtn->mapTo(mb, QPoint(0, 0)).y(), item.top());
            QVERIFY2(mb->height() - item.bottom() - 1 <= 1,
                     qPrintable(QStringLiteral("栏高 %1,菜单项 %2+%3")
                                    .arg(mb->height()).arg(item.top()).arg(item.height())));
        }
#endif
        // 设计 44 高;启动时与换主题后一致(QToolBarLayout 边距须在命名后重取)。
        QVERIFY2(qAbs(bar->height() - 44) <= 1,
                 qPrintable(QStringLiteral("工具栏高 %1,设计 44").arg(bar->height())));
        for (const char* name : {"qbMode", "qbMore", "qbEdit"}) {
            auto* button = window.findChild<QToolButton*>(QLatin1String(name));
            QVERIFY2(button && button->isVisible(), name);
            const QString defect = menuButtonDefect(bar, button, chrome,
                                                    qstrcmp(name, "qbEdit") != 0);
            QVERIFY2(defect.isEmpty(), qPrintable(defect));
        }
        if (const QByteArray dir = qgetenv("JANUS_SNAP_DIR"); !dir.isEmpty())
            bar->grab().save(QString::fromLocal8Bit(dir) + (mode == plugin::ThemeMode::Light
                ? QStringLiteral("/quick-bar-light.png") : QStringLiteral("/quick-bar-dark.png")));
    }
}

// F16/P58 回归:运行期 DPR 升高(热插更高 DPI 屏/系统缩放调高)须重渲顶栏快捷条
// 图标。DevicePixelRatioChange 不经 changeEvent 派发,MainWindow 覆写 event() 拦截
// 调 retintQuickBar()。清空某键图标后发事件,验证回填(旧写法此用例必失败)。
void MainWindowChromeTest::quickBarRerendersOnDprChange() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("ChromeDpr"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);

    auto* open = window.findChild<QToolButton*>(QStringLiteral("qbOpen"));
    QVERIFY(open);
    open->setIcon(QIcon());
    QVERIFY(open->icon().isNull());
    QEvent ev(QEvent::DevicePixelRatioChange);
    QCoreApplication::sendEvent(&window, &ev);
    QVERIFY2(!open->icon().isNull(),
             "DevicePixelRatioChange 应经 MainWindow::event() 重渲 qbar 图标(F16/P58)");
}

// 设计悬浮工具栏稿:左旋 Ctrl+L / 右旋 Ctrl+R;action 挂窗口,全屏隐藏菜单时仍生效。
void MainWindowChromeTest::rotateShortcutsBound() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("ChromeRot"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);

    QMenu* view = findMenuByTitle(window.menuBar(), QStringLiteral("查看"));
    if (!view) view = findMenuByTitle(window.menuBar(), QStringLiteral("视图"));
    QVERIFY(view);
    QAction* right = nullptr;
    QAction* left  = nullptr;
    // B2-04:旋转在 视图 ▸ 旋转与翻转 子菜单里。
    QList<QAction*> actions = view->actions();
    for (QAction* a : view->actions())
        if (a->menu()) actions += a->menu()->actions();
    for (QAction* a : actions) {
        if (a->text().contains(QStringLiteral("向右旋转"))) right = a;
        if (a->text().contains(QStringLiteral("向左旋转"))) left  = a;
    }
    QVERIFY(right && left);
    QCOMPARE(right->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_R));
    QCOMPARE(left->shortcut(),  QKeySequence(Qt::CTRL | Qt::Key_L));
    QVERIFY(window.actions().contains(right));   // 全屏无菜单时快捷键仍可达
    QVERIFY(window.actions().contains(left));
}

// 设计快捷键表:命令面板 Ctrl+Shift+P;既有 Ctrl+K 保留为双绑定。
void MainWindowChromeTest::commandPaletteDualShortcut() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("ChromeCp"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);

    QAction* palette = nullptr;
    for (QAction* a : window.findChildren<QAction*>())
        if (a->text().contains(QStringLiteral("全部功能"))) { palette = a; break; }
    QVERIFY(palette);
    const auto keys = palette->shortcuts();
    QVERIFY(keys.contains(QKeySequence(Qt::CTRL | Qt::Key_K)));
    QVERIFY(keys.contains(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P)));
}

void MainWindowChromeTest::brandBadgeInMenuBarLeftCorner() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Chrome1"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);

    QWidget* corner = window.menuBar()->cornerWidget(Qt::TopLeftCorner);
    QVERIFY(corner);                                          // 左角有品牌徽标
    QCOMPARE(corner->objectName(), QStringLiteral("brandBadge"));
    auto* j = corner->findChild<QLabel*>(QStringLiteral("brandJanus"));
    QVERIFY(j);
    QCOMPARE(j->text(), QStringLiteral("JanusPic"));
    // 标题栏只放字标,不带中文副名「双映」(用户 2026-10-22)。
    QVERIFY(!corner->findChild<QLabel*>(QStringLiteral("brandSub")));
}

void MainWindowChromeTest::quickBarBelowMenuBar() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Chrome2"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);

    auto* bar = window.findChild<QToolBar*>(QStringLiteral("quickBar"));
    QVERIFY(bar);
    QCOMPARE(window.toolBarArea(bar), Qt::TopToolBarArea);
    QWidget* corner = window.menuBar()->cornerWidget(Qt::TopRightCorner);
    QVERIFY(!corner || !corner->findChild<QWidget*>(QStringLiteral("quickBar")));
    // 日常看图工具单独占一行，窗口控制留在菜单栏右侧。
    for (const QString& name : {QStringLiteral("qbOpen"), QStringLiteral("qbBrowse"),
                                QStringLiteral("qbEdit"), QStringLiteral("qbPrev"),
                                QStringLiteral("qbNext"), QStringLiteral("qbFit"),
                                QStringLiteral("qbZoomIn"), QStringLiteral("qbZoomOut"),
                                QStringLiteral("qbActual"), QStringLiteral("qbFull"),
                                QStringLiteral("qbProperties")}) {
        auto* b = bar->findChild<QToolButton*>(name);
        QVERIFY2(b, qPrintable(name));
        QVERIFY2(!b->icon().isNull(), qPrintable(name + " 应有矢量图标"));   // 非 Unicode 字形
    }
}

void MainWindowChromeTest::moreMenuFindActionTogglesFindBar() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Chrome3"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* more = window.findChild<QToolButton*>(QStringLiteral("qbMore"));
    auto* edit = window.findChild<QLineEdit*>(QStringLiteral("findEdit"));
    QVERIFY(more && more->menu() && edit);
    QAction* find = nullptr;
    for (auto* action : more->menu()->actions())
        if (action->shortcut() == QKeySequence::Find) { find = action; break; }
    QVERIFY(find);
    QVERIFY(!edit->isVisible());            // 查找栏默认隐藏
    find->trigger();                        // 更多中的同一查找动作 → 唤出查找栏
    QVERIFY(edit->isVisible());
}

void MainWindowChromeTest::quickEditMenusShareCommandsAndShortcuts() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QImage image(320, 240, QImage::Format_RGB32);
    image.fill(QColor(90, 140, 200));
    const QString path = tmp.filePath(QStringLiteral("quick-edit.png"));
    QVERIFY(image.save(path));
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("QuickEditMenus"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    const auto originalPalette = qApp->palette();
    const auto originalFont = qApp->font();
    const QString originalStyle = qApp->styleSheet();
    ui::ThemeService theme(&cfg, ctx.eventBus());
    ctx.services()->registerService<plugin::IThemeService>(&theme);
    const auto restoreTheme = qScopeGuard([&] {
        ctx.services()->unregisterService<plugin::IThemeService>();
        qApp->setStyleSheet(originalStyle);
        qApp->setPalette(originalPalette);
        qApp->setFont(originalFont);
    });
    theme.apply();
    ui::MainWindow window(&ctx);
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* button = window.findChild<QToolButton*>(QStringLiteral("qbEdit"));
    QVERIFY(button && button->menu());
    QCOMPARE(button->text(), QStringLiteral("编辑"));
    QCOMPARE(button->toolButtonStyle(), Qt::ToolButtonTextBesideIcon);
    QCOMPARE(button->popupMode(), QToolButton::InstantPopup);
    const QList<QAction*> actions = button->menu()->actions().mid(0, 5);
    QCOMPARE(actions.size(), 5);
    QVERIFY(button->isEnabled()); // Recovery remains reachable without executable tools.

    const QStringList ids{
        QStringLiteral("com.janus.geometry.crop-rotate"),
        QStringLiteral("com.janus.resize.dialog"),
        QStringLiteral("com.janus.annotation.workbench"),
        QStringLiteral("com.janus.mosaic.workbench"),
        QStringLiteral("com.janus.ocr.extract")};
    const QStringList labels{QStringLiteral("裁剪…"), QStringLiteral("调整尺寸…"),
        QStringLiteral("标注…"), QStringLiteral("马赛克…"), QStringLiteral("提取文字（OCR）…")};
    QHash<QString, int> triggered;
    for (qsizetype i = 0; i < ids.size(); ++i) {
        plugin::Command command;
        command.id = ids[i];
        command.title = QStringLiteral("Plugin command %1").arg(i);
        command.shortcut = QStringLiteral("Ctrl+Alt+%1").arg(i + 1);
        command.trigger = [&, id = ids[i]] { ++triggered[id]; };
        QVERIFY(ctx.commands()->registerCommand(command));
        QCOMPARE(actions[i]->data().toString(), ids[i]);
        QVERIFY(!actions[i]->isEnabled());
        QVERIFY(!actions[i]->icon().isNull());
    }
    window.openImage(path);
    QTRY_VERIFY_WITH_TIMEOUT(actions.first()->isEnabled(), 5000);
    for (qsizetype i = 0; i < actions.size(); ++i) {
        QVERIFY(actions[i]->isEnabled());
        QVERIFY(actions[i]->text().startsWith(labels[i] + QLatin1Char('\t')));
        // Menu labels show shortcuts; only the original command owns a binding.
        QVERIFY(actions[i]->shortcut().isEmpty());
        int bindings = 0;
        const QKeySequence expected(QStringLiteral("Ctrl+Alt+%1").arg(i + 1));
        for (QAction* action : window.actions())
            if (action->shortcut() == expected) ++bindings;
        QCOMPARE(bindings, 1);
    }

    // Inspect the real right-click popup, then dispatch each shared action.
    QList<QAction*> contextActions;
    QTimer popupTimeout;
    popupTimeout.setSingleShot(true);
    connect(&popupTimeout, &QTimer::timeout, &window, [] {
        if (QWidget* popup = QApplication::activePopupWidget()) popup->close();
    });
    popupTimeout.start(3000);
    QTimer::singleShot(0, &window, [&] {
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            contextActions = menu->actions();
            if (const QByteArray dir = qgetenv("JANUS_SNAP_DIR"); !dir.isEmpty()) {
                window.grab().save(QString::fromLocal8Bit(dir) + QStringLiteral("/quick-edit-window.png"));
                menu->grab().save(QString::fromLocal8Bit(dir) + QStringLiteral("/quick-edit-context.png"));
            }
            menu->close();
        }
    });
    QWidget* canvas = window.findChild<QWidget*>(QStringLiteral("imageCanvas"));
    QVERIFY(canvas);
    QVERIFY(QMetaObject::invokeMethod(canvas, "customContextMenuRequested", Qt::DirectConnection,
                                     Q_ARG(QPoint, QPoint(220, 120))));
    popupTimeout.stop();
    QVERIFY(contextActions.size() > actions.size());
    for (qsizetype i = 0; i < actions.size(); ++i) {
        QCOMPARE(contextActions[i], actions[i]);
        contextActions[i]->trigger();
        QCOMPARE(triggered.value(ids[i]), 1);
    }

    bool toolbarOpened = false;
    popupTimeout.start(3000);
    QTimer::singleShot(0, &window, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (!menu) return;
        toolbarOpened = menu == button->menu();
        if (const QByteArray dir = qgetenv("JANUS_SNAP_DIR"); !dir.isEmpty())
            menu->grab().save(QString::fromLocal8Bit(dir) + QStringLiteral("/quick-edit-toolbar-menu.png"));
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
                          menu->actionGeometry(actions.first()).center());
        menu->close();
    });
    QTest::mouseClick(button, Qt::LeftButton);
    popupTimeout.stop();
    QVERIFY(toolbarOpened);
    QCOMPARE(triggered.value(ids.first()), 2);

    ctx.eventBus()->publish(QStringLiteral("keybindings.changed"),
        {{QStringLiteral("id"), ids.last()}, {QStringLiteral("shortcut"), QStringLiteral("Ctrl+Shift+9")}});
    QTRY_VERIFY(actions.last()->text().endsWith(QKeySequence(QStringLiteral("Ctrl+Shift+9"))
                                                  .toString(QKeySequence::NativeText)));
    ctx.eventBus()->publish(QStringLiteral("keybindings.changed"),
        {{QStringLiteral("id"), ids.last()}, {QStringLiteral("shortcut"), QString()}});
    QTRY_COMPARE(actions.last()->text(), labels.last());
    if (const QByteArray dir = qgetenv("JANUS_SNAP_DIR"); !dir.isEmpty()) {
        const auto originalMode = theme.mode();
        theme.setMode(plugin::ThemeMode::Dark);
        QCoreApplication::processEvents();
        window.grab().save(QString::fromLocal8Bit(dir) + QStringLiteral("/quick-edit-window-dark.png"));
        theme.setMode(originalMode);
    }
}

void MainWindowChromeTest::quickEditFollowsDocumentAndPluginLifecycle() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QImage image(64, 48, QImage::Format_RGB32);
    image.fill(Qt::red);
    const QString path = tmp.filePath(QStringLiteral("lifecycle.png"));
    QVERIFY(image.save(path));
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("QuickEditLifecycle"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    auto* button = window.findChild<QToolButton*>(QStringLiteral("qbEdit"));
    QVERIFY(button && button->menu());
    QAction* crop = button->menu()->actions().first();
    window.openImage(path);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), path, 5000);
    QVERIFY(button->isEnabled()); // Recovery remains reachable without executable tools.
    auto* cropStatus = window.findChild<QAction*>(QStringLiteral("quickEditStatus.com.janus.geometry.crop-rotate"));
    QVERIFY(cropStatus && cropStatus->text().contains(QStringLiteral("未找到插件")));

    int fired = 0;
    plugin::Command command;
    command.id = QStringLiteral("com.janus.geometry.crop-rotate");
    command.title = QStringLiteral("Crop workbench");
    command.trigger = [&] { ++fired; };
    QVERIFY(ctx.commands()->registerCommand(command));
    QTRY_VERIFY(crop->isEnabled());
    QVERIFY(button->isEnabled());
    QVERIFY(crop->isEnabled());
    QVERIFY(!button->menu()->actions()[1]->isEnabled());
    crop->trigger();
    QCOMPARE(fired, 1);

    QVERIFY(ctx.commands()->unregisterCommand(command.id));
    QTRY_VERIFY(!crop->isEnabled());
    QVERIFY(button->isEnabled()); // Recovery remains reachable without executable tools.
    crop->trigger();
    QCOMPARE(fired, 1);
    QVERIFY(ctx.commands()->registerCommand(command));
    QTRY_VERIFY(crop->isEnabled());
    QCOMPARE(button->menu()->actions().size(), 7);

    // A pending page keeps old pixels visible, but editing must be disabled.
    QVariantMap pending{{QStringLiteral("path"), path}, {QStringLiteral("page"), 1},
        {QStringLiteral("revision"), QVariant::fromValue(ctx.document()->stateRevision())}};
    QVERIFY(QMetaObject::invokeMethod(&window, "onDocumentEvent", Qt::DirectConnection,
        Q_ARG(QString, QString::fromUtf8(core::topics::kDocumentLoading)), Q_ARG(QVariantMap, pending)));
    QVERIFY(!crop->isEnabled());
    QVERIFY(button->isEnabled()); // Recovery remains reachable without executable tools.
    QVERIFY(cropStatus->text().contains(QStringLiteral("正在加载或编辑")));
    QVERIFY(QMetaObject::invokeMethod(&window, "onDocumentEvent", Qt::DirectConnection,
        Q_ARG(QString, QString::fromUtf8(core::topics::kDocumentError)), Q_ARG(QVariantMap, pending)));
    QVERIFY(crop->isEnabled());

    ctx.document()->close(); // The UI close notification is still queued.
    crop->trigger();
    QCOMPARE(fired, 1);
    QTRY_VERIFY(!crop->isEnabled());
    QVERIFY(button->isEnabled());
    QVERIFY(cropStatus->text().contains(QStringLiteral("请先打开图片")));
    window.openImage(path);
    QTRY_VERIFY_WITH_TIMEOUT(crop->isEnabled(), 5000);
    crop->trigger();
    QCOMPARE(fired, 2);
}

void MainWindowChromeTest::quickEditAvailabilityRoutesWithoutChangingHistory() {
    QTemporaryDir temp;
    QImage image(64, 48, QImage::Format_RGB32);
    image.fill(Qt::blue);
    const QString path = temp.filePath(QStringLiteral("availability.png"));
    QVERIFY(image.save(path));
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("QuickEditAvailability"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    QuickEditPlugins plugins;
    const auto add = [&](const QString& id, plugin::PluginState state, bool enabled, const QString& error = {}) {
        plugin::PluginEntry item;
        item.metadata.id = id; item.metadata.name = id;
        item.state = state; item.enabled = enabled; item.error = error;
        plugins.plugins.append(item);
    };
    add(QStringLiteral("com.janus.geometry"), plugin::PluginState::Unloaded, false);
    add(QStringLiteral("com.janus.resize"), plugin::PluginState::Error, true, QStringLiteral("fixture load error"));
    add(QStringLiteral("com.janus.annotation"), plugin::PluginState::Unloaded, true);
    add(QStringLiteral("com.janus.ocr"), plugin::PluginState::Active, false);
    ui::MainWindow window(&ctx, &plugins);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* button = window.findChild<QToolButton*>(QStringLiteral("qbEdit"));
    auto* statusMenu = window.findChild<QMenu*>(QStringLiteral("quickEditToolStatusMenu"));
    QVERIFY(button && button->isEnabled() && statusMenu);
    QCOMPARE(statusMenu->actions().size(), 5);
    QVERIFY(statusMenu->actions().first()->isEnabled());
    QVERIFY(statusMenu->actions().first()->text().contains(QStringLiteral("请先打开图片")));

    int ocrRecoveryOpened = 0;
    plugin::Command ocr;
    ocr.id = QStringLiteral("com.janus.ocr.extract");
    ocr.title = QStringLiteral("OCR recovery route probe");
    ocr.trigger = [&] { ++ocrRecoveryOpened; };
    QVERIFY(ctx.commands()->registerCommand(ocr));
    window.openImage(path);
    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    QTRY_VERIFY_WITH_TIMEOUT(edit->captureSnapshot().isValid(), 5000);
    QImage changed = image; changed.fill(Qt::red);
    QVERIFY(edit->applyImage(changed));
    const auto edited = edit->captureSnapshot();
    QVERIFY(window.findChild<QAction*>(QStringLiteral("actEditUndo"))->isEnabled());
    bool canceledCrop = false;
    QVERIFY(edit->beginRegionSelection(0, [&](const QRect& rect) { canceledCrop = rect.isEmpty(); }));
    QVERIFY(QMetaObject::invokeMethod(statusMenu, "aboutToShow", Qt::DirectConnection));
    QVERIFY(statusMenu->actions().first()->text().contains(QStringLiteral("正在加载或编辑")));
    auto* canvas = window.findChild<QWidget*>(QStringLiteral("imageCanvas"));
    QVERIFY(canvas);
    QTest::keyClick(canvas, Qt::Key_Escape);
    QVERIFY(canceledCrop);
    QVERIFY(QMetaObject::invokeMethod(statusMenu, "aboutToShow", Qt::DirectConnection));
    const auto statuses = statusMenu->actions();
    QVERIFY(statuses[0]->text().contains(QStringLiteral("插件已禁用")));
    QVERIFY(statuses[1]->text().contains(QStringLiteral("插件加载失败")));
    QVERIFY(statuses[1]->toolTip().contains(QStringLiteral("fixture load error")));
    QVERIFY(statuses[2]->text().contains(QStringLiteral("启用后需重启")));
    QVERIFY(statuses[3]->text().contains(QStringLiteral("未找到插件")));
    QVERIFY(statuses[4]->text().contains(QStringLiteral("可使用")));
    // Desired disabled is next-launch only. The existing OCR command remains
    // executable so its own missing-language recovery dialog can still open.
    auto* ocrAction = button->menu()->actions()[4];
    QVERIFY(ocrAction->isEnabled());
    ocrAction->trigger();
    QCOMPARE(ocrRecoveryOpened, 1);

    // Open the real toolbar popup with Space, enter its status submenu with
    // Right, and activate management with Enter. No disabled execution row is
    // used as a hidden recovery button.
    bool keyboardRoute = false;
    QTimer menuTimeout;
    menuTimeout.setSingleShot(true);
    connect(&menuTimeout, &QTimer::timeout, &window, [&] {
        statusMenu->close(); button->menu()->close();
    });
    menuTimeout.start(3000);
    QTimer::singleShot(0, &window, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (menu != button->menu()) return;
        menu->setActiveAction(statusMenu->menuAction());
        QTest::keyClick(menu, Qt::Key_Right);
        keyboardRoute = statusMenu->isVisible();
        if (const auto directory = qEnvironmentVariable("JANUS_SNAP_DIR"); !directory.isEmpty())
            statusMenu->grab().save(directory + QStringLiteral("/quick-edit-tool-status.png"));
        statusMenu->setActiveAction(statuses[1]);
        QTest::keyClick(statusMenu, Qt::Key_Return);
        menu->close();
    });
    QVERIFY(button->focusPolicy() & Qt::TabFocus);
    button->setFocus();
    QTest::keyClick(button, Qt::Key_Space);
    menuTimeout.stop();
    QVERIFY(keyboardRoute);
    auto* hub = window.findChild<QWidget*>(QStringLiteral("pluginHubWindow"));
    QTRY_VERIFY(hub && hub->isVisible());
    QCOMPARE(hub->findChild<QLineEdit*>(QStringLiteral("hubSearch"))->text(), QStringLiteral("com.janus.resize"));
    QVERIFY(hub->findChild<QLabel*>(QStringLiteral("hubDrawerBody"))->text().contains(QStringLiteral("fixture load error")));
    if (const auto directory = qEnvironmentVariable("JANUS_SNAP_DIR"); !directory.isEmpty())
        hub->grab().save(directory + QStringLiteral("/quick-edit-plugin-recovery.png"));
    QCOMPARE(edit->captureSnapshot().version, edited.version);
    QCOMPARE(edit->captureSnapshot().image, edited.image);
    QVERIFY(window.findChild<QAction*>(QStringLiteral("actEditUndo"))->isEnabled());
    QVERIFY(window.isWindowModified());

    plugins.plugins[0].enabled = true;
    QVERIFY(QMetaObject::invokeMethod(statusMenu, "aboutToShow", Qt::DirectConnection));
    QVERIFY(statuses[0]->text().contains(QStringLiteral("启用后需重启")));
    plugins.plugins[0].state = plugin::PluginState::Active;
    plugin::Command crop;
    crop.id = QStringLiteral("com.janus.geometry.crop-rotate");
    crop.title = QStringLiteral("Crop availability probe");
    crop.trigger = [] {};
    QVERIFY(ctx.commands()->registerCommand(crop));
    auto* cropAction = button->menu()->actions().first();
    QTRY_VERIFY(cropAction->isEnabled());
    QAction* original = nullptr;
    for (auto* action : window.actions()) if (action->text() == crop.title) original = action;
    QVERIFY(original);
    original->setEnabled(false);
    QVERIFY(!cropAction->isEnabled());
    QVERIFY(statuses[0]->text().contains(QStringLiteral("工具暂不可用")));
    original->setEnabled(true);
    QVERIFY(cropAction->isEnabled());
    statuses[3]->trigger();
    QCOMPARE(hub->findChild<QLineEdit*>(QStringLiteral("hubSearch"))->text(), QStringLiteral("com.janus.mosaic"));
    const QString missing = hub->findChild<QLabel*>(QStringLiteral("hubDrawerBody"))->text();
    QVERIFY(missing.contains(QStringLiteral("未找到插件")));
    QVERIFY(!missing.contains(QStringLiteral("fixture load error")));
    QVERIFY(edit->undo());
    QCOMPARE(edit->currentImage(), image);
    QVERIFY(!window.isWindowModified());
}

void MainWindowChromeTest::windowControlsInRightCluster() {
#ifndef Q_OS_WIN
    QSKIP("自绘窗口控制仅在无边框平台(Windows)启用");
#endif
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Chrome4"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    QWidget* corner = window.menuBar()->cornerWidget(Qt::TopRightCorner);
    QVERIFY(corner);
    auto* wc = corner->findChild<QWidget*>(QStringLiteral("windowControls"));
    QVERIFY(wc);                                              // 右簇含自绘窗口控制
    QVERIFY(wc->findChild<QToolButton*>(QStringLiteral("winMinBtn")));
    QVERIFY(wc->findChild<QToolButton*>(QStringLiteral("winMaxBtn")));
    QVERIFY(wc->findChild<QToolButton*>(QStringLiteral("winCloseBtn")));
    QVERIFY(!corner->findChild<QToolButton*>(QStringLiteral("qbOpen")));
    QVERIFY(window.findChild<QToolBar*>(QStringLiteral("quickBar")));
}

void MainWindowChromeTest::maximizeButtonTogglesWindowState() {
#ifndef Q_OS_WIN
    QSKIP("自绘窗口控制仅在无边框平台(Windows)启用");
#endif
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Chrome5"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(900, 640);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* maxBtn = window.findChild<QToolButton*>(QStringLiteral("winMaxBtn"));
    QVERIFY(maxBtn);
    maxBtn->click();
    QTRY_VERIFY_WITH_TIMEOUT(window.isMaximized(), 3000);     // 最大化键 → 窗口最大化
    maxBtn->click();
    QTRY_VERIFY_WITH_TIMEOUT(!window.isMaximized(), 3000);    // 再点 → 还原
}

void MainWindowChromeTest::closeButtonClosesWindow() {
#ifndef Q_OS_WIN
    QSKIP("自绘窗口控制仅在无边框平台(Windows)启用");
#endif
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Chrome6"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(900, 640);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* closeBtn = window.findChild<QToolButton*>(QStringLiteral("winCloseBtn"));
    QVERIFY(closeBtn);
    closeBtn->click();
    QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), 3000);      // 关闭键 → 窗口关闭
}

void MainWindowChromeTest::pluginMenuHasCategoryGroups() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Chrome7"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);

    QMenu* plugins = findMenuByTitle(window.menuBar(), QStringLiteral("插件"));
    QVERIFY(plugins);
    // 固定分类子菜单在册(插件命令按功能归组,顶层不再平铺)。
    for (const char* name : {"pluginGroupAdjust", "pluginGroupDecorate",
                             "pluginGroupTransform", "pluginGroupTools"}) {
        QVERIFY2(plugins->findChild<QMenu*>(QLatin1String(name),
                                            Qt::FindDirectChildrenOnly),
                 name);
    }
}

void MainWindowChromeTest::pluginCommandLandsInCategoryGroup() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Chrome8"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);

    int fired = 0;
    plugin::Command cmd;
    cmd.id      = QStringLiteral("com.janus.filters.dialog");
    cmd.title   = QStringLiteral("滤镜库(&L)...");
    cmd.anchor  = QStringLiteral("main_menu/plugins");
    cmd.trigger = [&fired]() { ++fired; };
    QVERIFY(ctx.commands()->registerCommand(cmd));

    QMenu* plugins = findMenuByTitle(window.menuBar(), QStringLiteral("插件"));
    QVERIFY(plugins);
    auto* adjust = plugins->findChild<QMenu*>(QStringLiteral("pluginGroupAdjust"),
                                              Qt::FindDirectChildrenOnly);
    QVERIFY(adjust);
    // 挂载经 queued invokeMethod,QTRY 等到位,避免单轮 processEvents 偶发不够
    QTRY_VERIFY2_WITH_TIMEOUT(topLevelContains(adjust, cmd.title),
                              "滤镜命令应归入「调整增强」组", 3000);
    QVERIFY2(!topLevelContains(plugins, cmd.title), "顶层不应再平铺该命令");
    // 触发组内 action,回执到注册的 trigger,验证挂进来的正是本命令
    for (QAction* a : adjust->actions())
        if (a->text() == cmd.title) { a->trigger(); break; }
    QCOMPARE(fired, 1);
}

void MainWindowChromeTest::unknownPluginCommandStaysTopLevel() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Chrome9"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);

    plugin::Command cmd;
    cmd.id      = QStringLiteral("com.example.thirdparty.hello");
    cmd.title   = QStringLiteral("第三方示例...");
    cmd.anchor  = QStringLiteral("main_menu/plugins");
    cmd.trigger = []() {};
    QVERIFY(ctx.commands()->registerCommand(cmd));

    QMenu* plugins = findMenuByTitle(window.menuBar(), QStringLiteral("插件"));
    QVERIFY(plugins);
    QTRY_VERIFY2_WITH_TIMEOUT(topLevelContains(plugins, cmd.title),
                              "未在分类表中的插件命令保持顶层(新插件默认可见)", 3000);
}

void MainWindowChromeTest::unregisterRemovesMenuActionAndReregisterNoDup() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Chrome10"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);

    plugin::Command cmd;
    cmd.id      = QStringLiteral("com.janus.watermark.dialog");
    cmd.title   = QStringLiteral("添加水印(&W)...");
    cmd.anchor  = QStringLiteral("main_menu/plugins");
    cmd.trigger = []() {};

    QMenu* plugins = findMenuByTitle(window.menuBar(), QStringLiteral("插件"));
    QVERIFY(plugins);
    auto* decorate = plugins->findChild<QMenu*>(QStringLiteral("pluginGroupDecorate"),
                                                Qt::FindDirectChildrenOnly);
    QVERIFY(decorate);

    auto countInMenu = [decorate](const QString& title) {
        int n = 0;
        for (QAction* a : decorate->actions())
            if (a->text() == title) ++n;
        return n;
    };

    QVERIFY(ctx.commands()->registerCommand(cmd));
    QTRY_COMPARE_WITH_TIMEOUT(countInMenu(cmd.title), 1, 3000);

    // 注销(如插件运行时卸载)→ 菜单项移除,不残留死项
    QVERIFY(ctx.commands()->unregisterCommand(cmd.id));
    QTRY_COMPARE_WITH_TIMEOUT(countInMenu(cmd.title), 0, 3000);

    // 重注册同 id(插件重新启用)→ 恰好一条,不重复
    QVERIFY(ctx.commands()->registerCommand(cmd));
    QTRY_COMPARE_WITH_TIMEOUT(countInMenu(cmd.title), 1, 3000);
}

void MainWindowChromeTest::fullScreenTogglesFloatingBar() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Chrome11"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* fsBar = window.findChild<QWidget*>(QStringLiteral("fullScreenBar"));
    QVERIFY(fsBar);
    QVERIFY(!fsBar->isVisible());               // 非全屏隐藏

    auto* full = window.findChild<QToolButton*>(QStringLiteral("qbFull"));
    QVERIFY(full);
    full->click();                              // 进入全屏 → 悬浮条亮相
    QTRY_VERIFY_WITH_TIMEOUT(window.isFullScreen(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(fsBar->isVisible(), 3000);
    QVERIFY(!window.menuBar()->isVisible());    // chrome 让位沉浸

    // 离屏视觉核对:设 JANUS_SNAP_DIR 时把全屏帧存为 PNG(等淡入动画收尾)。
    if (const QByteArray snapDir = qgetenv("JANUS_SNAP_DIR"); !snapDir.isEmpty()) {
        QTest::qWait(300);
        window.grab().save(QString::fromLocal8Bit(snapDir)
                           + QStringLiteral("/fsbar_offscreen.png"));
    }

    auto* exit = fsBar->findChild<QToolButton*>(QStringLiteral("fsExit"));
    QVERIFY(exit);
    exit->click();                              // 悬浮条退出键 → 还原
    QTRY_VERIFY_WITH_TIMEOUT(!window.isFullScreen(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!fsBar->isVisible(), 3000);
    QVERIFY(window.menuBar()->isVisible());
}

void MainWindowChromeTest::floatToolbarFollowsDocAndFullscreen() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString img = tmp.filePath(QStringLiteral("ft.png"));
    {
        QImage px(64, 48, QImage::Format_RGB32);
        px.fill(QColor(90, 140, 200));
        QVERIFY(px.save(img, "PNG"));
    }

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Chrome12"));
    // 该用例结尾会把开关写成 false 持久化;开头显式复位,避免跨次自污染。
    cfg.set(QStringLiteral("ui/floatToolbar/visible"), true);
    cfg.set(QStringLiteral("ui/floatToolbar/relX"), -1.0);
    cfg.set(QStringLiteral("ui/floatToolbar/relY"), -1.0);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* bar = window.findChild<QWidget*>(QStringLiteral("floatToolbar"));
    QVERIFY(bar);
    QVERIFY2(!bar->isVisible(), "无图时悬浮工具栏应隐藏(画布让给状态页)");

    window.openImage(img);                       // 开图 → 亮相,默认贴左缘
    QTRY_VERIFY_WITH_TIMEOUT(bar->isVisible(), 3000);
    QVERIFY2(bar->x() < window.width() / 4, "默认位应贴画布左缘");

    // 离屏视觉核对:设 JANUS_SNAP_DIR 时存窗口态浮条帧。
    if (const QByteArray snapDir = qgetenv("JANUS_SNAP_DIR"); !snapDir.isEmpty()) {
        QTest::qWait(200);
        window.grab().save(QString::fromLocal8Bit(snapDir)
                           + QStringLiteral("/floattoolbar_offscreen.png"));
    }

    auto* full = window.findChild<QToolButton*>(QStringLiteral("qbFull"));
    QVERIFY(full);
    full->click();                               // 进全屏 → 与 fs-bar 互斥
    QTRY_VERIFY_WITH_TIMEOUT(window.isFullScreen(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!bar->isVisible(), 3000);
    full->click();                               // 退出 → 恢复
    QTRY_VERIFY_WITH_TIMEOUT(!window.isFullScreen(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(bar->isVisible(), 3000);

    // 视图菜单开关:取消勾选 → 隐藏并持久化。
    QMenu* view = findMenuByTitle(window.menuBar(), QStringLiteral("视图"));
    QVERIFY(view);
    QAction* toggle = nullptr;
    for (QAction* a : view->actions())
        if (a->text().contains(QStringLiteral("悬浮工具栏"))) { toggle = a; break; }
    QVERIFY(toggle);
    QVERIFY(toggle->isCheckable() && toggle->isChecked());
    toggle->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(!bar->isVisible(), 3000);
    QCOMPARE(cfg.get(QStringLiteral("ui/floatToolbar/visible"), true).toBool(), false);
}

void MainWindowChromeTest::helpMenuHasSetDefaultViewerAction() {
    // F34 片4:帮助菜单常驻「设为默认看图器…」入口(打开设置→文件关联)。
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("ChromeAssoc"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    QMenu* help = findMenuByTitle(window.menuBar(), QStringLiteral("帮助"));
    QVERIFY(help);
    QVERIFY(topLevelContains(help, QStringLiteral("设为默认看图器…")));
    QVERIFY(window.findChild<QAction*>(QStringLiteral("actSetDefaultViewer")));
}

void MainWindowChromeTest::assocOnboardingHintGatesByConfig() {
    // F34 片4(复核修正 M1):一次性标记 firstRunProbeDone 只在探测实际
    // 执行且提示渠道(状态栏)可见后才消耗——2s 内关窗/窗未显示/中途
    // 「不再提示」都不得吞掉引导机会。
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("ChromeAssoc2"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    cfg.remove(QStringLiteral("ui/assoc/onboardDismissed"));
    cfg.remove(QStringLiteral("ui/assoc/firstRunProbeDone"));
    const auto probed = [&cfg]() {
        return cfg.get(QStringLiteral("ui/assoc/firstRunProbeDone"), false)
            .toBool();
    };
    // ① 调度即返回不消耗;2s 内关窗 → 定时器随窗销毁取消,机会保留。
    {
        ui::MainWindow w(&ctx);
        w.scheduleAssocOnboardingHint();
        QVERIFY(!probed());
    }
    QTest::qWait(2600);   // 窗已销毁:被取消的定时器不得偷跑
    QVERIFY(!probed());
    // ② 窗在但未显示(状态栏不可见)→ 回调放弃且不消耗,下次再试。
    {
        ui::MainWindow w(&ctx);
        w.scheduleAssocOnboardingHint();
        QTest::qWait(2600);
        QVERIFY(!probed());
    }
    // ③ 调度后、探测前置「不再提示」(设置窗横幅路径)→ 回调复查,
    //    静默退出且不消耗标记。
    {
        ui::MainWindow w(&ctx);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.scheduleAssocOnboardingHint();
        cfg.set(QStringLiteral("ui/assoc/onboardDismissed"), true);
        QTest::qWait(2600);
        QVERIFY(!probed());
    }
    // ④ dismissed 在调度时即拦(不排定时器)。
    {
        ui::MainWindow w(&ctx);
        w.scheduleAssocOnboardingHint();
        QVERIFY(!probed());
    }
    cfg.remove(QStringLiteral("ui/assoc/onboardDismissed"));
    // ⑤ 两个同周期定时器的先后顺序不固定;无论哪窗先探测,共享的一次性
    //    标记都应阻止另一个窗口重复提示。已是默认看图器时两窗都静默。
    {
        ui::MainWindow w1(&ctx);
        ui::MainWindow w2(&ctx);
        w1.show();
        w2.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w1));
        QVERIFY(QTest::qWaitForWindowExposed(&w2));
        QSignalSpy firstMessages(w1.statusBar(), &QStatusBar::messageChanged);
        QSignalSpy secondMessages(w2.statusBar(), &QStatusBar::messageChanged);
        w1.scheduleAssocOnboardingHint();
        w2.scheduleAssocOnboardingHint();
        QTRY_VERIFY_WITH_TIMEOUT(probed(), 8000);
        QTest::qWait(400);   // 让另一个同周期回调也处理完。
        const auto hintCount = [](const QSignalSpy& messages) {
            int count = 0;
            for (const auto& arguments : messages)
                if (arguments.first().toString().contains(QStringLiteral("设为默认看图器")))
                    ++count;
            return count;
        };
        QVERIFY2(hintCount(firstMessages) + hintCount(secondMessages) <= 1,
                 "Concurrent windows displayed duplicate association hints");
    }
    cfg.remove(QStringLiteral("ui/assoc/onboardDismissed"));
    cfg.remove(QStringLiteral("ui/assoc/firstRunProbeDone"));
}

#if defined(Q_OS_LINUX) && !defined(JANUS_PLATFORM_HARMONY)
void MainWindowChromeTest::linuxCsdBorderResizeReachesThumbViewportAndStateScrollBar() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("ChromeLinuxCsdEdge"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(640, 260);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QCoreApplication::processEvents();

    auto* thumbDock = window.findChild<QWidget*>(QStringLiteral("thumbnailDock"));
    QVERIFY(thumbDock);
    auto* thumbView = thumbDock->findChild<QListView*>();
    QVERIFY(thumbView && thumbView->viewport() && thumbView->viewport()->isVisible());

    QWidget* thumbVp = thumbView->viewport();
    const QPoint leftBorderInVp = thumbVp->mapFrom(&window, QPoint(2, thumbVp->mapTo(&window, QPoint(0, 10)).y()));
    QVERIFY(thumbVp->rect().contains(leftBorderInVp));

    QMouseEvent hoverMove(QEvent::MouseMove, QPointF(leftBorderInVp),
                          QPointF(thumbVp->mapToGlobal(leftBorderInVp)),
                          Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(thumbVp, &hoverMove);
    QCOMPARE(window.cursor().shape(), Qt::SizeHorCursor);

    QObject* windowAsObj = &window;
    QMouseEvent pressBorder(QEvent::MouseButtonPress, QPointF(leftBorderInVp),
                            QPointF(thumbVp->mapToGlobal(leftBorderInVp)),
                            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QVERIFY(windowAsObj->eventFilter(thumbVp, &pressBorder));

    const QPoint innerInVp = thumbVp->mapFrom(&window, QPoint(24, thumbVp->mapTo(&window, QPoint(0, 10)).y()));
    QMouseEvent moveInner(QEvent::MouseMove, QPointF(innerInVp),
                          QPointF(thumbVp->mapToGlobal(innerInVp)),
                          Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(thumbVp, &moveInner);
    QCOMPARE(window.cursor().shape(), Qt::ArrowCursor);
    QMouseEvent pressInner(QEvent::MouseButtonPress, QPointF(innerInVp),
                           QPointF(thumbVp->mapToGlobal(innerInVp)),
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QVERIFY(!windowAsObj->eventFilter(thumbVp, &pressInner));

    QScrollBar* visibleStateSb = nullptr;
    for (QScrollArea* sa : window.findChildren<QScrollArea*>(QStringLiteral("stateScroll"))) {
        if (sa->isVisible() && sa->verticalScrollBar() && sa->verticalScrollBar()->isVisible()) {
            visibleStateSb = sa->verticalScrollBar();
            break;
        }
    }
    QVERIFY2(visibleStateSb, "Expected #stateScroll verticalScrollBar to be visible at height 260");
    visibleStateSb->setValue(0);
    const QPoint sbGlobal = visibleStateSb->mapTo(&window, QPoint(0, visibleStateSb->height() / 2));
    const QPoint sbRightBorder = visibleStateSb->mapFrom(&window, QPoint(window.width() - 2, sbGlobal.y()));
    QVERIFY(visibleStateSb->rect().contains(sbRightBorder));

    QMouseEvent sbMove(QEvent::MouseMove, QPointF(sbRightBorder),
                       QPointF(visibleStateSb->mapToGlobal(sbRightBorder)),
                       Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(visibleStateSb, &sbMove);
    QCOMPARE(window.cursor().shape(), Qt::SizeHorCursor);

    QTest::mousePress(visibleStateSb, Qt::LeftButton, Qt::NoModifier, sbRightBorder);
    QVERIFY(!visibleStateSb->isSliderDown());
    QCOMPARE(visibleStateSb->value(), 0);
    QMouseEvent sbPress(QEvent::MouseButtonPress, QPointF(sbRightBorder),
                        QPointF(visibleStateSb->mapToGlobal(sbRightBorder)),
                        Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QVERIFY(windowAsObj->eventFilter(visibleStateSb, &sbPress));
}
#endif

void MainWindowChromeTest::lazyOverlaysAndBatchedCommandFlushPreserveOrderAndToastPriority() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("ChromeLazyP1"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);

    // Primary mode toast stays pre-wired (hidden) for existing findChild("canvasToast")
    // consumers, while secondary toasts, low-frequency overlays, and single-tab strip stay lazy.
    auto* modeToast = window.findChild<QWidget*>(QStringLiteral("canvasToast"));
    QVERIFY(modeToast && !modeToast->isVisible());
    QVERIFY(!modeToast->property("editToast").toBool());
    QVERIFY(!modeToast->property("captureToast").toBool());
    QCOMPARE(window.findChildren<QWidget*>(QStringLiteral("canvasToast")).size(), 1);
    QVERIFY(!window.findChild<QWidget*>(QStringLiteral("hudLabel")));
    QVERIFY(!window.findChild<QWidget*>(QStringLiteral("taskCard")));
    QVERIFY(!window.findChild<QWidget*>(QStringLiteral("canvasBanner")));
    QVERIFY(!window.findChild<QWidget*>(QStringLiteral("playbackBar")));
    QVERIFY(!window.findChild<QWidget*>(QStringLiteral("pagePill")));
    QVERIFY(!window.findChild<QWidget*>(QStringLiteral("bookInfoCard")));
    QVERIFY(!window.findChild<QWidget*>(QStringLiteral("longImageModes")));
    QVERIFY(!window.findChild<QWidget*>(QStringLiteral("viewerTabToolbar")));

    // Negative path: clearing edit feedback when never shown must not construct secondary toast.
    window.showEditFeedback(QStringLiteral("clear"), QString(), QString(), QString());
    QCOMPARE(window.findChildren<QWidget*>(QStringLiteral("canvasToast")).size(), 1);

    // Positive path: triggering edit feedback constructs editToast after m_modeToast
    // so findChild("canvasToast") still resolves to m_modeToast first.
    window.showEditFeedback(QStringLiteral("done"), QStringLiteral("裁剪"), QString(), QString());
    auto* firstToast = window.findChild<QWidget*>(QStringLiteral("canvasToast"));
    QCOMPARE(firstToast, modeToast);
    QCOMPARE(window.findChildren<QWidget*>(QStringLiteral("canvasToast")).size(), 2);

    // Silent tray startup followed by leaveResidencyAndShow() applies deferred frameless chrome cleanly.
    window.setStartupIntent(ui::MainWindow::StartupIntent::TrayStart);
    window.setTrayAvailabilityProbe([] { return true; });
    window.startInTrayResidency();
    QVERIFY(!window.isVisible());
    window.leaveResidencyAndShow();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(window.isVisible());

    // Same-turn register -> unregister -> re-register batching must coalesce cleanly in FIFO order.
    int triggered = 0;
    plugin::Command cmd;
    cmd.id = QStringLiteral("com.janus.watermark.dialog");
    cmd.title = QStringLiteral("批量注册水印(&W)...");
    cmd.anchor = QStringLiteral("main_menu/plugins");
    cmd.trigger = [&triggered]() { ++triggered; };

    QVERIFY(ctx.commands()->registerCommand(cmd));
    QVERIFY(ctx.commands()->unregisterCommand(cmd.id));
    QVERIFY(ctx.commands()->registerCommand(cmd));
    QCoreApplication::processEvents();

    QMenu* plugins = findMenuByTitle(window.menuBar(), QStringLiteral("插件"));
    QVERIFY(plugins);
    auto* decorate = plugins->findChild<QMenu*>(QStringLiteral("pluginGroupDecorate"),
                                                Qt::FindDirectChildrenOnly);
    QVERIFY(decorate);
    QAction* found = nullptr;
    int matches = 0;
    for (QAction* a : decorate->actions()) {
        if (a->text() == cmd.title) {
            found = a;
            ++matches;
        }
    }
    QCOMPARE(matches, 1);
    QVERIFY(found);
    found->trigger();
    QCOMPARE(triggered, 1);
}

void MainWindowChromeTest::lazyPluginPreservesCustomAndUnboundShortcutsAcrossMaterialization() {
    const QString pluginsDir =
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("plugins"));
    if (!QFileInfo::exists(QDir(pluginsDir).filePath(QStringLiteral("com.janus.magnifier/plugin.json"))))
        QSKIP("Bundled plugins directory not deployed alongside test binary");

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("ChromeLazyKeybindingOverride"));
    cfg.remove(QStringLiteral("keybindings/overrides/com.janus.magnifier.toggle"));
    cfg.remove(QStringLiteral("keybindings/overrides/com.janus.collage.create"));
    cfg.sync();

    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);

    core::ScopedContextFactory scopedFactory;
    plugin::PluginManager pluginMgr(&ctx, &cfg);
    pluginMgr.setScopedContextFactory(&scopedFactory);
    pluginMgr.scan(pluginsDir);
    for (const plugin::PluginEntry& e : pluginMgr.entries()) {
        const bool keep = (e.metadata.id == QStringLiteral("com.janus.magnifier")
                           || e.metadata.id == QStringLiteral("com.janus.collage"));
        pluginMgr.setPluginEnabled(e.metadata.id, keep);
    }
    QCOMPARE(pluginMgr.loadAll(), 2);
    QVERIFY(!pluginMgr.isPluginMaterialized(QStringLiteral("com.janus.magnifier")));
    QVERIFY(!pluginMgr.isPluginMaterialized(QStringLiteral("com.janus.collage")));
    QCoreApplication::processEvents();

    auto findPluginAction = [&window](const QKeySequence& expectedSeq) -> QAction* {
        for (QAction* act : window.actions()) {
            if (act && act->shortcut() == expectedSeq) return act;
        }
        return nullptr;
    };

    QAction* magAct = findPluginAction(QKeySequence::fromString(QStringLiteral("M")));
    QAction* colAct = findPluginAction(QKeySequence::fromString(QStringLiteral("Ctrl+Alt+J")));
    QVERIFY(magAct != nullptr);
    QVERIFY(colAct != nullptr);

    // 1. Rebind com.janus.magnifier.toggle to Ctrl+Shift+M BEFORE the lazy plugin is materialized.
    cfg.set(QStringLiteral("keybindings/overrides/com.janus.magnifier.toggle"),
            QStringLiteral("Ctrl+Shift+M"));
    ctx.eventBus()->publish(
        QStringLiteral("keybindings.changed"),
        {{QStringLiteral("id"), QStringLiteral("com.janus.magnifier.toggle")},
         {QStringLiteral("shortcut"), QStringLiteral("Ctrl+Shift+M")}});
    QCoreApplication::processEvents();
    QCOMPARE(magAct->shortcut(), QKeySequence::fromString(QStringLiteral("Ctrl+Shift+M")));
    QVERIFY(!pluginMgr.isPluginMaterialized(QStringLiteral("com.janus.magnifier")));

    // 2. Explicitly unbind com.janus.collage.create ("") BEFORE materialization.
    cfg.set(QStringLiteral("keybindings/overrides/com.janus.collage.create"), QString());
    ctx.eventBus()->publish(
        QStringLiteral("keybindings.changed"),
        {{QStringLiteral("id"), QStringLiteral("com.janus.collage.create")},
         {QStringLiteral("shortcut"), QString()}});
    QCoreApplication::processEvents();
    QVERIFY(colAct->shortcut().isEmpty());

    // 3. Triggering magAct materializes com.janus.magnifier, reuses QAction* in-place,
    //    and preserves Ctrl+Shift+M instead of resetting to C++ default "M".
    magAct->trigger();
    QVERIFY(pluginMgr.isPluginMaterialized(QStringLiteral("com.janus.magnifier")));
    QCoreApplication::processEvents();
    QVERIFY(window.actions().contains(magAct));
    QCOMPARE(magAct->shortcut(), QKeySequence::fromString(QStringLiteral("Ctrl+Shift+M")));

    // 4. Unload + reload in the same session keeps persisted overrides & unbound state,
    //    resets cleanly when overrides are removed, and handles Command Palette queries
    //    concurrently before lazy materialization.
    pluginMgr.unloadAll();
    QCoreApplication::processEvents();
    QCOMPARE(pluginMgr.loadAll(), 2);
    QVERIFY(!pluginMgr.isPluginMaterialized(QStringLiteral("com.janus.magnifier")));
    QVERIFY(!pluginMgr.isPluginMaterialized(QStringLiteral("com.janus.collage")));
    QCoreApplication::processEvents();
    QVERIFY(findPluginAction(QKeySequence::fromString(QStringLiteral("Ctrl+Shift+M"))) != nullptr);
    for (QAction* act : window.actions()) {
        if (act && act->text().contains(QStringLiteral("拼接")))
            QVERIFY(act->shortcut().isEmpty());
    }

    // Remove persisted override for magnifier and reload -> resets back to default "M".
    cfg.remove(QStringLiteral("keybindings/overrides/com.janus.magnifier.toggle"));
    QCOMPARE(pluginMgr.loadAll(), 2);
    QCoreApplication::processEvents();
    QAction* magReloaded = findPluginAction(QKeySequence::fromString(QStringLiteral("M")));
    QVERIFY(magReloaded != nullptr);

    QVERIFY(QMetaObject::invokeMethod(&window, "showCommandPalette", Qt::DirectConnection,
                                      Q_ARG(QString, QStringLiteral("放大镜"))));
    if (auto* pal = window.findChild<QWidget*>(QStringLiteral("commandPalette")))
        pal->hide();
    QVERIFY(!pluginMgr.isPluginMaterialized(QStringLiteral("com.janus.magnifier")));
    magReloaded->trigger();
    QVERIFY(pluginMgr.isPluginMaterialized(QStringLiteral("com.janus.magnifier")));
    QCoreApplication::processEvents();
    QCOMPARE(magReloaded->shortcut(), QKeySequence::fromString(QStringLiteral("M")));

    pluginMgr.unloadAll();
    QCoreApplication::processEvents();
}

void MainWindowChromeTest::wheelZoomLeadingEdgeAndBurstCoalesceStatusAndHud() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QImage img(240, 180, QImage::Format_RGB32);
    img.fill(QColor(40, 110, 190));
    const QString path = QDir(tmp.path()).absoluteFilePath(QStringLiteral("zoom.png"));
    QVERIFY(img.save(path, "PNG"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("ChromeWheelBurst"));
    cfg.remove(QStringLiteral("ui/general/wheelNavigates"));
    cfg.sync();

    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(900, 650);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QVERIFY(ctx.navigator()->setCurrent(path));
    QVERIFY(ctx.document()->open(path));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    auto* sbZoom = window.statusBar()->findChild<QLabel*>(QStringLiteral("sbZoom"));
    QVERIFY(sbZoom != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(sbZoom->text().endsWith(QLatin1Char('%')), 5000);

    const auto parsePct = [](const QString& s) -> int {
        static const QRegularExpression re(QStringLiteral("(\\d+)%"));
        const auto m = re.match(s);
        return m.hasMatch() ? m.captured(1).toInt() : -1;
    };
    const auto statusTailPct = [&]() -> int {
        static const QRegularExpression tailRe(QStringLiteral("(\\d+)%\\s*$"));
        const auto m = tailRe.match(window.statusBar()->currentMessage());
        return m.hasMatch() ? m.captured(1).toInt() : -1;
    };

    const int initialPct = parsePct(sbZoom->text());
    QVERIFY(initialPct > 0);
    QCOMPARE(statusTailPct(), initialPct);

    // Enable HUD via its public checkable QAction (Ctrl+H / Ctrl+I -> toggled -> onHudToggled).
    QAction* hudAct = nullptr;
    for (QAction* a : window.actions()) {
        if (a && a->isCheckable()
            && (a->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_H)
                || a->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_I))) {
            hudAct = a;
            break;
        }
    }
    QVERIFY(hudAct != nullptr);
    hudAct->setChecked(true);
    auto* hud = window.findChild<QLabel*>(QStringLiteral("hudLabel"));
    QVERIFY(hud != nullptr);
    QVERIFY(hud->isVisible());
    QVERIFY(hud->text().contains(QStringLiteral("%1%").arg(initialPct)));

    auto* view = qobject_cast<QAbstractScrollArea*>(window.centralWidget());
    QVERIFY(view != nullptr);
    QWidget* vp = view->viewport();
    const auto sendNotch = [&](int dy) {
        const QPointF pos = QRectF(vp->rect()).center();
        QWheelEvent we(pos, vp->mapToGlobal(pos.toPoint()), QPoint(),
                       QPoint(0, dy), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(vp, &we);
    };

    // Wait >16ms after open so the leading-edge throttle window is fresh.
    QTest::qWait(25);

    // 1. Leading wheel notch updates statusBar message, sbZoom, AND hudLabel synchronously (0 ms lag).
    sendNotch(+120);
    const int afterLeadingPct = parsePct(sbZoom->text());
    QVERIFY2(afterLeadingPct > initialPct,
             "Leading zoom event must update statusbar zoom readout synchronously without timer lag");
    QCOMPARE(statusTailPct(), afterLeadingPct);
    QVERIFY(hud->text().contains(QStringLiteral("%1%").arg(afterLeadingPct)));

    // 2. Rapid burst of 5 additional wheel notches within the same <16ms window coalesces into
    //    the trailing timer rather than rebuilding statusbar/HUD on every intermediate notch,
    //    then converges cleanly to the final zoom percentage once the 16ms timer fires.
    for (int i = 0; i < 5; ++i)
        sendNotch(+120);
    QTRY_VERIFY_WITH_TIMEOUT(parsePct(sbZoom->text()) > afterLeadingPct, 1000);
    const int settledPct = parsePct(sbZoom->text());
    QCOMPARE(statusTailPct(), settledPct);
    QTRY_VERIFY_WITH_TIMEOUT(hud->text().contains(QStringLiteral("%1%").arg(settledPct)), 1000);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowChrome, MainWindowChromeTest)
#include "MainWindowChromeTest.moc"
