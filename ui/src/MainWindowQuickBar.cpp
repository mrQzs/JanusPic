#include <QCoreApplication>
#include "MainWindowImpl.h"
#include "WindowTitleDrag.h"
#include "janus/uikit/IHostUiService.h"
#include "janus/uikit/ICanvasViewportService.h"
#include "janus/ui/WindowGeometryPolicy.h"
#include "WallpaperSetter.h"
#include "UrlImageFetcher.h"
#include "ProgressDialog.h"
#include "UrlOpenDialog.h"
#include "AnimationProbe.h"
#include "ImageView.h"
#include "DailyToolbarLayoutDialog.h"
#include "PixelResidencyController.h"
#include "MagnifierPanel.h"
#include "JanusStatusBar.h"
#include "SegmentedControl.h"
#include "ThumbSizeSelector.h"
#include "BrandBadge.h"
#include "DockToggleHandle.h"
#include "NavEdgeArrow.h"
#include "janus/uikit/IconRepository.h"
#include "janus/ui/ClipboardFileCache.h"
#include "janus/ui/WindowsOpenWithController.h"
#include "janus/ui/WindowsFileExplorerController.h"
#include "janus/ui/WindowsLockScreenController.h"
#include "janus/ui/WindowsShareController.h"
#include "AboutDialog.h"
#include "ConfirmDialog.h"
#include "CullStore.h"
#include "FileOpDialogs.h"
#include "FindBar.h"
#include "CanvasToast.h"
#include "TaskCard.h"
#include "CanvasBanner.h"
#include "PagePill.h"
#include "BookInfoCard.h"
#include "janus/core/Precision.h"   // B3-04:16 位取色
#include "janus/core/ArchiveBrowseSession.h"
#include <QCollator>
#include "TitleBarHitTest.h"
#include "MenuBarMenu.h"
#include "RatingStars.h"
#include "MetalBar.h"
#include "WindowControls.h"
#include <QAbstractButton>
#include <QEvent>
#include <algorithm>
#include <functional>   // std::function（qbar 动作回调）
#include <utility>      // std::exchange（T9.2 pending 动作排水）
#include "janus/ui/UiShellRegistry.h"
#include "UiShellBackend.h"


#include "InfoManagerDialog.h"
#include "ThumbnailModel.h"
#include "SettingsDialog.h"
#include "TrayLifecycleCoordinator.h"   // F14 片6:驻留/退出纯决策
#include "janus/base/Logger.h"          // F35 片5:派发丢弃/守卫留痕
#include "GestureActions.h"             // F35 片5:动作目录(HUD 名/派发)
#include "GestureMap.h"                 // F35 片5:映射持久层
#include "GestureRecognizer.h"          // F35 片5:灵敏度档→阈值
#include "FileAssociation.h"   // F34 片4:首运行默认查看器引导(探测+判定)
#include "AnimPlaybackController.h"   // F18 HUD 片2:HUD 动画字段行数据源
#include "PlaybackBar.h"              // F18 片3:动图底部控制条
#include "janus/ui/GpuProbe.h"   // 片8:GPU 能力探测门禁
#include <QOpenGLWidget>         // 片8:GPU 画布视口
#include "CommandPalette.h"
#include "FloatToolbar.h"
#include "FullScreenBar.h"
#include "EditHistory.h"
#include "EditHistoryPanel.h"
#include "janus/core/EditRecord.h"
#include "DiagnosticsDialog.h"
#include "RawDevelopDialog.h"
#include "janus/core/RawDevelop.h"
#include "CompareBar.h"
#include "StateView.h"
#include "SlideshowWindow.h"
#include "CompareWindow.h"
#include "DuplicateCleanerWindow.h"
#include "MetadataPrivacyDialog.h"
#include "ViewerTabBar.h"
#include "ViewerTabModel.h"
#include "janus/core/MetadataPrivacy.h"
#include "PluginHubWindow.h"
#include "DualPageWindow.h"
#include "PrintPreviewDialog.h"
#include "PrintOptionsStore.h"
#include "UpdateChecker.h"
#include "UpdateInstaller.h"
#include "UpdateDialog.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/IDocumentChangeUiService.h"
#include "janus/uikit/IThumbnailStripUiService.h"
#include "janus/core/ApngDecoder.h"   // F18 片3c:APNG 异步组帧
#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/FrameCache.h"   // 16d:kFrameBudgetBytesPerMegapixel
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDocumentPixelStorage.h"
#include "janus/core/IImageSource.h"
#include "janus/core/IImagePyramid.h"
#include "janus/core/ImageExportSafety.h"
#include "janus/core/QuickSaver.h"
#include "janus/core/SafeSaver.h"
#include "janus/core/RecentFiles.h"
#include "janus/base/ConfigStore.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IFavoritesService.h"   // D9:放映窗收藏服务注入
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/ThemeService.h"   // 字号缩放:驱动全局 QSS 重生成
#include <QAction>
#include <QActionGroup>
#include <QClipboard>
#include <QColor>
#include <QCloseEvent>
#include <QDir>
#include <QDialog>
#include <QDialogButtonBox>
#include <QCursor>
#include <QDockWidget>
#include <QFrame>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QImage>
#include <QImageReader>
#include <QInputDialog>
#include <QKeyEvent>
#include <QShortcut>
#include <QKeySequence>
#include <QColorSpace>
#include <QLocale>
#include <QRegularExpression>
#include <QLabel>
#include <QDesktopServices>
#include <QSet>
#include <QStyle>
#include <QFutureWatcher>
#include <QThread>
#include <QtConcurrent/QtConcurrentRun>
#include <QLineEdit>
#include <QTextEdit>        // 片F3a:抢键守卫覆盖多行文本控件
#include <QPlainTextEdit>
#include <QComboBox>
#include <QSlider>
#include <QWindow>
#include <QStyleOptionMenuItem>
#include <QSysInfo>
#include <QScreen>       // 片F4:壁纸降采样按屏幕物理像素
#include <QScrollBar>
#include <QMovie>
#include <QListView>
#include <QListWidget>
#include <QHBoxLayout>
#include <QToolBar>
#include <QToolButton>
#include <QPainter>
#include <QTransform>
#include <QProcess>
#include <QApplication>
#include <QStyleHints>
#include <QSizePolicy>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cmath>
#include <QShowEvent>
#include <QMoveEvent>
#include <QMimeData>
#include <QDateTime>   // 片F3:粘贴落盘文件名时间戳
#include <QUrl>
#include <QPointer>
#include <QtMath>
#include <QSignalBlocker>
#include <QScopedValueRollback>
#include <QScopeGuard>
#include <QEventLoop>
#include <optional>
#include <QWidgetAction>
#include <span>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStringList>
#include <QTimer>
#include <QToolTip>
#include <QVariantMap>


namespace janus::ui {
using namespace janus::uikit;
using namespace janus::ui::mw_detail;

namespace {
std::vector<ModeTool> allModeTools(UsageMode mode) {
    std::vector<ModeTool> tools = modeTools(mode);
    for (ModeTool& extra : modeExtraTools(mode)) tools.push_back(std::move(extra));
    return tools;
}

ToolbarCatalog modeToolbarCatalog(UsageMode mode) {
    ToolbarCatalog catalog;
    for (const ModeTool& tool : modeTools(mode)) catalog.known.append(QLatin1String(tool.id));
    for (const ModeTool& tool : modeExtraTools(mode)) {
        catalog.known.append(QLatin1String(tool.id));
        catalog.defaultHidden.append(QLatin1String(tool.id));
    }
    return catalog;
}

QString modeToolbarKey(UsageMode mode) {
    return QStringLiteral("ui/modeToolbarLayout/") + QLatin1String(usageModeInfo(mode).configId);
}

class CustomModeNameDialog final : public BrandDialog {
public:
    CustomModeNameDialog(const QString& title, const QString& initialText,
                         const QString& confirmText, janus::plugin::ThemeMode theme,
                         QWidget* parent)
        : BrandDialog({title, {}, {}, {}, Tone::Accent, 420, QStringLiteral("customModeName")},
                      theme, parent) {
        setObjectName(QStringLiteral("customModeNameDialog"));
        m_edit = new QLineEdit(initialText, this);
        m_edit->setObjectName(QStringLiteral("customModeNameEdit"));
        m_edit->setMaxLength(CustomUsageModeStore::kMaxNameLength);
        m_edit->setAccessibleName(qtTrId("模式名称"));
        m_edit->selectAll();
        content()->addWidget(m_edit);
        addButtonStretch();
        auto* cancel = addButton(qtTrId("取消"), ButtonKind::Secondary,
                                 QStringLiteral("customModeNameCancel"));
        auto* ok = addButton(confirmText, ButtonKind::Primary,
                             QStringLiteral("customModeNameConfirm"));
        setPreferredButton(ok);
        const auto syncOk = [this, ok] {
            ok->setEnabled(!CustomUsageModeStore::sanitizeName(m_edit->text()).isEmpty());
        };
        connect(m_edit, &QLineEdit::textChanged, this, syncOk);
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        connect(ok, &QPushButton::clicked, this, &QDialog::accept);
        syncOk();
    }

    [[nodiscard]] QString modeName() const {
        return CustomUsageModeStore::sanitizeName(m_edit->text());
    }

private:
    QLineEdit* m_edit = nullptr;
};

// 工具组按钮(设计稿 B2-07):单击 = 主按钮(组内最下方的可用工具);按住、右键或
// Alt+↓ 展开组内其他工具。右下角的小三角(QSS ::menu-indicator)标出这是一组。
void setupToolGroupButton(QToolButton* button, QMenu* menu) {
    button->setMenu(menu);
    button->setPopupMode(QToolButton::DelayedPopup);
    button->setProperty("janusQuickBtn", true);
    button->setProperty("janusToolGroup", true);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setAutoRaise(true);
    auto* expand = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_Down), button);
    expand->setContext(Qt::WidgetShortcut);
    QObject::connect(expand, &QShortcut::activated, button, &QToolButton::showMenu);
    button->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(button, &QWidget::customContextMenuRequested, button,
                     &QToolButton::showMenu);
}

struct QuickBarCoreItem {
    const char* key;
    const char* name;
    const char* icon;
    bool text;
};

constexpr QuickBarCoreItem kQuickBarCoreItems[] = {
    {"open", "qbOpen", "open", true}, {"browse", "qbBrowse", "folder", true},
    {"prev", "qbPrev", "prev", false}, {"next", "qbNext", "next", false},
    {"fit", "qbFit", "fit", false}, {"actual", "qbActual", "actual", false},
    {"zoomOut", "qbZoomOut", "zoom-out", false}, {"zoomIn", "qbZoomIn", "zoom-in", false},
    {"properties", "qbProperties", "info", true},
    {"fullscreen", "qbFull", "fullscreen", false},
    {"rotateLeft", "qbRotateLeft", "rotate-ccw", false},
    {"rotateRight", "qbRotateRight", "rotate-cw", false},
    {"slideshow", "qbSlideshow", "play", true},
    {"compare", "qbCompare", "compare", true},
    {"screenshotLibrary", "qbScreenshotLib", "collection", true},
    {"find", "qbFind", "search", false},
    {"history", "qbHistory", "clock", false},
    {"saveCopy", "qbSaveCopy", "save", true},
    {"copyImage", "qbCopyImage", "copy", false},
    {"paste", "qbPaste", "paste", true},
    {"print", "qbPrint", "print", false},
    {"undo", "qbUndo", "undo", false},
    {"redo", "qbRedo", "redo", false},
    {"beforeAfter", "qbBeforeAfter", "compare", true},
};

QToolButton* attachQuickBarMenuButton(QToolBar* bar, const QString& name,
                                      const QString& title, QMenu* menu) {
    menu->setTitle(title);
    auto* action = menu->menuAction();
    bar->addAction(action);
    auto* button = qobject_cast<QToolButton*>(bar->widgetForAction(action));
    // setMenu re-adds its action; remove first so Qt's ActionRemoved event
    // cannot clear the menu while it is being installed.
    button->removeAction(action);
    button->setMenu(menu);
    button->setDefaultAction(action);
    button->setObjectName(name);
    button->setText(title);
    button->setAccessibleName(title);
    button->setToolTip(title);
    button->setAutoRaise(true);
    button->setPopupMode(QToolButton::InstantPopup);
    return button;
}

void addQuickBarActionButton(QToolBar* bar, const QHash<QString, QAction*>& dailyActions,
                             QHash<QToolButton*, QString>& quickBtnIcons,
                             const char* key, const char* name, const char* iconId,
                             bool text = false) {
    QAction* action = dailyActions.value(QLatin1String(key));
    bar->addAction(action);
    auto* button = qobject_cast<QToolButton*>(bar->widgetForAction(action));
    button->setObjectName(QLatin1String(name));
    button->setAccessibleName(cleanCommandTitle(action->text()));
    button->setToolButtonStyle(text ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
    button->setProperty("janusQuickBtn", true);
    quickBtnIcons.insert(button, QLatin1String(iconId));
}
}  // namespace


// ---- P04 文件名搜索栏 ----
QToolBar* MainWindow::Impl::createQuickBarShell() {
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
        m_dailyToolbarLayout = DailyToolbarLayoutModel::fromVariant(
            cfg->get(QStringLiteral("ui/dailyToolbarLayout")).toMap());
    else
        m_dailyToolbarLayout = DailyToolbarLayoutModel::defaults();
    auto* bar = new QToolBar(qtTrId("日常看图"), q);
    m_dailyToolbar = bar;
    bar->setObjectName(QStringLiteral("quickBar"));
    bar->setMovable(false);
    bar->setFloatable(false);
    bar->setContextMenuPolicy(Qt::PreventContextMenu);
    bar->setIconSize(QSize(18, 18));
    if (m_tabToolbar) {
        q->insertToolBar(m_tabToolbar, bar);
        q->insertToolBarBreak(m_tabToolbar);
    } else {
        q->addToolBar(Qt::TopToolBarArea, bar);
    }
    // QToolBarLayout 在构造时(尚无 objectName)就取了边距 / 间距,`QToolBar#quickBar`
    // 的 padding / spacing 要到下一次 StyleChange(换主题)才生效:启动时工具栏偏矮,
    // 切一次主题又变高。命名后先 polish(刷新 QSS 规则缓存)再补发一次 StyleChange。
    bar->ensurePolished();
    QEvent styleChange(QEvent::StyleChange);
    QCoreApplication::sendEvent(bar, &styleChange);
    return bar;
}

QMenu* MainWindow::Impl::populateQuickBarModeMenu(QToolBar* bar, QString* outActiveCustomId) {
    // 使用模式(设计稿 B2-01):看图组 M1 / M3 / M5、动手组 M2 / M4 / M6,组间分隔线;
    // 模式说明只进提示与读屏(AGENTS.md 规则 6)。勾选态由互斥动作组维持。
    const QList<CustomUsageMode> customModes = m_ctx && m_ctx->config()
        ? CustomUsageModeStore::fromVariant(
              m_ctx->config()->get(QStringLiteral("ui/customUsageModes")))
        : QList<CustomUsageMode>{};
    if (!m_usageModeResolved) {
        m_usageModeResolved = true;
        const QString stored = m_ctx && m_ctx->config()
            ? m_ctx->config()->get(QStringLiteral("ui/usageMode")).toString() : QString();
        if (const auto builtin = usageModeFromConfigId(stored)) {
            m_usageMode = *builtin;
            m_customModeId.clear();
        } else if (const auto* custom = CustomUsageModeStore::findById(customModes, stored)) {
            m_usageMode = custom->baseMode;
            m_customModeId = custom->id;
        } else {
            m_usageMode = UsageMode::Daily;
            m_customModeId.clear();
        }
    }
    const CustomUsageMode* activeCustom = m_customModeId.isEmpty()
        ? nullptr : CustomUsageModeStore::findById(customModes, m_customModeId);
    if (!m_customModeId.isEmpty() && !activeCustom)
        m_customModeId.clear();
    if (outActiveCustomId)
        *outActiveCustomId = activeCustom ? activeCustom->id : QString();
    const UsageModeInfo& current = usageModeInfo(m_usageMode);
    auto* modeMenu = new QMenu(bar);
    modeMenu->setObjectName(QStringLiteral("dailyModeMenu"));
    modeMenu->setToolTipsVisible(true);
    auto* modeGroup = new QActionGroup(modeMenu);
    modeGroup->setExclusive(true);
    for (const bool viewing : {true, false}) {
        if (!viewing) modeMenu->addSeparator();
        for (const auto& info : usageModes()) {
            if (info.viewing != viewing) continue;
            auto* act = modeMenu->addAction(qtTrId(info.title));
            act->setObjectName(QStringLiteral("usageMode.") + QLatin1String(info.configId));
            act->setCheckable(true);
            act->setChecked(!activeCustom && info.mode == m_usageMode);
            act->setToolTip(qtTrId(info.summary));
            act->setStatusTip(act->toolTip());
            act->setProperty("dailyToolbarIcon", QLatin1String(info.iconId));
            modeGroup->addAction(act);
            const UsageMode mode = info.mode;
            connect(act, &QAction::triggered, q, [this, mode] { switchUsageMode(mode); });
        }
    }
    if (!customModes.isEmpty()) {
        modeMenu->addSeparator();
        for (const CustomUsageMode& custom : customModes) {
            const UsageModeInfo& baseInfo = usageModeInfo(custom.baseMode);
            QString escapedName = custom.name;
            escapedName.replace(QLatin1Char('&'), QStringLiteral("&&"));
            auto* act = modeMenu->addAction(escapedName);
            act->setObjectName(QStringLiteral("usageMode.") + custom.id);
            act->setCheckable(true);
            act->setChecked(activeCustom && activeCustom->id == custom.id);
            act->setToolTip(qtTrId("个人模式 · 基于「%1」").arg(qtTrId(baseInfo.title)));
            act->setStatusTip(act->toolTip());
            act->setProperty("dailyToolbarIcon", QLatin1String(baseInfo.iconId));
            modeGroup->addAction(act);
            const QString customId = custom.id;
            connect(act, &QAction::triggered, q,
                    [this, customId] { switchCustomUsageMode(customId); });
        }
    }
    modeMenu->addSeparator();
    auto* copyMode = modeMenu->addAction(qtTrId("复制当前模式…"));
    copyMode->setObjectName(QStringLiteral("actCopyCurrentMode"));
    copyMode->setEnabled(customModes.size() < CustomUsageModeStore::kMaxModes);
    connect(copyMode, &QAction::triggered, q, [this] { promptCreateCustomUsageMode(); });
    if (activeCustom) {
        auto* renameMode = modeMenu->addAction(qtTrId("重命名当前模式…"));
        renameMode->setObjectName(QStringLiteral("actRenameCustomMode"));
        connect(renameMode, &QAction::triggered, q, [this] { promptRenameCustomUsageMode(); });
        auto* deleteMode = modeMenu->addAction(qtTrId("删除当前模式"));
        deleteMode->setObjectName(QStringLiteral("actDeleteCustomMode"));
        const QString activeId = activeCustom->id;
        connect(deleteMode, &QAction::triggered, q,
                [this, activeId] { q->deleteCustomUsageMode(activeId); });
    }
    modeMenu->addAction(m_dailyActions.value(QStringLiteral("restoreDaily")));
    // 自定义的是当前模式的工具栏(设计稿 B2-06:每个模式一份布局)。
    auto* customize = modeMenu->addAction(qtTrId("自定义工具栏…"));
    customize->setObjectName(QStringLiteral("actCustomizeDailyToolbar"));
    connect(customize, &QAction::triggered,
            q, [this] { openDailyToolbarLayoutEditor(); });
    // 缩略图栏 / 图像信息开关只在「视图」菜单(设计稿模式菜单只放模式与布局)。
    const QString activeModeTitle = activeCustom ? activeCustom->name : qtTrId(current.title);
    QString activeModeButtonText = activeModeTitle;
    activeModeButtonText.replace(QLatin1Char('&'), QStringLiteral("&&"));
    auto* modeButton = attachQuickBarMenuButton(bar, QStringLiteral("qbMode"),
                                                activeModeButtonText, modeMenu);
    modeButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    modeButton->setIconSize(QSize(16, 16));
    modeButton->setAccessibleName(qtTrId("使用模式：%1").arg(activeModeTitle));
    m_quickBtnIcons.insert(modeButton, QLatin1String(current.iconId));
    bar->addSeparator();
    return modeMenu;
}

void MainWindow::Impl::populateQuickBarCoreItems(QToolBar* bar, bool dailyLayout,
                                                 const QString& activeCustomId) {
    bar->addSeparator();
    for (const auto& item : kQuickBarCoreItems)
        if (auto* action = m_dailyActions.value(QLatin1String(item.key)))
            action->setProperty("dailyToolbarIcon", QLatin1String(item.icon));
    // 日常看图:可自定义的日常布局(含全屏)。其它模式:与之同名同动作的通用核心
    // (设计稿 B2-01:打开 | 上一张 下一张 | 适应 实际 缩小 放大),专属工具段在
    // 「编辑」之后,全屏与「更多」靠右。
    const CustomUsageMode* activeCustom = nullptr;
    QList<CustomUsageMode> customModes;
    if (!activeCustomId.isEmpty() && m_ctx && m_ctx->config()) {
        customModes = CustomUsageModeStore::fromVariant(
            m_ctx->config()->get(QStringLiteral("ui/customUsageModes")));
        activeCustom = CustomUsageModeStore::findById(customModes, activeCustomId);
    }
    if (activeCustom) {
        m_modeToolbarLayout = activeCustom->layout;
    }
    if (!dailyLayout) {
        if (!activeCustom) {
            // 本模式的专属工具布局(B2-06);没存过就是模式默认。只读不回写。
            const QVariantMap stored = m_ctx && m_ctx->config()
                ? m_ctx->config()->get(modeToolbarKey(m_usageMode)).toMap() : QVariantMap{};
            m_modeToolbarLayout = DailyToolbarLayoutModel::fromVariant(
                stored, modeToolbarCatalog(m_usageMode));
        }
        addQuickBarActionButton(bar, m_dailyActions, m_quickBtnIcons, "open", "qbOpen", "open", true);
        bar->addSeparator();
        addQuickBarActionButton(bar, m_dailyActions, m_quickBtnIcons, "prev", "qbPrev", "prev");
        addQuickBarActionButton(bar, m_dailyActions, m_quickBtnIcons, "next", "qbNext", "next");
        bar->addSeparator();
        addQuickBarActionButton(bar, m_dailyActions, m_quickBtnIcons, "fit", "qbFit", "fit");
        addQuickBarActionButton(bar, m_dailyActions, m_quickBtnIcons, "actual", "qbActual", "actual");
        addQuickBarActionButton(bar, m_dailyActions, m_quickBtnIcons, "zoomOut", "qbZoomOut", "zoom-out");
        addQuickBarActionButton(bar, m_dailyActions, m_quickBtnIcons, "zoomIn", "qbZoomIn", "zoom-in");
    }
    const DailyToolbarLayout& activeDailyLayout =
        activeCustom ? m_modeToolbarLayout : m_dailyToolbarLayout;
    const int layoutPositions = dailyLayout ? int(activeDailyLayout.positions.size()) : 0;
    for (int position = 0; position < layoutPositions; ++position) {
        const auto ids = activeDailyLayout.positions[position];
        if (ids.size() == 1) {
            for (const auto& item : kQuickBarCoreItems) {
                if (ids.first() != QLatin1String(item.key)) continue;
                addQuickBarActionButton(bar, m_dailyActions, m_quickBtnIcons,
                                        item.key, item.name, item.icon, item.text);
                break;
            }
            continue;
        }
        auto* menu = new QMenu(bar);
        menu->setObjectName(QStringLiteral("dailyToolbarGroupMenu.%1").arg(position));
        menu->setToolTipsVisible(true);
        // Snow stacks expose the bottom available member first. Disabled
        // members remain visible in the menu, and selecting a menu item does
        // not change the stored order or introduce a recent-tool preference.
        for (auto it = ids.crbegin(); it != ids.crend(); ++it)
            if (auto* action = m_dailyActions.value(*it)) menu->addAction(action);
        auto* groupAction = menu->menuAction();
        bar->addAction(groupAction);
        auto* button = qobject_cast<QToolButton*>(bar->widgetForAction(groupAction));
        button->removeAction(groupAction);
        button->setObjectName(QStringLiteral("qbGroup_%1").arg(position));
        button->setProperty("dailyToolbarGroupIds", ids);
        setupToolGroupButton(button, menu);
        const auto refresh = [this, button, menu, ids] {
            const auto presentation = DailyToolbarLayoutModel::stackPresentation(ids,
                [this](const QString& id) {
                    const auto* action = m_dailyActions.value(id);
                    return action && action->isEnabled() && action->isVisible();
                });
            auto* primary = m_dailyActions.value(presentation.entryItemId());
            if (!primary) primary = m_dailyActions.value(ids.last());
            if (!primary) return;
            button->setDefaultAction(primary);
            // QToolButton inherits the QAction's menu when defaultAction
            // changes. Restore our stack menu after each availability change.
            button->setMenu(menu);
            button->setPopupMode(QToolButton::DelayedPopup);
            button->setEnabled(!presentation.entryItemId().isEmpty());
            menu->menuAction()->setEnabled(!presentation.entryItemId().isEmpty());
            const QString title = cleanCommandTitle(primary->text());
            button->setAccessibleName(qtTrId("工具组：%1").arg(title));
            button->setToolTip(qtTrId("工具组：%1（Alt+↓ 展开其他工具）").arg(title));
            menu->setTitle(qtTrId("工具组：%1").arg(title));
            menu->setIcon(primary->icon());
        };
        for (const auto& id : ids) {
            if (auto* action = m_dailyActions.value(id))
                connect(action, &QAction::changed, button, refresh);
        }
        connect(menu, &QMenu::triggered, button, [refresh](QAction*) { refresh(); });
        refresh();
    }
    bar->addSeparator();
}

void MainWindow::Impl::populateQuickBarEditMenu(QToolBar* bar) {
    m_quickEditMenu = new QMenu(q);
    m_quickEditMenu->setObjectName(QStringLiteral("quickEditMenu"));
    m_quickEditMenu->setToolTipsVisible(true);
    int lastGroup = -1;
    for (const auto& tool : quickEditTools(m_usageMode)) {
        const QString id = QString::fromLatin1(tool.commandId);
        if (tool.group >= 0 && tool.group != lastGroup) {
            // 分组标题:不可选的标签行(键盘上下键跳过),读屏读作分组名。
            lastGroup = tool.group;
            auto* header = new QWidgetAction(m_quickEditMenu);
            auto* label = new QLabel(qtTrId(kCreateEditGroups[tool.group].title), m_quickEditMenu);
            label->setObjectName(QStringLiteral("quickEditGroup%1").arg(tool.group));
            label->setProperty("janusRole", QStringLiteral("menuGroupTitle"));
            label->setContentsMargins(12, 8, 12, 4);
            QFont f = label->font();
            f.setPixelSize(12);
            f.setWeight(QFont::DemiBold);
            label->setFont(f);
            label->setForegroundRole(QPalette::PlaceholderText);
            header->setDefaultWidget(label);
            header->setEnabled(false);
            m_quickEditMenu->addAction(header);
        }
        auto* action = m_quickEditMenu->addAction(qtTrId(tool.title));
        action->setData(id);
        action->setObjectName(QStringLiteral("quickEdit.") + id);
        m_quickEditActions.insert(id, action);
        connect(action, &QAction::triggered, q, [this, id, action] {
            // Recheck the current document revision: queued loading/close
            // notifications may not have reached the visible menu yet.
            refreshQuickEditActions();
            if (m_editorSourceChanging || !action->isEnabled()) return;
            if (QAction* command = m_commandActions.value(id)) command->trigger();
        });
    }
    m_quickEditMenu->addSeparator();
    auto* toolStatus = m_quickEditMenu->addMenu(qtTrId("工具状态与管理…"));
    toolStatus->setObjectName(QStringLiteral("quickEditToolStatusMenu"));
    toolStatus->setToolTipsVisible(true);
    for (const auto& tool : quickEditTools(m_usageMode)) {
        const QString id = QString::fromLatin1(tool.commandId);
        const QString pluginId = QString::fromLatin1(tool.pluginId);
        auto* status = toolStatus->addAction(qtTrId(tool.title));
        status->setObjectName(QStringLiteral("quickEditStatus.") + id);
        status->setProperty("pluginId", pluginId);
        m_quickEditStatusActions.insert(id, status);
        connect(status, &QAction::triggered, q, [this, pluginId] {
            openQuickEditToolManager(pluginId);
        });
    }
    connect(toolStatus, &QMenu::aboutToShow, q, [this] { refreshQuickEditActions(); });
    connect(m_quickEditMenu, &QMenu::aboutToShow,
            q, [this] { refreshQuickEditActions(); });
    m_quickEditMenu->setTitle(qtTrId("编辑"));
    auto* editAction = m_quickEditMenu->menuAction();
    bar->addAction(editAction);
    m_quickEditButton = qobject_cast<QToolButton*>(bar->widgetForAction(editAction));
    m_quickEditButton->removeAction(editAction);
    m_quickEditButton->setMenu(m_quickEditMenu);
    m_quickEditButton->setDefaultAction(editAction);
    m_quickEditButton->setObjectName(QStringLiteral("qbEdit"));
    m_quickEditButton->setFocusPolicy(Qt::StrongFocus);
    m_quickEditButton->setText(qtTrId("编辑"));
    m_quickEditButton->setToolTip(qtTrId("编辑图像与管理工具"));
    m_quickEditButton->setAccessibleName(qtTrId("编辑图像与管理工具"));
    m_quickEditButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_quickEditButton->setPopupMode(QToolButton::InstantPopup);
    m_quickEditButton->setAutoRaise(true);
    m_quickEditButton->setProperty("janusQuickBtn", true);
    m_quickEditButton->setCursor(Qt::PointingHandCursor);
    m_quickEditButton->setIconSize(QSize(18, 18));
    m_quickBtnIcons.insert(m_quickEditButton, QStringLiteral("annotate"));
    refreshQuickEditActions();
}

void MainWindow::Impl::populateQuickBarMoreMenu(QToolBar* bar) {
    auto* more = new QMenu(bar);
    m_moreMenu = more;
    more->setObjectName(QStringLiteral("dailyMoreMenu"));
    more->setToolTipsVisible(true);
    more->addAction(m_safeSaveAct);
    more->addMenu(m_quickSaveMenu);
    more->addAction(m_copyImageAct);
    more->addAction(m_copyFileAct);
    more->addSeparator();
    more->addAction(m_dailyActions.value(QStringLiteral("slideshow")));
    more->addAction(m_printAct);
    if (m_shareAct) more->addAction(m_shareAct);
    if (m_openWithAct) more->addAction(m_openWithAct);
    if (m_revealInExplorerAct) more->addAction(m_revealInExplorerAct);
    more->addMenu(m_wallpaperMenu);
    //
    if (m_lockScreenAct) more->addAction(m_lockScreenAct);
    //
    more->addSeparator();
    more->addAction(m_dailyActions.value(QStringLiteral("rotateLeft")));
    more->addAction(m_dailyActions.value(QStringLiteral("rotateRight")));
    more->addAction(m_dailyActions.value(QStringLiteral("find")));
    more->addAction(m_dailyActions.value(QStringLiteral("history")));
    more->addAction(m_dailyActions.value(QStringLiteral("screenshotLibrary")));
    more->addAction(m_dailyActions.value(QStringLiteral("theme")));
    more->addSeparator();
    m_paletteAct->setText(qtTrId("全部功能…"));
    more->addAction(m_paletteAct);
    attachQuickBarMenuButton(bar, QStringLiteral("qbMore"), qtTrId("更多"), more);
}

QWidget* MainWindow::Impl::buildQuickBar() {
    auto* bar = createQuickBarShell();
    QString activeCustomId;
    QMenu* modeMenu = populateQuickBarModeMenu(bar, &activeCustomId);
    const bool dailyLayout = m_usageMode == UsageMode::Daily;
    populateQuickBarCoreItems(bar, dailyLayout, activeCustomId);
    populateQuickBarEditMenu(bar);
    if (dailyLayout) {
        if (!bar->findChild<QToolButton*>(QStringLiteral("qbScreenshotLib"))) {
            addQuickBarActionButton(bar, m_dailyActions, m_quickBtnIcons,
                                    "screenshotLibrary", "qbScreenshotLib", "collection", true);
        }
    } else {
        bar->addSeparator();
        buildModeTools(bar);
        auto* spacer = new QWidget(bar);
        spacer->setObjectName(QStringLiteral("qbSpacer"));
        spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        spacer->setStyleSheet(QStringLiteral("background: transparent;"));
        bar->addWidget(spacer);
        if (m_usageMode != UsageMode::Office
            && !bar->findChild<QToolButton*>(QStringLiteral("qbTool_screenshotLibrary"))) {
            addQuickBarActionButton(bar, m_dailyActions, m_quickBtnIcons,
                                    "screenshotLibrary", "qbScreenshotLib", "collection", false);
        }
        addQuickBarActionButton(bar, m_dailyActions, m_quickBtnIcons,
                                "fullscreen", "qbFull", "fullscreen");
    }
    populateQuickBarMoreMenu(bar);
    m_modeMenu = modeMenu;
    bar->installEventFilter(q);   // 宽度变化 → 专属工具按优先级收进「更多」
    retintQuickBar();
    refreshModeTools();
    updateModeToolOverflow();
    refreshDailyActions();
    if (m_titleDrag) m_titleDrag->addDragArea(bar);   // 快捷栏空白区可拖拽窗口
    return bar;
}


void MainWindow::Impl::openDailyToolbarLayoutEditor() {
    if (m_dailyToolbarDialog) {
        m_dailyToolbarDialog->raise();
        m_dailyToolbarDialog->activateWindow();
        return;
    }
    if (!m_customModeId.isEmpty()) {
        const QList<CustomUsageMode> customModes = m_ctx && m_ctx->config()
            ? CustomUsageModeStore::fromVariant(
                  m_ctx->config()->get(QStringLiteral("ui/customUsageModes")))
            : QList<CustomUsageMode>{};
        if (const auto* custom = CustomUsageModeStore::findById(customModes, m_customModeId)) {
            const QString customId = custom->id;
            const ToolbarEditorSpec spec = custom->baseMode == UsageMode::Daily
                ? ToolbarEditorSpec::customDaily(custom->name, custom->id, chromeThemeMode())
                : customModeToolbarEditorSpec(*custom);
            auto* dialog = new DailyToolbarLayoutDialog(spec, custom->layout, q, false);
            m_dailyToolbarDialog = dialog;
            connect(dialog, &QDialog::finished, q, [this, dialog, customId](int result) {
                if (result == QDialog::Accepted)
                    applyCustomModeToolbarLayout(customId, dialog->result());
                if (m_dailyToolbarDialog == dialog) m_dailyToolbarDialog = nullptr;
                dialog->deleteLater();
            });
            dialog->open();
            return;
        }
    }
    const UsageMode mode = m_usageMode;
    const bool daily = mode == UsageMode::Daily;
    const auto stored = m_ctx && m_ctx->config()
        ? m_ctx->config()->get(daily ? QStringLiteral("ui/dailyToolbarLayout")
                                     : modeToolbarKey(mode)).toMap()
        : QVariantMap{};
    auto* dialog = new DailyToolbarLayoutDialog(
        daily ? ToolbarEditorSpec::daily(chromeThemeMode()) : modeToolbarEditorSpec(mode),
        daily ? m_dailyToolbarLayout : m_modeToolbarLayout, q,
        !DailyToolbarLayoutModel::isSupportedVariant(stored));
    m_dailyToolbarDialog = dialog;
    connect(dialog, &QDialog::finished, q, [this, dialog, mode](int result) {
        if (result == QDialog::Accepted) {
            if (mode == UsageMode::Daily) applyDailyToolbarLayout(dialog->result());
            else applyModeToolbarLayout(mode, dialog->result());
        }
        if (m_dailyToolbarDialog == dialog) m_dailyToolbarDialog = nullptr;
        dialog->deleteLater();
    });
    dialog->open();
}


// 模式工具栏的编辑范围:专属工具段可排序、隐藏、成组;前后的通用项按工具栏实际次序
// 列成固定行(设计稿 B2-06)。插件命令没注册的工具在隐藏列标「插件未加载」。
ToolbarEditorSpec MainWindow::Impl::modeToolbarEditorSpec(UsageMode mode) const {
    ToolbarEditorSpec spec;
    spec.title = qtTrId("自定义工具栏 · %1").arg(qtTrId(usageModeInfo(mode).title));
    spec.modeId = QLatin1String(usageModeInfo(mode).configId);
    spec.catalog = modeToolbarCatalog(mode);
    spec.theme = chromeThemeMode();
    const auto loaded = [this](const char* command) {
        return !command || m_commandActions.contains(QLatin1String(command));
    };
    for (const ModeTool& tool : allModeTools(mode)) {
        bool available = loaded(tool.command);
        if (!tool.menu.empty() && !tool.action && !tool.command) {
            available = false;
            for (const ModeToolItem& item : tool.menu)
                if (item.title) available = available || (item.action != nullptr) || loaded(item.command);
        }
        ToolbarEditorTool info{QLatin1String(tool.id), qtTrId(tool.title),
                               QLatin1String(tool.iconId), {}, {}};
        if (!tool.menu.empty() && !tool.rating) info.tag = qtTrId("下拉");
        if (!available) info.note = qtTrId("插件未加载");
        spec.tools.append(info);
        if (tool.rating) spec.ungroupable.append(info.id);   // 评分星是控件,不能收进组按钮
    }
    const QString fixed = qtTrId("固定位置");
    spec.leading = {
        {QStringLiteral("mode"), qtTrId("模式切换器"), QStringLiteral("adjust"), {}, {}},
        {QStringLiteral("open"), qtTrId("打开"), QStringLiteral("open"), fixed, {}},
        {QStringLiteral("nav"), qtTrId("上一张 / 下一张"), QStringLiteral("prev"), fixed, {}},
        {QStringLiteral("zoom"), qtTrId("适应 · 实际大小 · 缩小 · 放大"), QStringLiteral("zoom-in"),
         fixed, {}},
        {QStringLiteral("edit"), qtTrId("编辑"), QStringLiteral("annotate"), {}, {}},
    };
    spec.trailing = {
        {QStringLiteral("fullscreen"), qtTrId("全屏"), QStringLiteral("fullscreen"), fixed, {}},
        {QStringLiteral("more"), qtTrId("更多"), QStringLiteral("menu"), {}, {}},
    };
    return spec;
}


ToolbarEditorSpec MainWindow::Impl::customModeToolbarEditorSpec(const CustomUsageMode& custom) const {
    ToolbarEditorSpec spec = modeToolbarEditorSpec(custom.baseMode);
    spec.title = qtTrId("自定义工具栏 · %1").arg(custom.name);
    spec.modeId = custom.id;
    spec.catalog = customModeToolbarCatalog(custom.baseMode);
    spec.tools.clear();
    spec.ungroupable.clear();
    const auto loaded = [this](const char* command) {
        return !command || m_commandActions.contains(QLatin1String(command));
    };
    for (const ModeTool& tool : customModeTools(custom.baseMode)) {
        bool available = loaded(tool.command);
        if (!tool.menu.empty() && !tool.action && !tool.command) {
            available = false;
            for (const ModeToolItem& item : tool.menu)
                if (item.title) available = available || (item.action != nullptr) || loaded(item.command);
        }
        ToolbarEditorTool info{QLatin1String(tool.id), qtTrId(tool.title),
                               QLatin1String(tool.iconId), {}, {}};
        if (!tool.menu.empty() && !tool.rating) info.tag = qtTrId("下拉");
        if (!available) info.note = qtTrId("插件未加载");
        spec.tools.append(info);
        if (tool.rating) spec.ungroupable.append(info.id);
    }
    return spec;
}


void MainWindow::Impl::applyDailyToolbarLayout(const DailyToolbarLayout& layout) {
    m_dailyToolbarLayout = DailyToolbarLayoutModel::normalize(layout);
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
        cfg->set(QStringLiteral("ui/dailyToolbarLayout"),
                 DailyToolbarLayoutModel::toVariant(m_dailyToolbarLayout));
    rebuildQuickBar();
}


void MainWindow::Impl::applyModeToolbarLayout(UsageMode mode, const DailyToolbarLayout& layout) {
    const ToolbarCatalog catalog = modeToolbarCatalog(mode);
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
        cfg->set(modeToolbarKey(mode), DailyToolbarLayoutModel::toVariant(layout, catalog));
    if (mode == m_usageMode && m_customModeId.isEmpty()) rebuildQuickBar();
}


void MainWindow::Impl::applyCustomModeToolbarLayout(const QString& customId,
                                              const DailyToolbarLayout& layout) {
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    if (!cfg) return;
    QList<CustomUsageMode> modes = CustomUsageModeStore::fromVariant(
        cfg->get(QStringLiteral("ui/customUsageModes")));
    bool updated = false;
    for (CustomUsageMode& m : modes) {
        if (m.id != customId) continue;
        m.layout = DailyToolbarLayoutModel::normalize(
            layout, customModeToolbarCatalog(m.baseMode));
        updated = true;
        break;
    }
    if (!updated) return;
    cfg->set(QStringLiteral("ui/customUsageModes"), CustomUsageModeStore::toVariant(modes));
    if (m_customModeId == customId) rebuildQuickBar();
}


void MainWindow::Impl::restoreDailyLayout() {
    m_usageMode = UsageMode::Daily;   // 「恢复日常看图布局」也回到日常看图模式
    m_customModeId.clear();
    m_customModeBeforeSwitch.clear();
    if (m_modeToast) m_modeToast->dismiss();   // 旧提示的「撤销」已不对
    applyUsageModeTheme();
    applyDailyToolbarLayout(DailyToolbarLayoutModel::defaults());
    if (q->isFullScreen()) q->onActionFullScreen();
    if (m_dailyToolbar) m_dailyToolbar->show();
    if (m_thumbDock) {
        m_thumbDock->setFloating(false);
        q->addDockWidget(Qt::BottomDockWidgetArea, m_thumbDock);
        m_thumbDock->show();
    }
    if (m_hudAct) m_hudAct->setChecked(false);
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr) {
        cfg->set(QStringLiteral("ui/usageMode"), QStringLiteral("daily"));
        cfg->set(QStringLiteral("ui/thumbStripVisible"), true);
        cfg->set(QStringLiteral("ui/thumbStripArea"), QStringLiteral("bottom"));
    }
}


void MainWindow::Impl::refreshDailyActions() {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    const bool ready = doc && doc->isOpen()
        && m_editorSession->recoverableSnapshot(doc->stateRevision()).isValid();
    for (const char* key : {"fit", "actual", "zoomIn", "zoomOut", "rotateLeft", "rotateRight"}) {
        if (auto* a = m_dailyActions.value(QLatin1String(key))) a->setEnabled(ready);
    }
    if (m_shareAct) m_shareAct->setEnabled(ready);
    if (m_openWithAct) m_openWithAct->setEnabled(ready);
    if (m_revealInExplorerAct)
        m_revealInExplorerAct->setEnabled(ready && !m_revealInExplorerInFlight);
    if (m_lockScreenAct)
        m_lockScreenAct->setEnabled(ready && !m_lockScreenInFlight);
    const bool navigable = nav && nav->count() > 1 && !nav->isScanning();
    for (const char* key : {"prev", "next", "first", "last"}) {
        if (auto* a = m_dailyActions.value(QLatin1String(key))) {
            const bool previous = QLatin1String(key) == QLatin1String("prev") || QLatin1String(key) == QLatin1String("first");
            const bool edge = previous ? nav && nav->index() <= 0 : nav && nav->index() >= nav->count() - 1;
            const bool wraps = m_wrapAround && (QLatin1String(key) == QLatin1String("prev") || QLatin1String(key) == QLatin1String("next"));
            a->setEnabled(navigable && (wraps || !edge));
        }
    }
}


void MainWindow::Impl::refreshQuickEditActions() {
    // The Windows chrome is frameless, so the native [*] title marker alone
    // is not visible. Keep the pending edits visible beside the main action.
    if (m_quickEditMenu)
        m_quickEditMenu->setTitle(m_editorSession->isModified()
            ? qtTrId("编辑 · 未保存") : qtTrId("编辑"));
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const bool ready = doc && doc->isOpen()
        && m_editorSession->recoverableSnapshot(doc->stateRevision()).isValid();
    const bool busy = m_editorSourceChanging || m_editPromptActive || m_saveInProgress
        || (m_view && m_view->cropSelectionActive())
        || m_editorSession->state() == core::EditorSession::State::Loading
        || (doc && doc->isOpen() && m_editorSession->state() == core::EditorSession::State::Ready && !ready);
    const auto document = busy ? EditDocumentState::Busy
        : ready ? EditDocumentState::Ready : EditDocumentState::NoImage;
    const auto plugins = m_pluginManager ? toHubItems(m_pluginManager->entries()) : QVector<HubItem>{};
    for (const auto& tool : quickEditTools(m_usageMode)) {
        const QString id = QString::fromLatin1(tool.commandId);
        QAction* action = m_quickEditActions.value(id);
        if (!action) continue;
        QAction* command = m_commandActions.value(id);
        const HubItem* plugin = nullptr;
        for (const auto& item : plugins)
            if (item.id == QLatin1String(tool.pluginId)) { plugin = &item; break; }
        const auto availability = editToolAvailability(plugin, document, command != nullptr,
                                                       command && command->isEnabled());
        // B10-01:命令面板把这句原因写在置灰的命令旁(属性先于 setEnabled,changed 时已就位)。
        action->setProperty("janusUnavailableReason",
                            availability.available() ? QString() : availability.summary);
        action->setEnabled(availability.available());
        QString title = qtTrId(tool.title);
        // Show the effective shortcut without registering a second binding.
        if (command && !command->shortcut().isEmpty())
            title += QLatin1Char('\t') + command->shortcut().toString(QKeySequence::NativeText);
        action->setText(title);
        action->setToolTip(availability.detail);
        if (auto* status = m_quickEditStatusActions.value(id)) {
            status->setText(qtTrId("%1 — %2").arg(qtTrId(tool.title), availability.summary));
            status->setToolTip(availability.detail + QLatin1Char('\n') + qtTrId("打开此工具的插件管理"));
            status->setStatusTip(status->toolTip());
        }
    }
    if (m_quickEditButton) {
        // Keep the keyboard recovery route reachable even when all tools are
        // absent or no image is open. Only the five execution actions disable.
        m_quickEditButton->setEnabled(true);
        if (auto* action = m_quickEditButton->defaultAction()) action->setEnabled(true);
    }
}


// ---- 使用模式(设计稿 B2-01 / B2-03 / B2-09 / B2-10) ----

void MainWindow::Impl::setUsageMode(UsageMode mode) {
    // 从模式菜单选定即视为完成首次引导(与欢迎页「开始使用」同一落点)。
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr) {
        cfg->set(QStringLiteral("ui/usageMode"), QLatin1String(usageModeInfo(mode).configId));
        cfg->set(QStringLiteral("ui/usageModeOnboardingDone"), true);
    }
    if (m_stateView) m_stateView->setDailyModePromptVisible(false);
    if (m_launchHint) m_launchHint->hide();   // B12 / U02:选过模式,启动提示收起
    if (mode == m_usageMode && m_customModeId.isEmpty()) return;
    if (m_modeToast) m_modeToast->dismiss();   // 别的途径切换过,旧提示的「撤销」已不对
    if (m_taskCard) m_taskCard->dismiss();
    m_customModeId.clear();
    m_usageMode = mode;
    applyUsageModeTheme();   // 先换主题,新工具栏直接按新调色板建
    rebuildQuickBar();
}


void MainWindow::Impl::switchUsageMode(UsageMode mode) {
    const UsageMode previous = m_usageMode;
    const QString prevCustom = m_customModeId;
    setUsageMode(mode);
    if ((mode == previous && prevCustom.isEmpty()) || !ensureModeToast()) return;
    // 设计稿还有一句「当前图片和编辑已保留」:画布上图片本来就在,不写(规则 6)。
    m_modeBeforeSwitch = previous;
    m_customModeBeforeSwitch = prevCustom;
    const QString modeTitle = qtTrId(usageModeInfo(mode).title);
    const QString task = m_backgroundTask.value(QStringLiteral("title")).toString();
    if (task.isEmpty()) {
        m_modeToast->popup(qtTrId("已切换到「%1」").arg(modeTitle), qtTrId("撤销"));
        return;
    }
    // B2-10 任务进行中:说清楚任务没被打断,顶部任务卡给出进度与「查看任务」。
    m_modeToast->popup(qtTrId("已切换到「%1」· %2在后台继续，未被中断").arg(modeTitle, task),
                       qtTrId("撤销"));
    if (auto* card = ensureTaskCard()) card->popup(6000);
}


void MainWindow::Impl::setCustomUsageMode(const QString& id) {
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    if (!cfg || !CustomUsageModeStore::isValidId(id)) return;
    const QList<CustomUsageMode> modes = CustomUsageModeStore::fromVariant(
        cfg->get(QStringLiteral("ui/customUsageModes")));
    const auto* custom = CustomUsageModeStore::findById(modes, id);
    if (!custom) return;
    cfg->set(QStringLiteral("ui/usageMode"), custom->id);
    cfg->set(QStringLiteral("ui/usageModeOnboardingDone"), true);
    if (m_stateView) m_stateView->setDailyModePromptVisible(false);
    if (m_launchHint) m_launchHint->hide();
    if (m_customModeId == custom->id) return;
    if (m_modeToast) m_modeToast->dismiss();
    if (m_taskCard) m_taskCard->dismiss();
    m_customModeId = custom->id;
    m_usageMode = custom->baseMode;
    applyUsageModeTheme();
    rebuildQuickBar();
}


void MainWindow::Impl::switchCustomUsageMode(const QString& id) {
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    if (!cfg) return;
    const QList<CustomUsageMode> modes = CustomUsageModeStore::fromVariant(
        cfg->get(QStringLiteral("ui/customUsageModes")));
    const auto* custom = CustomUsageModeStore::findById(modes, id);
    if (!custom) return;
    const UsageMode previous = m_usageMode;
    const QString prevCustom = m_customModeId;
    const QString modeTitle = custom->name;
    setCustomUsageMode(id);
    if (m_customModeId != id || m_customModeId == prevCustom || !ensureModeToast()) return;
    m_modeBeforeSwitch = previous;
    m_customModeBeforeSwitch = prevCustom;
    const QString task = m_backgroundTask.value(QStringLiteral("title")).toString();
    if (task.isEmpty()) {
        m_modeToast->popup(qtTrId("已切换到「%1」").arg(modeTitle), qtTrId("撤销"));
        return;
    }
    m_modeToast->popup(qtTrId("已切换到「%1」· %2在后台继续，未被中断").arg(modeTitle, task),
                       qtTrId("撤销"));
    if (auto* card = ensureTaskCard()) card->popup(6000);
}


QString MainWindow::createCustomUsageMode(const QString& name) {
    const QString cleaned = CustomUsageModeStore::sanitizeName(name);
    auto* cfg = d->m_ctx ? d->m_ctx->config() : nullptr;
    if (cleaned.isEmpty() || !cfg) return {};
    QList<CustomUsageMode> modes = CustomUsageModeStore::fromVariant(
        cfg->get(QStringLiteral("ui/customUsageModes")));
    if (modes.size() >= CustomUsageModeStore::kMaxModes) return {};
    const auto* activeCustom = d->m_customModeId.isEmpty()
        ? nullptr : CustomUsageModeStore::findById(modes, d->m_customModeId);
    CustomUsageMode created;
    created.id = CustomUsageModeStore::nextId(modes);
    if (created.id.isEmpty()) return {};
    created.name = cleaned;
    created.baseMode = d->m_usageMode;
    created.viewing = activeCustom ? activeCustom->viewing
                                   : usageModeInfo(d->m_usageMode).viewing;
    const DailyToolbarLayout& sourceLayout = activeCustom
        ? activeCustom->layout
        : (d->m_usageMode == UsageMode::Daily ? d->m_dailyToolbarLayout : d->m_modeToolbarLayout);
    created.layout = DailyToolbarLayoutModel::normalize(
        sourceLayout, customModeToolbarCatalog(created.baseMode));
    const QString newId = created.id;
    modes.append(std::move(created));
    cfg->set(QStringLiteral("ui/customUsageModes"), CustomUsageModeStore::toVariant(modes));
    d->switchCustomUsageMode(newId);
    return newId;
}


bool MainWindow::renameCustomUsageMode(const QString& id, const QString& newName) {
    const QString cleaned = CustomUsageModeStore::sanitizeName(newName);
    auto* cfg = d->m_ctx ? d->m_ctx->config() : nullptr;
    if (cleaned.isEmpty() || !cfg || !CustomUsageModeStore::isValidId(id)) return false;
    QList<CustomUsageMode> modes = CustomUsageModeStore::fromVariant(
        cfg->get(QStringLiteral("ui/customUsageModes")));
    bool found = false;
    for (CustomUsageMode& m : modes) {
        if (m.id != id) continue;
        m.name = cleaned;
        found = true;
        break;
    }
    if (!found) return false;
    cfg->set(QStringLiteral("ui/customUsageModes"), CustomUsageModeStore::toVariant(modes));
    d->rebuildQuickBar();
    return true;
}


bool MainWindow::deleteCustomUsageMode(const QString& id) {
    auto* cfg = d->m_ctx ? d->m_ctx->config() : nullptr;
    if (!cfg || !CustomUsageModeStore::isValidId(id)) return false;
    QList<CustomUsageMode> modes = CustomUsageModeStore::fromVariant(
        cfg->get(QStringLiteral("ui/customUsageModes")));
    UsageMode fallback = UsageMode::Daily;
    bool removed = false;
    for (qsizetype i = 0; i < modes.size(); ++i) {
        if (modes[i].id != id) continue;
        fallback = modes[i].baseMode;
        modes.removeAt(i);
        removed = true;
        break;
    }
    if (!removed) return false;
    if (modes.isEmpty()) cfg->remove(QStringLiteral("ui/customUsageModes"));
    else cfg->set(QStringLiteral("ui/customUsageModes"), CustomUsageModeStore::toVariant(modes));
    if (d->m_customModeBeforeSwitch == id) {
        d->m_customModeBeforeSwitch.clear();
        if (d->m_modeToast) d->m_modeToast->dismiss();
    }
    if (d->m_customModeId == id) d->setUsageMode(fallback);
    else d->rebuildQuickBar();
    return true;
}


void MainWindow::Impl::promptCreateCustomUsageMode() {
    QString baseTitle = qtTrId(usageModeInfo(m_usageMode).title);
    if (!m_customModeId.isEmpty() && m_ctx && m_ctx->config()) {
        const auto modes = CustomUsageModeStore::fromVariant(
            m_ctx->config()->get(QStringLiteral("ui/customUsageModes")));
        if (const auto* custom = CustomUsageModeStore::findById(modes, m_customModeId))
            baseTitle = custom->name;
    }
    const QString suggested = qtTrId("%1（个人）").arg(baseTitle);
    auto* dlg = new CustomModeNameDialog(
        qtTrId("复制当前模式"), suggested, qtTrId("创建模式"), chromeThemeMode(), q);
    connect(dlg, &QDialog::finished, q, [this, dlg](int result) {
        if (result == QDialog::Accepted)
            q->createCustomUsageMode(dlg->modeName());
        dlg->deleteLater();
    });
    dlg->open();
}


void MainWindow::Impl::promptRenameCustomUsageMode() {
    if (m_customModeId.isEmpty() || !m_ctx || !m_ctx->config()) return;
    const auto modes = CustomUsageModeStore::fromVariant(
        m_ctx->config()->get(QStringLiteral("ui/customUsageModes")));
    const auto* custom = CustomUsageModeStore::findById(modes, m_customModeId);
    if (!custom) return;
    const QString targetId = custom->id;
    auto* dlg = new CustomModeNameDialog(
        qtTrId("重命名模式"), custom->name, qtTrId("保存名称"), chromeThemeMode(), q);
    connect(dlg, &QDialog::finished, q, [this, dlg, targetId](int result) {
        if (result == QDialog::Accepted)
            q->renameCustomUsageMode(targetId, dlg->modeName());
        dlg->deleteLater();
    });
    dlg->open();
}


void MainWindow::Impl::rebuildQuickBar() {
    if (!m_dailyToolbar) return;
    // Rebuild the small toolbar in place so order and visibility take effect
    // immediately. The actions remain owned by their menus and are reused;
    // every map keyed by toolbar children is cleared before the bar is deleted.
    if (m_quickEditMenu) {
        delete m_quickEditMenu;
        m_quickEditMenu = nullptr;
        m_quickEditActions.clear();
        m_quickEditStatusActions.clear();
    }
    for (const auto& connection : std::as_const(m_modeToolBindings))
        QObject::disconnect(connection);
    m_modeToolBindings.clear();
    m_modeTools.clear();
    m_moreFolded.clear();
    const bool wasHidden = m_dailyToolbar->isHidden();   // 全屏 / 用户收起时保持收起
    q->removeToolBar(m_dailyToolbar);
    delete m_dailyToolbar;
    m_dailyToolbar = nullptr;
    m_quickEditButton = nullptr;
    m_quickBtnIcons.clear();
    buildQuickBar();
    if (wasHidden && m_dailyToolbar) m_dailyToolbar->hide();
}


void MainWindow::Impl::bindModeToolProxy(QAction* p, const char* action, const char* command,
                                            bool dynamicText) {
    if (action) p->setProperty("modeAction", QLatin1String(action));
    if (command) p->setProperty("modeCommand", QLatin1String(command));
    if (dynamicText) p->setProperty("modeDynamicText", true);
    connect(p, &QAction::triggered, q, [this, p] { triggerModeTool(p); });
}

// 下拉工具(截图 ▾ / 输出 ▾ / AI 修图 ▾)与评分的成员菜单:成员各自绑定目标。
QMenu* MainWindow::Impl::buildModeToolMemberMenu(const ModeTool& tool, QWidget* parent) {
    const QString id = QLatin1String(tool.id);
    auto* menu = new QMenu(qtTrId(tool.title), parent);
    menu->setObjectName(QStringLiteral("modeToolMenu.") + id);
    menu->setToolTipsVisible(true);
    int index = 0;
    for (const ModeToolItem& item : tool.menu) {
        if (!item.title) {
            menu->addSeparator();
            continue;
        }
        if (item.action && qstrcmp(item.action, "quickSave") == 0) {
            // 与「文件」菜单共用同一个快速另存为子菜单(启用态由文档状态统一管)。
            if (m_quickSaveMenu) menu->addMenu(m_quickSaveMenu);
            continue;
        }
        auto* member = menu->addAction(qtTrId(item.title));
        member->setObjectName(QStringLiteral("modeTool.%1.%2").arg(id).arg(index++));
        // B4-07:菜单行右侧显示目标动作的快捷键(只显示,不另注册,免得和主窗口冲突)。
        member->setProperty("modeTitle", qtTrId(item.title));
        member->setProperty("modeShowKey", true);
        bindModeToolProxy(member, item.action, item.command, false);
    }
    return menu;
}

void MainWindow::Impl::addSingleModeTool(QToolBar* bar, const ModeTool& tool) {
    const QString id = QLatin1String(tool.id);
    const QString title = qtTrId(tool.title);
    QMenu* menu = tool.menu.empty() ? nullptr : buildModeToolMemberMenu(tool, bar);
    const bool split = menu && (tool.action || tool.command);
    ModeToolEntry entry;
    entry.menu = menu;
    entry.split = split;
    if (tool.rating) {
        // 评分:工具栏上是 5 颗可点的星;收进「更多」时用同一份成员子菜单。
        auto* stars = new RatingStars(bar);
        stars->setObjectName(QStringLiteral("qbTool_") + id);
        stars->setOnRate([this](int rating) { setCurrentRating(rating); });
        m_ratingStars = stars;
        entry.widget = stars;
        entry.proxy = menu ? menu->menuAction() : nullptr;
        entry.holder = bar->addWidget(stars);
    } else {
        auto* button = new QToolButton(bar);
        button->setObjectName(QStringLiteral("qbTool_") + id);
        button->setProperty("janusQuickBtn", true);
        button->setAutoRaise(true);
        button->setFocusPolicy(Qt::StrongFocus);
        button->setToolButtonStyle(tool.textBeside ? Qt::ToolButtonTextBesideIcon
                                                   : Qt::ToolButtonIconOnly);
        auto* proxy = new QAction(title, button);
        proxy->setObjectName(QStringLiteral("modeTool.") + id);
        button->setDefaultAction(proxy);
        button->setAccessibleName(title);
        if (split) {
            bindModeToolProxy(proxy, tool.action, tool.command, tool.dynamicText);
            button->setMenu(menu);
            button->setPopupMode(QToolButton::MenuButtonPopup);
            button->setProperty("janusSplitMenu", true);
        } else if (menu) {
            button->setMenu(menu);
            button->setPopupMode(QToolButton::InstantPopup);
            button->setProperty("janusModeMenu", true);
        } else {
            bindModeToolProxy(proxy, tool.action, tool.command, tool.dynamicText);
        }
        entry.widget = button;
        entry.proxy = proxy;
        entry.holder = bar->addWidget(button);
        if (tool.iconId && *tool.iconId)
            m_quickBtnIcons.insert(button, QLatin1String(tool.iconId));
    }
    m_modeTools.append(entry);
}

// 工具组(设计稿 B2-07):成员沿用各自的代理 / 成员菜单,按钮的默认动作就是当前
// 主按钮成员的代理,勾选态、动态文字与提示不另做一份。
void MainWindow::Impl::addGroupModeTool(QToolBar* bar, int position,
                                          const QList<const ModeTool*>& members) {
    auto* menu = new QMenu(bar);
    menu->setObjectName(QStringLiteral("modeToolGroupMenu.%1").arg(position));
    menu->setToolTipsVisible(true);
    auto* button = new QToolButton(bar);
    button->setObjectName(QStringLiteral("qbModeGroup_%1").arg(position));
    ModeToolEntry entry;
    entry.group = true;
    entry.menu = menu;
    entry.widget = button;
    // 与日常看图的工具组同一顺序:组内最下方的排在菜单最上,主按钮从它起找可用的。
    for (auto it = members.crbegin(); it != members.crend(); ++it) {
        const ModeTool& tool = **it;
        QAction* member = nullptr;
        if (!tool.menu.empty() && !tool.action && !tool.command) {
            QMenu* sub = buildModeToolMemberMenu(tool, menu);
            menu->addMenu(sub);
            member = sub->menuAction();
            member->setProperty("modeToolIcon", QLatin1String(tool.iconId));
            entry.members.append(member);
        } else {
            member = menu->addAction(qtTrId(tool.title));
            member->setObjectName(QStringLiteral("modeTool.") + QLatin1String(tool.id));
            bindModeToolProxy(member, tool.action, tool.command, tool.dynamicText);
            member->setProperty("modeToolIcon", QLatin1String(tool.iconId));
            entry.members.append(member);
            if (!tool.menu.empty()) {
                QMenu* sub = buildModeToolMemberMenu(tool, menu);
                menu->addMenu(sub);
                QAction* subAct = sub->menuAction();
                subAct->setProperty("modeToolIcon", QLatin1String(tool.iconId));
                entry.members.append(subAct);
            }
        }
    }
    setupToolGroupButton(button, menu);
    // 主按钮是下拉工具(AI 修图 ▾、评分)时,单击直接展开它的成员。
    connect(button, &QToolButton::clicked, q, [button] {
        if (QAction* primary = button->defaultAction(); primary && primary->menu())
            primary->menu()->popup(button->mapToGlobal(QPoint(0, button->height())));
    });
    entry.holder = bar->addWidget(button);
    m_modeTools.append(entry);
}

void MainWindow::Impl::buildModeTools(QToolBar* bar) {
    const std::vector<ModeTool> tools = m_customModeId.isEmpty()
        ? allModeTools(m_usageMode) : customModeTools(m_usageMode);
    const auto find = [&tools](const QString& id) -> const ModeTool* {
        for (const ModeTool& tool : tools)
            if (id == QLatin1String(tool.id)) return &tool;
        return nullptr;
    };
    for (int position = 0; position < m_modeToolbarLayout.positions.size(); ++position) {
        QList<const ModeTool*> members;
        for (const QString& id : m_modeToolbarLayout.positions.at(position))
            if (const ModeTool* tool = find(id)) members.append(tool);
        if (members.size() == 1) addSingleModeTool(bar, *members.first());
        else if (members.size() > 1) addGroupModeTool(bar, position, members);
    }
}


QAction* MainWindow::Impl::modeToolTarget(const QAction* proxy) const {
    if (!proxy) return nullptr;
    const QString command = proxy->property("modeCommand").toString();
    if (!command.isEmpty()) return m_commandActions.value(command);
    return m_dailyActions.value(proxy->property("modeAction").toString());
}


void MainWindow::Impl::refreshModeTools() {
    const auto sync = [this](QAction* proxy) {
        // 分隔线与嵌入的子菜单(快速另存为)不是代理,启用态由各自的主人管。
        if (proxy->isSeparator()) return false;
        if (proxy->menu() && proxy->property("modeAction").isNull()
            && proxy->property("modeCommand").isNull())
            return proxy->isEnabled();
        QAction* target = modeToolTarget(proxy);
        // 目标换了(插件命令后到 / 卸载重注册)就改订阅,目标状态一变代理即跟随。
        auto bound = m_modeToolBindings.find(proxy);
        if (bound != m_modeToolBindings.end()
            && proxy->property("modeBoundTarget").value<QObject*>() != target) {
            QObject::disconnect(bound.value());
            m_modeToolBindings.erase(bound);
            bound = m_modeToolBindings.end();
        }
        if (target && bound == m_modeToolBindings.end()) {
            proxy->setProperty("modeBoundTarget", QVariant::fromValue<QObject*>(target));
            m_modeToolBindings.insert(proxy, connect(target, &QAction::changed, proxy,
                                                     [this] { refreshModeTools(); }));
        }
        // 阅读方向、页码这类按钮文字跟随目标(目标的 modeText);勾选态同步(封面单页)。
        if (target && proxy->property("modeDynamicText").toBool()) {
            const QString text = target->property("modeText").toString();
            if (!text.isEmpty()) proxy->setText(text);
        }
        if (target && target->isCheckable()) {
            proxy->setCheckable(true);
            proxy->setChecked(target->isChecked());
        }
        proxy->setEnabled(target && target->isEnabled());
        if (proxy->property("modeShowKey").toBool()) {
            const QString base = proxy->property("modeTitle").toString();
            const QString key = target ? target->shortcut().toString(QKeySequence::NativeText) : QString();
            proxy->setText(key.isEmpty() ? base : base + QLatin1Char('\t') + key);
        }
        const QString title = cleanCommandTitle(target ? target->text() : proxy->text());
        if (!target)
            proxy->setToolTip(qtTrId("%1 · 插件未加载").arg(cleanCommandTitle(proxy->text())));
        else if (!target->shortcut().isEmpty())
            proxy->setToolTip(QStringLiteral("%1 (%2)").arg(
                title, target->shortcut().toString(QKeySequence::NativeText)));
        else
            proxy->setToolTip(title);
        return proxy->isEnabled();
    };
    for (ModeToolEntry& entry : m_modeTools) {
        if (entry.group) {
            // 工具组:先同步成员,主按钮取菜单里第一个可用的(组内最下方),不记最近使用。
            QAction* primary = nullptr;
            for (const QPointer<QAction>& member : std::as_const(entry.members)) {
                if (!member) continue;
                bool enabled = false;
                if (QMenu* sub = member->menu()) {
                    for (QAction* item : sub->actions()) enabled = sync(item) || enabled;
                    member->setEnabled(enabled);
                } else {
                    enabled = sync(member);
                }
                if (enabled && !primary) primary = member;
            }
            if (!primary && !entry.members.isEmpty()) primary = entry.members.first();
            auto* button = qobject_cast<QToolButton*>(entry.widget.data());
            if (!button || !primary) continue;
            if (button->defaultAction() != primary) button->setDefaultAction(primary);
            button->setMenu(entry.menu);   // setDefaultAction 会换上成员自己的菜单
            button->setPopupMode(QToolButton::DelayedPopup);
            const bool available = primary->isEnabled();
            button->setEnabled(available);
            const QString title = cleanCommandTitle(primary->text());
            button->setAccessibleName(qtTrId("工具组：%1").arg(title));
            button->setToolTip(qtTrId("工具组：%1（Alt+↓ 展开其他工具）").arg(title));
            entry.menu->setTitle(qtTrId("工具组：%1").arg(title));
            entry.menu->setIcon(primary->icon());
            entry.menu->menuAction()->setEnabled(available);
            entry.proxy = primary;
            continue;
        }
        if (entry.split) {
            if (entry.proxy) sync(entry.proxy);
            if (entry.menu) {
                bool any = false;
                for (QAction* item : entry.menu->actions()) any = sync(item) || any;
                entry.menu->menuAction()->setEnabled(any);
            }
            continue;
        }
        if (entry.menu) {
            bool any = false;
            for (QAction* item : entry.menu->actions()) any = sync(item) || any;
            if (entry.proxy) {
                entry.proxy->setEnabled(any);
                entry.proxy->setToolTip(cleanCommandTitle(entry.proxy->text()));
            }
            if (entry.widget && !qobject_cast<QToolButton*>(entry.widget.data()))
                entry.widget->setEnabled(any);   // 评分星
            continue;
        }
        if (entry.proxy) sync(entry.proxy);
    }
}


void MainWindow::Impl::triggerModeTool(QAction* proxy) {
    if (!proxy) return;
    // 可勾选目标(封面单页):Qt 已先翻转了代理,先记下用户要的新状态——下面的刷新
    // 会把代理拨回目标的旧状态。
    const bool wanted = proxy->isChecked();
    refreshModeTools();   // 插件可能刚卸载:以当前注册表为准
    if (!proxy->isEnabled()) return;
    QAction* target = modeToolTarget(proxy);
    if (!target) return;
    if (target->isCheckable() && proxy->isCheckable()) {
        if (target->isChecked() != wanted) target->trigger();
        return;
    }
    target->trigger();
}


void MainWindow::Impl::updateModeToolOverflow() {
    // 新建的工具栏在主窗口排版给出几何前宽度只是默认值:这时不收,免得先全收进
    // 「更多」再在下一次 Resize 里放回(闪一下);首次定宽的 Resize 会再进来。
    if (!m_dailyToolbar || !m_dailyToolbar->testAttribute(Qt::WA_Resized)) return;
    // 先全部放回,再从后往前收,直到工具栏的自然宽度不超过可用宽度;通用项
    // (打开、导航、缩放、编辑、全屏、更多)不参与收放,极窄时才交给 Qt 的溢出按钮。
    int shown = int(m_modeTools.size());
    for (const ModeToolEntry& entry : std::as_const(m_modeTools))
        if (entry.holder) entry.holder->setVisible(true);
    const int available = m_dailyToolbar->width();
    while (shown > 0 && m_dailyToolbar->sizeHint().width() > available)
        if (QAction* holder = m_modeTools[--shown].holder.data()) holder->setVisible(false);

    if (!m_moreMenu) return;
    for (const QPointer<QAction>& folded : std::as_const(m_moreFolded))
        if (folded) m_moreMenu->removeAction(folded);
    m_moreFolded.clear();
    if (shown >= m_modeTools.size()) return;
    // 收进来的工具排在「更多」顶部(与工具栏同一个代理 / 同一份成员菜单),分隔线隔开。
    QAction* before = m_moreMenu->actions().value(0);
    for (int i = shown; i < m_modeTools.size(); ++i) {
        const ModeToolEntry& entry = m_modeTools.at(i);
        if (entry.split) {
            if (entry.proxy) {
                m_moreMenu->insertAction(before, entry.proxy);
                m_moreFolded.append(entry.proxy);
            }
            if (entry.menu) {
                if (entry.proxy)
                    entry.menu->setIcon(entry.proxy->icon());
                QAction* subAct = entry.menu->menuAction();
                m_moreMenu->insertAction(before, subAct);
                m_moreFolded.append(subAct);
            }
            continue;
        }
        QAction* item = entry.proxy;
        if (entry.menu) {
            if (entry.proxy && entry.proxy != entry.menu->menuAction())
                entry.menu->setIcon(entry.proxy->icon());
            item = entry.menu->menuAction();
        }
        if (!item) continue;
        m_moreMenu->insertAction(before, item);
        m_moreFolded.append(item);
    }
    m_moreFolded.append(m_moreMenu->insertSeparator(before));
}


void MainWindow::Impl::onOpenBook() {
    // 打开书册:同一个打开对话框,默认选中压缩包过滤(漫画 / 绘本多为 cbz、zip 等)。
    if (!m_ctx || m_editPromptActive || m_saveInProgress) return;
    QStringList pats;
    if (auto* reg = m_ctx->imageSources())
        for (const QString& e : reg->supportedExtensions())
            pats << (QStringLiteral("*.") + e);
    pats.removeDuplicates();
    const QString filter =
        qtTrId("图片 (%1);;压缩包 (*.zip *.cbz *.rar *.cbr *.7z *.cb7);;所有文件 (*)")
            .arg(pats.join(' '));
    QString selected = filter.section(QStringLiteral(";;"), 1, 1);
    const QString path = QFileDialog::getOpenFileName(q, qtTrId("打开书册"), {}, filter,
                                                      &selected);
    if (!path.isEmpty()) openPath(path);
}


void MainWindow::Impl::toggleReadDirection() {
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr) {
        const bool rtl = cfg->get(QStringLiteral("dualPage/direction"), QStringLiteral("ltr"))
                             .toString() == QLatin1String("rtl");
        cfg->set(QStringLiteral("dualPage/direction"),
                 rtl ? QStringLiteral("ltr") : QStringLiteral("rtl"));
    }
    refreshReaderActions();
}


void MainWindow::Impl::onGoToPage() {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    if (!nav || nav->count() < 2) return;
    const QStringList entries = nav->entries();
    bool ok = false;
    const int page = QInputDialog::getInt(q, qtTrId("跳页"), qtTrId("跳到第几张"),
                                          nav->index() + 1, 1, int(entries.size()), 1, &ok);
    if (!ok || page < 1 || page > entries.size() || page == nav->index() + 1) return;
    // 与缩略图点击同一条路:文件夹按路径定位,压缩包内按页路径跳页。
    openPath(entries.at(page - 1));
}


void MainWindow::Impl::setCurrentRating(int rating) {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    if (!m_cull || !doc || !doc->isOpen() || (nav && nav->isArchiveContext())) return;
    const QString path = doc->currentPath();
    if (path.isEmpty()) return;
    rating = std::clamp(rating, 0, 5);
    m_cull->setRating(path, rating);
    m_ratingPath = path;
    m_ratingValue = rating;
    refreshReaderActions();
    if (m_statusBar)
        notify(rating > 0 ? qtTrId("已评 %1 星").arg(rating)
                                            : qtTrId("已清除评分"));
}


void MainWindow::Impl::refreshReaderActions() {
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    const bool open = doc && doc->isOpen();
    if (m_readDirAct) {
        const bool rtl = cfg && cfg->get(QStringLiteral("dualPage/direction"),
                                         QStringLiteral("ltr")).toString()
                                    == QLatin1String("rtl");
        const QString dir = rtl ? qtTrId("右 → 左") : qtTrId("左 → 右");
        m_readDirAct->setProperty("modeText", dir);
        m_readDirAct->setText(qtTrId("阅读方向：%1").arg(dir));
    }
    if (m_coverAloneAct) {
        const QSignalBlocker block(m_coverAloneAct);
        m_coverAloneAct->setChecked(
            !cfg || cfg->get(QStringLiteral("dualPage/coverAlone"), true).toBool());
    }
    const int index = nav ? nav->index() : -1;
    const int count = nav ? nav->count() : 0;
    if (m_goToPageAct) {
        m_goToPageAct->setProperty("modeText", open && index >= 0 && count > 0
            ? QStringLiteral("%1 / %2").arg(index + 1).arg(count) : qtTrId("页码"));
        m_goToPageAct->setEnabled(open && count > 1);
    }
    // 评分:换图才重读 CullStore(配置里的 JSON);压缩包内是临时页路径,不可评。
    const QString path = open ? doc->currentPath() : QString();
    const bool rateable = !path.isEmpty() && !(nav && nav->isArchiveContext());
    if (!rateable) {
        m_ratingPath.clear();
        m_ratingValue = 0;
    } else if (path != m_ratingPath && m_cull) {
        m_cull->reload();
        m_ratingPath = path;
        m_ratingValue = m_cull->record(path).rating;
    }
    for (int rating = 0; rating < m_rateActs.size(); ++rating) {
        QAction* rate = m_rateActs.at(rating);
        rate->setEnabled(rateable);
        if (rate->isCheckable()) rate->setChecked(rateable && rating == m_ratingValue);
    }
    if (m_ratingStars) {
        m_ratingStars->setRating(m_ratingValue);
        m_ratingStars->setEnabled(rateable);
    }
    refreshModeTools();   // 动态文字(方向 / 页码)不发 changed,这里统一同步
}


QList<QAction*> MainWindow::Impl::modeContextActions() const {
    QList<QAction*> actions;
    for (const ModeToolItem& item : janus::ui::modeContextActions(m_usageMode)) {
        QAction* target = item.command ? m_commandActions.value(QLatin1String(item.command))
                                       : m_dailyActions.value(QLatin1String(item.action));
        if (target) actions.append(target);
    }
    return actions;
}


void MainWindow::Impl::openQuickEditToolManager(const QString& pluginId) {
    q->onPluginHub();
    if (m_pluginHub) m_pluginHub->focusPlugin(pluginId);
}


void MainWindow::Impl::retintQuickBar() {
    // 主工具栏在 chrome 底上:普通按钮正文色,悬停经 QIcon::Active 换强调
    // 字色 accent.ink(Link;青填充当图标只有 1.5:1);编辑按钮在强调填充上
    // 用填充上的字色。DPR 变化同样经此按新倍率重渲保持锐利。
    const QColor c = q->palette().color(QPalette::WindowText);
    const QColor hover = q->palette().color(QPalette::Link);
    // Group members need icons even when they have no standalone button.
    // Updating the shared action also refreshes an available group primary.
    if (m_usageMode == UsageMode::Daily) {
        const DailyToolbarLayout& activeDaily = m_customModeId.isEmpty()
            ? m_dailyToolbarLayout : m_modeToolbarLayout;
        for (const auto& position : activeDaily.positions) {
            if (position.size() < 2) continue;
            for (const auto& id : position) {
                auto* action = m_dailyActions.value(id);
                if (!action) continue;
                const QString iconId = action->property("dailyToolbarIcon").toString();
                QIcon icon = IconRepository::icon(iconId, c, 18);
                if (!icon.isNull())
                    icon.addPixmap(IconRepository::pixmap(iconId, hover, 18), QIcon::Active);
                action->setIcon(icon);
            }
        }
    }
    for (auto it = m_quickBtnIcons.cbegin(); it != m_quickBtnIcons.cend(); ++it) {
        const bool isEdit = it.key() == m_quickEditButton;
        const QColor foreground = isEdit ? q->palette().color(QPalette::HighlightedText) : c;
        QIcon icon = IconRepository::icon(it.value(), foreground, 18);
        if (!icon.isNull())
            icon.addPixmap(IconRepository::pixmap(it.value(), isEdit ? foreground : hover, 18), QIcon::Active);
        if (isEdit)
            icon.addPixmap(IconRepository::pixmap(
                it.value(), q->palette().color(QPalette::Disabled, QPalette::WindowText), 18),
                QIcon::Disabled);
        if (QAction* action = it.key()->defaultAction()) action->setIcon(icon);
        else it.key()->setIcon(icon);
    }
    // 模式工具组的成员:组按钮显示的是当前主按钮成员的图标。
    for (const ModeToolEntry& entry : std::as_const(m_modeTools)) {
        for (const QPointer<QAction>& member : entry.members) {
            const QString iconId = member ? member->property("modeToolIcon").toString() : QString();
            if (iconId.isEmpty()) continue;
            QIcon icon = IconRepository::icon(iconId, c, 18);
            if (!icon.isNull())
                icon.addPixmap(IconRepository::pixmap(iconId, hover, 18), QIcon::Active);
            member->setIcon(icon);
        }
    }
    if (m_ratingStars)
        m_ratingStars->setColors(q->palette().color(QPalette::Link),
                                 q->palette().color(QPalette::PlaceholderText));
    if (m_modeMenu) {
        // 模式菜单行:模式图标随主题正文色(当前模式由勾选标明)。
        const QColor textColor = m_modeMenu->palette().color(QPalette::WindowText);
        for (QAction* action : m_modeMenu->actions()) {
            const QString iconId = action->property("dailyToolbarIcon").toString();
            if (!iconId.isEmpty()) action->setIcon(IconRepository::icon(iconId, textColor, 18));
        }
    }
    if (m_quickEditMenu) {
        const QColor textColor = m_quickEditMenu->palette().color(QPalette::WindowText);
        for (const auto& tool : quickEditTools(m_usageMode)) {
            if (QAction* action = m_quickEditActions.value(QString::fromLatin1(tool.commandId)))
                action->setIcon(IconRepository::icon(QString::fromLatin1(tool.icon), textColor, 18));
        }
    }
    if (m_tabBar) m_tabBar->retintIcons(c, q->devicePixelRatioF());
}


janus::plugin::ThemeMode MainWindow::Impl::chromeThemeMode() const {
    auto* ts = (m_ctx && m_ctx->services())
        ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr;
    return ts ? ts->mode() : janus::plugin::ThemeMode::Light;
}


void MainWindow::Impl::applyChromeTheme() {
    using janus::uikit::MetalBar;
    const auto mode = chromeThemeMode();
    const auto title = janus::uikit::metalBarPalette(MetalBar::Title, mode);
    if (m_titleBarDecor) m_titleBarDecor->setPalette(title);
    if (m_statusBar)
        m_statusBar->setMetalPalette(janus::uikit::metalBarPalette(MetalBar::Status, mode));
    if (m_brand) m_brand->setBadgeColors(title.badge, title.badgeRing);
    if (const auto chrome = UiShellRegistry::windowChromeBridge();
        chrome && chrome->usesCustomFramelessChrome() && chrome->usesNativeTrafficLights()
        && (!m_ctx || !m_ctx->config()
            || m_ctx->config()->get(QStringLiteral("ui/macos/nativeTitleBarFusion"), true).toBool())) {
        if (const WId wid = q->internalWinId()) {
            chrome->applyFramelessChrome(
                platform::makeNativeWindowHandle(wid),
                mode == janus::plugin::ThemeMode::Dark);
        }
    }
    syncMacTitleBarText();
}


void MainWindow::Impl::syncWindowControlsHeight() {
    // QMenuBar 不垂直居中菜单项:项从顶边起排,栏高 = 项高 + 底部 1px
    // (SH_MainWindow_SpaceBelowMenuBar)。窗控取菜单项高度,与菜单文字同一中线、
    // 悬停底贴齐菜单项;底部 1px 留给金属栏交界线。按字高另算会差 1–2px。
    // 菜单项高度按 QMenuBarPrivate::calcActionRects 同法现算(不读菜单栏缓存的
    // 布局):字体 / 样式一变即同步得到新值,窗控在首次显示前就定好尺寸,
    // 不会在显示后再触发一轮重排(那会把画布视口尺寸再改一次)。
    if (!m_winControls) return;
    QMenuBar* bar = q->menuBar();
    const QFontMetrics fm = bar->fontMetrics();
    int height = 0;
    for (QAction* act : bar->actions()) {
        if (!act->isVisible() || act->isSeparator() || act->text().isEmpty()) continue;
        QStyleOptionMenuItem opt;
        opt.initFrom(bar);
        opt.menuRect = bar->rect();
        opt.menuItemType = QStyleOptionMenuItem::Normal;
        opt.checkType = QStyleOptionMenuItem::NotCheckable;
        opt.text = act->text();
        const QSize text = fm.size(Qt::TextShowMnemonic, act->text());
        height = std::max(height, bar->style()->sizeFromContents(
                                      QStyle::CT_MenuBarItem, &opt, text, bar).height());
    }
    if (height > 0) m_winControls->setBarHeight(height);
}


void MainWindow::Impl::toggleThemeMode() {
    if (!m_ctx || !m_ctx->services()) return;
    auto* ts = m_ctx->services()->get<janus::plugin::IThemeService>();
    if (!ts) return;
    setThemeChoice(ts->mode() == janus::plugin::ThemeMode::Dark ? ThemeChoice::Light
                                                                : ThemeChoice::Dark);
}


void MainWindow::Impl::setThemeChoice(ThemeChoice choice) {
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    auto* ts = (m_ctx && m_ctx->services())
        ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr;
    const bool follow = choice == ThemeChoice::System;
    if (cfg) {
        cfg->set(QStringLiteral("ui/theme/followSystem"), follow);
        cfg->set(QStringLiteral("ui/theme/followMode"), choice == ThemeChoice::Mode);
    }
    if (choice == ThemeChoice::Mode) {
        applyUsageModeTheme();
        syncThemeMenu();
        return;
    }
    const bool dark = follow
        ? QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark
        : choice == ThemeChoice::Dark;
    if (ts) ts->setMode(dark ? janus::plugin::ThemeMode::Dark : janus::plugin::ThemeMode::Light);
    syncThemeMenu();
}


void MainWindow::Impl::syncThemeMenu() {
    if (!m_themeMenu) return;
    const auto actions = m_themeMenu->actions();
    if (actions.size() < 4) return;
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    auto* ts = (m_ctx && m_ctx->services())
        ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr;
    const bool follow = cfg && cfg->get(QStringLiteral("ui/theme/followSystem"), false).toBool();
    const bool dark = ts && ts->mode() == janus::plugin::ThemeMode::Dark;
    actions[themeFollowsUsageMode() ? 0 : follow ? 3 : dark ? 2 : 1]->setChecked(true);
}


bool MainWindow::Impl::themeFollowsUsageMode() const {
    // 旧配置没有这个键:一律按跟随模式(用户 2026-10-29 定的新默认,也压过以前选的跟随系统);
    // 之后手选绿白 / 红黑 / 跟随系统才写 false。
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    return cfg && cfg->get(QStringLiteral("ui/theme/followMode"), true).toBool();
}


void MainWindow::Impl::applyUsageModeTheme() {
    if (!themeFollowsUsageMode()) return;
    auto* ts = (m_ctx && m_ctx->services())
        ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr;
    if (!ts) return;
    if (!m_customModeId.isEmpty() && m_ctx && m_ctx->config()) {
        const auto customs = CustomUsageModeStore::fromVariant(
            m_ctx->config()->get(QStringLiteral("ui/customUsageModes")));
        ts->setMode(themeForStoredUsageMode(m_customModeId, customs));
        return;
    }
    ts->setMode(themeForUsageMode(m_usageMode));
}

}  // namespace janus::ui
