#include <QCoreApplication>
#include "janus/ui/MainWindow.h"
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
#include "janus/ui/IconRepository.h"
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

#ifdef Q_OS_WIN
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <windowsx.h>
#  include <dwmapi.h>
#endif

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
#include "janus/ui/IImageEditUiService.h"
#include "janus/ui/IDocumentChangeUiService.h"
#include "janus/ui/IThumbnailStripUiService.h"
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

namespace {

// Observe modal/window lifecycle without globally re-running MainWindow's
// existing widget event filters. The controller owns this observer, so it is
// removed before EditorSession or ImageView can be destroyed.
class PixelResidencyWindowObserver final : public QObject {
public:
    PixelResidencyWindowObserver(std::function<void(bool)> changed, QObject* parent)
        : QObject(parent), m_changed(std::move(changed)) { qApp->installEventFilter(this); }
protected:
    bool eventFilter(QObject* object, QEvent* event) override {
        if (event->type() == QEvent::Show || event->type() == QEvent::Hide
            || event->type() == QEvent::WindowStateChange) {
            if (auto* widget = qobject_cast<QWidget*>(object); widget && widget->isWindow())
                m_changed(event->type() == QEvent::Show && widget->isModal());
        }
        return false;
    }
private:
    std::function<void(bool)> m_changed;
};

constexpr int kWindowStateVersion = 1;
constexpr auto kWindowGeometryKey = "ui/windowGeometry";
constexpr auto kWindowGeometryPolicyKey = "ui/windowGeometryPolicy";
constexpr auto kWindowStateKey = "ui/windowState";
constexpr auto kLastDocumentKey = "session/lastDocument";
constexpr auto kLastZoomKey = "session/lastZoom";
constexpr auto kLastRotationKey = "session/lastRotation";
constexpr auto kLastFlipHKey = "session/lastFlipH";
constexpr auto kLastFlipVKey = "session/lastFlipV";
constexpr auto kOpenTabsKey  = "session/openTabs";
constexpr int kThumbSizeDefault = 96;
constexpr int kThumbSizeMin     = 32;
constexpr int kThumbSizeMax     = 256;
constexpr auto kThumbSizeKey    = "ui/thumbnailSize";
constexpr auto kHudEnabledKey   = "ui/hudEnabled";
constexpr int  kRecentMenuMax   = 12;   // 最近文件子菜单最多直显条数（更多见浏览历史）

// Existing editing plugins synchronously request pixels. Keep that ABI while
// doing exact file I/O on a worker. Only immutable leases cross the thread;
// the caller validates its editor/document ticket after the nested event loop.
template<class Work>
auto restorePixelLease(QWidget* window, const QString& fileName, Work work)
    -> std::optional<decltype(work(static_cast<const std::atomic_bool*>(nullptr)))> {
    using Result = decltype(work(static_cast<const std::atomic_bool*>(nullptr)));
    const QPointer<QWidget> owner(window);
    const auto canceled = std::make_shared<std::atomic_bool>(false);
    QEventLoop loop;
    QFutureWatcher<Result> watcher; // No parent: destroying the window must not delete stack objects.
    // B3-15:没有字节级进度来源 → 不确定型;正文只写文件名(设计的用途说明不放,规则 6)。
    QPointer<janus::ui::ProgressDialog> progress = new janus::ui::ProgressDialog(
        qtTrId("恢复完整像素"), qtTrId("正在恢复完整像素"), window);
    progress->setObjectName(QStringLiteral("exactPixelRestoreProgress"));
    progress->setSub(fileName);
    progress->setMinimumDuration(150);
    QObject::connect(progress, &janus::ui::ProgressDialog::canceled, &loop, [&] {
        canceled->store(true, std::memory_order_relaxed);
        loop.quit();
    });
    QObject::connect(window, &QObject::destroyed, &loop, [&] {
        canceled->store(true, std::memory_order_relaxed);
        loop.quit();
    });
    QObject::connect(&watcher, &QFutureWatcher<Result>::finished, &loop, &QEventLoop::quit);
    watcher.setFuture(QtConcurrent::run([work = std::move(work), canceled] {
        return work(canceled.get());
    }));
    // Dispatch completion through the event loop, even for a tiny file; queued
    // close/cancel/navigation events can invalidate the operation before commit.
    loop.exec();
    if (progress) delete progress.data();
    if (!owner || canceled->load(std::memory_order_relaxed) || !watcher.isFinished()) {
        canceled->store(true, std::memory_order_relaxed);
        return std::nullopt;
    }
    try { return watcher.result(); }
    catch (...) { return std::nullopt; }
}

QList<QRect> availableScreenGeometries() {
    QList<QRect> geometries;
    const QScreen* primary = QGuiApplication::primaryScreen();
    if (primary) geometries.push_back(primary->availableGeometry());
    for (const QScreen* screen : QGuiApplication::screens()) {
        if (!screen || screen == primary) continue;
        geometries.push_back(screen->availableGeometry());
    }
    return geometries;
}

struct QuickEditTool {
    const char* commandId;
    const char* pluginId;
    const char* title;
    const char* icon;
    int         group = -1;   // B6-01:修图与创作模式的分组(-1 = 不分组)
};
constexpr QuickEditTool kQuickEditTools[] = {
    {"com.janus.geometry.crop-rotate", "com.janus.geometry", QT_TRID_NOOP("裁剪…"), "crop"},
    {"com.janus.resize.dialog", "com.janus.resize", QT_TRID_NOOP("调整尺寸…"), "resize"},
    {"com.janus.annotation.workbench", "com.janus.annotation", QT_TRID_NOOP("标注…"), "annotate"},
    {"com.janus.mosaic.workbench", "com.janus.mosaic", QT_TRID_NOOP("马赛克…"), "mosaic"},
    {"com.janus.ocr.extract", "com.janus.ocr", QT_TRID_NOOP("提取文字（OCR）…"), "type"},
};
// B6-01 / M4「修图与创作」:编辑菜单展开为三组(基础调整 · 效果与叠加 · AI 修图)。
constexpr QuickEditTool kCreateEditTools[] = {
    {"com.janus.geometry.crop-rotate", "com.janus.geometry", QT_TRID_NOOP("裁剪 / 旋转…"), "crop", 0},
    {"com.janus.resize.dialog", "com.janus.resize", QT_TRID_NOOP("调整尺寸…"), "resize", 0},
    {"com.janus.color-adjust.dialog", "com.janus.color-adjust", QT_TRID_NOOP("调色…"), "adjust", 0},
    {"com.janus.auto-enhance.retinex", "com.janus.auto-enhance", QT_TRID_NOOP("自动增强"), "enhance", 0},
    {"com.janus.filters.dialog", "com.janus.filters", QT_TRID_NOOP("滤镜库…"), "filter", 0},
    {"com.janus.redeye.fix", "com.janus.redeye", QT_TRID_NOOP("红眼消除…"), "redeye", 0},
    {"com.janus.annotation.workbench", "com.janus.annotation", QT_TRID_NOOP("标注…"), "annotate", 1},
    {"com.janus.mosaic.workbench", "com.janus.mosaic", QT_TRID_NOOP("马赛克…"), "mosaic", 1},
    {"com.janus.watermark.dialog", "com.janus.watermark", QT_TRID_NOOP("添加水印…"), "watermark", 1},
    {"com.janus.frame.dialog", "com.janus.frame", QT_TRID_NOOP("加边框…"), "border", 1},
    {"com.janus.collage.create", "com.janus.collage", QT_TRID_NOOP("图片拼接…"), "collage", 1},
    {"com.janus.palette.extract", "com.janus.palette", QT_TRID_NOOP("调色板提取…"), "palette", 1},
    {"com.janus.ai-matting.remove-background", "com.janus.ai-matting", QT_TRID_NOOP("抠图 / 移除背景…"), "ai", 2},
    {"com.janus.ai-upscale.dialog", "com.janus.ai-upscale", QT_TRID_NOOP("AI 超分辨率…"), "ai", 2},
    {"com.janus.ai-inpaint.dialog", "com.janus.ai-inpaint", QT_TRID_NOOP("AI 消除…"), "ai", 2},
};
struct QuickEditGroup { const char* title; const char* icon; };
constexpr QuickEditGroup kCreateEditGroups[] = {
    {QT_TRID_NOOP("基础调整"), "adjust"},
    {QT_TRID_NOOP("效果与叠加"), "stack"},
    {QT_TRID_NOOP("AI 修图"), "ai"},
};

std::span<const QuickEditTool> quickEditTools(janus::ui::UsageMode mode) {
    if (mode == janus::ui::UsageMode::Create) return kCreateEditTools;
    return kQuickEditTools;
}

using janus::ui::DailyToolbarLayout;
using janus::ui::DailyToolbarLayoutModel;

QSize documentPixelSize(janus::core::IDocumentSession* document) {
    if (!document) return {};
    if (auto* tiled = dynamic_cast<janus::core::IPyramidDocumentSession*>(document)) {
        if (const auto pyramid = tiled->currentPyramid()) {
            const auto levels = pyramid->levelSizes();
            if (!levels.isEmpty()) return levels.first();
        }
    }
    return document->currentImage().size();
}

// Windows 上解码器、缩略图 worker 或防病毒软件可能短暂持有不共享
// DELETE 的句柄。用定时器分散重试，避免在 GUI 线程 sleep 近 1 秒。
// context 销毁时 Qt 会取消尚未投递的回调，因此闭窗后不会触发悬空 this。
void scheduleFileOperationRetries(QObject* context,
                                  int attemptsRemaining,
                                  std::function<bool()> attempt,
                                  std::function<void(bool)> complete) {
    if (attemptsRemaining <= 0) {
        complete(false);
        return;
    }
    QTimer::singleShot(100, context,
        [context, attemptsRemaining, attempt = std::move(attempt),
         complete = std::move(complete)]() mutable {
            if (attempt()) {
                complete(true);
                return;
            }
            scheduleFileOperationRetries(context, attemptsRemaining - 1,
                                         std::move(attempt), std::move(complete));
        });
}

// 缩略图绘制：上方图片、下方文件名，格子大小由 setCellSize() 动态调节。
class ThumbnailDelegate final : public QStyledItemDelegate {
public:
    // B3-09 缩略格配色(随主题由 MainWindow 喂):格底 / 当前 / 悬停、三种描边、两级字。
    struct Colors {
        QColor cell{0xE9, 0xE9, 0xEC};
        QColor current{0xDD, 0xF7, 0xFC};
        QColor hover{Qt::white};
        QColor hair{0xE2, 0xE2, 0xE6};
        QColor hairHover{0x62, 0x68, 0x76};
        QColor ring{0x00, 0x89, 0xC7};
        QColor text{0x12, 0x17, 0x22};
        QColor text2{0x4B, 0x51, 0x61};
        QColor text3{0x8A, 0x8F, 0x9B};
        QColor danger{0xC0, 0x39, 0x1B};
    };

    explicit ThumbnailDelegate(QObject* parent) : QStyledItemDelegate(parent) {}

    void setCellSize(int sz) { m_size = qBound(kThumbSizeMin, sz, kThumbSizeMax); }
    int  cellSize() const noexcept { return m_size; }
    void setColors(const Colors& c) { m_colors = c; }

    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override {
        return QSize(m_size, m_size);
    }

    void paint(QPainter* p, const QStyleOptionViewItem& opt,
               const QModelIndex& index) const override {
        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        p->setRenderHint(QPainter::SmoothPixmapTransform, true);

        const QRect cell = opt.rect;
        const bool current = opt.state & QStyle::State_Selected;
        const bool hover = opt.state & QStyle::State_MouseOver;
        // 文件名条(格 ≥ 56 才有):等宽 10px 一行,高度按字体度量派生。
        const int textH = (m_size >= 56) ? qMin(m_nameFm.height() + 4, m_size / 3) : 0;
        const QRectF frame = QRectF(cell.adjusted(3, 3, -3, -(textH + 3)));
        const qreal radius = m_size >= 96 ? 6.0 : 4.0;
        // B3-09:格底(当前 = accent-soft、悬停 = raised、其余 = 格底灰)+ 描边(当前 2px 强调环、
        // 悬停次级字色、其余发丝)。
        p->setPen(Qt::NoPen);
        p->setBrush(current ? m_colors.current : hover ? m_colors.hover : m_colors.cell);
        p->drawRoundedRect(frame, radius, radius);
        const QPixmap pm = index.data(Qt::DecorationRole).value<QPixmap>();
        if (!pm.isNull()) {
            const QRect imageR = frame.toRect().adjusted(3, 3, -3, -3);
            QSize sz = pm.size();
            sz.scale(imageR.size(), Qt::KeepAspectRatio);
            QRect target(QPoint(0, 0), sz);
            target.moveCenter(imageR.center());
            p->drawPixmap(target, pm);
            paintFormatBadge(p, frame, index.data(Qt::DisplayRole).toString());
        } else if (index.data(janus::ui::ThumbnailModel::FailedRole).toBool()) {
            paintFailed(p, frame);
        } else {
            paintLoading(p, frame);
        }
        p->setBrush(Qt::NoBrush);
        if (current) {
            p->setPen(QPen(m_colors.ring, 2));
            p->drawRoundedRect(frame.adjusted(1, 1, -1, -1), radius, radius);
        } else {
            p->setPen(QPen(hover ? m_colors.hairHover : m_colors.hair, 1));
            p->drawRoundedRect(frame.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
        }

        if (textH > 0) {
            const QString name = index.data(Qt::DisplayRole).toString();
            if (!name.isEmpty()) {
                const QRect textR(cell.left() + 4, cell.bottom() - textH - 1, cell.width() - 8, textH);
                p->setFont(current ? m_nameFontBold : m_nameFont);
                p->setPen(current ? m_colors.text : m_colors.text2);
                p->drawText(textR, Qt::AlignLeft | Qt::AlignVCenter,
                            (current ? m_nameFmBold : m_nameFm)
                                .elidedText(name, Qt::ElideRight, textR.width()));
            }
        }
        p->restore();
    }

private:
    // B3-09 角标:RAW / GIF 格式签(格 ≥ 96 才画,深底白字,左上)。
    void paintFormatBadge(QPainter* p, const QRectF& frame, const QString& name) const {
        if (m_size < 96) return;
        static const QSet<QString> kRaw{
            QStringLiteral("cr2"), QStringLiteral("cr3"), QStringLiteral("crw"), QStringLiteral("nef"),
            QStringLiteral("nrw"), QStringLiteral("arw"), QStringLiteral("sr2"), QStringLiteral("srf"),
            QStringLiteral("dng"), QStringLiteral("raf"), QStringLiteral("orf"), QStringLiteral("rw2"),
            QStringLiteral("rwl"), QStringLiteral("pef"), QStringLiteral("srw"), QStringLiteral("x3f"),
            QStringLiteral("3fr"), QStringLiteral("iiq"), QStringLiteral("raw")};
        const QString suffix = QFileInfo(name).suffix().toLower();
        const QString badge = kRaw.contains(suffix) ? QStringLiteral("RAW")
            : suffix == QLatin1String("gif") ? QStringLiteral("GIF") : QString();
        if (badge.isEmpty()) return;
        const QFontMetrics& fm = m_nameFmBold;
        const QRectF r(frame.left() + 4, frame.top() + 4, fm.horizontalAdvance(badge) + 8, 14);
        p->setPen(Qt::NoPen);
        p->setBrush(QColor(18, 20, 23, 204));
        p->drawRoundedRect(r, 3, 3);
        p->setFont(m_nameFontBold);
        p->setPen(QColor(0xF2, 0xF2, 0xF4));
        p->drawText(r, Qt::AlignCenter, badge);
    }

    // 解不出:危险色的「破图」图标,格够大时下面写「无法解码」。
    void paintFailed(QPainter* p, const QRectF& frame) const {
        const qreal side = std::min<qreal>(18, frame.height() / 3);
        const QRectF icon(frame.center().x() - side / 2, frame.center().y() - side * 0.8, side, side * 0.78);
        p->setPen(QPen(m_colors.danger, 1.4));
        p->setBrush(Qt::NoBrush);
        p->drawRect(icon);
        const QRectF cross = icon.adjusted(side * 0.25, side * 0.2, -side * 0.25, -side * 0.2);
        p->drawLine(cross.topLeft(), cross.bottomRight());
        p->drawLine(cross.topRight(), cross.bottomLeft());
        if (m_size < 56) return;
        p->setFont(m_nameFont);
        p->drawText(QRectF(frame.left(), icon.bottom() + 2, frame.width(), m_nameFm.height()),
                    Qt::AlignHCenter | Qt::AlignTop, qtTrId("无法解码"));
    }

    // 还没解出来:一道斜向的浅色光带(静态,不做动画免得一直重绘),格够大时写「加载中…」。
    void paintLoading(QPainter* p, const QRectF& frame) const {
        QLinearGradient band(frame.topLeft(), frame.bottomRight());
        band.setColorAt(0.30, QColor(127, 127, 135, 0));
        band.setColorAt(0.50, QColor(127, 127, 135, 46));
        band.setColorAt(0.70, QColor(127, 127, 135, 0));
        p->setPen(Qt::NoPen);
        p->setBrush(band);
        p->drawRoundedRect(frame.adjusted(1, 1, -1, -1), 5, 5);
        if (m_size < 56) return;
        p->setFont(m_nameFont);
        p->setPen(m_colors.text3);
        p->drawText(frame.adjusted(0, 0, 0, -6), Qt::AlignHCenter | Qt::AlignBottom, qtTrId("加载中…"));
    }

    // 文件名:等宽 10px,当前格加粗;字体与度量在构造时建好,绘制时不再新建(规则 5)。
    static QFont nameFont(bool bold) {
        QFont f;
        f.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"),
                       QStringLiteral("Consolas"), QStringLiteral("Microsoft YaHei UI")});
        f.setPixelSize(10);
        if (bold) f.setWeight(QFont::DemiBold);
        return f;
    }

    int m_size = kThumbSizeDefault;
    Colors m_colors;
    QFont m_nameFont = nameFont(false);
    QFont m_nameFontBold = nameFont(true);
    QFontMetrics m_nameFm{m_nameFont};
    QFontMetrics m_nameFmBold{m_nameFontBold};
};

}  // namespace

namespace janus::ui {

namespace {
// 菜单栏下的子菜单(含插件锚点建的)沿用 MenuBarMenu 的无图标画法。
QMenu* addMenuBarSubmenu(QMenu* parent, const QString& title) {
    if (auto* menu = qobject_cast<MenuBarMenu*>(parent)) return menu->addSubmenu(title);
    return parent->addMenu(title);
}

// 本模式可上工具栏的全部工具:默认工具在前,默认隐藏的备选在后(设计稿 B2-06)。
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
}  // namespace

class ThumbnailStripUiService final : public QObject, public IThumbnailStripUiService {
public:
    explicit ThumbnailStripUiService(MainWindow* window) : QObject(window), m_window(window) {}

    bool addControl(const QString& id, QWidget* widget) override;
    bool removeControl(const QString& id) override;
    void refresh() override;
    void setThumbnailSize(int px) override;
    int  thumbnailSize() const override;

private:
    QPointer<MainWindow> m_window;
};

bool ThumbnailStripUiService::addControl(const QString& id, QWidget* widget) {
    return m_window ? m_window->addThumbnailControl(id, widget) : false;
}

bool ThumbnailStripUiService::removeControl(const QString& id) {
    return m_window ? m_window->removeThumbnailControl(id) : false;
}

void ThumbnailStripUiService::refresh() {
    if (m_window) {
        m_window->syncThumbnails();
        m_window->updateStatus();
    }
}

void ThumbnailStripUiService::setThumbnailSize(int px) {
    if (m_window) m_window->setThumbnailSize(px);
}

int ThumbnailStripUiService::thumbnailSize() const {
    return m_window ? m_window->thumbnailSize() : kThumbSizeDefault;
}

// P11：编辑类插件的显示图通道（IImageEditUiService 的窗口侧实现）。
class ImageEditUiService final : public QObject, public IImageEditUiService,
                                 public IDocumentChangeUiService {
public:
    explicit ImageEditUiService(MainWindow* window) : QObject(window), m_window(window) {}

    bool confirmDocumentChange() override {
        return QThread::currentThread() == thread() && m_window
            && m_window->confirmLeaveEditedImage();
    }

    bool confirmDocumentChangeTo(const QString& targetName) override {
        return QThread::currentThread() == thread() && m_window
            && m_window->confirmLeaveEditedImage(targetName);
    }

    QImage currentImage() const override {
        if (QThread::currentThread() != thread() || !m_window) return {};
        const auto full = m_window->ensureFullCurrentImage();
        return full.fullAvailable ? full.image : QImage();
    }

    bool applyImage(const QImage& image) override {
        // Compatibility for immediate GUI actions, not delayed work.
        if (image.isNull()) return false;
        const QPointer<ImageEditUiService> self(this);
        const auto snapshot = captureSnapshot();
        return self && snapshot.isValid() && self->applyImage(image, snapshot.version);
    }

    janus::core::EditorSnapshot captureSnapshot() const override {
        if (QThread::currentThread() != thread() || !m_window) return {};
        const QPointer<MainWindow> window(m_window);
        const auto full = window->ensureFullCurrentImage();
        if (!window || !full.fullAvailable) return {};
        if (window->m_view)
            if (auto* animation = window->m_view->animPlayback()) animation->pause();
        auto* doc = window->m_ctx ? window->m_ctx->document() : nullptr;
        const auto metadata = doc ? window->m_editorSession->recoverableSnapshot(doc->stateRevision())
                                  : janus::core::EditorPixelSnapshot{};
        if (!metadata.isValid() || metadata.version != full.version) return {};
        // Preserve the plugin ABI. Only this returned snapshot owns the
        // materialized pixels; backed-only session/history owners stay released.
        return {full.image, metadata.path, metadata.page, metadata.fullResolution,
                metadata.animated, metadata.version};
    }

    bool isCurrent(const janus::core::EditorVersion& expected) const override {
        if (QThread::currentThread() != thread() || !m_window
            || m_window->m_editorSourceChanging) return false;
        auto* doc = m_window->m_ctx ? m_window->m_ctx->document() : nullptr;
        return doc && doc->isOpen()
            && m_window->m_editorSession->isCurrent(expected, doc->stateRevision());
    }

    bool applyImage(const QImage& image, const janus::core::EditorVersion& expected) override {
        return isCurrent(expected) && m_window->applyEditorImage(image, expected);
    }

    bool applyRaster(const QImage& image, const QString& title, const QString& detail,
                     const janus::core::EditorVersion& expected) override {
        if (!isCurrent(expected) || image.isNull()) return false;
        janus::core::EditStep step;
        step.kind = janus::core::EditStep::Kind::Raster;
        step.title = title;
        step.detail = detail;
        return m_window->applyEditorImage(image, expected, &step);
    }

    bool applyOperation(const QString& opId, const QVariantMap& params, const QImage& result,
                        const janus::core::EditorVersion& expected) override {
        if (!isCurrent(expected) || result.isNull()) return false;
        janus::core::EditStep step;
        if (const auto* op = m_window->m_editHistory ? m_window->m_editHistory->operation(opId) : nullptr) {
            step.opId = opId;
            step.opVersion = op->version();
            step.params = params;
            step.title = op->titleFor(params);
            step.detail = op->summarize(params);
        } else {   // 操作没注册(插件版本不配套):退成像素步骤,至少能撤销、能留下
            step.kind = janus::core::EditStep::Kind::Raster;
            step.title = opId;
        }
        return m_window->applyEditorImage(result, expected, &step);
    }

    bool undo() override {
        return QThread::currentThread() == thread() && m_window
            && m_window->moveEditorHistory(false);
    }
    bool redo() override {
        return QThread::currentThread() == thread() && m_window
            && m_window->moveEditorHistory(true);
    }

    void setRegionSelectionHint(const QString& action, const QString& hint,
                                const QString& iconId, int style) override {
        if (QThread::currentThread() != thread() || !m_window || !m_window->m_view) return;
        // 图标在这里按浮层强调色栅格化,画布本身不依赖图标库。
        const QPixmap icon = iconId.isEmpty() ? QPixmap()
            : janus::ui::IconRepository::pixmap(
                  iconId, janus::core::chromeColor(janus::core::ChromeToken::OverlayAccent,
                                                   m_window->chromeThemeMode()), 15);
        m_window->m_view->setCropHint(action, hint, icon, style);
    }

    bool beginRegionSelection(double aspectRatio,
                              std::function<void(const QRect&)> done) override {
        if (QThread::currentThread() != thread() || !m_window || !m_window->m_view || !done)
            return false;
        const QPointer<ImageEditUiService> self(this);
        const auto snapshot = captureSnapshot();
        if (!self || !snapshot.isValid()) {
            if (self && m_window && m_window->m_view) m_window->m_view->setCropHint({}, {}, {}, 0);
            return false;
        }
        ImageView* view = m_window->m_view;
        if (view->cropSelectionActive()) return false;   // 进行中的圈选保留自己的提示

        // 单次会话：选择或取消任一信号触发后即断开（以临时上下文对象承载连接）。
        auto* once = new QObject(view);
        QObject::connect(view, &ImageView::cropSelected, once,
                         [this, view, once, done, version = snapshot.version](const QRect& rect) {
                             QObject::disconnect(view, nullptr, once, nullptr);
                             done(isCurrent(version) ? rect : QRect());
                             once->deleteLater();
                         });
        QObject::connect(view, &ImageView::cropCanceled, once,
                         [view, once, done]() {
                             QObject::disconnect(view, nullptr, once, nullptr);
                             done(QRect());
                             once->deleteLater();
                         });
        view->beginCropSelection(aspectRatio);
        m_window->updatePixelResidency();
        if (!view->cropSelectionActive()) {   // 无图等原因未进入圈选
            view->setCropHint({}, {}, {}, 0);   // 提示不能留给下一次圈选
            once->deleteLater();
            return false;
        }
        return true;
    }

    // 新品牌(简报 §2.8 C):每套主题只有一个强调族,打开编辑工具不再换色。
    // 接口保留(插件 ABI),登记即接受、不改主题。
    void adoptEditorDialog(QWidget*) override {}

private:
    QPointer<MainWindow> m_window;
};

MainWindow::MainWindow(janus::core::ICoreContext* ctx,
                       janus::plugin::IPluginManager* pluginManager,
                       QWidget* parent)
    : QMainWindow(parent), m_ctx(ctx), m_pluginManager(pluginManager) {
    setWindowTitle(QStringLiteral("JanusPic[*]"));
    // 初始尺寸夹到当前屏可用区:4K 下作参考尺寸,小屏(如 1366×768 笔记本,
    // 工作区约 1366×728)下不超出而使标题栏/窗控出屏。
    {
        const QScreen* scr = screen();
        const QSize avail = scr ? scr->availableGeometry().size() : QSize(1200, 800);
        resize(qMin(1200, avail.width()), qMin(800, avail.height()));
    }
    setAcceptDrops(true);
    m_editorSession = std::make_unique<janus::core::EditorSession>();
    m_tabModel = std::make_unique<ViewerTabModel>();

    const bool gpuCanvas = m_ctx && m_ctx->config()
        && m_ctx->config()->get(QStringLiteral("perf/gpuCanvas"), false).toBool();
#ifdef Q_OS_WIN
    // D3D11 child rendering keeps the raster viewport and ordinary overlays.
    // Backend failure and unsupported sources fall back inside ImageView.
    m_view = new ImageView(this);
    m_view->setRhiCanvasEnabled(gpuCanvas);
#else
    const bool glCanvas = gpuCanvas && GpuProbe::supported();
    m_view = new ImageView(this, glCanvas ? new QOpenGLWidget : nullptr);
    if (glCanvas) m_view->setViewportUpdateMode(QGraphicsView::FullViewportUpdate);
#endif
    connect(m_view, &ImageView::animationFrameChanged, this, [this](const QImage& frame) {
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        if (doc) m_editorSession->animationFrame(frame, doc->stateRevision());
    });
    m_view->setObjectName(QStringLiteral("imageCanvas"));   // F35:E2E 反射定位
    if (m_ctx && m_ctx->services()) {                // 画布舞台底色随主题
        if (auto* ts = m_ctx->services()->get<janus::plugin::IThemeService>())
            m_view->setThemeService(ts);
    }
    setCentralWidget(m_view);   // 中央始终是 ImageView（测试/插件据此 qobject_cast）
    setStatusBar(m_statusBar = new JanusStatusBar(this));   // 定制状态栏（对齐设计稿）
    setupFramelessWindow();     // 无边框 + DWM 阴影(标题栏由 nativeEvent 抹除,自绘窗口控制接管)
    buildFindBar();             // P04 文件名搜索栏：顶部可隐藏工具条，默认隐藏
    connect(m_view, &ImageView::zoomChanged, this, &MainWindow::onZoomChanged);
    // F18 HUD 片2:播放体装/卸 → HUD 动画行重算;并重挂 playStateChanged
    // (live 点随播放/暂停)。适配器随播放体销毁,连接经收敛点重建,
    // 不缓存跨换图。
    connect(m_view, &ImageView::animationChanged, this, [this]() {
        disconnect(m_animHudConn);
        disconnect(m_animHudFpsConn);
        if (auto* ctrl = m_view->animPlayback()) {
            m_animHudConn = connect(
                ctrl, &AnimPlaybackController::playStateChanged, this,
                [this]() { updateHud(); });
            // 联审修正:变帧率动画的 HUD 帧率要随帧——但逐帧重建富文本太
            // 贵,仅当前帧名义延时变化才刷。
            m_animHudFpsConn = connect(
                ctrl, &AnimPlaybackController::frameIndexChanged, this,
                [this]() {
                    AnimPlaybackController* c =
                        m_view ? m_view->animPlayback() : nullptr;
                    if (!c) return;
                    const int d = c->currentDelayMs();
                    if (d != m_lastHudDelayMs) {
                        m_lastHudDelayMs = d;
                        updateHud();
                    }
                });
        }
        m_lastHudDelayMs = -1;
        updateHud();
    });

    // P05 取色画布浮层(.pick-readout):色板 + X,Y/RGB/HEX/HSL 四行,
    // 跟随光标(右下偏移,越界翻转),仅取色悬停时可见。
    m_pickReadout = new QLabel(m_view->viewport());
    m_pickReadout->setObjectName(QStringLiteral("pickReadout"));
    m_pickReadout->setTextFormat(Qt::RichText);
    // B3-04:画布浮层深底卡片(rgba(18,20,23,.88)、10 圆角、10 内距)。
    m_pickReadout->setStyleSheet(QStringLiteral(
        "QLabel#pickReadout { color:#F2F2F4; background:rgba(18,20,23,224); padding:10px;"
        " border-radius:10px; }"));
    m_pickReadout->hide();

    // P05 颜色拾取器信号
    connect(m_view, &ImageView::colorHovered, this,
            [this](const QColor& c, const QPoint& p, const QPoint& viewPos) {
        // 悬停去重:同像素同色跳过(高频 mouseMove 下避免 RichText 重排)。
        static QPoint lastPos(-1, -1);
        static QRgb lastRgb = 0;
        if (p == lastPos && c.rgba() == lastRgb) return;
        lastPos = p;
        lastRgb = c.rgba();
        if (m_statusBar) m_statusBar->setReadout(p, c);   // 右侧常驻读出（色板+颜色）
        m_pickColor = c;
        m_pickPixel = p;
        m_pickViewPos = viewPos;
        showPickCard(false);
        // 消息区保留文件信息行(B3-10):颜色读数只在右侧取色段与取色卡片上。
    });
    connect(m_view, &ImageView::colorPicked, this, [this](const QColor& c, const QPoint& p) {
        const QString hex = QStringLiteral("#%1").arg(c.rgba() & 0xFFFFFF, 6, 16, QLatin1Char('0')).toUpper();
        // B3-04:16 位图按住 Shift 单击复制 16 位原值,否则复制 HEX。
        const bool raw16 = (QGuiApplication::keyboardModifiers() & Qt::ShiftModifier)
            && janus::core::isDeepColor(m_view->currentSourceImage());
        m_pickCopied = raw16
            ? QStringLiteral("%1 %2 %3").arg(c.rgba64().red()).arg(c.rgba64().green()).arg(c.rgba64().blue())
            : hex;
        QGuiApplication::clipboard()->setText(m_pickCopied);
        notify(qtTrId("已复制到剪贴板：%1").arg(m_pickCopied));
        // B3-04:卡片留着,底行换成「✓ 已复制 #HEX」(下次移动鼠标恢复读数)。
        m_pickColor = c;
        m_pickPixel = p;
        showPickCard(true);
    });

    // P06 HUD：半透明文字悬浮层，位于图像左上角
    m_hudLabel = new QLabel(m_view->viewport());
    m_hudLabel->setObjectName(QStringLiteral("hudLabel"));
    m_hudLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_hudLabel->setWordWrap(false);
    m_hudLabel->setTextFormat(Qt::RichText);   // P06 键值行
    // B3-01:画布浮层深底(overlay.canvas,不随主题)、10 圆角、12/14 内距,离左上 16。
    m_hudLabel->setStyleSheet(QStringLiteral(
        "QLabel#hudLabel { color:#F2F2F4; background:rgba(18,20,23,204);"
        " padding:12px 14px; border-radius:10px; }"));
    m_hudLabel->move(16, 16);
    m_hudLabel->hide();
    m_hudLabel->raise();

    // 状态栏「相机 · 日期」常驻组(设计主界面稿,exifSummary 同源)。
    if (m_statusBar) m_statusBar->setCameraInfo(QString());

    // 全屏悬浮控制条(对齐设计稿 .fs-bar):挂画布视口,仅全屏时显示。
    m_fsBar = new FullScreenBar(m_view->viewport());
    m_fsBar->hide();
    connect(m_fsBar, &FullScreenBar::prevRequested,   this, &MainWindow::onNavPrev);
    connect(m_fsBar, &FullScreenBar::nextRequested,   this, &MainWindow::onNavNext);
    connect(m_fsBar, &FullScreenBar::fitRequested,    this,
            [this] { if (m_view) m_view->fitToWindow(); });
    connect(m_fsBar, &FullScreenBar::actualRequested, this,
            [this] { if (m_view) m_view->actualSize(); });
    connect(m_fsBar, &FullScreenBar::rotateRequested, this,
            [this] { if (m_view) m_view->rotateRight(); });
    connect(m_fsBar, &FullScreenBar::infoRequested,   this,
            [this] { openInfoManager(0); });
    connect(m_fsBar, &FullScreenBar::exitRequested,   this, &MainWindow::onActionFullScreen);
    // 自动收起 / 唤回时,手势结果浮层的底部让位跟着变。
    connect(m_fsBar, &FullScreenBar::shownChanged, this, &MainWindow::updateGestureOverlayInset);
    retintFullScreenBar();

    // B2-10:模式切换后画布底部「已切换到…  撤销」;撤销静默切回,不再提示。
    m_modeToast = new CanvasToast(m_view->viewport());
    connect(m_modeToast, &CanvasToast::actionTriggered, this, [this] {
        if (!m_customModeBeforeSwitch.isEmpty())
            setCustomUsageMode(m_customModeBeforeSwitch);
        else
            setUsageMode(m_modeBeforeSwitch);
    });
    // 后台任务在跑时一并弹出的任务卡;「查看任务」= 再触发任务自己的命令(把它的窗口提到前面)。
    m_taskCard = new TaskCard(m_view->viewport());
    connect(m_taskCard, &TaskCard::viewRequested, this, [this] {
        const QString id = m_backgroundTask.value(QStringLiteral("commandId")).toString();
        if (auto* commands = m_ctx ? m_ctx->commands() : nullptr; commands && !id.isEmpty())
            commands->trigger(id);
    });
    // B4-08 截图反馈。objectName 保持 canvasToast(样式表按 #canvasToast 上色,改名会掉样式);
    // 建在模式提示之后,按名字找 canvasToast 的地方仍先拿到模式提示。
    // B7-T4:重开时「上次的 N 步编辑仍可调整」;超大图的「恢复」在这里接。
    m_editRecordToast = new CanvasToast(m_view->viewport());
    m_editRecordToast->setTopAnchored(true);
    connect(m_editRecordToast, &CanvasToast::actionTriggered, this, [this] {
        if (!m_editToastRestores) {
            showEditHistoryPanel(true);
            return;
        }
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        if (!doc || !m_editHistory) return;
        const auto full = ensureFullCurrentImage();
        if (!full.fullAvailable) return;
        janus::core::EditRecordStore store(m_editHistory->renderContext().storeRoot);
        if (const auto record = store.find(doc->currentPath(), doc->currentPage())) restoreEditRecord(*record, true);
    });
    m_captureToast = new CanvasToast(m_view->viewport());
    m_captureToast->setProperty("captureToast", true);
    connect(m_captureToast, &CanvasToast::actionTriggered, this, [this] {
        // 打开截图:走正常的切换流程(有未保存编辑会再问一次)。
        if (QFileInfo(m_keptCapturePath).isFile()) openPath(m_keptCapturePath);
    });
    connect(m_captureToast, &CanvasToast::secondaryTriggered, this, [this] {
        QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(m_keptCapturePath));
        notify(qtTrId("已复制路径"));
    });
    // B6-09 一键命令反馈:画布顶部居中;「撤销」走编辑历史,「重新框选」重跑命令。
    m_editToast = new CanvasToast(m_view->viewport());
    m_editToast->setProperty("editToast", true);
    m_editToast->setTopAnchored(true);
    connect(m_editToast, &CanvasToast::actionTriggered, this, [this] {
        if (!m_editToastCommand.isEmpty()) {
            if (QAction* command = m_commandActions.value(m_editToastCommand)) command->trigger();
        } else if (m_undoAct && m_undoAct->isEnabled()) {
            m_undoAct->trigger();
        }
    });
    // B3-12:编辑中的源文件被移走时,画布顶部常驻提示,直到另存 / 放弃 / 换图。
    m_sourceBanner = new CanvasBanner(m_view->viewport());
    connect(m_sourceBanner, &CanvasBanner::secondaryTriggered, this, &MainWindow::onCopyImage);
    connect(m_sourceBanner, &CanvasBanner::primaryTriggered, this, &MainWindow::onSafeSaveAs);
    // B3-07:多页文档的画布页码胶囊;两个箭头走与 Ctrl+PgUp / PgDn 相同的动作。
    m_pagePill = new PagePill(m_view->viewport());
    connect(m_pagePill, &PagePill::prevRequested, this,
            [this] { if (m_prevPageAct && m_prevPageAct->isEnabled()) m_prevPageAct->trigger(); });
    connect(m_pagePill, &PagePill::nextRequested, this,
            [this] { if (m_nextPageAct && m_nextPageAct->isEnabled()) m_nextPageAct->trigger(); });
    // B8-04:压缩包停在封面时的书册信息卡。
    m_bookInfo = new BookInfoCard(m_view->viewport());
    connect(m_bookInfo, &BookInfoCard::readRequested, this, [this] { onDualPage(); });
    connect(m_bookInfo, &BookInfoCard::continueRequested, this, [this](int page) {
        m_dualPageStart = page;
        onDualPage();
    });
    // B8-05:单张长图的缩放胶囊(画布顶部居中;左上角留给信息浮层 / 画中画)与键位提示。
    {
        auto* modes = new QFrame(m_view->viewport());
        modes->setObjectName(QStringLiteral("longImageModes"));
        modes->setAccessibleName(qtTrId("缩放"));
        auto* row = new QHBoxLayout(modes);
        row->setContentsMargins(2, 2, 2, 2);
        row->setSpacing(2);
        const auto modeButton = [&](const QString& name, const QString& text, auto apply) {
            auto* b = new QPushButton(text, modes);
            b->setObjectName(name);
            b->setCheckable(true);
            b->setFocusPolicy(Qt::NoFocus);
            b->setCursor(Qt::PointingHandCursor);
            connect(b, &QPushButton::clicked, this, [this, apply] {
                if (m_view) apply();
                refreshLongImageUi();
            });
            row->addWidget(b);
            return b;
        };
        m_longFitWidth = modeButton(QStringLiteral("longFitWidth"), qtTrId("适应宽度"),
                                    [this] { m_view->fitToWidth(); });
        m_longFitWindow = modeButton(QStringLiteral("longFitWindow"), qtTrId("适应窗口"), [this] {
            m_view->fitToWindow();
            const QSize size = m_view->imageSize();
            showLongImageHint(qtTrId("整张 %1 px 高").arg(size.height()) + QStringLiteral(" · <b>%1</b> %2")
                                  .arg(qtTrId("双击"), qtTrId("回到适应宽度")));
        });
        m_longActual = modeButton(QStringLiteral("longActual"), qtTrId("实际大小"), [this] { m_view->actualSize(); });
        modes->hide();
        m_longModes = modes;
        m_longHint = new QLabel(m_view->viewport());
        m_longHint->setObjectName(QStringLiteral("longImageHint"));
        m_longHint->setTextFormat(Qt::RichText);
        m_longHint->setAttribute(Qt::WA_TransparentForMouseEvents);
        m_longHint->hide();
        m_longHintTimer = new QTimer(this);
        m_longHintTimer->setSingleShot(true);
        m_longHintTimer->setInterval(4000);
        connect(m_longHintTimer, &QTimer::timeout, m_longHint, &QWidget::hide);
        connect(m_view, &ImageView::viewMoved, this, &MainWindow::refreshLongImageUi);
    }
    // B3-T2/R30: 专业格式浮条(PSD/PSB 合成预览限制标识; EXR 通道选择 + EV 曝光调节)。
    {
        auto* bar = new QFrame(m_view->viewport());
        bar->setObjectName(QStringLiteral("proFormatBar"));
        bar->setAccessibleName(qtTrId("专业格式预览"));
        auto* row = new QHBoxLayout(bar);
        row->setContentsMargins(12, 4, 12, 4);
        row->setSpacing(8);
        m_proFormatLabel = new QLabel(bar);
        m_proFormatLabel->setObjectName(QStringLiteral("proFormatLabel"));
        row->addWidget(m_proFormatLabel);

        m_proChannelCombo = new QComboBox(bar);
        m_proChannelCombo->setObjectName(QStringLiteral("proFormatChannelCombo"));
        m_proChannelCombo->setAccessibleName(qtTrId("EXR 通道"));
        m_proChannelCombo->addItem(QStringLiteral("RGB"), int(core::PreviewChannel::Rgb));
        m_proChannelCombo->addItem(QStringLiteral("R"), int(core::PreviewChannel::Red));
        m_proChannelCombo->addItem(QStringLiteral("G"), int(core::PreviewChannel::Green));
        m_proChannelCombo->addItem(QStringLiteral("B"), int(core::PreviewChannel::Blue));
        m_proChannelCombo->addItem(QStringLiteral("A"), int(core::PreviewChannel::Alpha));
        m_proChannelCombo->addItem(qtTrId("亮度"), int(core::PreviewChannel::Luminance));
        row->addWidget(m_proChannelCombo);

        m_proExposureSlider = new QSlider(Qt::Horizontal, bar);
        m_proExposureSlider->setObjectName(QStringLiteral("proFormatExposureSlider"));
        m_proExposureSlider->setAccessibleName(qtTrId("EXR 曝光"));
        m_proExposureSlider->setRange(-60, 60);
        m_proExposureSlider->setValue(0);
        m_proExposureSlider->setFixedWidth(120);
        row->addWidget(m_proExposureSlider);

        m_proExposureLabel = new QLabel(QStringLiteral("0.0 EV"), bar);
        m_proExposureLabel->setObjectName(QStringLiteral("proFormatExposureLabel"));
        row->addWidget(m_proExposureLabel);

        auto* resetBtn = new QPushButton(qtTrId("重置"), bar);
        resetBtn->setObjectName(QStringLiteral("proFormatResetButton"));
        resetBtn->setAccessibleName(qtTrId("重置 EXR 通道与曝光"));
        resetBtn->setFocusPolicy(Qt::NoFocus);
        resetBtn->setCursor(Qt::PointingHandCursor);
        row->addWidget(resetBtn);
        m_proResetBtn = resetBtn;

        connect(m_proChannelCombo, &QComboBox::currentIndexChanged, this,
                [this](int) { applyExrPreviewControls(); });
        connect(m_proExposureSlider, &QSlider::valueChanged, this,
                [this](int) { applyExrPreviewControls(); });
        connect(resetBtn, &QPushButton::clicked, this, [this] {
            if (m_proChannelCombo) { QSignalBlocker b(m_proChannelCombo); m_proChannelCombo->setCurrentIndex(0); }
            if (m_proExposureSlider) { QSignalBlocker b(m_proExposureSlider); m_proExposureSlider->setValue(0); }
            applyExrPreviewControls();
        });
        bar->hide();
        m_proFormatBar = bar;
    }
    retintCanvasToast();

    // 窗口悬浮工具栏(设计稿 .float-tools):竖向可拖拽,默认贴画布左缘。
    // 与全屏 fs-bar 互斥;有图且非全屏才显示(refreshFloatToolbar 集中判定)。
    m_floatBar = new FloatToolbar(m_view->viewport());
    m_floatBar->hide();
    connect(m_floatBar, &FloatToolbar::fitRequested,    this,
            [this] { if (m_view) m_view->fitToWindow(); });
    connect(m_floatBar, &FloatToolbar::actualRequested, this,
            [this] { if (m_view) m_view->actualSize(); });
    connect(m_floatBar, &FloatToolbar::zoomInRequested,  this,
            [this] { if (m_view) m_view->zoomIn(); });
    connect(m_floatBar, &FloatToolbar::zoomOutRequested, this,
            [this] { if (m_view) m_view->zoomOut(); });
    connect(m_floatBar, &FloatToolbar::rotateLeftRequested,  this,
            [this] { if (m_view) m_view->rotateLeft(); });
    connect(m_floatBar, &FloatToolbar::rotateRightRequested, this,
            [this] { if (m_view) m_view->rotateRight(); });
    connect(m_floatBar, &FloatToolbar::infoRequested,   this,
            [this] { openInfoManager(0); });
    connect(m_floatBar, &FloatToolbar::fullscreenRequested, this,
            &MainWindow::onActionFullScreen);
    // 位置记忆:相对画布比例持久化;-1 表示默认位(左缘垂直居中)。
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr) {
        const double rx = cfg->get(QStringLiteral("ui/floatToolbar/relX"), -1.0).toDouble();
        const double ry = cfg->get(QStringLiteral("ui/floatToolbar/relY"), -1.0).toDouble();
        if (rx >= 0 && ry >= 0) m_floatBar->setRelativePos(QPointF(rx, ry));
    }
    connect(m_floatBar, &FloatToolbar::placementChanged, this, [this] {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        if (!cfg || !m_floatBar) return;
        // 复位后 relativePos() 为 (-1,-1):哨兵语义与上方读入端的 -1=默认约定配对。
        const QPointF rel = m_floatBar->relativePos();
        cfg->set(QStringLiteral("ui/floatToolbar/relX"), rel.x());
        cfg->set(QStringLiteral("ui/floatToolbar/relY"), rel.y());
        refreshNavArrows();   // 工具栏拖动落点后,边缘箭头避让重评估
    });
    retintFloatToolbar();

    // 片F6b:前后对比悬浮控制条(挂画布视口;对比激活时贴下缘居中显示)。
    // 变更发信号→转调 ImageView setter;ImageView::compareChanged→refreshCompareBar 回写同步。
    m_compareBar = new CompareBar(m_view->viewport());
    m_compareBar->hide();
    connect(m_compareBar, &CompareBar::styleChanged, this, [this](int i) {
        if (m_view) m_view->setCompareStyle(i == 0 ? ImageView::CompareStyle::Split
                                                   : ImageView::CompareStyle::Fade);
    });
    connect(m_compareBar, &CompareBar::axisChanged, this, [this](int i) {
        if (m_view) m_view->setCompareAxis(i == 0 ? ImageView::CompareAxis::Vertical
                                                  : ImageView::CompareAxis::Horizontal);
    });
    connect(m_compareBar, &CompareBar::exitRequested, this, [this] {   // B3-05「退出对比 \」
        if (m_beforeAfterAct) m_beforeAfterAct->setChecked(false);
    });
    connect(m_compareBar, &CompareBar::fadeChanged, this, [this](int v) {
        if (m_view) m_view->setCompareFade(v);
    });
    connect(m_view, &ImageView::compareChanged, this, &MainWindow::refreshCompareBar);
    retintCompareBar();

    // F18 片3:动图 playbar(设计 动图播放.dc #playbar)。三角接线仿
    // CompareBar:bar 发请求 → 此处转调统一控制器 → 控制器信号回来
    // syncFrom(适配器随播放体销毁,一律现取 animPlayback() 不缓存)。
    m_playbackBar = new PlaybackBar(m_view->viewport());
    retintFullScreenBar();   // B3-06:播放条随全屏条一起取浮层强调色
    const auto animCtrl = [this]() -> AnimPlaybackController* {
        return m_view ? m_view->animPlayback() : nullptr;
    };
    connect(m_playbackBar, &PlaybackBar::playToggleRequested, this,
            [animCtrl]() { if (auto* c = animCtrl()) c->togglePlay(); });
    connect(m_playbackBar, &PlaybackBar::seekRequested, this,
            [this, animCtrl](int f) {
        // 联审修正:scrub 拖拽逐像素发请求,同步 jumpToFrame 会在 GUI 线程
        // 连续解码——33ms 节流合并,窗口内只应用最新目标帧。
        m_pendingSeekFrame = f;
        m_pendingSeekCtrl = animCtrl();   // 终轮中2:尾巴绑发起时的控制器
        if (m_seekThrottle.isValid()
            && m_seekThrottle.elapsed() < 33) {
            if (!m_seekFlushQueued) {
                m_seekFlushQueued = true;
                QTimer::singleShot(33, this, [this, animCtrl]() {
                    m_seekFlushQueued = false;
                    m_seekThrottle.restart();
                    AnimPlaybackController* c = animCtrl();
                    // 33ms 内换图/换控制器 → 旧尾请求作废,不落错目标。
                    if (c && c == m_pendingSeekCtrl.data())
                        c->seek(m_pendingSeekFrame);
                });
            }
            return;
        }
        m_seekThrottle.restart();
        if (auto* c = animCtrl()) c->seek(f);
    });
    connect(m_playbackBar, &PlaybackBar::scrubPressed, this,
            [animCtrl]() { if (auto* c = animCtrl()) c->pause(); });
    connect(m_playbackBar, &PlaybackBar::stepRequested, this,
            [this, animCtrl](int dir) {
                m_pendingSeekCtrl = nullptr;   // 显式跳转作废节流尾巴
                if (auto* c = animCtrl())
                    dir > 0 ? c->stepForward() : c->stepBackward();
            });
    connect(m_playbackBar, &PlaybackBar::firstFrameRequested, this,
            [this, animCtrl]() {
                m_pendingSeekCtrl = nullptr;
                if (auto* c = animCtrl()) { c->pause(); c->seek(0); }
            });
    connect(m_playbackBar, &PlaybackBar::lastFrameRequested, this,
            [this, animCtrl]() {
                m_pendingSeekCtrl = nullptr;
                if (auto* c = animCtrl()) {
                    c->pause();
                    if (c->frameCount() > 0) c->seek(c->frameCount() - 1);
                }
            });
    connect(m_playbackBar, &PlaybackBar::speedPercentRequested, this,
            [animCtrl](int p) { if (auto* c = animCtrl()) c->setSpeedPercent(p); });
    connect(m_playbackBar, &PlaybackBar::loopToggleRequested, this,
            [this, animCtrl](bool on) {
                if (auto* c = animCtrl()) c->setLoopEnabled(on);
                updateHud();   // HUD 循环字段同步(setLoop 不发状态信号)
            });
    connect(m_playbackBar, &PlaybackBar::exportFrameRequested, this,
            [this]() { exportCurrentAnimFrame(); });
    connect(m_view, &ImageView::animationChanged, this,
            &MainWindow::refreshPlaybackBar);
    // F18 片4:动图键位(设计 空格=播放暂停,,/.=逐帧)。仅动画在场启用;
    // Home/End 保留给首末图导航(既有肌肉记忆),首末帧走 playbar 键——
    // 与设计稿的偏差记录在案。
    m_animToggleAct = new QAction(qtTrId("动图播放/暂停"), this);
    m_animToggleAct->setObjectName(QStringLiteral("actAnimTogglePlay"));
    m_animToggleAct->setShortcut(QKeySequence(Qt::Key_Space));
    m_animToggleAct->setEnabled(false);
    connect(m_animToggleAct, &QAction::triggered, this,
            [animCtrl]() { if (auto* c = animCtrl()) c->togglePlay(); });
    addAction(m_animToggleAct);
    m_animStepBackAct = new QAction(qtTrId("动图上一帧"), this);
    m_animStepBackAct->setObjectName(QStringLiteral("actAnimStepBack"));
    m_animStepBackAct->setShortcut(QKeySequence(Qt::Key_Comma));
    m_animStepBackAct->setEnabled(false);
    connect(m_animStepBackAct, &QAction::triggered, this,
            [this, animCtrl]() {
                m_pendingSeekCtrl = nullptr;   // 复核加固低1:键位步进同 playbar
                if (auto* c = animCtrl()) c->stepBackward();   // 键,作废节流尾巴
            });
    addAction(m_animStepBackAct);
    m_animStepFwdAct = new QAction(qtTrId("动图下一帧"), this);
    m_animStepFwdAct->setObjectName(QStringLiteral("actAnimStepFwd"));
    m_animStepFwdAct->setShortcut(QKeySequence(Qt::Key_Period));
    m_animStepFwdAct->setEnabled(false);
    connect(m_animStepFwdAct, &QAction::triggered, this,
            [this, animCtrl]() {
                m_pendingSeekCtrl = nullptr;   // 复核加固低1:同上
                if (auto* c = animCtrl()) c->stepForward();
            });
    addAction(m_animStepFwdAct);

    // 显示区边缘导航箭头(用户需求):骑 viewport 左右缘垂直居中,点击与
    // 菜单「上一张/下一张」同链路切图;无图隐藏(画布让给状态页),全屏
    // 保留(fs-bar 贴底自动隐藏时两侧仍可单手切图)。glyph 品牌双色恒定,
    // 底盘随主题令牌换肤(retintNavArrows)。
    m_navPrev = new NavEdgeArrow(NavEdgeArrow::Direction::Prev, m_view->viewport());
    m_navNext = new NavEdgeArrow(NavEdgeArrow::Direction::Next, m_view->viewport());
    m_navPrev->hide();
    m_navNext->hide();
    connect(m_navPrev, &QAbstractButton::clicked, this, &MainWindow::onNavPrev);
    connect(m_navNext, &QAbstractButton::clicked, this, &MainWindow::onNavNext);
    retintNavArrows();

    // 看图态状态覆盖层（欢迎/加载/错误），覆盖画布视口。
    m_stateView = new StateView(m_ctx, m_view->viewport());
    m_stateView->setGeometry(m_view->viewport()->rect());
    m_stateView->raise();
    m_view->viewport()->installEventFilter(this);   // 视口 resize → 同步几何
    // R1/T3.1:未命中缓存不再立即清屏——旧帧保留 150ms,超时仍未 opened/error
    // 才显示加载指示(短解码无白屏闪烁)。成员单定时器 + stop/start 串行于 GUI
    // 线程,天然无「旧定时器晚触发盖新图」竞态(设计门二轮采纳的 token 语义)。
    m_loadingDelayTimer = new QTimer(this);
    m_loadingDelayTimer->setSingleShot(true);
    m_loadingDelayTimer->setInterval(150);
    connect(m_loadingDelayTimer, &QTimer::timeout,
            this, &MainWindow::applyDeferredLoadingVisuals);
    // R1/T2.5:放大回清晰防抖——滚轮连缩放只触发一次全尺寸重解。
    m_zoomSharpenTimer = new QTimer(this);
    m_zoomSharpenTimer->setSingleShot(true);
    m_zoomSharpenTimer->setInterval(400);
    connect(m_zoomSharpenTimer, &QTimer::timeout, this, [this]() {
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        if (doc && doc->currentIsDownscaled() && m_view && !m_view->hasPyramid() && m_view->zoom() > 1.0)
            doc->requestFullResolution();
    });
    connect(m_stateView, &StateView::openRequested,       this, &MainWindow::onActionOpen);
    connect(m_stateView, &StateView::openFolderRequested, this, &MainWindow::onActionOpenFolder);
    connect(m_stateView, &StateView::recentActivated,     this, [this](const QString& p){ openPath(p); });
    connect(m_stateView, &StateView::openContainingFolderRequested, this,
            [this](const QString& p) {
                const QString dir = QFileInfo(p).absolutePath();
                if (QFileInfo(dir).isDir()) openPath(dir);
                else onActionOpenFolder();   // 文件夹也不在了:让用户自己挑
            });
    connect(m_stateView, &StateView::removeRecentRequested, this, [this](const QString& p) {
        if (m_recent) m_recent->remove(p);
        rebuildRecentMenu();
        m_stateView->showWelcome();
        setStatusInfo(qtTrId("就绪 — 打开图片或文件夹 (Ctrl+O)"));
    });
    connect(m_stateView, &StateView::dailyModeSelected, this, [this]() {
        setUsageMode(UsageMode::Daily);
        if (m_statusBar)
            notify(qtTrId("已选择日常看图模式"));
    });
    connect(m_stateView, &StateView::usageModeSkipped, this, [this]() {
        if (auto* cfg = m_ctx ? m_ctx->config() : nullptr) {
            cfg->set(QStringLiteral("ui/usageMode"), QStringLiteral("daily"));
            cfg->set(QStringLiteral("ui/usageModeOnboardingDone"), true);
        }
    });
    connect(m_stateView, &StateView::cancelRequested, this, [this]() {
        // 加载态取消：关文档回欢迎页（closed 事件自动切换）。
        closeCurrentDocumentGuarded();
    });
    // 压缩包错误页的「跳到下一个」:包里没有可翻的页,跳到同文件夹里的下一个文件。
    connect(m_stateView, &StateView::skipRequested, this, [this] {
        if (m_stateView->kind() == StateView::Kind::Archive && !m_lastOpenPath.isEmpty())
            openNextSiblingOf(m_lastOpenPath);
        else
            onNavNext();
    });
    connect(m_stateView, &StateView::revealRequested, this, &MainWindow::onRevealCurrentInExplorer);
    connect(m_stateView, &StateView::openWithRequested,
            this, &MainWindow::onOpenWithCurrent);
    connect(m_stateView, &StateView::retryRequested,      this, [this]() {
        if (!m_lastOpenPath.isEmpty()) openPath(m_lastOpenPath); else onActionOpen();
    });

    setStatusInfo(qtTrId("就绪 — 打开图片或文件夹 (Ctrl+O)"));

    if (m_ctx && m_ctx->config())
        m_recent = std::make_unique<janus::core::RecentFiles>(m_ctx->config(), 100);   // P09：保留最近 100 条
    if (m_stateView) m_stateView->setRecentFiles(m_recent ? m_recent->items() : QStringList{});

    // 底部缩略图条
    m_thumbModel = new ThumbnailModel(m_ctx ? m_ctx->imageSources() : nullptr, this);
    m_thumbView  = new QListView(this);
    m_thumbView->setModel(m_thumbModel);
    m_thumbView->setViewMode(QListView::IconMode);
    m_thumbView->setFlow(QListView::LeftToRight);
    m_thumbView->setWrapping(false);
    m_thumbView->setMovement(QListView::Static);
    m_thumbDelegate = new ThumbnailDelegate(m_thumbView);
    m_thumbView->setItemDelegate(m_thumbDelegate);
    m_thumbView->viewport()->setAttribute(Qt::WA_Hover);   // 悬停格换描边(B3-09)
    retintThumbDelegate();
    m_thumbView->setFixedHeight(kThumbSizeDefault + 16);   // 初始；setThumbnailSize 会更新
    m_thumbView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_thumbView->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_thumbView->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(m_thumbView, &QListView::clicked, this, [this](const QModelIndex& idx) {
        if (idx.isValid()) openPath(m_thumbModel->pathAt(idx.row()));
    });
    // P03 完成：Ctrl+滚轮调节缩略图大小（步长 16px，范围同 setThumbnailSize）
    m_thumbView->setContextMenuPolicy(Qt::NoContextMenu);
    m_thumbView->installEventFilter(this);

    // P10: 图像区域右键上下文菜单
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_view, &QWidget::customContextMenuRequested, this,
            [this](const QPoint& pos) {
                auto* doc = m_ctx ? m_ctx->document() : nullptr;
                const bool hasImage = doc && doc->isOpen() && !doc->currentImage().isNull();

                QMenu menu(this);
                menu.setObjectName(QStringLiteral("imageContextMenu"));
                refreshQuickEditActions();
                if (m_quickEditMenu) {
                    menu.addActions(m_quickEditMenu->actions());
                    menu.addSeparator();
                }
                // 设计稿 B2-09:固定编辑区段之后是当前模式的动作(至多 3 项,只列
                // 已注册的),分隔线隔开即可,不加区段标题(AGENTS.md 规则 6)。
                if (const auto modeActions = modeContextActions(); !modeActions.isEmpty()) {
                    menu.addActions(modeActions);
                    menu.addSeparator();
                }
                const auto addDailyAction = [&menu, this](const QString& key) {
                    QAction* action = m_dailyActions.value(key);
                    if (action) menu.addAction(action);
                    return action;
                };
                addDailyAction(QStringLiteral("fit"));
                addDailyAction(QStringLiteral("actual"));
                menu.addSeparator();
                addDailyAction(QStringLiteral("zoomIn"));
                addDailyAction(QStringLiteral("zoomOut"));
                menu.addSeparator();
                auto* saveAct = menu.addAction(qtTrId("安全另存为..."));
                saveAct->setEnabled(hasImage);
                if (m_quickSaveMenu) menu.addMenu(m_quickSaveMenu);   // P10 快速另存为
                if (m_shareAct) menu.addAction(m_shareAct);           // Snow:系统分享
                if (m_openWithAct) menu.addAction(m_openWithAct);
                if (m_revealInExplorerAct) menu.addAction(m_revealInExplorerAct);
                if (m_wallpaperMenu) menu.addMenu(m_wallpaperMenu);   // 片F4 设为壁纸
#if defined(Q_OS_WIN)
                if (m_lockScreenAct) menu.addAction(m_lockScreenAct);
#endif
                menu.addSeparator();
                auto* propAct = menu.addAction(qtTrId("属性..."));
                propAct->setEnabled(hasImage);

                // These actions are already connected to ImageView and share
                // the toolbar/menu enabled state; do not create context-only
                // copies that can drift from the daily viewing controls.
                connect(saveAct, &QAction::triggered, this,   &MainWindow::onSafeSaveAs);
                connect(propAct, &QAction::triggered, this,   &MainWindow::onImageProperties);

                menu.exec(m_view->mapToGlobal(pos));
            });

    m_thumbDock = new QDockWidget(qtTrId("缩略图栏"), this);
    m_thumbHost = new QWidget(this);
    auto* thumbLayout = new QVBoxLayout(m_thumbHost);
    thumbLayout->setContentsMargins(0, 0, 0, 0);
    thumbLayout->setSpacing(0);
    m_thumbControls = new QWidget(m_thumbHost);
    // S-MAIN 坞控制条形态(新稿 app.css .dock-controls):行底 hairline 分线
    // (QSS janusDockControls 段;plain QWidget 画边框须 StyledBackground),
    // 内边距按字高派生(设计 7px/16px @13)。
    m_thumbControls->setProperty("janusDockControls", true);
    m_thumbControls->setAttribute(Qt::WA_StyledBackground, true);
    // 控制条高度固定为自身所需:缩略图调小时坞跟着变矮,多出来的高度不能
    // 被这一栏吃掉(原先首选策略会把它撑高)。
    m_thumbControls->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_thumbControlsLayout = new QHBoxLayout(m_thumbControls);
    updateDockControlsMetrics();   // 复核修正(低2):边距字高派生,FontChange 重算
    m_thumbControlsLayout->setSpacing(8);
    // 领字「缩略图栏」(设计 .dock-controls .label:text-xs faint)。
    auto* dockLabel = new QLabel(qtTrId("缩略图栏"), m_thumbControls);
    dockLabel->setObjectName(QStringLiteral("dockControlsLabel"));
    dockLabel->setProperty("janusRole", QStringLiteral("dockLabel"));
    m_thumbControlsLayout->addWidget(dockLabel);
    m_thumbControlsLayout->addStretch(1);   // 插件排序控件插在 stretch 左侧
    // 右侧常驻:尺寸步进器(B3-09 不再放「缩略图大小」小字,名字留在读屏上)。
    m_thumbSizeSel = new ThumbSizeSelector(kThumbSizeMin, kThumbSizeMax, 16, m_thumbControls);
    m_thumbSizeSel->setAccessibleName(qtTrId("缩略图大小"));
    m_thumbControlsLayout->addWidget(m_thumbSizeSel);
    connect(m_thumbSizeSel, &ThumbSizeSelector::sizeChanged, this,
            [this](int px) { setThumbnailSize(px); });
    // 尾端「文件浏览」入口(设计 .dock-controls 右缘 minisel):与 文件▸浏览…
    // 同链发 browseRequested,由 main 唤起/前置 FileBrowserWindow。
    m_dockBrowseBtn = new QToolButton(m_thumbControls);
    m_dockBrowseBtn->setObjectName(QStringLiteral("dockBrowseBtn"));
    m_dockBrowseBtn->setProperty("janusMiniSel", true);
    m_dockBrowseBtn->setText(qtTrId("文件浏览"));
    m_dockBrowseBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_dockBrowseBtn->setCursor(Qt::PointingHandCursor);
    m_dockBrowseBtn->setFocusPolicy(Qt::NoFocus);
    connect(m_dockBrowseBtn, &QToolButton::clicked,
            this, &MainWindow::browseRequested);
    m_thumbControlsLayout->addWidget(m_dockBrowseBtn);
    m_thumbControls->setVisible(true);      // 含常驻尺寸选择器,始终可见
    thumbLayout->addWidget(m_thumbControls);
    thumbLayout->addWidget(m_thumbView);

    m_thumbDock->setObjectName(QStringLiteral("thumbnailDock"));
    m_thumbDock->setTitleBarWidget(new QWidget(m_thumbDock));   // 去标题栏，更紧凑（开关走 Ctrl+T/菜单）
    m_thumbDock->setAllowedAreas(Qt::BottomDockWidgetArea | Qt::TopDockWidgetArea);
    m_thumbDock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable);
    m_thumbDock->setWidget(m_thumbHost);
    // S-SETTINGS 片2:初始停靠边缘按 ui/thumbStripArea(设置页「缩略图栏
    // 位置」);随后 restoreWindowSession 的 restoreState 可按上次拖拽结果
    // 复位,拖拽/恢复引发的 dockLocationChanged 会把 config 同步回真值,
    // 两个入口(设置段/拖坞)共享单一真源。
    const bool thumbTop = (m_ctx && m_ctx->config())
        && m_ctx->config()->get(QStringLiteral("ui/thumbStripArea"),
                                QStringLiteral("bottom")).toString()
               == QLatin1String("top");
    addDockWidget(thumbTop ? Qt::TopDockWidgetArea : Qt::BottomDockWidgetArea,
                  m_thumbDock);
    connect(m_thumbDock, &QDockWidget::dockLocationChanged, this,
            [this](Qt::DockWidgetArea a) {
        // 复核修正(中4):restoreState 恢复期不回写——windowState 可能陈旧
        // (异常退出未保存最新拖拽),config 是真源,只认用户动作。
        if (m_restoringLayout) return;
        if (!m_ctx || !m_ctx->config()) return;
        if (a != Qt::TopDockWidgetArea && a != Qt::BottomDockWidgetArea) return;
        m_ctx->config()->set(QStringLiteral("ui/thumbStripArea"),
                             a == Qt::TopDockWidgetArea
                                 ? QStringLiteral("top")
                                 : QStringLiteral("bottom"));
    });

    const bool thumbVisible = (m_ctx && m_ctx->config())
        ? m_ctx->config()->get(QStringLiteral("ui/thumbStripVisible"), true).toBool()
        : true;
    m_thumbDock->setVisible(thumbVisible);
    connect(m_thumbDock, &QDockWidget::visibilityChanged, this, [this](bool v) {
        // 仅持久化用户主动切换：关窗/隐藏主窗口时 Qt 会联动隐藏子 dock 并发
        // visibilityChanged(false)，此时主窗口已不可见，忽略以免把状态误存为隐藏。
        if (!isVisible()) return;
        if (m_ctx && m_ctx->config())
            m_ctx->config()->set(QStringLiteral("ui/thumbStripVisible"), v);
    });

    // 片2(app.html .dock-toggle):坞折叠手柄骑在坞上缘正中,点击与 Ctrl+T
    // 同链路(toggleViewAction),状态经上面的 visibilityChanged 持久化;坞收起
    // 后手柄贴 central 底缘留守,可再展开。
    m_dockHandle = new DockToggleHandle(this);
    connect(m_dockHandle, &QAbstractButton::clicked, this, [this] {
        m_peekShowTimer->stop();
        if (m_thumbPeek && m_thumbPeek->isVisible()) {   // 浮出时点手柄 = 钉住
            hideThumbPeek();
            if (m_thumbDock) m_thumbDock->show();
            return;
        }
        if (m_thumbDock) m_thumbDock->toggleViewAction()->trigger();
    });
    // 收起后悬停手柄浮出:稍等一下再出,免得指针只是路过去状态栏时闪一下。
    m_dockHandle->installEventFilter(this);
    m_peekShowTimer = new QTimer(this);
    m_peekShowTimer->setSingleShot(true);
    m_peekShowTimer->setInterval(150);
    connect(m_peekShowTimer, &QTimer::timeout, this, &MainWindow::showThumbPeek);
    m_peekHideTimer = new QTimer(this);
    m_peekHideTimer->setSingleShot(true);
    m_peekHideTimer->setInterval(300);
    connect(m_peekHideTimer, &QTimer::timeout, this, [this] {
        if (thumbPeekShouldStay()) m_peekHideTimer->start();   // 下拉框开着 / 还在输入:再等等
        else hideThumbPeek();
    });
    m_thumbDock->installEventFilter(this);   // 坞 Resize/Move(拖分隔条)→ 手柄重定位
    // 坞显隐后 central 的扩张/收缩发生在下一轮布局,visibilityChanged 时刻
    // 读到的是过期几何(手柄会悬在原坞顶位置)→ 监听 central 的 Resize/Move
    // 在布局真正收敛时重定位。
    if (centralWidget()) centralWidget()->installEventFilter(this);
    connect(m_thumbDock, &QDockWidget::visibilityChanged, this, [this](bool shown) {
        if (shown) hideThumbPeek();   // Ctrl+T / 菜单展开时把借走的内容还给坞
        refreshDockToggle();
    });
    connect(m_thumbDock, &QDockWidget::dockLocationChanged, this,
            [this](Qt::DockWidgetArea) { refreshDockToggle(); });
    connect(m_thumbDock, &QDockWidget::topLevelChanged, this,
            [this](bool) { refreshDockToggle(); });
    retintDockToggle();

    if (m_ctx && m_ctx->services()) {
        m_thumbService = new ThumbnailStripUiService(this);
        m_ctx->services()->registerService<IThumbnailStripUiService>(m_thumbService);
        auto* editorService = new ImageEditUiService(this); // owned by the window
        m_ctx->services()->registerService<IImageEditUiService>(editorService);
        m_ctx->services()->registerService<IDocumentChangeUiService>(editorService);
    }
    // B7-T4 编辑记录:默认存在 %LOCALAPPDATA%\JanusPic\JanusPic\edits;edit/recordDir 可改。
    // 不是正式程序(测试)又没指定目录时只记不落盘,免得测试之间按内容指纹串记录。
    {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        const QString recordDir = janus::core::EditRecordStore::resolveRoot(
            cfg ? cfg->get(QStringLiteral("edit/recordDir"), QString()).toString() : QString());
        m_editHistory = new EditHistory(recordDir, this);
        if (cfg) m_editHistory->setCapBytes(cfg->get(QStringLiteral("edit/recordCapMB"), 2048).toLongLong() * 1048576);
        connect(m_editHistory, &EditHistory::changed, this, &MainWindow::refreshEditHistoryPanel);
        if (m_ctx && m_ctx->services())
            m_ctx->services()->registerService<IEditOperationRegistry>(m_editHistory);
    }

    // 缩略图大小 debounce 持久化定时器（fix #7）
    m_thumbSizePersistTimer = new QTimer(this);
    m_thumbSizePersistTimer->setSingleShot(true);
    m_thumbSizePersistTimer->setInterval(400);
    connect(m_thumbSizePersistTimer, &QTimer::timeout, this, [this]() {
        if (m_ctx && m_ctx->config())
            m_ctx->config()->set(QString::fromLatin1(kThumbSizeKey), thumbnailSize());
    });

    buildMenus();
    buildTabBar();
    rebuildRecentMenu();
    wireBusSubscriptions();
    wireCommandRegistry();
    // Apply persisted thumbnail size (P03) after menus are built
    {
        const int savedSize = (m_ctx && m_ctx->config())
            ? m_ctx->config()->get(QString::fromLatin1(kThumbSizeKey), kThumbSizeDefault).toInt()
            : kThumbSizeDefault;
        setThumbnailSize(savedSize);
    }
    applyMemoryBudgetFromConfig();
    applyOverlayFromConfig();
    // Restore HUD toggle state
    if (m_hudAct && m_ctx && m_ctx->config()) {
        const bool on = m_ctx->config()->get(
            QString::fromLatin1(kHudEnabledKey), false).toBool();
        QSignalBlocker block(m_hudAct);
        m_hudAct->setChecked(on);
    }

    // 当前目录文件监控：外部增删/重命名后自动 refresh navigator + 缩略图条。
    // 多次 directoryChanged 防抖合并（保存图片常会连续触发）。
    m_dirWatcher = new QFileSystemWatcher(this);
    m_dirRefreshTimer = new QTimer(this);
    m_dirRefreshTimer->setSingleShot(true);
    m_dirRefreshTimer->setInterval(200);
    connect(m_dirWatcher, &QFileSystemWatcher::directoryChanged,
            m_dirRefreshTimer, qOverload<>(&QTimer::start));
    connect(m_dirRefreshTimer, &QTimer::timeout,
            this, &MainWindow::onDirectoryChanged);

    restoreWindowSession();
    if (m_findBar) m_findBar->hide();   // 搜索栏永远默认隐藏，不随窗口状态恢复显示

    // P25 设置项启动应用:字号缩放/状态栏可见/滚轮模式/循环浏览/跟随系统主题。
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr) {
        const int fontScale = qBound(85,
            cfg->get(QStringLiteral("ui/appearance/fontScale"), 100).toInt(), 130);
        if (fontScale != 100) applyFontScale(fontScale);
        statusBar()->setVisible(
            cfg->get(QStringLiteral("ui/appearance/statusBar"), true).toBool());
        if (m_view) {
            // 出厂默认滚轮=缩放(用户反馈,看图器常规预期);设置页可切回切图。
            m_view->setWheelNavigatesImages(
                cfg->get(QStringLiteral("ui/general/wheelNavigates"), false).toBool());
            // P13 视图锁定:切图保持缩放/平移,默认开启。
            m_view->setLockZoom(
                cfg->get(QStringLiteral("ui/viewer/lockZoom"), true).toBool());
            m_view->setLockPan(
                cfg->get(QStringLiteral("ui/viewer/lockPan"), true).toBool());
            m_view->setUpscaleSmallFit(
                cfg->get(QStringLiteral("ui/viewer/upscaleSmall"), false).toBool());
            m_view->setViewMemoryEnabled(
                cfg->get(QStringLiteral("ui/viewer/perImageView"), true).toBool());
            // 片2:透明背景棋盘格(默认关;设置页即时生效同键)。
            m_view->setCheckerboardEnabled(
                cfg->get(QStringLiteral("ui/appearance/checkerboard"), false)
                    .toBool());
        }
        applyDisplayColorConfig();
        m_wrapAround = cfg->get(QStringLiteral("ui/general/wrapAround"), true).toBool();
        const auto applySystemScheme = [this]() {
            const bool dark = QGuiApplication::styleHints()->colorScheme()
                              == Qt::ColorScheme::Dark;
            if (auto* t = (m_ctx && m_ctx->services())
                    ? m_ctx->services()->get<janus::plugin::IThemeService>()
                    : nullptr)
                t->setMode(dark ? janus::plugin::ThemeMode::Dark
                                : janus::plugin::ThemeMode::Light);
        };
        // 跟随使用模式优先:旧配置里的「跟随系统」只在用户之后明确选它时才生效。
        if (themeFollowsUsageMode())
            applyUsageModeTheme();   // 默认主题跟着上次的使用模式
        else if (cfg->get(QStringLiteral("ui/theme/followSystem"), false).toBool())
            applySystemScheme();
        // 监听无条件建立:lambda 每次读最新 config,运行期在设置中开启
        // 跟随后同样联动(Codex review 高级项)。
        connect(QGuiApplication::styleHints(),
                &QStyleHints::colorSchemeChanged, this,
                [this, applySystemScheme](Qt::ColorScheme) {
            if (auto* c = m_ctx ? m_ctx->config() : nullptr)
                if (!themeFollowsUsageMode()
                    && c->get(QStringLiteral("ui/theme/followSystem"), false).toBool())
                    applySystemScheme();
        });
    }
    if (m_view)
        connect(m_view, &ImageView::wheelNavigateRequested, this, [this](int step) {
            step > 0 ? onNavNext() : onNavPrev();
        });

    QTimer::singleShot(0, this, [this]() {
        // S-SETTINGS 片2:启动三选(restore/blank/folder)。旧档只有
        // restoreSession 布尔:true→restore / false→blank(迁移口径与
        // 设置页一致)。
        // 复核修正(中3):CLI/外呼已请求打开(含压缩包/目录 seed 的异步
        // 扫描期,此刻文档尚未 open)→ 三模式统一让位,不作废扫描、
        // 不盖加载态。
        if (m_startupOpenRequested) return;
        // F14 片6(二审高1):`--tray-start` 静默冷启——restore 会后台解码
        // 上次图片、folder 会目录扫描,全部让位;呼出后画布空态即欢迎页。
        if (m_startupIntent == StartupIntent::TrayStart) return;
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        const bool legacyRestore = !cfg
            || cfg->get(QStringLiteral("ui/general/restoreSession"), true).toBool();
        const QString mode = cfg
            ? cfg->get(QStringLiteral("ui/general/startupMode"),
                       legacyRestore ? QStringLiteral("restore")
                                     : QStringLiteral("blank")).toString()
            : QStringLiteral("restore");
        if (mode == QLatin1String("folder")) {
            const QString dir = cfg
                ? cfg->get(QStringLiteral("ui/general/startupFolder")).toString()
                : QString();
            if (!dir.isEmpty() && QFileInfo(dir).isDir()
                && m_ctx && m_ctx->navigator()) {
                // 与「打开文件夹」菜单同链:目录 seed 异步受理,首图/空目录态
                // 由 onDirectoryScanCompleted 接管。
                m_pendingScanActions.clear();
                m_ctx->navigator()->setCurrent(dir);
                return;
            }
            // 目录缺失/失效 → 空白起始页兜底(设置页行描述同口径)。
            if (m_stateView) m_stateView->showWelcome();
            return;
        }
        const bool restore = mode != QLatin1String("blank");
        if (!(restore && restoreLastDocument()) && m_stateView)
            m_stateView->showWelcome();
    });

    // 片3:启动后延迟静默检查更新(配置判断在 slot 内,默认关)。
    // 延迟避开启动解码/网络会话竞争;QNAM 惰性建在 slot 里。
    QTimer::singleShot(3000, this, &MainWindow::onLaunchUpdateCheck);

    // F14 片6(一审高2/二审中1):Windows 注销/关机——保存必须在信号内完成
    // (注销后 exec() 之后代码不保证执行);**不置退出旗标**(注销可取消,
    // isSavingSession 快照已足以让 closeEvent 走 QuitNow)。
    connect(qApp, &QGuiApplication::commitDataRequest, this,
            [this](QSessionManager&) { saveWindowSession(); },
            Qt::DirectConnection);

    // F35 片5:手势装配。派发走「Direct 抓快照 → singleShot(0) 排队 → 执行
    // 前比对」(设计 T6:手势按住期间异步换图后,排队的 delete 不得错删新
    // 图;不一致丢弃,导航/缩放同规则,语义统一)。
    m_gestureMap = std::make_unique<GestureMap>(m_ctx ? m_ctx->config() : nullptr);
    if (m_view) {
        connect(m_view, &ImageView::gestureTriggered, this,
                [this](const QString& actionId) {
                    // 双快照(一审高2 完整口径):shownPath=帧就绪身份,
                    // currentPath=文档层身份——手势按住期间异步打开 B 时
                    // currentPath 先变而旧帧还显示着 A,单看 shownPath 会
                    // 把 delete 落在 B 上。任一漂移即丢弃。
                    const QString snapShown = m_editorSession->path();
                    const auto editorVersion = m_editorSession->version();
                    const QString snapCur =
                        (m_ctx && m_ctx->document())
                            ? m_ctx->document()->currentPath() : QString();
                    // 片4/5 复核修正(高):入队时两身份已不一致 = 换图在飞
                    // (画布显 A、文档已是 B),此态到执行仍可能双双未变而
                    // 放行,close/refresh 会作用 B——直接拒绝,不入队。
                    if (!snapShown.isEmpty() && !snapCur.isEmpty()
                        && snapShown != snapCur) {
                        if (m_ctx && m_ctx->logger())
                            m_ctx->logger()->info(
                                "janus.ui.gesture",
                                QStringLiteral("dropped '%1': document "
                                               "transition in flight")
                                    .arg(actionId));
                        return;
                    }
                    QTimer::singleShot(0, this,
                                       [this, actionId, snapShown, snapCur, editorVersion]() {
                        const QString curNow =
                            (m_ctx && m_ctx->document())
                                ? m_ctx->document()->currentPath() : QString();
                        if (m_editorSession->path() != snapShown || curNow != snapCur
                            || m_editorSession->version() != editorVersion
                            || (m_ctx && m_ctx->document() && !snapCur.isEmpty()
                                && !m_editorSession->isCurrent(editorVersion,
                                                    m_ctx->document()->stateRevision()))) {
                            if (m_ctx && m_ctx->logger())
                                m_ctx->logger()->info(
                                    "janus.ui.gesture",
                                    QStringLiteral("dropped '%1': document "
                                                   "changed during dispatch")
                                        .arg(actionId));
                            return;
                        }
                        dispatchGestureAction(actionId);
                        // B3-08:状态栏临时消息「手势 → 下一张」。
                        if (const auto* info = GestureActions::find(actionId))
                            notify(qtTrId("手势 → %1").arg(info->title));
                    });
                });
    }
    applyGestureConfig();
    configurePixelResidency();
}

void MainWindow::onLaunchUpdateCheck() {
    // F14 片6(三审中2):TrayStart 驻留期发现新版会从隐藏进程弹框(孤儿
    // 模态)——挂起,首次呼出补跑(leaveResidencyAndShow)。
    if (m_startupIntent == StartupIntent::TrayStart && m_resident) {
        m_deferredLaunchChecks = true;
        return;
    }
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    if (!cfg || !cfg->get(QStringLiteral("update/checkOnLaunch"), false).toBool())
        return;                                  // 默认关:不做未经同意的网络请求
    if (m_launchUpdateChecker) return;           // 幂等(重复触发不重建不重查)
    m_launchUpdateChecker = new UpdateChecker(this);
    m_launchUpdateChecker->setObjectName(QStringLiteral("launchUpdateChecker"));
    // 仅发现新版提示(用户「跳过此版本」的那一版也不提示);upToDate/failed 静默(启动路径
    // 不打扰)。B11-04:提示是非模态的在线更新面板,同意下载才走流式下载/哈希/签名/版本绑定链。
    connect(m_launchUpdateChecker, &UpdateChecker::releaseAvailable, this,
            [this](const UpdateRelease& release) {
        auto* c = m_ctx ? m_ctx->config() : nullptr;
        if (c && c->get(QStringLiteral("update/skippedVersion")).toString() == release.version) return;
        showUpdateFound(release);
    });
    const QString endpoint = cfg->get(
        QStringLiteral("update/endpoint"),
        UpdateChecker::officialEndpoint().toString()).toString();
    m_launchUpdateChecker->check(UpdateChecker::configuredEndpoint(endpoint),
                                 QCoreApplication::applicationVersion());
}

void MainWindow::onManualUpdateCheck() {
    UpdateDialog* dialog = updateDialog();
    dialog->showChecking();
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
    if (!m_manualUpdateChecker) {
        m_manualUpdateChecker = new UpdateChecker(this);
        // 面板被关掉(「取消」)后才回来的结果不再弹出来。
        connect(m_manualUpdateChecker, &UpdateChecker::releaseAvailable, this,
                [this](const UpdateRelease& release) {
            if (m_updateDialog && m_updateDialog->isVisible()) showUpdateFound(release);
        });
        connect(m_manualUpdateChecker, &UpdateChecker::upToDate, this, [this] {
            if (!m_updateDialog || !m_updateDialog->isVisible()) return;
            auto* c = m_ctx ? m_ctx->config() : nullptr;
            m_updateDialog->showLatest(c && c->get(QStringLiteral("update/checkOnLaunch"), false).toBool());
        });
        connect(m_manualUpdateChecker, &UpdateChecker::failed, this, [this](const QString& error) {
            if (m_updateDialog && m_updateDialog->isVisible()) m_updateDialog->showFailed(error, false);
        });
    }
    auto* c = m_ctx ? m_ctx->config() : nullptr;
    const QString endpoint = c
        ? c->get(QStringLiteral("update/endpoint"), UpdateChecker::officialEndpoint().toString()).toString()
        : UpdateChecker::officialEndpoint().toString();
    m_manualUpdateChecker->check(UpdateChecker::configuredEndpoint(endpoint),
                                 QCoreApplication::applicationVersion());
}

UpdateDialog* MainWindow::updateDialog() {
    if (m_updateDialog) return m_updateDialog;
    m_updateDialog = new UpdateDialog(chromeThemeMode(), this);
    connect(m_updateDialog, &UpdateDialog::installRequested, this, &MainWindow::startUpdateDownload);
    connect(m_updateDialog, &UpdateDialog::downloadPageRequested, this, [this] {
        if (m_pendingRelease && !m_pendingRelease->releaseNotesUrl.isEmpty())
            QDesktopServices::openUrl(m_pendingRelease->releaseNotesUrl);
    });
    connect(m_updateDialog, &UpdateDialog::skipRequested, this, [this](const QString& version) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("update/skippedVersion"), version);
    });
    connect(m_updateDialog, &UpdateDialog::cancelDownloadRequested, this, [this] {
        if (!m_launchUpdateInstaller || !m_launchUpdateInstaller->isBusy()) return;
        m_updateDownloadCancelled = true;
        m_launchUpdateInstaller->cancel();
    });
    connect(m_updateDialog, &UpdateDialog::retryRequested, this, [this](bool download) {
        if (download && m_pendingRelease) startUpdateDownload();
        else onManualUpdateCheck();
    });
    return m_updateDialog;
}

void MainWindow::noteLaunchPaths(const QStringList& paths) {
    if (paths.isEmpty()) return;
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    if (!cfg) return;
    // 选过模式(或明确说过不再提示)的用户不再看到;老配置只有 ui/usageMode 也算选过。
    const QVariant done = cfg->get(QStringLiteral("ui/usageModeOnboardingDone"));
    if (done.isValid() ? done.toBool() : cfg->get(QStringLiteral("ui/usageMode")).isValid()) return;
    m_launchHintPath = paths.last();
    m_launchHintTries = 0;
    // 先让图片显示出来,再出提示(提示不抢文件参数,也不挡看图)。
    QTimer::singleShot(700, this, &MainWindow::showLaunchModeHint);
}

void MainWindow::showLaunchModeHint() {
    auto* modeButton = findChild<QToolButton*>(QStringLiteral("qbMode"));
    if (!isVisible() || !modeButton || !modeButton->isVisible()) {
        if (++m_launchHintTries < 10) QTimer::singleShot(400, this, &MainWindow::showLaunchModeHint);
        return;
    }
    delete m_launchHint;
    const int fh = fontMetrics().height();
    const QFileInfo info(m_launchHintPath);
    static const QStringList kArchives{QStringLiteral("zip"), QStringLiteral("cbz"), QStringLiteral("rar"),
                                       QStringLiteral("cbr"), QStringLiteral("7z"), QStringLiteral("cb7")};
    const bool folder = info.isDir();
    const bool archive = !folder && kArchives.contains(info.suffix().toLower());
    const QString current = qtTrId(usageModeInfo(m_usageMode).title);
    const UsageMode recommended = folder ? UsageMode::Organize : UsageMode::Reader;
    const QString recName = qtTrId(usageModeInfo(recommended).title);

    m_launchHint = new QFrame(this);
    m_launchHint->setObjectName(QStringLiteral("launchModeHint"));
    m_launchHint->setProperty("janusLaunchHint", true);
    m_launchHint->setAccessibleName(qtTrId("选择使用模式"));
    auto* lay = new QVBoxLayout(m_launchHint);
    lay->setContentsMargins(qRound(fh * 0.8), qRound(fh * 0.8), qRound(fh * 0.8), qRound(fh * 0.8));
    lay->setSpacing(qRound(fh * 0.55));
    auto* top = new QHBoxLayout;
    top->setSpacing(qRound(fh * 0.66));
    auto* tile = new QLabel(m_launchHint);
    tile->setObjectName(QStringLiteral("launchModeHintTile"));
    tile->setFixedSize(qRound(fh * 1.8), qRound(fh * 1.8));
    tile->setAlignment(Qt::AlignCenter);
    tile->setPixmap(IconRepository::pixmap(QStringLiteral("layout-grid"), palette().color(QPalette::Link),
                                           qRound(fh * 1.0)));
    top->addWidget(tile, 0, Qt::AlignTop);
    auto* texts = new QVBoxLayout;
    texts->setSpacing(qRound(fh * 0.2));
    auto* title = new QLabel(folder ? qtTrId("打开的是文件夹，推荐「%1」").arg(recName)
                             : archive ? qtTrId("打开的是压缩包，推荐「%1」").arg(recName)
                             : qtTrId("选择使用模式，让常用工具排在前面"), m_launchHint);
    title->setObjectName(QStringLiteral("launchModeHintTitle"));
    title->setProperty("janusRole", QStringLiteral("launchHintTitle"));
    title->setWordWrap(true);
    auto* body = new QLabel(folder
        ? qtTrId("「%1」：整理与选片会把文件浏览、对比选片排在前面。当前仍是「%2」。")
              .arg(info.fileName(), current)
        : archive
        ? qtTrId("「%1」：漫画与长图会把双页阅读、阅读方向排在前面。当前仍是「%2」。")
              .arg(info.fileName(), current)
        : qtTrId("图片已正常打开。当前为「%1」，以后也可以从左上角的模式切换器随时更改。").arg(current),
        m_launchHint);
    body->setObjectName(QStringLiteral("launchModeHintBody"));
    body->setProperty("janusRole", QStringLiteral("rowDesc"));
    body->setWordWrap(true);
    texts->addWidget(title);
    texts->addWidget(body);
    top->addLayout(texts, 1);
    auto* close = new QToolButton(m_launchHint);
    close->setObjectName(QStringLiteral("launchModeHintClose"));
    close->setAutoRaise(true);
    close->setIcon(IconRepository::icon(QStringLiteral("close"), palette().color(QPalette::WindowText), 12));
    close->setAccessibleName(qtTrId("关闭提示"));
    close->setToolTip(qtTrId("关闭提示"));
    connect(close, &QToolButton::clicked, m_launchHint, &QWidget::hide);   // 只关这一次
    top->addWidget(close, 0, Qt::AlignTop);
    lay->addLayout(top);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(qRound(fh * 0.45));
    buttons->addStretch(1);
    auto* never = new QPushButton(qtTrId("不再提示"), m_launchHint);
    never->setObjectName(QStringLiteral("launchModeHintNever"));
    never->setProperty("janusGhostBtn", true);
    connect(never, &QPushButton::clicked, this, [this] {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr)
            c->set(QStringLiteral("ui/usageModeOnboardingDone"), true);
        if (m_launchHint) m_launchHint->hide();
    });
    buttons->addWidget(never);
    if (folder || archive) {
        auto* keep = new QPushButton(qtTrId("保持「%1」").arg(current), m_launchHint);
        keep->setObjectName(QStringLiteral("launchModeHintKeep"));
        connect(keep, &QPushButton::clicked, this, [this] {
            setUsageMode(m_usageMode);   // 记下这个选择(之后不再提示)
            if (m_launchHint) m_launchHint->hide();
        });
        buttons->addWidget(keep);
    }
    auto* primary = new QPushButton(folder || archive ? qtTrId("切到「%1」").arg(recName) : qtTrId("选择…"),
                                    m_launchHint);
    primary->setObjectName(QStringLiteral("launchModeHintPrimary"));
    primary->setProperty("janusPrimary", true);
    connect(primary, &QPushButton::clicked, this, [this, folder, archive, recommended] {
        if (m_launchHint) m_launchHint->hide();
        if (folder || archive) switchUsageMode(recommended);
        else if (auto* button = findChild<QToolButton*>(QStringLiteral("qbMode")))   // 工具栏可能已重建
            button->showMenu();
    });
    buttons->addWidget(primary);
    for (QPushButton* b : {never, primary}) b->setAutoDefault(false);
    lay->addLayout(buttons);

    m_launchHint->setFixedWidth(qRound(fh * (folder || archive ? 24.0 : 21.0)));
    m_launchHint->adjustSize();
    const QPoint at = modeButton->mapTo(this, QPoint(0, modeButton->height() + qRound(fh * 0.45)));
    m_launchHint->move(std::max(8, at.x()), at.y());
    m_launchHint->show();
    m_launchHint->raise();
}

void MainWindow::showUpdateFound(const UpdateRelease& release) {
    m_pendingRelease = std::make_unique<UpdateRelease>(release);
    UpdateDialog* dialog = updateDialog();
    dialog->showFound(release);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void MainWindow::startUpdateDownload() {
    if (!m_pendingRelease || !m_pendingRelease->installer.isUsable()) return;
    if (!m_launchUpdateInstaller) {
        m_launchUpdateInstaller = new UpdateInstaller(this);
        connect(m_launchUpdateInstaller, &UpdateInstaller::progress, this,
                [this](qint64 received, qint64 total) {
            const int percent = total > 0
                ? int((received * 100) / total) : 0;
            statusBar()->showMessage(
                qtTrId("正在下载并校验安装器… %1%").arg(percent));
            if (m_updateDialog) m_updateDialog->showDownloading(received, total);
        });
        connect(m_launchUpdateInstaller, &UpdateInstaller::failed, this,
                [this](const QString& error) {
            if (m_launchUpdateInstallPending) {
                m_launchUpdateInstallPending = false;
                finishUpdateInstall(false);
            }
            if (std::exchange(m_updateDownloadCancelled, false)) {
                statusBar()->showMessage(qtTrId("已取消下载"), 4000);
                if (m_updateDialog && m_pendingRelease) m_updateDialog->showFound(*m_pendingRelease);
                return;
            }
            statusBar()->showMessage(qtTrId("更新失败：%1").arg(error),
                                     10000);
            // 失败留在面板里(复制详情 / 重试);「后台继续」藏起来的面板重新出来说明。
            UpdateDialog* dialog = updateDialog();
            dialog->showFailed(error, true);
            dialog->show();
            dialog->raise();
        });
        connect(m_launchUpdateInstaller, &UpdateInstaller::ready, this,
                [this](const QString& path) {
            if (!beginUpdateInstall()) {
                if (m_updateDialog) m_updateDialog->showInstallCancelled();
                return;
            }
            m_launchUpdateInstallPending = true;
            statusBar()->showMessage(
                qtTrId("签名校验通过，正在启动安装器…"));
            if (m_updateDialog) m_updateDialog->showVerified();
            m_launchUpdateInstaller->launchInstallerAsync(path);
        });
        connect(m_launchUpdateInstaller, &UpdateInstaller::launched, this,
                [this] {
            if (m_launchUpdateInstallPending) {
                m_launchUpdateInstallPending = false;
                finishUpdateInstall(true);
            }
        });
    }
    if (m_launchUpdateInstaller->isBusy()) return;
    m_updateDownloadCancelled = false;
    if (m_updateDialog) m_updateDialog->showDownloading(0, m_pendingRelease->installer.size);
    m_launchUpdateInstaller->download(*m_pendingRelease);
}

MainWindow::~MainWindow() {
    // QObject children otherwise outlive the EditorSession member they use.
    delete std::exchange(m_pixelResidency, nullptr);
    m_compareReopenRequested = false;
    // Child destruction happens after our members are gone. In particular it
    // must not enqueue a compare reopen or access the archive lease map then.
    if (m_compare) m_compare->disconnect(this);
    // Save active slideshow preferences while this window and its config
    // context are still alive. QObject child destruction does not close it.
    if (m_slideshow) m_slideshow->close();
    // F18 片3c(六审中3):关窗即取消在途 APNG 解码——context 绑定与
    // shared_ptr 令牌保证无悬挂,但不取消的话 worker 会解完全部帧,
    // 空耗 CPU/内存并拖延进程退出。
    invalidateApngCandidate();
    // 片2:先断坞→本窗的信号与事件过滤。子控件在 ~QObject 阶段按任意顺序
    // 删除,坞拆除中仍会发 visibilityChanged/事件,而此时 QMainWindow 布局
    // 已亡,refreshDockToggle 里的 dockWidgetArea() 会踩悬垂布局崩溃。
    if (m_thumbDock) {
        m_thumbDock->disconnect(this);
        m_thumbDock->removeEventFilter(this);
    }
    if (m_tabBar) m_tabBar->disconnect(this);
    if (centralWidget()) centralWidget()->removeEventFilter(this);
    m_dockHandle = nullptr;
    if (m_ctx && m_ctx->services()) {
        m_ctx->services()->unregisterService<IThumbnailStripUiService>();
        m_ctx->services()->unregisterService<IImageEditUiService>();
        m_ctx->services()->unregisterService<IDocumentChangeUiService>();
    }
    m_thumbService = nullptr;
}

void MainWindow::closeEvent(QCloseEvent* e) {
    // F14 片6:驻留/退出决策集中在 Coordinator(设计 T5,真值表单测)。
    TrayLifecycleCoordinator::Inputs in;
    in.closeToTraySetting = m_ctx && m_ctx->config()
        && m_ctx->config()->get(QStringLiteral("ui/tray/closeToTray"), false)
               .toBool();
    in.trayAvailable = m_trayAvailabilityProbe && m_trayAvailabilityProbe();
    in.quitRequested = m_quitting;
    in.savingSession = qApp->isSavingSession();
    if (TrayLifecycleCoordinator::decideOnClose(in)
        == TrayLifecycleCoordinator::Decision::EnterResidency) {
        m_compareReopenRequested = false;
        saveWindowSession();   // 驻留前存几何(恒做,与退出路径同口径)
        enterResidency();
        e->ignore();
        return;
    }
    if (!(m_quitting && m_updateExitApproved)) {
        if (!confirmLeaveEditedImage()) {
            e->ignore();
            return;
        }
        if (m_tabModel) {
            const QList<int> dirtyBg = m_tabModel->dirtyTabIndices(m_tabModel->activeIndex());
            for (const int idx : dirtyBg) {
                if (!confirmDiscardBackgroundTab(idx)) {
                    e->ignore();
                    return;
                }
            }
        }
    }
    m_compareReopenRequested = false;
    saveWindowSession();
    if (m_slideshow) m_slideshow->close();
    QMainWindow::closeEvent(e);
    // QuitNow 显式退出(一审高1):qOLWC 可能为 false(驻留能力开且此次是
    // 降级/注销路径),accept 不会隐式退——排队显式 quit。requestQuit 路径
    // 自带 quit,不重复。
    if (!QApplication::quitOnLastWindowClosed() && !m_quitting)
        QTimer::singleShot(0, qApp, &QCoreApplication::quit);
}

void MainWindow::setTrayAvailabilityProbe(std::function<bool()> probe) {
    m_trayAvailabilityProbe = std::move(probe);
}

void MainWindow::requestQuit() {
    if (m_editPromptActive || m_saveInProgress) return;
    const QPointer<MainWindow> self(this);
    m_quitting = true;
    updatePixelResidency();
    const bool accepted = close();
    if (!self) return;
    if (accepted) qApp->quit();
    else {
        m_quitting = false;
        updatePixelResidency();
    }
}

void MainWindow::requestRestart() {
    m_restartRequested = true;
    requestQuit();
    if (!m_quitting) m_restartRequested = false;   // 在未保存提示里取消了,或正忙
}

// ---- F35 片5:手势装配/派发(设计 T6/T7) ----

void MainWindow::applyGestureConfig() {
    if (!m_view) return;
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    const bool enabled =
        cfg ? cfg->get(QStringLiteral("ui/gestures/enabled"), true).toBool()
            : true;
    const Qt::MouseButton btn =
        (cfg && cfg->get(QStringLiteral("ui/gestures/triggerButton"),
                         QStringLiteral("right")).toString()
                    == QLatin1String("middle"))
            ? Qt::MiddleButton : Qt::RightButton;
    const int sens =
        cfg ? cfg->get(QStringLiteral("ui/gestures/sensitivity"), 1).toInt() : 1;
    if (m_gestureMap) m_gestureMap->reload();   // 设置页映射变更即时生效
    m_view->setGestureConfig(enabled, btn,
                             GestureRecognizer::minSegForSensitivity(sens));
    m_view->setGestureMapLookup([this](const QString& seq) {
        return m_gestureMap ? m_gestureMap->actionFor(seq) : QString();
    });
    m_view->setGestureActionTitleLookup([](const QString& id) {
        const auto* info = GestureActions::find(id);
        return info ? info->title : id;
    });
    updateGestureOverlayInset();
}

// HUD 底部让位 = 可见底部工具条的真实占位(一审中6:bar 尺寸随字体动态
// 派生,固定值必失准;fs-bar/playbar parent 均为 viewport,y 即视口坐标)。
void MainWindow::updateGestureOverlayInset() {
    if (!m_view) return;
    int inset = 0;
    const int vh = m_view->viewport()->height();
    if (m_fsBar && m_fsBar->barShown())   // 落定位置:进场浮起途中也按最终占位让
        inset = std::max(inset, vh - m_fsBar->restingTop());
    if (m_playbackBar && m_playbackBar->isVisible())
        inset = std::max(inset, vh - m_playbackBar->y());
    if (m_compareBar && m_compareBar->isVisible())   // 片4/5 复核修正(中1)
        inset = std::max(inset, vh - m_compareBar->y());
    if (m_modeToast) m_modeToast->setBottomInset(std::max(0, inset));   // B2-10 提示站在底部浮条上面
    if (m_captureToast) m_captureToast->setBottomInset(std::max(0, inset));
    m_view->setGestureBottomInset(std::max(0, inset));
}

void MainWindow::closeCurrentDocumentGuarded() {
    // 二审中2:关闭图片无成员 QAction(菜单是 lambda 直调)——守卫函数
    // 替门控:doc 存在且 open 才执行,否则 no-op。
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (doc && doc->isOpen() && confirmLeaveEditedImage()) doc->close();
}

void MainWindow::refreshCurrentDocumentGuarded() {
    // 二审中3:直接再 open 会命中帧缓存不重解——invalidate+close+open 正规
    // 链;多页图刷新后回第 1 页(文件已被外部改写,页数可能已变,保守);
    // archive 上下文 no-op(临时抽取页无重载语义)。
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    if (m_ctx->navigator() && m_ctx->navigator()->isArchiveContext()) {
        if (m_ctx->logger())
            m_ctx->logger()->info("janus.ui.gesture",
                                  QStringLiteral("refresh: archive context, "
                                                 "no-op"));
        return;
    }
    const QString path = doc->currentPath();
    if (path.isEmpty()) return;
    if (!confirmLeaveEditedImage()) return;
    doc->invalidate(path);
    doc->close();
    doc->open(path);
}

void MainWindow::dispatchGestureAction(const QString& actionId) {
    if (actionId == QLatin1String("next")) { onNavNext(); return; }
    if (actionId == QLatin1String("prev")) { onNavPrev(); return; }
    if (!m_view) return;
    if (actionId == QLatin1String("zoom-in"))  { m_view->zoomIn();  return; }
    if (actionId == QLatin1String("zoom-out")) { m_view->zoomOut(); return; }
    if (actionId == QLatin1String("fit"))      { m_view->fitToWindow(); return; }
    if (actionId == QLatin1String("rotate-cw"))  { m_view->rotateRight(); return; }
    if (actionId == QLatin1String("rotate-ccw")) { m_view->rotateLeft();  return; }
    if (actionId == QLatin1String("fullscreen")) { onActionFullScreen(); return; }
    if (actionId == QLatin1String("refresh")) {
        refreshCurrentDocumentGuarded();
        return;
    }
    if (actionId == QLatin1String("close")) {
        closeCurrentDocumentGuarded();
        return;
    }
    if (actionId == QLatin1String("delete")) {
        // 破坏性:走 QAction 门控(disabled 时 trigger 内部 no-op,加载期
        // 禁用态天然生效,设计 T6)。
        if (m_deleteAct) m_deleteAct->trigger();
        return;
    }
    if (m_ctx && m_ctx->logger())
        m_ctx->logger()->warn("janus.ui.gesture",
                              QStringLiteral("unknown action '%1'").arg(actionId));
}

// 恢复 perf 预算——与启动应用/设置页同口径(memory/cacheBudgetMB ×1MiB,
// maxFrameMP × kFrameBudgetBytesPerMegapixel)。
void MainWindow::applyCacheBudgetFromConfig() {
    if (!m_ctx || !m_ctx->config() || !m_ctx->document()) return;
    const int mb =
        m_ctx->config()->get(QStringLiteral("memory/cacheBudgetMB"), 256).toInt();
    const int mp =
        m_ctx->config()->get(QStringLiteral("memory/maxFrameMP"), 32).toInt();
    m_ctx->document()->setCacheBudget(
        qint64(mb) * 1048576,
        qint64(mp) * janus::core::kFrameBudgetBytesPerMegapixel);
}

// F14 片6:进驻留(设计 T7 policy:可再生缓存清/用户状态留/周期活动停)。
void MainWindow::enterResidency() {
    if (m_resident) return;   // 幂等:重复 enter 不覆盖播放态快照(二审中2)
    m_resident = true;
    emit residencyChanged(true);   // hide 前发:app 层销毁浏览窗+托盘显图标
    // 可见次级顶层窗随隐(放映/对比/双页等走各自 close 语义;Popup/ToolTip
    // 瞬态除外;浏览窗 close=hide,销毁由 residencyChanged 在 app 层完成)。
    const auto tops = QApplication::topLevelWidgets();
    for (QWidget* w : tops) {
        if (w == this || !w->isVisible()) continue;
        const Qt::WindowType t = w->windowType();
        if (t == Qt::Popup || t == Qt::ToolTip) continue;
        w->close();
    }
    // 预读预算钳零:既存帧全逐出 + 在飞预读完成后回填被拒(竞态闭合)。
    if (m_ctx && m_ctx->document()) m_ctx->document()->setCacheBudget(0, 0);
    if (m_thumbModel) m_thumbModel->clearPixmapCache();
    // 动画:帧序列保留(用户状态),仅停计时器;记播放态供呼出恢复。
    AnimPlaybackController* ctrl = m_view ? m_view->animPlayback() : nullptr;
    m_animWasPlayingBeforeResidency =
        ctrl && ctrl->state() == AnimPlaybackController::State::Playing;
    if (ctrl) ctrl->pause();
    hide();
}

void MainWindow::leaveResidencyAndShow() {
    const bool wasResident = m_resident;
    if (wasResident) {
        m_resident = false;
        applyCacheBudgetFromConfig();
        AnimPlaybackController* ctrl = m_view ? m_view->animPlayback() : nullptr;
        if (ctrl && m_animWasPlayingBeforeResidency) ctrl->resume();
        m_animWasPlayingBeforeResidency = false;
        if (m_deferredLaunchChecks) {   // TrayStart 挂起的启动期检查补跑(T9)
            m_deferredLaunchChecks = false;
            QTimer::singleShot(0, this, &MainWindow::onLaunchUpdateCheck);
            scheduleAssocOnboardingHint();
        }
    }
    show();
    setWindowState(windowState() & ~Qt::WindowMinimized);
    raise();
    activateWindow();
    if (wasResident) emit residencyChanged(false);   // show 后发(§3)
}

void MainWindow::toggleMainWindowVisibility() {
    // 片6 复核修正(中2):契约=「可见**且前台**才隐」——主窗在后台时按
    // 热键是想呼到前台,原实现漏 isActiveWindow 会反把它藏进驻留。
    if (isVisible() && !isMinimized() && isActiveWindow()) {
        // 热键隐藏不经 closeEvent 决策,但同样受「不可达」保护:托盘不可用
        // 时退化最小化,绝不藏进程(设计 §6-1)。
        if (m_trayAvailabilityProbe && m_trayAvailabilityProbe())
            enterResidency();
        else
            showMinimized();
        return;
    }
    leaveResidencyAndShow();
}

void MainWindow::startInTrayResidency() {
    // `--tray-start` 主实例:本就未 show,仅置驻留位并广播(托盘图标可见性
    // 由 app 层 residencyChanged 接线决定;预算本空,无收敛动作)。
    if (m_resident) return;
    m_resident = true;
    emit residencyChanged(true);
}

void MainWindow::buildMenus() {
    // 品牌徽标放菜单栏左角(对齐设计稿 .brand);菜单随其右排。
    m_brand = new BrandBadge(this);
    menuBar()->setCornerWidget(m_brand, Qt::TopLeftCorner);
#ifdef Q_OS_WIN
    // 无边框平台:右角簇 = 高频动作条 + 自绘窗口控制(对齐设计稿 .qbar + .winctrls)。
    auto* rightCluster = new QWidget(this);
    rightCluster->setObjectName(QStringLiteral("menuRightCluster"));
    auto* rcl = new QHBoxLayout(rightCluster);
    rcl->setContentsMargins(0, 0, 0, 0);
    rcl->setSpacing(2);
    m_winControls = new WindowControls(rightCluster);
    rcl->addWidget(m_winControls);
    connect(m_winControls, &WindowControls::minimizeRequested, this, &QWidget::showMinimized);
    connect(m_winControls, &WindowControls::maximizeToggleRequested, this,
            [this] { if (isMaximized()) showNormal(); else showMaximized(); });
    connect(m_winControls, &WindowControls::closeRequested, this, &QWidget::close);
    menuBar()->setCornerWidget(rightCluster, Qt::TopRightCorner);
#else
    // 其它平台:保留原生标题栏与窗口控制,右角仅放高频动作条。
    // Viewing actions live in their own row so menus remain usable on narrow windows.
#endif
    // 品牌色金属标题栏(B2-12):底色在 QMenuBar 自绘前铺,失焦叠层置顶。
    m_titleBarDecor = new MetalBarDecor(
        menuBar(), MetalEdge::Bottom,
        janus::core::metalBarPalette(janus::core::MetalBar::Title, chromeThemeMode()));
    applyChromeTheme();
    // 菜单栏换字号 / 换主题后,窗控跟随菜单项高度(eventFilter → syncWindowControlsHeight)。
    menuBar()->installEventFilter(this);

    // 菜单栏(设计稿 B2-04)是全部功能的骨架,不随使用模式变化。菜单与子菜单都用
    // MenuBarMenu:不画工具栏共用动作带来的图标,左侧统一留勾选列。
    const auto topMenu = [this](const QString& title) {
        auto* menu = new MenuBarMenu(title, this);
        menuBar()->addMenu(menu);
        return menu;
    };
    m_fileMenu     = topMenu(qtTrId("文件(&F)"));
    m_editMenu     = topMenu(qtTrId("编辑(&E)"));   // 片U1
    m_viewMenu     = topMenu(qtTrId("视图(&V)"));
    m_pluginMenu   = topMenu(qtTrId("插件(&P)"));
    m_settingsMenu = topMenu(qtTrId("设置(&S)"));
    m_helpMenu     = topMenu(qtTrId("帮助(&H)"));

    auto* settingsAct = m_settingsMenu->addAction(qtTrId("设置..."));
    settingsAct->setShortcut(QKeySequence(QStringLiteral("Ctrl+,")));
    connect(settingsAct, &QAction::triggered, this, &MainWindow::onSettings);

    // 片U1:全局编辑撤销/重做——编辑类插件统一经 applyImage 换帧,此处是
    // 用户侧唯一回撤入口;无历史时置灰(refreshUndoActions 联动)。
    m_editPanelAct = new QAction(qtTrId("编辑记录"), this);
    m_editPanelAct->setObjectName(QStringLiteral("actEditHistory"));
    m_editPanelAct->setCheckable(true);
    connect(m_editPanelAct, &QAction::toggled, this, &MainWindow::showEditHistoryPanel);
    m_undoAct = m_editMenu->addAction(qtTrId("撤销(&U)"));
    m_undoAct->setObjectName(QStringLiteral("actEditUndo"));
    m_undoAct->setShortcut(QKeySequence::Undo);   // Windows: Ctrl+Z
    m_undoAct->setEnabled(false);
    connect(m_undoAct, &QAction::triggered, this, &MainWindow::onEditUndo);
    m_redoAct = m_editMenu->addAction(qtTrId("重做(&R)"));
    m_redoAct->setObjectName(QStringLiteral("actEditRedo"));
    m_redoAct->setShortcut(QKeySequence::Redo);   // Windows: Ctrl+Y
    m_redoAct->setEnabled(false);
    connect(m_redoAct, &QAction::triggered, this, &MainWindow::onEditRedo);
    m_editMenu->addAction(m_editPanelAct);   // B7-T4 编辑记录
    m_rawDevelopAct = m_editMenu->addAction(qtTrId("RAW 显影…"));   // B7-T5,只对 RAW 可用
    m_rawDevelopAct->setObjectName(QStringLiteral("actRawDevelop"));
    m_rawDevelopAct->setEnabled(false);
    connect(m_rawDevelopAct, &QAction::triggered, this, &MainWindow::onRawDevelop);

    // 片F3(P30):剪贴板互通。复制走显示帧(含已应用编辑,与保存链路同源),
    // 粘贴支持位图(截图)与文件/目录 URL;位图落临时 PNG 走常规打开。
    m_editMenu->addSeparator();
    m_copyImageAct = m_editMenu->addAction(qtTrId("复制图像(&C)"));
    m_copyImageAct->setObjectName(QStringLiteral("actEditCopyImage"));
    m_copyImageAct->setShortcut(QKeySequence::Copy);   // Windows: Ctrl+C
    m_copyImageAct->setEnabled(false);
    m_copyImageAct->setStatusTip(
        qtTrId("把当前显示图像复制到剪贴板（含已应用的编辑效果）"));
    connect(m_copyImageAct, &QAction::triggered, this, &MainWindow::onCopyImage);

    m_copyFileAct = m_editMenu->addAction(qtTrId("复制文件(&F)"));
    m_copyFileAct->setObjectName(QStringLiteral("actEditCopyFile"));
    m_copyFileAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C));
    m_copyFileAct->setEnabled(false);
    m_copyFileAct->setStatusTip(
        qtTrId("把当前图片文件复制到剪贴板（粘贴到资源管理器/聊天工具即为文件）"));
    connect(m_copyFileAct, &QAction::triggered, this, &MainWindow::onCopyFile);

    m_pasteAct = m_editMenu->addAction(qtTrId("粘贴(&P)"));
    m_pasteAct->setObjectName(QStringLiteral("actEditPaste"));
    m_pasteAct->setShortcut(QKeySequence::Paste);   // Windows: Ctrl+V
    m_pasteAct->setStatusTip(qtTrId("打开剪贴板中的图像（截图）或文件/文件夹"));
    connect(m_pasteAct, &QAction::triggered, this, &MainWindow::onPasteClipboard);
    // 可用态随剪贴板内容联动(本进程与外部进程的变更都经 dataChanged 到达)。
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged,
            this, &MainWindow::refreshPasteAction);
    refreshPasteAction();

    m_anchorMenus.insert(QStringLiteral("main_menu/file"),    m_fileMenu);
    m_anchorMenus.insert(QStringLiteral("main_menu/edit"),    m_editMenu);
    m_anchorMenus.insert(QStringLiteral("main_menu/view"),    m_viewMenu);
    m_anchorMenus.insert(QStringLiteral("main_menu/plugins"), m_pluginMenu);
    m_anchorMenus.insert(QStringLiteral("main_menu/help"),    m_helpMenu);

    auto* pluginHubAct = m_pluginMenu->addAction(qtTrId("插件中心..."));
    connect(pluginHubAct, &QAction::triggered, this, &MainWindow::onPluginHub);
    auto* pluginManagerAct = m_pluginMenu->addAction(qtTrId("插件管理..."));
    connect(pluginManagerAct, &QAction::triggered, this, &MainWindow::onPluginManager);
    m_pluginMenu->addSeparator();

    // 插件命令分类子菜单:顶层只留固定项 + 4 组,不再平铺全部插件命令。
    // 锚点段为稳定英文 id(main_menu/plugins/<组>),显示名中文;
    // 归组映射见 groupedPluginAnchor(按命令 id 的插件段查表)。
    const struct { const char* seg; const char* objName; QString title; } kGroups[] = {
        {"adjust",    "pluginGroupAdjust",    qtTrId("调整增强(&A)")},
        {"decorate",  "pluginGroupDecorate",  qtTrId("修饰叠加(&D)")},
        {"transform", "pluginGroupTransform", qtTrId("变换尺寸(&T)")},
        {"tools",     "pluginGroupTools",     qtTrId("工具(&U)")},
    };
    for (const auto& g : kGroups) {
        QMenu* sub = addMenuBarSubmenu(m_pluginMenu, g.title);
        sub->setObjectName(QLatin1String(g.objName));
        m_anchorMenus.insert(QStringLiteral("main_menu/plugins/") + QLatin1String(g.seg), sub);
    }

    auto* openAct = m_fileMenu->addAction(qtTrId("打开(&O)..."));
    openAct->setObjectName(QStringLiteral("daily.open"));
    m_dailyActions.insert(QStringLiteral("open"), openAct);
    openAct->setShortcut(QKeySequence::Open);
    connect(openAct, &QAction::triggered, this, &MainWindow::onActionOpen);

    auto* openDirAct = m_fileMenu->addAction(qtTrId("打开文件夹(&D)..."));
    openDirAct->setObjectName(QStringLiteral("daily.openFolder"));
    m_dailyActions.insert(QStringLiteral("openFolder"), openDirAct);
    openDirAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    connect(openDirAct, &QAction::triggered, this, &MainWindow::onActionOpenFolder);

    // F11(P42) 网络 URL 直接打开:输入/粘贴图片网址,下载到临时区走常规打开。
    // 快捷入口另有 Ctrl+V 粘贴链接(onPasteClipboard 识别 http/https 文本)。
    auto* openUrlAct = m_fileMenu->addAction(qtTrId("打开网络图片(&U)..."));
    openUrlAct->setObjectName(QStringLiteral("actFileOpenUrl"));
    openUrlAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_U));
    openUrlAct->setStatusTip(qtTrId("输入或粘贴图片网址，下载后直接查看"));
    connect(openUrlAct, &QAction::triggered, this, &MainWindow::onOpenFromUrl);
    addAction(openUrlAct);

    // F45: multi-tab menu actions (MenuBarMenu submenu keeps File menu compact
    // while exposing every tab action to shortcuts and Command Palette).
    QMenu* tabMenu = addMenuBarSubmenu(m_fileMenu, qtTrId("标签页(&B)"));
    tabMenu->setObjectName(QStringLiteral("menuFileTabs"));
    m_newTabAct = tabMenu->addAction(qtTrId("新建标签页"));
    m_newTabAct->setObjectName(QStringLiteral("actTabNew"));
    m_newTabAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_N));
    connect(m_newTabAct, &QAction::triggered, this, &MainWindow::onNewTab);
    addAction(m_newTabAct);

    m_openInNewTabAct = tabMenu->addAction(qtTrId("在新标签页中打开…"));
    m_openInNewTabAct->setObjectName(QStringLiteral("actTabOpenNew"));
    m_openInNewTabAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N));
    connect(m_openInNewTabAct, &QAction::triggered, this, &MainWindow::onOpenInNewTab);
    addAction(m_openInNewTabAct);

    m_closeTabAct = tabMenu->addAction(qtTrId("关闭标签页"));
    m_closeTabAct->setObjectName(QStringLiteral("actTabClose"));
    m_closeTabAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_W));
    m_closeTabAct->setEnabled(false);
    connect(m_closeTabAct, &QAction::triggered, this, &MainWindow::onCloseCurrentTab);
    addAction(m_closeTabAct);

    m_closeOtherTabsAct = tabMenu->addAction(qtTrId("关闭其他标签页"));
    m_closeOtherTabsAct->setObjectName(QStringLiteral("actTabCloseOthers"));
    m_closeOtherTabsAct->setEnabled(false);
    connect(m_closeOtherTabsAct, &QAction::triggered, this, &MainWindow::onCloseOtherTabs);

    tabMenu->addSeparator();
    m_prevTabAct = tabMenu->addAction(qtTrId("上一个标签页"));
    m_prevTabAct->setObjectName(QStringLiteral("actTabPrev"));
    m_prevTabAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab));
    m_prevTabAct->setEnabled(false);
    connect(m_prevTabAct, &QAction::triggered, this, &MainWindow::onPrevTab);
    addAction(m_prevTabAct);

    m_nextTabAct = tabMenu->addAction(qtTrId("下一个标签页"));
    m_nextTabAct->setObjectName(QStringLiteral("actTabNext"));
    m_nextTabAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Tab));
    m_nextTabAct->setEnabled(false);
    connect(m_nextTabAct, &QAction::triggered, this, &MainWindow::onNextTab);
    addAction(m_nextTabAct);

    // 文件浏览窗：发 browseRequested 让 main 唤起/前置 FileBrowserWindow。
    auto* browseAct = m_fileMenu->addAction(qtTrId("浏览…"));
    browseAct->setObjectName(QStringLiteral("daily.browse"));
    m_dailyActions.insert(QStringLiteral("browse"), browseAct);
    connect(browseAct, &QAction::triggered, this, &MainWindow::browseRequested);

    m_recentMenu = addMenuBarSubmenu(m_fileMenu, qtTrId("最近文件(&R)"));

    // P09：按时间分组的浏览历史（最近文件只直显前若干条，完整历史在此）
    auto* historyAct = m_fileMenu->addAction(qtTrId("浏览历史(&Y)..."));
    historyAct->setObjectName(QStringLiteral("daily.history"));
    m_dailyActions.insert(QStringLiteral("history"), historyAct);
    historyAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_H));
    connect(historyAct, &QAction::triggered, this, &MainWindow::onRecentHistory);
    addAction(historyAct);

    m_fileMenu->addSeparator();
    m_propertiesAct = m_fileMenu->addAction(qtTrId("属性(&I)..."));
    m_propertiesAct->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Return));
    m_propertiesAct->setEnabled(false);
    connect(m_propertiesAct, &QAction::triggered, this, &MainWindow::onImageProperties);
    m_fileMenu->addSeparator();

    // P07：安全另存为——按配置策略擦除元数据，core::SafeSaver 原子写盘。
    m_safeSaveAct = m_fileMenu->addAction(qtTrId("安全另存为(&E)..."));
    m_safeSaveAct->setStatusTip(
        qtTrId("另存为新文件，清除文本、EXIF/GPS 等隐私信息，保留色彩与分辨率信息（策略可在设置菜单配置）"));
    m_safeSaveAct->setEnabled(false);
    connect(m_safeSaveAct, &QAction::triggered, this, &MainWindow::onSafeSaveAs);

    // F30：无损隐私元数据擦除与 EXIF 编辑（JPEG/PNG/WebP 不重编码像素）。
    m_metadataPrivacyAct = m_fileMenu->addAction(qtTrId("隐私擦除与 EXIF 编辑…"));
    m_metadataPrivacyAct->setObjectName(QStringLiteral("actMetadataPrivacy"));
    m_metadataPrivacyAct->setStatusTip(
        qtTrId("无损抹除 GPS/隐私元数据，或修改拍摄时间、方向、作者与版权信息"));
    m_metadataPrivacyAct->setEnabled(false);
    connect(m_metadataPrivacyAct, &QAction::triggered, this, &MainWindow::onMetadataPrivacy);
    m_dailyActions.insert(QStringLiteral("metadataPrivacy"), m_metadataPrivacyAct);

    // P10：免对话框快速另存为。QImage 写盘不带元数据；命名冲突自动追加 "(n)"。
    m_quickSaveMenu = addMenuBarSubmenu(m_fileMenu, qtTrId("快速另存为(&Q)"));
    m_quickSaveMenu->menuAction()->setStatusTip(
        qtTrId("免对话框按默认参数另存 PNG/JPG/WebP/TIFF（JPG q=92 / WebP q=85）"));
    m_quickSaveMenu->setEnabled(false);
    // B4-07:格式行带参数(无损 / 质量),上次用的格式打点;点格式即保存。
    const struct { const char* name; QString detail; const char* suffix; } kQuickFormats[] = {
        {"PNG", qtTrId("无损"), "png"},
        {"JPG", qtTrId("质量 %1").arg(92), "jpg"},
        {"WebP", qtTrId("质量 %1").arg(85), "webp"},
        {"TIFF", qtTrId("无损"), "tif"},
    };
    const QString lastFormat = (m_ctx && m_ctx->config())
        ? m_ctx->config()->get(QStringLiteral("ui/quickSaveFormat"), QStringLiteral("png")).toString()
        : QStringLiteral("png");
    auto* formatGroup = new QActionGroup(m_quickSaveMenu);
    formatGroup->setExclusive(true);
    for (const auto& f : kQuickFormats) {
        auto* act = m_quickSaveMenu->addAction(
            QStringLiteral("%1 · %2").arg(QString::fromLatin1(f.name), f.detail));
        const QString suffix = QString::fromLatin1(f.suffix);
        act->setCheckable(true);
        act->setChecked(suffix == lastFormat);
        formatGroup->addAction(act);
        connect(act, &QAction::triggered, this, [this, act, suffix]() {
            act->setChecked(true);
            if (m_ctx && m_ctx->config())
                m_ctx->config()->set(QStringLiteral("ui/quickSaveFormat"), suffix);
            onQuickSaveTo(suffix);
        });
    }
    m_quickSaveMenu->addSeparator();
    m_quickSaveDirMenu = addMenuBarSubmenu(m_quickSaveMenu, qtTrId("输出目录"));
    auto* quickDirMenu = m_quickSaveDirMenu;
    {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        const QString curMode = cfg
            ? cfg->get(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("same")).toString()
            : QStringLiteral("same");
        auto* group = new QActionGroup(quickDirMenu);
        auto addMode = [&](const QString& text, const QString& mode) {
            QAction* a = quickDirMenu->addAction(text);
            a->setCheckable(true);
            a->setChecked(curMode == mode);
            group->addAction(a);
            return a;
        };
        QAction* sameAct = addMode(qtTrId("与原图同目录"), QStringLiteral("same"));
        QAction* deskAct = addMode(qtTrId("桌面"),       QStringLiteral("desktop"));
        QAction* custAct = addMode(qtTrId("自定义..."),   QStringLiteral("custom"));
        // B4-07:截图在临时文件夹时「与原图同目录」给出提醒;自定义行带上所选路径。
        connect(quickDirMenu, &QMenu::aboutToShow, this, [this, sameAct, custAct] {
            const QString current = (m_ctx && m_ctx->document()) ? m_ctx->document()->currentPath() : QString();
            const QString tempShots = QDir::cleanPath(QDir::tempPath() + QStringLiteral("/JanusPic/screenshots"));
            const bool inTemp = !current.isEmpty()
                && QDir::cleanPath(QFileInfo(current).absolutePath())
                       .startsWith(tempShots, Qt::CaseInsensitive);
            sameAct->setText(inTemp ? qtTrId("与原图同目录（截图在临时文件夹，关闭后会被清理）")
                                    : qtTrId("与原图同目录"));
            const QString path = (m_ctx && m_ctx->config())
                ? m_ctx->config()->get(QStringLiteral("ui/quickSaveDirPath"), QString{}).toString()
                : QString{};
            custAct->setText(path.isEmpty() ? qtTrId("自定义...")
                                            : qtTrId("自定义…（%1）").arg(QDir::toNativeSeparators(path)));
        });
        if (!deskAct->isChecked() && !custAct->isChecked()) sameAct->setChecked(true);
        connect(sameAct, &QAction::triggered, this, [this]() {
            if (m_ctx && m_ctx->config())
                m_ctx->config()->set(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("same"));
        });
        connect(deskAct, &QAction::triggered, this, [this]() {
            if (m_ctx && m_ctx->config())
                m_ctx->config()->set(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("desktop"));
        });
        connect(custAct, &QAction::triggered, this, [this, sameAct, deskAct, custAct]() {
            auto* cfg = m_ctx ? m_ctx->config() : nullptr;
            const QString prev = cfg
                ? cfg->get(QStringLiteral("ui/quickSaveDirPath"), QString{}).toString()
                : QString{};
            const QString picked = QFileDialog::getExistingDirectory(
                this, qtTrId("选择快速另存为输出目录"), prev);
            if (picked.isEmpty()) {
                // 取消选择：勾选回退到当前配置的模式
                const QString mode = cfg
                    ? cfg->get(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("same")).toString()
                    : QStringLiteral("same");
                sameAct->setChecked(mode == QLatin1String("same"));
                deskAct->setChecked(mode == QLatin1String("desktop"));
                custAct->setChecked(mode == QLatin1String("custom"));
                return;
            }
            if (cfg) {
                cfg->set(QStringLiteral("ui/quickSaveDirPath"), picked);
                cfg->set(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("custom"));
            }
        });
    }

    m_printAct = m_fileMenu->addAction(qtTrId("打印..."));
    m_printAct->setEnabled(false);
    m_printAct->setStatusTip(
        qtTrId("打印当前图片（适配页面，原生预览可选纸张/方向/边距/份数）"));
    connect(m_printAct, &QAction::triggered, this, &MainWindow::onPrint);

    // Snow viewer parity: expose the Windows Share contract from the daily
    // More menu and the image canvas context menu. Keep the action out of
    // non-Windows menus because the platform API is not available there.
#if defined(Q_OS_WIN)
    m_shareAct = m_fileMenu->addAction(qtTrId("分享"));
    m_shareAct->setObjectName(QStringLiteral("actFileShare"));
    m_shareAct->setEnabled(false);
    m_shareAct->setStatusTip(qtTrId("通过 Windows 分享当前图片文件"));
    connect(m_shareAct, &QAction::triggered, this, &MainWindow::onShareCurrent);

    m_openWithAct = m_fileMenu->addAction(qtTrId("用其他程序打开..."));
    m_openWithAct->setObjectName(QStringLiteral("actFileOpenWith"));
    m_openWithAct->setEnabled(false);
    m_openWithAct->setStatusTip(qtTrId("使用 Windows 打开方式选择其他图片程序"));
    connect(m_openWithAct, &QAction::triggered, this, &MainWindow::onOpenWithCurrent);

    m_revealInExplorerAct = m_fileMenu->addAction(qtTrId("在资源管理器中显示"));
    m_revealInExplorerAct->setObjectName(QStringLiteral("actFileRevealInExplorer"));
    m_revealInExplorerAct->setEnabled(false);
    m_revealInExplorerAct->setStatusTip(qtTrId("在 Windows 文件资源管理器中定位当前图片"));
    connect(m_revealInExplorerAct, &QAction::triggered,
            this, &MainWindow::onRevealCurrentInExplorer);
#endif

    // 片F4(P31):设为壁纸三样式子菜单。显示帧(含已应用编辑)经降采样落
    // AppData 固定路径后交系统渲染;样式由注册表键控制,应用侧不合成。
    m_wallpaperMenu = addMenuBarSubmenu(m_fileMenu, qtTrId("设为壁纸(&W)"));
    m_wallpaperMenu->setObjectName(QStringLiteral("menuFileWallpaper"));
    m_wallpaperMenu->menuAction()->setStatusTip(
        qtTrId("把当前显示图像设为桌面壁纸（含已应用的编辑效果）"));
    m_wallpaperMenu->setEnabled(false);
    const struct { WallpaperStyle style; const char* objName; QString text; }
        kWallpaperStyles[] = {
            {WallpaperStyle::Fill,   "actFileWallpaperFill",   qtTrId("填充（推荐）")},
            {WallpaperStyle::Center, "actFileWallpaperCenter", qtTrId("居中")},
            {WallpaperStyle::Tile,   "actFileWallpaperTile",   qtTrId("平铺")},
        };
    for (const auto& s : kWallpaperStyles) {
        QAction* act = m_wallpaperMenu->addAction(s.text);
        act->setObjectName(QLatin1String(s.objName));
        connect(act, &QAction::triggered, this,
                [this, style = s.style]() { setWallpaperWithStyle(style); });
    }
#if defined(Q_OS_WIN)
    m_wallpaperMenu->addSeparator();
    m_lockScreenAct = m_wallpaperMenu->addAction(qtTrId("设置为锁屏背景"));
    m_lockScreenAct->setObjectName(QStringLiteral("actFileLockScreen"));
    m_lockScreenAct->setEnabled(false);
    m_lockScreenAct->setStatusTip(qtTrId("把当前显示图像设为 Windows 锁屏背景"));
    connect(m_lockScreenAct, &QAction::triggered,
            this, &MainWindow::onSetLockScreenBackground);
#endif

    // 插件挂到「文件」的命令(收藏插件的 收藏 / 取消收藏、收藏夹…)排在这两条分隔线
    // 之间,不落到「退出」之后;没有插件时相邻分隔线由 QMenu 合并。
    m_fileMenu->addSeparator();
    m_anchorSlots.insert(m_fileMenu, m_fileMenu->addSeparator());

    // 片F2a:重命名当前文件。F2 对齐主流看图器;成功后无缝续看新路径。
    m_renameAct = m_fileMenu->addAction(qtTrId("重命名(&M)..."));
    m_renameAct->setObjectName(QStringLiteral("actFileRename"));
    m_renameAct->setShortcut(QKeySequence(Qt::Key_F2));
    m_renameAct->setEnabled(false);
    m_renameAct->setStatusTip(
        qtTrId("重命名当前图片文件（同名不覆盖，缩放/朝向随新名保持）"));
    connect(m_renameAct, &QAction::triggered, this, &MainWindow::onRenameCurrent);

    // 片F2b:复制到/移动到文件夹。目标经目录框选择并记住上次;同名冲突
    // 复用 P10 三选语义(confirmOverwrite 关时自动让位,永不覆盖)。
    m_copyToAct = m_fileMenu->addAction(qtTrId("复制到文件夹(&C)..."));
    m_copyToAct->setObjectName(QStringLiteral("actFileCopyTo"));
    m_copyToAct->setEnabled(false);
    m_copyToAct->setStatusTip(qtTrId("把当前图片复制到所选文件夹（原图不动）"));
    connect(m_copyToAct, &QAction::triggered, this, &MainWindow::onCopyToFolder);

    m_moveToAct = m_fileMenu->addAction(qtTrId("移动到文件夹(&V)..."));
    m_moveToAct->setObjectName(QStringLiteral("actFileMoveTo"));
    m_moveToAct->setEnabled(false);
    m_moveToAct->setStatusTip(qtTrId("把当前图片移动到所选文件夹（随后续看相邻图片）"));
    connect(m_moveToAct, &QAction::triggered, this, &MainWindow::onMoveToFolder);

    // A5:删除当前图。回收站/永久按 ui/general/deleteMode,删除后跳最近邻。
    m_deleteAct = m_fileMenu->addAction(qtTrId("删除(&T)"));
    m_deleteAct->setShortcut(QKeySequence::Delete);
    m_deleteAct->setEnabled(false);
    m_deleteAct->setStatusTip(
        qtTrId("删除当前图片（回收站或永久删除，可在设置▸常规配置）"));
    connect(m_deleteAct, &QAction::triggered, this, &MainWindow::onDeleteCurrent);

    m_fileMenu->addSeparator();
    // 不设 QKeySequence::Quit:Windows 上它是 PC 键盘没有的 Exit 键,菜单里只会多一个
    // 「Exit」读数;关窗仍是 Alt+F4。
    auto* quitAct = m_fileMenu->addAction(qtTrId("退出(&X)"));
    // F14 片6:显式退出走 requestQuit(close-to-tray 下 close 会驻留,
    // 「文件→退出」必须真退,设计 T5)。
    connect(quitAct, &QAction::triggered, this, &MainWindow::requestQuit);

    // 视图 — 缩放
    auto* fitAct = m_viewMenu->addAction(qtTrId("适应窗口"));
    fitAct->setObjectName(QStringLiteral("daily.fit"));
    m_dailyActions.insert(QStringLiteral("fit"), fitAct);
    fitAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_0));
    connect(fitAct, &QAction::triggered, m_view, &ImageView::fitToWindow);

    auto* actualAct = m_viewMenu->addAction(qtTrId("实际大小"));
    actualAct->setObjectName(QStringLiteral("daily.actual"));
    m_dailyActions.insert(QStringLiteral("actual"), actualAct);
    actualAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_1));
    connect(actualAct, &QAction::triggered, m_view, &ImageView::actualSize);

    auto* zoomInAct = m_viewMenu->addAction(qtTrId("放大"));
    zoomInAct->setObjectName(QStringLiteral("daily.zoomIn"));
    m_dailyActions.insert(QStringLiteral("zoomIn"), zoomInAct);
    zoomInAct->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_Plus),
                             QKeySequence(Qt::CTRL | Qt::Key_Equal)});
    connect(zoomInAct, &QAction::triggered, m_view, &ImageView::zoomIn);

    auto* zoomOutAct = m_viewMenu->addAction(qtTrId("缩小"));
    zoomOutAct->setObjectName(QStringLiteral("daily.zoomOut"));
    m_dailyActions.insert(QStringLiteral("zoomOut"), zoomOutAct);
    zoomOutAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Minus));
    connect(zoomOutAct, &QAction::triggered, m_view, &ImageView::zoomOut);

    // 视图 — 旋转 / 翻转（显示级，不改源文件；快捷键对齐设计悬浮工具栏稿 Ctrl+L/R）
    auto* rotateRightAct = m_viewMenu->addAction(qtTrId("向右旋转 90°"));
    rotateRightAct->setObjectName(QStringLiteral("daily.rotateRight"));
    m_dailyActions.insert(QStringLiteral("rotateRight"), rotateRightAct);
    rotateRightAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_R));
    connect(rotateRightAct, &QAction::triggered, m_view, &ImageView::rotateRight);
    addAction(rotateRightAct);   // 全屏隐藏菜单时快捷键仍生效

    auto* rotateLeftAct = m_viewMenu->addAction(qtTrId("向左旋转 90°"));
    rotateLeftAct->setObjectName(QStringLiteral("daily.rotateLeft"));
    m_dailyActions.insert(QStringLiteral("rotateLeft"), rotateLeftAct);
    rotateLeftAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_L));
    connect(rotateLeftAct, &QAction::triggered, m_view, &ImageView::rotateLeft);
    addAction(rotateLeftAct);

    auto* flipHAct = m_viewMenu->addAction(qtTrId("水平翻转"));
    connect(flipHAct, &QAction::triggered, m_view, &ImageView::flipHorizontal);

    auto* flipVAct = m_viewMenu->addAction(qtTrId("垂直翻转"));
    connect(flipVAct, &QAction::triggered, m_view, &ImageView::flipVertical);

    // P04 文件名搜索：Ctrl+F 唤出搜索栏（addAction 到窗口，全屏隐藏菜单时仍生效）
    auto* findAct = m_viewMenu->addAction(qtTrId("查找文件名(&F)..."));
    findAct->setObjectName(QStringLiteral("daily.find"));
    m_dailyActions.insert(QStringLiteral("find"), findAct);
    findAct->setShortcut(QKeySequence::Find);
    findAct->setStatusTip(qtTrId("按文件名过滤当前文件夹（支持子串/通配符/正则）"));
    connect(findAct, &QAction::triggered, this, &MainWindow::onFindToggle);
    addAction(findAct);

    // 视图 — 浏览（同时 addAction 到窗口，保证全屏隐藏菜单后快捷键仍生效）
    auto* prevAct = m_viewMenu->addAction(qtTrId("上一张"));
    prevAct->setObjectName(QStringLiteral("daily.prev"));
    m_dailyActions.insert(QStringLiteral("prev"), prevAct);
    prevAct->setShortcut(QKeySequence(Qt::Key_Left));
    connect(prevAct, &QAction::triggered, this, &MainWindow::onNavPrev);
    addAction(prevAct);

    auto* nextAct = m_viewMenu->addAction(qtTrId("下一张"));
    nextAct->setObjectName(QStringLiteral("daily.next"));
    m_dailyActions.insert(QStringLiteral("next"), nextAct);
    nextAct->setShortcut(QKeySequence(Qt::Key_Right));
    connect(nextAct, &QAction::triggered, this, &MainWindow::onNavNext);
    addAction(nextAct);

    auto* firstAct = m_viewMenu->addAction(qtTrId("第一张"));
    firstAct->setObjectName(QStringLiteral("daily.first"));
    m_dailyActions.insert(QStringLiteral("first"), firstAct);
    firstAct->setShortcut(QKeySequence(Qt::Key_Home));
    connect(firstAct, &QAction::triggered, this, &MainWindow::onNavFirst);
    addAction(firstAct);

    auto* lastAct = m_viewMenu->addAction(qtTrId("最后一张"));
    lastAct->setObjectName(QStringLiteral("daily.last"));
    m_dailyActions.insert(QStringLiteral("last"), lastAct);
    lastAct->setShortcut(QKeySequence(Qt::Key_End));
    connect(lastAct, &QAction::triggered, this, &MainWindow::onNavLast);
    addAction(lastAct);

    // T8.2:多页文档翻页(Ctrl+PgUp/PgDn,IrfanView/XnView 同键惯例)。
    // pageCount>1 才启用,边界方向禁用不循环(扫描件语义,设计 T8 §2.4)。
    m_prevPageAct = m_viewMenu->addAction(qtTrId("上一页"));
    m_prevPageAct->setObjectName(QStringLiteral("actPrevPage"));
    m_prevPageAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_PageUp));
    m_prevPageAct->setEnabled(false);
    connect(m_prevPageAct, &QAction::triggered, this, [this]() {
        if (auto* doc = m_ctx ? m_ctx->document() : nullptr;
            doc && confirmLeaveEditedImage())
            doc->setCurrentPage(doc->currentPage() - 1);
    });
    addAction(m_prevPageAct);

    m_nextPageAct = m_viewMenu->addAction(qtTrId("下一页"));
    m_nextPageAct->setObjectName(QStringLiteral("actNextPage"));
    m_nextPageAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_PageDown));
    m_nextPageAct->setEnabled(false);
    connect(m_nextPageAct, &QAction::triggered, this, [this]() {
        if (auto* doc = m_ctx ? m_ctx->document() : nullptr;
            doc && confirmLeaveEditedImage())
            doc->setCurrentPage(doc->currentPage() + 1);
    });
    addAction(m_nextPageAct);

    if (m_thumbDock) {
        QAction* toggleThumb = m_thumbDock->toggleViewAction();
        toggleThumb->setText(qtTrId("缩略图栏(&T)"));
        toggleThumb->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_T));
        m_viewMenu->addAction(toggleThumb);
        addAction(toggleThumb);
    }

    // 窗口悬浮工具栏开关:默认开,持久化;显隐还叠加「有图 && 非全屏」条件。
    m_floatBarAct = m_viewMenu->addAction(qtTrId("悬浮工具栏(&B)"));
    m_floatBarAct->setCheckable(true);
    {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        m_floatBarAct->setChecked(
            !cfg || cfg->get(QStringLiteral("ui/floatToolbar/visible"), true).toBool());
    }
    connect(m_floatBarAct, &QAction::toggled, this, [this](bool on) {
        if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
            cfg->set(QStringLiteral("ui/floatToolbar/visible"), on);
        refreshFloatToolbar();
    });

    // 缩略图大小（P03）：四档预设，运行时生效并持久化
    auto* thumbSizeMenu = addMenuBarSubmenu(m_viewMenu, qtTrId("缩略图大小(&Z)"));
    const std::pair<int, QString> thumbnailSizes[] = {
        {48, qtTrId("小 (48px)")}, {96, qtTrId("中 (96px)")},
        {128, qtTrId("大 (128px)")}, {192, qtTrId("特大 (192px)")}};
    for (const auto& [px, label] : thumbnailSizes) {
        auto* act = thumbSizeMenu->addAction(label);
        connect(act, &QAction::triggered, this, [this, px]() { setThumbnailSize(px); });
    }

    m_hudAct = m_viewMenu->addAction(qtTrId("信息浮层(&H)"));   // 与「属性」对话框区分(简报附录 B #2)
    m_hudAct->setCheckable(true);
    m_hudAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_H));
    connect(m_hudAct, &QAction::toggled, this, &MainWindow::onHudToggled);
    addAction(m_hudAct);

    // P05 颜色拾取器
    m_pickerAct = m_viewMenu->addAction(qtTrId("颜色拾取(&P)"));
    m_pickerAct->setCheckable(true);
    m_pickerAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_P));
    m_pickerAct->setStatusTip(qtTrId("激活后移动鼠标查看像素颜色，左键点击复制到剪贴板"));
    connect(m_pickerAct, &QAction::toggled, this, &MainWindow::onPickerToggled);
    addAction(m_pickerAct);

    // 片G1(F04/P22) 画中画放大:常驻角落面板放大显示鼠标所在区域细节(修图审片)。
    m_magnifierAct = m_viewMenu->addAction(qtTrId("画中画放大(&M)"));
    m_magnifierAct->setObjectName(QStringLiteral("actMagnifierPanel"));
    m_magnifierAct->setCheckable(true);
    m_magnifierAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_M));
    m_magnifierAct->setStatusTip(qtTrId("常驻小窗放大显示鼠标所在区域"));
    connect(m_magnifierAct, &QAction::toggled, this, &MainWindow::onMagnifierToggled);
    addAction(m_magnifierAct);   // 全屏隐藏菜单时快捷键仍生效
    // F04 片1:面板头部关闭钮 → 取消勾选(经 toggled 走同一关闭路径)。
    connect(m_view, &ImageView::magnifierCloseRequested, m_magnifierAct,
            [act = m_magnifierAct]() { act->setChecked(false); });
    // F04 片2:读数镜像到状态栏(无读数/关面板即清段)。
    connect(m_view, &ImageView::magnifierReadoutChanged, this,
            [this](bool valid, int zoomFactor, QPoint srcPixel, QColor c) {
                if (!m_statusBar) return;
                if (valid)
                    m_statusBar->setMagnifierInfo(zoomFactor, srcPixel, c,
                                                  m_view && m_view->magnifierPinned());
                else
                    m_statusBar->clearMagnifier();
            });
    // F04 片3:P/G 裸键(仅面板开启时启用;文本控件聚焦时经
    // ShortcutOverride 自然让位,同 F18 Space/,/. 模式)。
    // F04 终轮确认:P/G 不进快捷键表(Qt 对同时匹配的多上下文快捷键判
    // ambiguous 而非择优,插件命令重绑 P/G 即双双失效)——实际按键由
    // ImageView::keyPressEvent 处理;动作保留供程序触发/可发现性,
    // 提示文案标注键位。
    m_magnifierPinAct = new QAction(qtTrId("固定取样点 (P)"), this);
    m_magnifierPinAct->setObjectName(QStringLiteral("actMagnifierPin"));
    m_magnifierPinAct->setEnabled(false);
    connect(m_magnifierPinAct, &QAction::triggered, this, [this]() {
        if (auto* p = m_view->findChild<MagnifierPanel*>())
            p->setPinned(!p->isPinned());
    });
    m_magnifierGridAct = new QAction(qtTrId("像素网格 (G)"), this);
    m_magnifierGridAct->setObjectName(QStringLiteral("actMagnifierGrid"));
    m_magnifierGridAct->setEnabled(false);
    connect(m_magnifierGridAct, &QAction::triggered, this, [this]() {
        if (auto* p = m_view->findChild<MagnifierPanel*>())
            p->setPixelGridEnabled(!p->pixelGridEnabled());
    });
    // F04 片3:停靠角变化 → 信息 HUD 左上让位重算。
    connect(m_view, &ImageView::magnifierDockChanged, this,
            [this](int) { updateHud(); });

    m_overlayAct = m_viewMenu->addAction(qtTrId("鸟瞰图(&O)"));
    m_overlayAct->setCheckable(true);
    m_overlayAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_B));
    connect(m_overlayAct, &QAction::toggled, this, &MainWindow::onOverlayToggled);
    addAction(m_overlayAct);   // 全屏隐藏菜单时快捷键仍生效

    // 片F5(P24) 前后对比:把打开时原图按竖直分界叠在编辑结果左半,拖动揭示。
    // 仅在存在编辑历史(可撤销)时可用;快捷键 `\`(Lightroom 惯例)。
    m_beforeAfterAct = m_viewMenu->addAction(qtTrId("前后对比(&B)"));
    m_beforeAfterAct->setObjectName(QStringLiteral("actBeforeAfter"));
    m_beforeAfterAct->setCheckable(true);
    m_beforeAfterAct->setShortcut(QKeySequence(Qt::Key_Backslash));
    m_beforeAfterAct->setStatusTip(qtTrId("拖动分界线对比编辑前后（需有编辑历史）"));
    m_beforeAfterAct->setEnabled(false);
    connect(m_beforeAfterAct, &QAction::toggled, this, &MainWindow::onBeforeAfterToggled);
    addAction(m_beforeAfterAct);   // 全屏隐藏菜单时快捷键仍生效

    auto* fsAct = m_viewMenu->addAction(qtTrId("全屏"));
    fsAct->setObjectName(QStringLiteral("daily.fullscreen"));
    m_dailyActions.insert(QStringLiteral("fullscreen"), fsAct);
    fsAct->setShortcut(QKeySequence(Qt::Key_F11));
    connect(fsAct, &QAction::triggered, this, &MainWindow::onActionFullScreen);
    addAction(fsAct);

    auto* slideshowAct = m_viewMenu->addAction(qtTrId("幻灯片放映"));
    slideshowAct->setObjectName(QStringLiteral("daily.slideshow"));
    m_dailyActions.insert(QStringLiteral("slideshow"), slideshowAct);
    slideshowAct->setShortcut(QKeySequence(Qt::Key_F5));
    connect(slideshowAct, &QAction::triggered, this, &MainWindow::onSlideshow);
    addAction(slideshowAct);

    auto* compareAct = m_viewMenu->addAction(qtTrId("对比选片"));
    compareAct->setObjectName(QStringLiteral("actCompare"));
    connect(compareAct, &QAction::triggered, this, &MainWindow::onCompare);
    auto* dupCleanerAct = m_viewMenu->addAction(qtTrId("重复与相似图片清理…"));
    dupCleanerAct->setObjectName(QStringLiteral("actDuplicateCleaner"));
    connect(dupCleanerAct, &QAction::triggered, this, &MainWindow::onDuplicateCleaner);
    auto* dualPageAct = m_viewMenu->addAction(qtTrId("双页阅读"));
    dualPageAct->setObjectName(QStringLiteral("actDualPage"));
    connect(dualPageAct, &QAction::triggered, this, &MainWindow::onDualPage);
    // 使用模式的专属工具按键名复用这些动作(UsageModes.h),不另建同快捷键副本。
    m_dailyActions.insert(QStringLiteral("compare"), compareAct);
    m_dailyActions.insert(QStringLiteral("duplicates"), dupCleanerAct);
    m_dailyActions.insert(QStringLiteral("dualPage"), dualPageAct);
    m_dailyActions.insert(QStringLiteral("paste"), m_pasteAct);
    m_dailyActions.insert(QStringLiteral("copyImage"), m_copyImageAct);
    m_dailyActions.insert(QStringLiteral("copyFile"), m_copyFileAct);
    m_dailyActions.insert(QStringLiteral("print"), m_printAct);
    m_dailyActions.insert(QStringLiteral("undo"), m_undoAct);
    m_dailyActions.insert(QStringLiteral("redo"), m_redoAct);
    m_dailyActions.insert(QStringLiteral("beforeAfter"), m_beforeAfterAct);
    // B2 切片 B:模式专属工具需要、此前没有的命令(漫画与长图 / 整理与选片)。
    m_openBookAct = new QAction(qtTrId("打开书册…"), this);
    m_openBookAct->setObjectName(QStringLiteral("actOpenBook"));
    connect(m_openBookAct, &QAction::triggered, this, &MainWindow::onOpenBook);
    m_dailyActions.insert(QStringLiteral("openBook"), m_openBookAct);
    m_readDirAct = new QAction(qtTrId("阅读方向"), this);
    m_readDirAct->setObjectName(QStringLiteral("actReadDirection"));
    connect(m_readDirAct, &QAction::triggered, this, &MainWindow::toggleReadDirection);
    m_dailyActions.insert(QStringLiteral("readDirection"), m_readDirAct);
    m_coverAloneAct = new QAction(qtTrId("封面单页"), this);
    m_coverAloneAct->setObjectName(QStringLiteral("actCoverAlone"));
    m_coverAloneAct->setCheckable(true);
    connect(m_coverAloneAct, &QAction::toggled, this, [this](bool on) {
        if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
            cfg->set(QStringLiteral("dualPage/coverAlone"), on);
    });
    m_dailyActions.insert(QStringLiteral("coverAlone"), m_coverAloneAct);
    m_goToPageAct = new QAction(qtTrId("跳页…"), this);
    m_goToPageAct->setObjectName(QStringLiteral("actGoToPage"));
    connect(m_goToPageAct, &QAction::triggered, this, &MainWindow::onGoToPage);
    m_dailyActions.insert(QStringLiteral("goToPage"), m_goToPageAct);
    m_cull = std::make_unique<CullStore>(m_ctx ? m_ctx->config() : nullptr);
    for (int rating = 0; rating <= 5; ++rating) {
        auto* rate = new QAction(rating == 0 ? qtTrId("清除评分") : qtTrId("%1 星").arg(rating), this);
        rate->setObjectName(QStringLiteral("actRate%1").arg(rating));
        rate->setCheckable(rating > 0);
        connect(rate, &QAction::triggered, this, [this, rating] { setCurrentRating(rating); });
        m_dailyActions.insert(QStringLiteral("rate%1").arg(rating), rate);
        m_rateActs.append(rate);
    }
    refreshReaderActions();

    m_paletteAct = m_viewMenu->addAction(qtTrId("命令面板..."));
    // Ctrl+K 为主(既有习惯);Ctrl+Shift+P 对齐设计快捷键表(P25)。
    m_paletteAct->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_K),
                                QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P)});
    connect(m_paletteAct, &QAction::triggered, this, &MainWindow::onCommandPalette);
    addAction(m_paletteAct);   // 菜单未弹也生效（historyAct 先例）

    auto* escAct = new QAction(this);
    escAct->setShortcut(QKeySequence(Qt::Key_Escape));
    connect(escAct, &QAction::triggered, this, [this]() {
        // B3-04:取色中先退出取色,再按一次才退出全屏。
        if (m_pickerAct && m_pickerAct->isChecked()) {
            m_pickerAct->setChecked(false);
            return;
        }
        if (isFullScreen()) onActionFullScreen();
    });
    addAction(escAct);

    // F34 片4:默认查看器引导常驻入口(直达设置→文件关联)。
    auto* setDefaultAct = m_helpMenu->addAction(
        qtTrId("设为默认看图器…"));
    setDefaultAct->setObjectName(QStringLiteral("actSetDefaultViewer"));
    connect(setDefaultAct, &QAction::triggered, this,
            [this]() { openSettingsPage(qtTrId("文件关联")); });

    // B11-T1:版本、程序路径与各扩展名打开路径的只读诊断(可修复旧路径残留)。
    auto* diagAct = m_helpMenu->addAction(qtTrId("版本与打开路径诊断…"));
    diagAct->setObjectName(QStringLiteral("actDiagnostics"));
    connect(diagAct, &QAction::triggered, this, &MainWindow::onDiagnostics);

    m_helpMenu->addSeparator();
    auto* aboutAct = m_helpMenu->addAction(qtTrId("关于 JanusPic"));
    connect(aboutAct, &QAction::triggered, this, &MainWindow::onActionAbout);

    m_safeSaveAct->setShortcut(QKeySequence::Save);
    m_safeSaveAct->setObjectName(QStringLiteral("daily.saveCopy"));
    m_dailyActions.insert(QStringLiteral("saveCopy"), m_safeSaveAct);
    m_dailyActions.insert(QStringLiteral("properties"), m_propertiesAct);
    auto* themeAct = m_viewMenu->addAction(qtTrId("切换深/浅主题"));
    m_dailyActions.insert(QStringLiteral("theme"), themeAct);
    connect(themeAct, &QAction::triggered, this, &MainWindow::toggleThemeMode);
    auto* restoreAct = m_viewMenu->addAction(qtTrId("恢复日常看图布局"));
    restoreAct->setObjectName(QStringLiteral("actRestoreDailyLayout"));
    m_dailyActions.insert(QStringLiteral("restoreDaily"), restoreAct);
    connect(restoreAct, &QAction::triggered, this, &MainWindow::restoreDailyLayout);

    // 视图 ▸ 主题:跟随使用模式(默认)/ 绿白 / 红黑 / 跟随系统,与设置 ▸ 外观同一配置;
    // 手选颜色即退出跟随。
    m_themeMenu = addMenuBarSubmenu(m_viewMenu, qtTrId("主题"));
    m_themeMenu->setObjectName(QStringLiteral("menuViewTheme"));
    {
        auto* group = new QActionGroup(m_themeMenu);
        const struct { const char* name; QString text; ThemeChoice choice; } kThemes[] = {
            {"actThemeMode",   qtTrId("跟随使用模式"), ThemeChoice::Mode},
            {"actThemeLight",  qtTrId("绿白"),     ThemeChoice::Light},
            {"actThemeDark",   qtTrId("红黑"),     ThemeChoice::Dark},
            {"actThemeSystem", qtTrId("跟随系统"), ThemeChoice::System},
        };
        for (const auto& theme : kThemes) {
            QAction* act = m_themeMenu->addAction(theme.text);
            act->setObjectName(QLatin1String(theme.name));
            act->setCheckable(true);
            group->addAction(act);
            connect(act, &QAction::triggered, this,
                    [this, choice = theme.choice] { setThemeChoice(choice); });
        }
        connect(m_themeMenu, &QMenu::aboutToShow, this, &MainWindow::syncThemeMenu);
        syncThemeMenu();
    }

    // 视图菜单次序(设计稿 B2-04):缩放、旋转与翻转 ▸、导航与翻页 ▸、查找 | 浮层与面板
    // 开关 | 全屏与放映 | 全部功能、主题 ▸、恢复布局。动作在上面按功能分块创建,这里只
    // 定次序;「切换深/浅主题」留在「更多」与命令面板,菜单栏用「主题」子菜单。
    auto* turnMenu = addMenuBarSubmenu(m_viewMenu, qtTrId("旋转与翻转"));
    auto* navMenu = addMenuBarSubmenu(m_viewMenu, qtTrId("导航与翻页"));
    const auto arrange = [](QMenu* menu, const QList<QAction*>& order) {
        for (QAction* action : menu->actions()) menu->removeAction(action);   // 只摘不删
        for (QAction* action : order) {
            if (action) menu->addAction(action);
            else menu->addSeparator();
        }
    };
    arrange(turnMenu, {rotateRightAct, rotateLeftAct, flipHAct, flipVAct});
    arrange(navMenu, {prevAct, nextAct, firstAct, lastAct, nullptr, m_prevPageAct, m_nextPageAct});
    QList<QAction*> viewOrder{zoomInAct, zoomOutAct, fitAct, actualAct,
                              turnMenu->menuAction(), navMenu->menuAction(), findAct, nullptr,
                              m_hudAct, m_overlayAct, m_floatBarAct, m_pickerAct, m_magnifierAct,
                              m_beforeAfterAct};
    if (m_thumbDock) viewOrder.append(m_thumbDock->toggleViewAction());
    viewOrder << thumbSizeMenu->menuAction() << nullptr
              << fsAct << slideshowAct << compareAct << dualPageAct << nullptr
              << m_paletteAct << m_themeMenu->menuAction() << restoreAct;
    arrange(m_viewMenu, viewOrder);
    buildQuickBar();
}

// ---- P04 文件名搜索栏 ----
QWidget* MainWindow::buildQuickBar() {
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
        m_dailyToolbarLayout = DailyToolbarLayoutModel::fromVariant(
            cfg->get(QStringLiteral("ui/dailyToolbarLayout")).toMap());
    else
        m_dailyToolbarLayout = DailyToolbarLayoutModel::defaults();
    auto* bar = new QToolBar(qtTrId("日常看图"), this);
    m_dailyToolbar = bar;
    bar->setObjectName(QStringLiteral("quickBar"));
    bar->setMovable(false);
    bar->setFloatable(false);
    bar->setContextMenuPolicy(Qt::PreventContextMenu);
    bar->setIconSize(QSize(18, 18));
    if (m_tabToolbar) {
        insertToolBar(m_tabToolbar, bar);
        insertToolBarBreak(m_tabToolbar);
    } else {
        addToolBar(Qt::TopToolBarArea, bar);
    }
    // QToolBarLayout 在构造时(尚无 objectName)就取了边距 / 间距,`QToolBar#quickBar`
    // 的 padding / spacing 要到下一次 StyleChange(换主题)才生效:启动时工具栏偏矮,
    // 切一次主题又变高。命名后先 polish(刷新 QSS 规则缓存)再补发一次 StyleChange。
    bar->ensurePolished();
    QEvent styleChange(QEvent::StyleChange);
    QCoreApplication::sendEvent(bar, &styleChange);

    const auto menuButton = [&](const QString& name, const QString& title, QMenu* menu) {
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
    };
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
            connect(act, &QAction::triggered, this, [this, mode] { switchUsageMode(mode); });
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
            connect(act, &QAction::triggered, this,
                    [this, customId] { switchCustomUsageMode(customId); });
        }
    }
    modeMenu->addSeparator();
    auto* copyMode = modeMenu->addAction(qtTrId("复制当前模式…"));
    copyMode->setObjectName(QStringLiteral("actCopyCurrentMode"));
    copyMode->setEnabled(customModes.size() < CustomUsageModeStore::kMaxModes);
    connect(copyMode, &QAction::triggered, this, &MainWindow::promptCreateCustomUsageMode);
    if (activeCustom) {
        auto* renameMode = modeMenu->addAction(qtTrId("重命名当前模式…"));
        renameMode->setObjectName(QStringLiteral("actRenameCustomMode"));
        connect(renameMode, &QAction::triggered, this, &MainWindow::promptRenameCustomUsageMode);
        auto* deleteMode = modeMenu->addAction(qtTrId("删除当前模式"));
        deleteMode->setObjectName(QStringLiteral("actDeleteCustomMode"));
        const QString activeId = activeCustom->id;
        connect(deleteMode, &QAction::triggered, this,
                [this, activeId] { deleteCustomUsageMode(activeId); });
    }
    modeMenu->addAction(m_dailyActions.value(QStringLiteral("restoreDaily")));
    // 自定义的是当前模式的工具栏(设计稿 B2-06:每个模式一份布局)。
    auto* customize = modeMenu->addAction(qtTrId("自定义工具栏…"));
    customize->setObjectName(QStringLiteral("actCustomizeDailyToolbar"));
    connect(customize, &QAction::triggered,
            this, &MainWindow::openDailyToolbarLayoutEditor);
    // 缩略图栏 / 图像信息开关只在「视图」菜单(设计稿模式菜单只放模式与布局)。
    const QString activeModeTitle = activeCustom ? activeCustom->name : qtTrId(current.title);
    QString activeModeButtonText = activeModeTitle;
    activeModeButtonText.replace(QLatin1Char('&'), QStringLiteral("&&"));
    auto* modeButton = menuButton(QStringLiteral("qbMode"), activeModeButtonText, modeMenu);
    modeButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    modeButton->setIconSize(QSize(16, 16));
    modeButton->setAccessibleName(qtTrId("使用模式：%1").arg(activeModeTitle));
    m_quickBtnIcons.insert(modeButton, QLatin1String(current.iconId));
    bar->addSeparator();

    const auto add = [&](const char* key, const char* name, const char* iconId,
                         bool text = false) {
        QAction* action = m_dailyActions.value(QLatin1String(key));
        bar->addAction(action);
        auto* button = qobject_cast<QToolButton*>(bar->widgetForAction(action));
        button->setObjectName(QLatin1String(name));
        button->setAccessibleName(cleanCommandTitle(action->text()));
        button->setToolButtonStyle(text ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
        button->setProperty("janusQuickBtn", true);
        m_quickBtnIcons.insert(button, QLatin1String(iconId));
    };
    bar->addSeparator();
    const struct { const char* key; const char* name; const char* icon; bool text; } items[] = {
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
    for (const auto& item : items)
        if (auto* action = m_dailyActions.value(QLatin1String(item.key)))
            action->setProperty("dailyToolbarIcon", QLatin1String(item.icon));
    // 日常看图:可自定义的日常布局(含全屏)。其它模式:与之同名同动作的通用核心
    // (设计稿 B2-01:打开 | 上一张 下一张 | 适应 实际 缩小 放大),专属工具段在
    // 「编辑」之后,全屏与「更多」靠右。
    const bool dailyLayout = m_usageMode == UsageMode::Daily;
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
        add("open", "qbOpen", "open", true);
        bar->addSeparator();
        add("prev", "qbPrev", "prev");
        add("next", "qbNext", "next");
        bar->addSeparator();
        add("fit", "qbFit", "fit");
        add("actual", "qbActual", "actual");
        add("zoomOut", "qbZoomOut", "zoom-out");
        add("zoomIn", "qbZoomIn", "zoom-in");
    }
    const DailyToolbarLayout& activeDailyLayout =
        activeCustom ? m_modeToolbarLayout : m_dailyToolbarLayout;
    const int layoutPositions = dailyLayout ? int(activeDailyLayout.positions.size()) : 0;
    for (int position = 0; position < layoutPositions; ++position) {
        const auto ids = activeDailyLayout.positions[position];
        if (ids.size() == 1) {
            for (const auto& item : items) {
                if (ids.first() != QLatin1String(item.key)) continue;
                add(item.key, item.name, item.icon, item.text);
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
    m_quickEditMenu = new QMenu(this);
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
        connect(action, &QAction::triggered, this, [this, id, action] {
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
        connect(status, &QAction::triggered, this, [this, pluginId] {
            openQuickEditToolManager(pluginId);
        });
    }
    connect(toolStatus, &QMenu::aboutToShow, this, &MainWindow::refreshQuickEditActions);
    connect(m_quickEditMenu, &QMenu::aboutToShow,
            this, &MainWindow::refreshQuickEditActions);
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
    if (!dailyLayout) {
        bar->addSeparator();
        buildModeTools(bar);
        auto* spacer = new QWidget(bar);
        spacer->setObjectName(QStringLiteral("qbSpacer"));
        spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        spacer->setStyleSheet(QStringLiteral("background: transparent;"));
        bar->addWidget(spacer);
        add("fullscreen", "qbFull", "fullscreen");
    }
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
#if defined(Q_OS_WIN)
    if (m_lockScreenAct) more->addAction(m_lockScreenAct);
#endif
    more->addSeparator();
    more->addAction(m_dailyActions.value(QStringLiteral("rotateLeft")));
    more->addAction(m_dailyActions.value(QStringLiteral("rotateRight")));
    more->addAction(m_dailyActions.value(QStringLiteral("find")));
    more->addAction(m_dailyActions.value(QStringLiteral("history")));
    more->addAction(m_dailyActions.value(QStringLiteral("theme")));
    more->addSeparator();
    m_paletteAct->setText(qtTrId("全部功能…"));
    more->addAction(m_paletteAct);
    menuButton(QStringLiteral("qbMore"), qtTrId("更多"), more);
    m_modeMenu = modeMenu;
    bar->installEventFilter(this);   // 宽度变化 → 专属工具按优先级收进「更多」
    retintQuickBar();
    refreshModeTools();
    updateModeToolOverflow();
    refreshDailyActions();
    return bar;
}

void MainWindow::openDailyToolbarLayoutEditor() {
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
            auto* dialog = new DailyToolbarLayoutDialog(spec, custom->layout, this, false);
            m_dailyToolbarDialog = dialog;
            connect(dialog, &QDialog::finished, this, [this, dialog, customId](int result) {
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
        daily ? m_dailyToolbarLayout : m_modeToolbarLayout, this,
        !DailyToolbarLayoutModel::isSupportedVariant(stored));
    m_dailyToolbarDialog = dialog;
    connect(dialog, &QDialog::finished, this, [this, dialog, mode](int result) {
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
ToolbarEditorSpec MainWindow::modeToolbarEditorSpec(UsageMode mode) const {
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
        if (!tool.menu.empty()) {
            available = false;
            for (const ModeToolItem& item : tool.menu) available = available || loaded(item.command);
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

ToolbarEditorSpec MainWindow::customModeToolbarEditorSpec(const CustomUsageMode& custom) const {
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
        if (!tool.menu.empty()) {
            available = false;
            for (const ModeToolItem& item : tool.menu) available = available || loaded(item.command);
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

void MainWindow::applyDailyToolbarLayout(const DailyToolbarLayout& layout) {
    m_dailyToolbarLayout = DailyToolbarLayoutModel::normalize(layout);
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
        cfg->set(QStringLiteral("ui/dailyToolbarLayout"),
                 DailyToolbarLayoutModel::toVariant(m_dailyToolbarLayout));
    rebuildQuickBar();
}

void MainWindow::applyModeToolbarLayout(UsageMode mode, const DailyToolbarLayout& layout) {
    const ToolbarCatalog catalog = modeToolbarCatalog(mode);
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr)
        cfg->set(modeToolbarKey(mode), DailyToolbarLayoutModel::toVariant(layout, catalog));
    if (mode == m_usageMode && m_customModeId.isEmpty()) rebuildQuickBar();
}

void MainWindow::applyCustomModeToolbarLayout(const QString& customId,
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

void MainWindow::restoreDailyLayout() {
    m_usageMode = UsageMode::Daily;   // 「恢复日常看图布局」也回到日常看图模式
    m_customModeId.clear();
    m_customModeBeforeSwitch.clear();
    if (m_modeToast) m_modeToast->dismiss();   // 旧提示的「撤销」已不对
    applyUsageModeTheme();
    applyDailyToolbarLayout(DailyToolbarLayoutModel::defaults());
    if (isFullScreen()) onActionFullScreen();
    if (m_dailyToolbar) m_dailyToolbar->show();
    if (m_thumbDock) {
        m_thumbDock->setFloating(false);
        addDockWidget(Qt::BottomDockWidgetArea, m_thumbDock);
        m_thumbDock->show();
    }
    if (m_hudAct) m_hudAct->setChecked(false);
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr) {
        cfg->set(QStringLiteral("ui/usageMode"), QStringLiteral("daily"));
        cfg->set(QStringLiteral("ui/thumbStripVisible"), true);
        cfg->set(QStringLiteral("ui/thumbStripArea"), QStringLiteral("bottom"));
    }
}

void MainWindow::refreshDailyActions() {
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

void MainWindow::refreshQuickEditActions() {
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

void MainWindow::setUsageMode(UsageMode mode) {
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

void MainWindow::switchUsageMode(UsageMode mode) {
    const UsageMode previous = m_usageMode;
    const QString prevCustom = m_customModeId;
    setUsageMode(mode);
    if ((mode == previous && prevCustom.isEmpty()) || !m_modeToast) return;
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
    if (m_taskCard) m_taskCard->popup(6000);
}

void MainWindow::setCustomUsageMode(const QString& id) {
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

void MainWindow::switchCustomUsageMode(const QString& id) {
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
    if (m_customModeId != id || m_customModeId == prevCustom || !m_modeToast) return;
    m_modeBeforeSwitch = previous;
    m_customModeBeforeSwitch = prevCustom;
    const QString task = m_backgroundTask.value(QStringLiteral("title")).toString();
    if (task.isEmpty()) {
        m_modeToast->popup(qtTrId("已切换到「%1」").arg(modeTitle), qtTrId("撤销"));
        return;
    }
    m_modeToast->popup(qtTrId("已切换到「%1」· %2在后台继续，未被中断").arg(modeTitle, task),
                       qtTrId("撤销"));
    if (m_taskCard) m_taskCard->popup(6000);
}

QString MainWindow::createCustomUsageMode(const QString& name) {
    const QString cleaned = CustomUsageModeStore::sanitizeName(name);
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    if (cleaned.isEmpty() || !cfg) return {};
    QList<CustomUsageMode> modes = CustomUsageModeStore::fromVariant(
        cfg->get(QStringLiteral("ui/customUsageModes")));
    if (modes.size() >= CustomUsageModeStore::kMaxModes) return {};
    const auto* activeCustom = m_customModeId.isEmpty()
        ? nullptr : CustomUsageModeStore::findById(modes, m_customModeId);
    CustomUsageMode created;
    created.id = CustomUsageModeStore::nextId(modes);
    if (created.id.isEmpty()) return {};
    created.name = cleaned;
    created.baseMode = m_usageMode;
    created.viewing = activeCustom ? activeCustom->viewing
                                   : usageModeInfo(m_usageMode).viewing;
    const DailyToolbarLayout& sourceLayout = activeCustom
        ? activeCustom->layout
        : (m_usageMode == UsageMode::Daily ? m_dailyToolbarLayout : m_modeToolbarLayout);
    created.layout = DailyToolbarLayoutModel::normalize(
        sourceLayout, customModeToolbarCatalog(created.baseMode));
    const QString newId = created.id;
    modes.append(std::move(created));
    cfg->set(QStringLiteral("ui/customUsageModes"), CustomUsageModeStore::toVariant(modes));
    switchCustomUsageMode(newId);
    return newId;
}

bool MainWindow::renameCustomUsageMode(const QString& id, const QString& newName) {
    const QString cleaned = CustomUsageModeStore::sanitizeName(newName);
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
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
    rebuildQuickBar();
    return true;
}

bool MainWindow::deleteCustomUsageMode(const QString& id) {
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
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
    if (m_customModeBeforeSwitch == id) {
        m_customModeBeforeSwitch.clear();
        if (m_modeToast) m_modeToast->dismiss();
    }
    if (m_customModeId == id) setUsageMode(fallback);
    else rebuildQuickBar();
    return true;
}

void MainWindow::promptCreateCustomUsageMode() {
    QString baseTitle = qtTrId(usageModeInfo(m_usageMode).title);
    if (!m_customModeId.isEmpty() && m_ctx && m_ctx->config()) {
        const auto modes = CustomUsageModeStore::fromVariant(
            m_ctx->config()->get(QStringLiteral("ui/customUsageModes")));
        if (const auto* custom = CustomUsageModeStore::findById(modes, m_customModeId))
            baseTitle = custom->name;
    }
    const QString suggested = qtTrId("%1（个人）").arg(baseTitle);
    auto* dlg = new CustomModeNameDialog(
        qtTrId("复制当前模式"), suggested, qtTrId("创建模式"), chromeThemeMode(), this);
    connect(dlg, &QDialog::finished, this, [this, dlg](int result) {
        if (result == QDialog::Accepted)
            createCustomUsageMode(dlg->modeName());
        dlg->deleteLater();
    });
    dlg->open();
}

void MainWindow::promptRenameCustomUsageMode() {
    if (m_customModeId.isEmpty() || !m_ctx || !m_ctx->config()) return;
    const auto modes = CustomUsageModeStore::fromVariant(
        m_ctx->config()->get(QStringLiteral("ui/customUsageModes")));
    const auto* custom = CustomUsageModeStore::findById(modes, m_customModeId);
    if (!custom) return;
    const QString targetId = custom->id;
    auto* dlg = new CustomModeNameDialog(
        qtTrId("重命名模式"), custom->name, qtTrId("保存名称"), chromeThemeMode(), this);
    connect(dlg, &QDialog::finished, this, [this, dlg, targetId](int result) {
        if (result == QDialog::Accepted)
            renameCustomUsageMode(targetId, dlg->modeName());
        dlg->deleteLater();
    });
    dlg->open();
}

void MainWindow::onTaskProgress(const QVariantMap& payload) {
    if (!payload.value(QStringLiteral("running")).toBool()) {
        m_backgroundTask.clear();
        if (m_taskCard) m_taskCard->dismiss();
        if (m_statusBar) m_statusBar->setTaskLine({});
        return;
    }
    m_backgroundTask = payload;
    const QString title = payload.value(QStringLiteral("title")).toString();
    const int done = payload.value(QStringLiteral("done")).toInt();
    const int total = payload.value(QStringLiteral("total")).toInt();
    const int eta = payload.value(QStringLiteral("etaSeconds"), -1).toInt();
    if (m_taskCard) m_taskCard->setTask(title, done, total, eta);
    // 状态栏跟进度(盖过文件信息行,临时消息与警告照常优先;任务结束换回)。
    QString text = qtTrId("正在处理 %1（%2 / %3）")
                       .arg(payload.value(QStringLiteral("current")).toString())
                       .arg(std::min(done + 1, std::max(total, 1)))
                       .arg(total);
    if (eta >= 0 && total > 0)
        text += QStringLiteral(" · ") + qtTrId("剩余 ~%1s · %2%").arg(eta).arg(done * 100 / total);
    if (m_statusBar) m_statusBar->setTaskLine(text);
}

QString MainWindow::currentFileName() const {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    return doc ? QFileInfo(doc->currentPath()).fileName() : QString();
}

// B3-09 缩略格:格底 / 当前 / 悬停与描边、文件名两级字色随主题。
void MainWindow::retintThumbDelegate() {
    if (!m_thumbDelegate) return;
    auto* ts = (m_ctx && m_ctx->services())
        ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr;
    ThumbnailDelegate::Colors c;
    if (ts) {
        using janus::plugin::ThemeToken;
        const bool dark = ts->mode() == janus::plugin::ThemeMode::Dark;
        c.cell = dark ? QColor(0x14, 0x14, 0x16) : QColor(0xE9, 0xE9, 0xEC);
        c.current = ts->color(ThemeToken::AccentCyanSoft);
        c.hover = ts->color(ThemeToken::SurfaceRaised);
        c.hair = ts->color(ThemeToken::Hairline);
        c.hairHover = ts->color(ThemeToken::TextFaint);
        c.ring = janus::core::chromeColor(janus::core::ChromeToken::AccentRing, ts->mode());
        c.text = ts->color(ThemeToken::Text);
        c.text2 = ts->color(ThemeToken::TextMuted);
        c.text3 = ts->color(ThemeToken::TextFaint);
        c.danger = ts->color(ThemeToken::Danger);
    }
    static_cast<ThumbnailDelegate*>(m_thumbDelegate)->setColors(c);
    if (m_thumbView) m_thumbView->viewport()->update();
}

void MainWindow::showKeptCapture(const QString& path) {
    if (!m_captureToast || path.isEmpty()) return;
    m_keptCapturePath = path;
    m_captureToast->setIconId(QStringLiteral("check"));
    m_captureToast->setIconColor(janus::core::tokenColor(janus::plugin::ThemeToken::Success,
                                                         chromeThemeMode()));
    m_captureToast->setTimeout(8000);
    m_captureToast->popup(qtTrId("截图已保留，未切换当前图片："), QFileInfo(path).fileName(),
                          qtTrId("打开截图"), qtTrId("复制路径"));
}

void MainWindow::showCaptureBusy() {
    if (!m_captureToast) return;
    m_captureToast->setIconId(QStringLiteral("clock"));
    m_captureToast->setIconColor(janus::core::tokenColor(janus::plugin::ThemeToken::TextMuted,
                                                         chromeThemeMode()));
    m_captureToast->setTimeout(3000);
    m_captureToast->popup(qtTrId("上一张截图正在保存，请稍候。"));
}

void MainWindow::showEditFeedback(const QString& kind, const QString& title,
                                  const QString& detail, const QString& commandId) {
    if (!m_editToast) return;
    const auto mode = chromeThemeMode();
    m_editToastCommand.clear();
    if (kind == QLatin1String("clear")) {
        m_editToast->dismiss();
        return;
    }
    if (kind == QLatin1String("busy")) {
        m_editToast->setBusy(true);
        m_editToast->setTimeout(60000);   // 完成 / 失败时由插件换成结果或 clear
        m_editToast->popup(qtTrId("正在应用 %1…").arg(title));
        return;
    }
    m_editToast->setBusy(false);
    const QString rest = detail.isEmpty() ? QString() : QStringLiteral(" · ") + detail.toHtmlEscaped();
    if (kind == QLatin1String("nochange")) {
        m_editToast->setIconId(QStringLiteral("info"));
        m_editToast->setIconColor(janus::core::tokenColor(janus::plugin::ThemeToken::TextMuted, mode));
        m_editToast->setTimeout(6000);
        m_editToastCommand = commandId;
        m_editToast->popup(QStringLiteral("<b>%1</b>%2").arg(title.toHtmlEscaped(), rest), QString(),
                           commandId.isEmpty() ? QString() : qtTrId("重新框选"), QString());
        notify(detail.isEmpty() ? title : title + QStringLiteral(" · ") + detail);
        return;
    }
    m_editToast->setIconId(QStringLiteral("check"));
    m_editToast->setIconColor(janus::core::tokenColor(janus::plugin::ThemeToken::Success, mode));
    m_editToast->setTimeout(5000);
    m_editToast->popup(QStringLiteral("<b>%1</b> %2%3").arg(qtTrId("已应用"), title.toHtmlEscaped(), rest),
                       qtTrId("Ctrl+Z 撤销"), qtTrId("撤销"), QString());
    notify(qtTrId("已应用 %1 · Ctrl+Z 撤销").arg(title));
}

void MainWindow::retintCanvasToast() {
    if (!m_modeToast) return;
    auto* ts = (m_ctx && m_ctx->services())
        ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr;
    if (m_taskCard) {
        using janus::plugin::ThemeToken;
        const auto mode = chromeThemeMode();
        m_taskCard->setColors(janus::core::chromeColor(janus::core::ChromeToken::AccentInk, mode),
                              janus::core::tokenColor(ThemeToken::SurfaceSunken, mode),
                              janus::core::tokenColor(ThemeToken::Hairline, mode),
                              janus::core::tokenColor(ThemeToken::AccentCyan, mode));
    }
    m_modeToast->setIconColor(ts ? ts->color(janus::plugin::ThemeToken::Success)
                                 : palette().color(QPalette::WindowText));
    if (m_sourceBanner)
        m_sourceBanner->setIconColor(ts ? ts->color(janus::plugin::ThemeToken::Warning)
                                        : palette().color(QPalette::WindowText));
    if (m_pagePill)
        m_pagePill->setAccent(janus::core::chromeColor(janus::core::ChromeToken::OverlayAccent,
                                                       chromeThemeMode()));
}

void MainWindow::rebuildQuickBar() {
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
    removeToolBar(m_dailyToolbar);
    delete m_dailyToolbar;
    m_dailyToolbar = nullptr;
    m_quickEditButton = nullptr;
    m_quickBtnIcons.clear();
    buildQuickBar();
    if (wasHidden && m_dailyToolbar) m_dailyToolbar->hide();
}

void MainWindow::buildModeTools(QToolBar* bar) {
    const auto bindProxy = [this](QAction* p, const char* action, const char* command,
                                  bool dynamicText) {
        if (action) p->setProperty("modeAction", QLatin1String(action));
        if (command) p->setProperty("modeCommand", QLatin1String(command));
        if (dynamicText) p->setProperty("modeDynamicText", true);
        connect(p, &QAction::triggered, this, [this, p] { triggerModeTool(p); });
    };
    // 下拉工具(截图 ▾ / 输出 ▾ / AI 修图 ▾)与评分的成员菜单:成员各自绑定目标。
    const auto memberMenu = [&](const ModeTool& tool, QWidget* parent) {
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
            bindProxy(member, item.action, item.command, false);
        }
        return menu;
    };
    const auto addSingle = [&](const ModeTool& tool) {
        const QString id = QLatin1String(tool.id);
        const QString title = qtTrId(tool.title);
        QMenu* menu = tool.menu.empty() ? nullptr : memberMenu(tool, bar);
        ModeToolEntry entry;
        entry.menu = menu;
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
            if (menu) {
                button->setMenu(menu);
                button->setPopupMode(QToolButton::InstantPopup);
                button->setProperty("janusModeMenu", true);
            } else {
                bindProxy(proxy, tool.action, tool.command, tool.dynamicText);
            }
            entry.widget = button;
            entry.proxy = proxy;
            entry.holder = bar->addWidget(button);
            if (tool.iconId && *tool.iconId)
                m_quickBtnIcons.insert(button, QLatin1String(tool.iconId));
        }
        m_modeTools.append(entry);
    };
    // 工具组(设计稿 B2-07):成员沿用各自的代理 / 成员菜单,按钮的默认动作就是当前
    // 主按钮成员的代理,勾选态、动态文字与提示不另做一份。
    const auto addGroup = [&](int position, const QList<const ModeTool*>& members) {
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
            if (!tool.menu.empty()) {
                QMenu* sub = memberMenu(tool, menu);
                menu->addMenu(sub);
                member = sub->menuAction();
            } else {
                member = menu->addAction(qtTrId(tool.title));
                member->setObjectName(QStringLiteral("modeTool.") + QLatin1String(tool.id));
                bindProxy(member, tool.action, tool.command, tool.dynamicText);
            }
            member->setProperty("modeToolIcon", QLatin1String(tool.iconId));
            entry.members.append(member);
        }
        setupToolGroupButton(button, menu);
        // 主按钮是下拉工具(AI 修图 ▾、评分)时,单击直接展开它的成员。
        connect(button, &QToolButton::clicked, this, [button] {
            if (QAction* primary = button->defaultAction(); primary && primary->menu())
                primary->menu()->popup(button->mapToGlobal(QPoint(0, button->height())));
        });
        entry.holder = bar->addWidget(button);
        m_modeTools.append(entry);
    };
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
        if (members.size() == 1) addSingle(*members.first());
        else if (members.size() > 1) addGroup(position, members);
    }
}

QAction* MainWindow::modeToolTarget(const QAction* proxy) const {
    if (!proxy) return nullptr;
    const QString command = proxy->property("modeCommand").toString();
    if (!command.isEmpty()) return m_commandActions.value(command);
    return m_dailyActions.value(proxy->property("modeAction").toString());
}

void MainWindow::refreshModeTools() {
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

void MainWindow::triggerModeTool(QAction* proxy) {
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

void MainWindow::updateModeToolOverflow() {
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

void MainWindow::onOpenBook() {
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
    const QString path = QFileDialog::getOpenFileName(this, qtTrId("打开书册"), {}, filter,
                                                      &selected);
    if (!path.isEmpty()) openPath(path);
}

void MainWindow::toggleReadDirection() {
    if (auto* cfg = m_ctx ? m_ctx->config() : nullptr) {
        const bool rtl = cfg->get(QStringLiteral("dualPage/direction"), QStringLiteral("ltr"))
                             .toString() == QLatin1String("rtl");
        cfg->set(QStringLiteral("dualPage/direction"),
                 rtl ? QStringLiteral("ltr") : QStringLiteral("rtl"));
    }
    refreshReaderActions();
}

void MainWindow::onGoToPage() {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    if (!nav || nav->count() < 2) return;
    const QStringList entries = nav->entries();
    bool ok = false;
    const int page = QInputDialog::getInt(this, qtTrId("跳页"), qtTrId("跳到第几张"),
                                          nav->index() + 1, 1, int(entries.size()), 1, &ok);
    if (!ok || page < 1 || page > entries.size() || page == nav->index() + 1) return;
    // 与缩略图点击同一条路:文件夹按路径定位,压缩包内按页路径跳页。
    openPath(entries.at(page - 1));
}

void MainWindow::setCurrentRating(int rating) {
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

void MainWindow::refreshReaderActions() {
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

QList<QAction*> MainWindow::modeContextActions() const {
    QList<QAction*> actions;
    for (const ModeToolItem& item : janus::ui::modeContextActions(m_usageMode)) {
        QAction* target = item.command ? m_commandActions.value(QLatin1String(item.command))
                                       : m_dailyActions.value(QLatin1String(item.action));
        if (target) actions.append(target);
    }
    return actions;
}

void MainWindow::openQuickEditToolManager(const QString& pluginId) {
    onPluginHub();
    if (m_pluginHub) m_pluginHub->focusPlugin(pluginId);
}

void MainWindow::retintQuickBar() {
    // 主工具栏在 chrome 底上:普通按钮正文色,悬停经 QIcon::Active 换强调
    // 字色 accent.ink(Link;青填充当图标只有 1.5:1);编辑按钮在强调填充上
    // 用填充上的字色。DPR 变化同样经此按新倍率重渲保持锐利。
    const QColor c = palette().color(QPalette::WindowText);
    const QColor hover = palette().color(QPalette::Link);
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
        const QColor foreground = isEdit ? palette().color(QPalette::HighlightedText) : c;
        QIcon icon = IconRepository::icon(it.value(), foreground, 18);
        if (!icon.isNull())
            icon.addPixmap(IconRepository::pixmap(it.value(), isEdit ? foreground : hover, 18), QIcon::Active);
        if (isEdit)
            icon.addPixmap(IconRepository::pixmap(
                it.value(), palette().color(QPalette::Disabled, QPalette::WindowText), 18),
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
        m_ratingStars->setColors(palette().color(QPalette::Link),
                                 palette().color(QPalette::PlaceholderText));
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
    if (m_tabBar) m_tabBar->retintIcons(c, devicePixelRatioF());
}

void MainWindow::retintFloatToolbar() {
    if (!m_floatBar) return;
    using janus::plugin::ThemeToken;
    janus::plugin::IThemeService* ts =
        (m_ctx && m_ctx->services())
            ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr;
    FloatToolbar::Theme t;
    if (ts) {
        t.surface    = ts->color(ThemeToken::SurfaceRaised);
        t.hairline   = ts->color(ThemeToken::Hairline);
        t.icon       = ts->color(ThemeToken::TextMuted);
        t.iconHover  = ts->color(ThemeToken::Text);
        t.hoverBg    = ts->color(ThemeToken::SurfaceHover);
        // 片1:按下换强调字色 accent.ink(按下底 accent.soft 上 4.7:1)。
        t.accent     = janus::core::chromeColor(janus::core::ChromeToken::AccentInk, ts->mode());
        t.accentSoft = ts->color(ThemeToken::AccentCyanSoft);
    } else {   // 无主题服务(测试等):调色板近似
        t.surface    = palette().color(QPalette::Base);
        t.hairline   = palette().color(QPalette::Mid);
        t.icon       = palette().color(QPalette::WindowText);
        t.iconHover  = palette().color(QPalette::Text);
        t.hoverBg    = palette().color(QPalette::Midlight);
        t.accent     = palette().color(QPalette::Link);
        t.accentSoft = palette().color(QPalette::Highlight).lighter(175);
    }
    m_floatBar->retint(t);
}

void MainWindow::refreshFloatToolbar() {
    if (!m_floatBar) return;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const bool on = m_floatBarAct && m_floatBarAct->isChecked()
                    && doc && doc->isOpen() && !isFullScreen();
    if (on) m_floatBar->relayout();
    m_floatBar->setVisible(on);
    if (on) m_floatBar->raise();
    // 边缘导航箭头避让以工具栏落位为准,凡工具栏显隐/重排后统一重评估
    // (开图/关图/全屏进出/窗口状态变化各路径均经此收敛)。
    refreshNavArrows();
}

void MainWindow::retintDockToggle() {
    if (!m_dockHandle) return;
    using janus::plugin::ThemeToken;
    janus::plugin::IThemeService* ts =
        (m_ctx && m_ctx->services())
            ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr;
    DockToggleHandle::Theme t;
    if (ts) {
        t.surface  = ts->color(ThemeToken::Surface);
        t.hover    = ts->color(ThemeToken::SurfaceHover);
        t.hairline = ts->color(ThemeToken::Hairline);
        t.icon     = ts->color(ThemeToken::TextMuted);
    } else {   // 无主题服务(测试等):调色板近似
        t.surface  = palette().color(QPalette::Window);
        t.hover    = palette().color(QPalette::Midlight);
        t.hairline = palette().color(QPalette::Mid);
        t.icon     = palette().color(QPalette::WindowText);
    }
    m_dockHandle->retint(t);
    // S-MAIN:坞控制条「文件浏览」入口的文件夹图标同批重打(位图非 QSS,
    // 主题/字号/DPR 变化经本函数收敛)。复核修正(低3):新稿 .minisel .i
    // 用 text-faint,与手柄的 muted 分开取色。
    if (m_dockBrowseBtn) {
        const QColor faint = ts ? ts->color(ThemeToken::TextFaint)
                                : palette().color(QPalette::PlaceholderText);
        const int side = std::max(12, m_dockBrowseBtn->fontMetrics().height() - 2);
        m_dockBrowseBtn->setIconSize(QSize(side, side));
        m_dockBrowseBtn->setIcon(
            IconRepository::icon(QStringLiteral("folder"), faint, side));
    }
}

// S-MAIN 复核修正(低2):坞控制条边距按字高派生——构造与 FontChange 级联
// 收尾各算一次(设计 7px/16px @13)。
void MainWindow::updateDockControlsMetrics() {
    if (!m_thumbControls || !m_thumbControlsLayout) return;
    const int fhD = m_thumbControls->fontMetrics().height();
    m_thumbControlsLayout->setContentsMargins(
        qRound(fhD * 0.9), qRound(fhD * 0.4),
        qRound(fhD * 0.9), qRound(fhD * 0.4));
}

// 片2:坞折叠手柄跟随——箭头方向(坞显隐)、位置(坞顶缘/收起后 central
// 底缘=状态栏上方)、显隐(全屏 chrome 让位;坞浮出或不在上下区时无处可骑)。
// S-SETTINGS 片2 复核修正(低5):坞可顶置——手柄镜像骑坞下缘/收起后贴
// central 顶缘,箭头语义随翻转,顶/底交互能力一致。
void MainWindow::refreshDockToggle() {
    if (!m_dockHandle || !m_thumbDock) return;
    const Qt::DockWidgetArea area = dockWidgetArea(m_thumbDock);
    const bool usable = !isFullScreen() && !m_thumbDock->isFloating()
        && (area == Qt::BottomDockWidgetArea || area == Qt::TopDockWidgetArea);
    if (!usable) {
        hideThumbPeek();
        m_dockHandle->hide();
        return;
    }
    const bool onTop = (area == Qt::TopDockWidgetArea);
    const bool shown = m_thumbDock->isVisible();
    const bool peeking = m_thumbPeek && m_thumbPeek->isVisible();
    m_dockHandle->setInverted(onTop);
    m_dockHandle->setCollapsed(!shown);   // 浮出时仍是收起态:点一下是钉住
    const QSize s = m_dockHandle->sizeHint();
    int y;   // 手柄顶缘 y
    if (onTop) {
        // 顶置:骑坞下缘;收起后贴 central 顶缘留守(浮出时骑浮层下缘)。
        QWidget* cw = centralWidget();
        y = shown     ? (m_thumbDock->geometry().bottom() + 1)
          : peeking   ? (m_thumbPeek->geometry().bottom() + 1)
                      : (cw ? cw->geometry().top() : 0);
    } else {
        const int bottom = shown
            ? m_thumbDock->y()
            : peeking ? m_thumbPeek->y()
            : (centralWidget() ? centralWidget()->geometry().bottom() + 1
                               : height());
        y = bottom - s.height();
    }
    m_dockHandle->setGeometry((width() - s.width()) / 2, y,
                              s.width(), s.height());
    m_dockHandle->show();
    m_dockHandle->raise();
}

void MainWindow::showThumbPeek() {
    if (!m_thumbDock || !m_thumbHost || m_thumbDock->isVisible() || isFullScreen()
        || !m_dockHandle || !m_dockHandle->isVisible())
        return;
    if (!m_thumbPeek) {
        m_thumbPeek = new QFrame(this);
        m_thumbPeek->setObjectName(QStringLiteral("thumbnailPeek"));
        m_thumbPeek->setAttribute(Qt::WA_StyledBackground, true);
        auto* lay = new QVBoxLayout(m_thumbPeek);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(0);
        m_thumbPeek->installEventFilter(this);
    }
    // 内容从坞里借出来(坞收起时它本来就不显示);收回时 setWidget 还回去。
    m_thumbPeek->layout()->addWidget(m_thumbHost);
    m_thumbHost->show();
    placeThumbPeek();
    m_thumbPeek->show();
    m_thumbPeek->raise();
    refreshDockToggle();
}

void MainWindow::hideThumbPeek() {
    if (!m_thumbPeek || !m_thumbPeek->isVisible()) return;
    m_peekHideTimer->stop();
    m_thumbPeek->hide();
    m_thumbDock->setWidget(m_thumbHost);
    m_thumbHost->show();
    refreshDockToggle();
}

void MainWindow::placeThumbPeek() {
    if (!m_thumbPeek || !centralWidget()) return;
    const QRect c = centralWidget()->geometry();
    const int h = qMin(m_thumbHost->sizeHint().height(), c.height());
    const bool onTop = dockWidgetArea(m_thumbDock) == Qt::TopDockWidgetArea;
    m_thumbPeek->setGeometry(c.left(), onTop ? c.top() : c.bottom() + 1 - h, c.width(), h);
}

bool MainWindow::thumbPeekShouldStay() const {
    if (!m_thumbPeek || !m_thumbPeek->isVisible()) return false;
    if (QApplication::activePopupWidget()) return true;   // 排序下拉 / 右键菜单还开着
    if (const QWidget* focus = QApplication::focusWidget(); focus && m_thumbPeek->isAncestorOf(focus))
        return true;                                       // 正在筛选框里输入
    const QPoint cursor = mapFromGlobal(QCursor::pos());
    return m_thumbPeek->geometry().contains(cursor) || m_dockHandle->geometry().contains(cursor);
}

void MainWindow::retintNavArrows() {
    if (!m_navPrev || !m_navNext) return;
    using janus::plugin::ThemeToken;
    janus::plugin::IThemeService* ts =
        (m_ctx && m_ctx->services())
            ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr;
    NavEdgeArrow::Theme t;
    if (ts) {
        t.surface  = ts->color(ThemeToken::Surface);
        t.hover    = ts->color(ThemeToken::SurfaceHover);
        t.hairline = ts->color(ThemeToken::Hairline);
    } else {   // 无主题服务(测试等):调色板近似
        t.surface  = palette().color(QPalette::Window);
        t.hover    = palette().color(QPalette::Midlight);
        t.hairline = palette().color(QPalette::Mid);
    }
    m_navPrev->retint(t);
    m_navNext->retint(t);
}

void MainWindow::retintFullScreenBar() {
    if (!m_fsBar) return;
    using janus::core::ChromeToken;
    const auto mode = chromeThemeMode();
    FullScreenBar::Colors colors;
    colors.canvas = janus::core::chromeColor(ChromeToken::OverlayCanvas, mode);
    colors.text   = janus::core::chromeColor(ChromeToken::OverlayText, mode);
    colors.muted  = janus::core::chromeColor(ChromeToken::OverlayTextMuted, mode);
    colors.accent = janus::core::chromeColor(ChromeToken::OverlayAccent, mode);
    m_fsBar->retint(colors);
    if (m_playbackBar)   // B3-06 动图播放条同一套浮层强调色
        m_playbackBar->setAccent(colors.accent,
                                 janus::core::chromeColor(ChromeToken::OverlayAccentInk, mode));
}

// 边缘导航箭头跟随:显隐(有图才有上下张可切)+ 位置(viewport 左右缘
// 垂直居中,留白由钮径派生随字号/DPI 缩放)。viewport Resize(含全屏进出
// 引发的布局变化)经 eventFilter 收敛到这里。
void MainWindow::refreshNavArrows() {
    if (!m_navPrev || !m_navNext || !m_view) return;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const bool on = doc && doc->isOpen();
    if (!on) { m_navPrev->hide(); m_navNext->hide(); return; }
    const QRect vp = m_view->viewport()->rect();
    const QSize s = m_navPrev->sizeHint();
    const int margin = s.width() / 2;
    const int y = vp.center().y() - s.height() / 2;
    QRect prevGeo(vp.left() + margin, y, s.width(), s.height());
    QRect nextGeo(vp.right() - margin - s.width() + 1, y, s.width(), s.height());
    // 用户反馈:悬浮工具栏默认位=左缘垂直居中,与左箭头天然同位。相交时
    // 箭头沿 x 向画布内侧避让(工具栏可拖,拖到右缘则右箭头对称让位;
    // placementChanged/refreshFloatToolbar 均会重进此处重新评估)。
    if (m_floatBar && m_floatBar->isVisible()) {
        const QRect fb = m_floatBar->geometry();
        if (prevGeo.intersects(fb)) prevGeo.moveLeft(fb.right() + 1 + margin);
        if (nextGeo.intersects(fb)) nextGeo.moveRight(fb.left() - 1 - margin);
    }
    m_navPrev->setGeometry(prevGeo);
    m_navNext->setGeometry(nextGeo);
    m_navPrev->show();
    m_navNext->show();
    m_navPrev->raise();
    m_navNext->raise();
}

// 片F6b:对比激活时显控制条并把控件同步到 ImageView 当前样式/方向/不透明度(防回环);
// 退出对比即隐。经 ImageView::compareChanged 驱动(开关/拖动/样式/方向/不透明度变更)。
// F18 片3:playbar 显隐与全量同步。显示条件 = 存在可播控制器(单帧/
// 静态已在 ImageView 侧不暴露);控制器信号经收敛点重挂(适配器随播放
// 体销毁,一律现取 animPlayback(),不缓存跨换图)。
void MainWindow::refreshPlaybackBar() {
    if (!m_playbackBar) return;
    disconnect(m_animBarIdxConn);
    disconnect(m_animBarStateConn);
    AnimPlaybackController* ctrl = m_view ? m_view->animPlayback() : nullptr;
    m_pendingSeekCtrl = nullptr;   // 终轮中2:换控制器即作废在途节流尾巴
    if (ctrl) {
        const auto resync = [this]() {
            if (!m_playbackBar || !m_view) return;
            if (isFullScreen()) return;   // 终轮中3:全屏期不复显(让位 fs-bar)
            AnimPlaybackController* c = m_view->animPlayback();
            m_playbackBar->syncFrom(c);
            if (c && m_statusBar)   // F18 片4:状态栏帧读数同拍(B3-10:· 播放中 / 已暂停)
                m_statusBar->setFrameInfo(c->frameIndex() + 1, c->frameCount(),
                    c->state() == AnimPlaybackController::State::Playing ? 1 : 0);
        };
        m_animBarIdxConn = connect(
            ctrl, &AnimPlaybackController::frameIndexChanged, this, resync);
        m_animBarStateConn = connect(
            ctrl, &AnimPlaybackController::playStateChanged, this, resync);
    }
    m_playbackBar->syncFrom(isFullScreen() ? nullptr : ctrl);   // 终轮中3
    // F18 片4:帧读数段与动图键位随动画在场启停。
    if (m_statusBar) {
        if (ctrl)
            m_statusBar->setFrameInfo(ctrl->frameIndex() + 1, ctrl->frameCount(),
                ctrl->state() == AnimPlaybackController::State::Playing ? 1 : 0);
        else
            m_statusBar->clearFrame();
    }
    for (QAction* a : {m_animToggleAct, m_animStepBackAct, m_animStepFwdAct})
        if (a) a->setEnabled(ctrl != nullptr);
    // F35:底部条显隐随全屏/播放态变化,此处是两条路径的公共汇点——手势
    // HUD 让位随刷(一审中6 真实几何)。
    updateGestureOverlayInset();
}

// F18 片3:导出当前帧——先暂停(所见即所得),SafeSaver 原子写盘(动画
// 帧无独立元数据,EraseAll 即正解),状态栏回报。
void MainWindow::exportCurrentAnimFrame() {
    AnimPlaybackController* ctrl = m_view ? m_view->animPlayback() : nullptr;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!ctrl || !doc || !doc->isOpen()) return;
    ctrl->pause();
    const QImage frame = m_view->orientedImage();
    if (frame.isNull()) return;
    const QFileInfo fi(doc->currentPath());
    const QString suggested = fi.dir().absoluteFilePath(
        QStringLiteral("%1_frame_%2.png")
            .arg(fi.completeBaseName())
            .arg(ctrl->frameIndex() + 1, 2, 10, QLatin1Char('0')));
    const QString target = QFileDialog::getSaveFileName(
        this, qtTrId("导出当前帧"), suggested,
        QStringLiteral("PNG (*.png)"));
    if (target.isEmpty()) return;
    const auto result = core::SafeSaver::save(
        frame, doc->currentPath(), target,
        core::SafeSaver::Strategy::EraseAll);
    statusBar()->showMessage(
        result == core::SafeSaver::Result::Failed
            ? qtTrId("导出失败:%1").arg(QFileInfo(target).fileName())
            : qtTrId("已导出 · %1").arg(QFileInfo(target).fileName()),
        5000);
}

void MainWindow::refreshCompareBar() {
    if (!m_compareBar || !m_view) return;
    // 全屏时让位 fs-bar(二者皆贴下缘居中,互斥);对比仍在画布上渲染,仅控制条隐。
    const bool on = m_view->compareActive() && !isFullScreen();
    if (on) {
        m_compareBar->syncFrom(
            m_view->compareStyle() == ImageView::CompareStyle::Split ? 0 : 1,
            m_view->compareAxis()  == ImageView::CompareAxis::Vertical ? 0 : 1,
            m_view->compareFade());
        m_compareBar->relayout();
    }
    m_compareBar->setVisible(on);
    if (on) m_compareBar->raise();
    // B3-05 状态栏「对比：竖向分屏 / 横向分屏 / 淡入淡出」。
    if (m_statusBar) {
        if (m_view->compareActive())
            m_statusBar->setCompareInfo(qtTrId("对比：%1").arg(
                m_view->compareStyle() == ImageView::CompareStyle::Fade ? qtTrId("淡入淡出")
                : m_view->compareAxis() == ImageView::CompareAxis::Vertical ? qtTrId("竖向分屏")
                                                                           : qtTrId("横向分屏")));
        else
            m_statusBar->clearCompare();
    }
    updateGestureOverlayInset();   // 片4/5 复核修正(中1):对比条显隐随刷
}

void MainWindow::retintCompareBar() {
    if (!m_compareBar) return;
    using janus::plugin::ThemeToken;
    janus::plugin::IThemeService* ts =
        (m_ctx && m_ctx->services())
            ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr;
    Q_UNUSED(ts)
    const auto mode = chromeThemeMode();
    m_compareBar->setAccent(janus::core::chromeColor(janus::core::ChromeToken::OverlayAccent, mode),
                            janus::core::chromeColor(janus::core::ChromeToken::OverlayAccentInk, mode));
}

janus::plugin::ThemeMode MainWindow::chromeThemeMode() const {
    auto* ts = (m_ctx && m_ctx->services())
        ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr;
    return ts ? ts->mode() : janus::plugin::ThemeMode::Light;
}

void MainWindow::applyChromeTheme() {
    using janus::core::MetalBar;
    const auto mode = chromeThemeMode();
    const auto title = janus::core::metalBarPalette(MetalBar::Title, mode);
    if (m_titleBarDecor) m_titleBarDecor->setPalette(title);
    if (m_statusBar)
        m_statusBar->setMetalPalette(janus::core::metalBarPalette(MetalBar::Status, mode));
    if (m_brand) m_brand->setBadgeColors(title.badge, title.badgeRing);
}

void MainWindow::syncWindowControlsHeight() {
    // QMenuBar 不垂直居中菜单项:项从顶边起排,栏高 = 项高 + 底部 1px
    // (SH_MainWindow_SpaceBelowMenuBar)。窗控取菜单项高度,与菜单文字同一中线、
    // 悬停底贴齐菜单项;底部 1px 留给金属栏交界线。按字高另算会差 1–2px。
    // 菜单项高度按 QMenuBarPrivate::calcActionRects 同法现算(不读菜单栏缓存的
    // 布局):字体 / 样式一变即同步得到新值,窗控在首次显示前就定好尺寸,
    // 不会在显示后再触发一轮重排(那会把画布视口尺寸再改一次)。
    if (!m_winControls) return;
    QMenuBar* bar = menuBar();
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

void MainWindow::changeEvent(QEvent* e) {
    QMainWindow::changeEvent(e);
    if (e->type() == QEvent::StyleChange || e->type() == QEvent::PaletteChange) {
        applyChromeTheme();      // 金属栏随主题换材质(标题栏本主题色,状态栏另一色)
        retintQuickBar();        // 主题切换重渲图标(DPR 自愈复用)
        retintFloatToolbar();    // 悬浮工具栏随主题令牌换肤
        retintCompareBar();      // 片F6b:对比控制条面板随主题换肤
        retintDockToggle();      // 片2:坞折叠手柄随主题令牌换肤
        retintNavArrows();       // 边缘导航箭头底盘随主题令牌换肤
        retintFullScreenBar();
        retintCanvasToast();
        retintThumbDelegate();
        if (m_dualPage) m_dualPage->setThemeMode(chromeThemeMode());
        m_bookInfoSig.clear();   // 卷号段的强调色随主题
        refreshBookInfo();
    }
    else if (e->type() == QEvent::WindowStateChange) {
        if (m_winControls) m_winControls->setMaximized(isMaximized());   // 同步最大化/还原图标
        refreshFloatToolbar();   // 系统级全屏还原(非 F11 路径)也保持显隐一致
        refreshCompareBar();     // 片F6b:同上,系统级全屏切换保持控制条显隐一致
        refreshDockToggle();     // 片2:全屏 chrome 让位/还原时手柄跟随
        refreshPlaybackBar();    // 复核加固低2:非 F11 全屏路径 playbar 同口径
                                 // 收敛(本体已全屏感知:进隐/退按动画在场恢复)
        // 边缘箭头经上面 refreshFloatToolbar 末尾统一收敛(避让以工具栏落位为准)
    }
    else if (e->type() == QEvent::FontChange) {
        // 片2 Codex 复核低级:字体缩放(设置页 applyFontScale/任意来源)后手柄
        // 尺寸由字高派生须跟随。字体传播父先于子:此刻手柄自身 fontMetrics
        // 还是旧值,队列化到事件级联收尾后再刷新(this 亡则自动取消)。
        QMetaObject::invokeMethod(this, &MainWindow::refreshDockToggle,
                                  Qt::QueuedConnection);
        // S-MAIN 复核修正(中2/低2):浏览入口图标尺寸与坞控制条边距同为
        // 字高派生——级联收尾后重打/重算(retintDockToggle 兼管该图标)。
        QMetaObject::invokeMethod(this, &MainWindow::retintDockToggle,
                                  Qt::QueuedConnection);
        QMetaObject::invokeMethod(this, &MainWindow::updateDockControlsMetrics,
                                  Qt::QueuedConnection);
        // 箭头尺寸同样由字高派生,同款队列化跟随。
        QMetaObject::invokeMethod(this, &MainWindow::refreshNavArrows,
                                  Qt::QueuedConnection);
    }
}

void MainWindow::resizeEvent(QResizeEvent* e) {
    QMainWindow::resizeEvent(e);
    if (isVisible() && !(windowState() & (Qt::WindowMinimized | Qt::WindowMaximized | Qt::WindowFullScreen)))
        m_lastNormalWindowGeometry = geometry();
    refreshDockToggle();   // 片2:窗口尺寸变化,手柄保持居中骑坞
}

void MainWindow::moveEvent(QMoveEvent* e) {
    QMainWindow::moveEvent(e);
    if (isVisible() && !(windowState() & (Qt::WindowMinimized | Qt::WindowMaximized | Qt::WindowFullScreen)))
        m_lastNormalWindowGeometry = geometry();
}

// Return a transient exact lease for a released editor state. Only a newly
// opened preview is promoted to a full editor baseline; existing edits/history
// are never reset or repopulated just because an output operation needs pixels.
MainWindow::EnsureFullResult MainWindow::ensureFullCurrentImage() {
    if (QThread::currentThread() != thread() || m_editorSourceChanging) return {};
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return {};
    const auto snapshot = m_editorSession->recoverableSnapshot(doc->stateRevision());
    if (!snapshot.isValid()) return {};
    if (snapshot.fullResolution && !snapshot.image.isNull())
        return {snapshot.image, true, snapshot.version};

    const QPointer<MainWindow> self(this);
    const bool previous = std::exchange(m_editorSourceChanging, true);
    if (m_pixelResidency) m_pixelResidency->cancel();
    const auto presenting = qScopeGuard([self, previous] {
        if (self) {
            self->m_editorSourceChanging = previous;
            self->updatePixelResidency();
        }
    });
    auto stillCurrent = [&] {
        if (!self) return false;
        auto* currentDoc = self->m_ctx ? self->m_ctx->document() : nullptr;
        return currentDoc == doc && currentDoc && currentDoc->isOpen()
            && self->m_editorSession->isCurrent(snapshot.version, currentDoc->stateRevision())
            && self->m_editorSession->storageStats().currentStateId == snapshot.stateId;
    };
    QImage full;
    if (snapshot.fullResolution) {
        const auto restored = restorePixelLease(this, currentFileName(), [snapshot](const std::atomic_bool* cancel) {
            return snapshot.materialize(cancel);
        });
        if (!stillCurrent() || !restored) return {};
        if (restored->succeeded()) full = restored->image;
    } else if (auto* storage = dynamic_cast<core::IDocumentPixelStorage*>(doc);
               storage && storage->pixelStorageState().exactBackingAvailable) {
        // A backed cache hit opens with a bounded preview. Restore the accepted
        // document file, including after deletion of the original source path.
        const auto request = storage->preparePixelRestore();
        if (!request.isValid()) return {};
        const auto restored = restorePixelLease(this, currentFileName(), [request](const std::atomic_bool* cancel) {
            return request.materialize(cancel);
        });
        if (!stillCurrent() || !restored) return {};
        full = storage->acceptPixelRestore(*restored);
    } else {
        // Existing decoder contract for ordinary previews/native providers.
        // DocumentSession is GUI-thread owned; this legacy call is not moved
        // into the exact-file worker or used for a backed state.
        QApplication::setOverrideCursor(Qt::WaitCursor);
        full = doc->decodeCurrentFullSync();
        QApplication::restoreOverrideCursor();
        if (!self) return {};
        auto* currentDoc = m_ctx ? m_ctx->document() : nullptr;
        // The legacy decoder advances the document revision on success. Its
        // preview editor must still be unchanged; promoteFullResolution then
        // explicitly adopts that new decoded revision. A backing restore above
        // never has this exception and must match the captured revision exactly.
        if (currentDoc != doc || !currentDoc || !currentDoc->isOpen()
            || currentDoc->currentPath() != snapshot.path || currentDoc->currentPage() != snapshot.page
            || currentDoc->stateRevision() < snapshot.version.document
            || m_editorSession->version() != snapshot.version
            || m_editorSession->storageStats().currentStateId != snapshot.stateId) return {};
    }
    if (full.isNull()) {
        const QString msg = qtTrId("原图无法完整解码,已取消以避免输出缩小图");
        statusBar()->showMessage(msg, 5000);
        if (isFullScreen() && m_view)
            QToolTip::showText(m_view->mapToGlobal(m_view->rect().center()), msg, m_view);
        return {};
    }
    if (snapshot.fullResolution) return {full, true, snapshot.version};
    if (!m_editorSession->promoteFullResolution(full, snapshot.version, doc->stateRevision()))
        return {};
    if (m_editHistory) m_editHistory->adoptBaseState(currentEditorStateId());
    const auto version = m_editorSession->version();
    invalidateApngCandidate();
    if (m_view) {
        m_view->captureReplaceState();
        m_view->setImage(full);
        m_view->restoreReplaceState();
    }
    refreshUndoActions();
    return {full, true, version};
}

MainWindow::EnsureFullResult MainWindow::ensureFullOrientedCurrentImage() {
    const QPointer<MainWindow> self(this);
    // View transforms do not advance EditorVersion. Capture them before the
    // nested restore so an output cannot silently acquire a later orientation.
    QTransform orientation;
    if (m_view) {
        if (m_view->rotation()) orientation.rotate(m_view->rotation());
        if (m_view->flippedH()) orientation.scale(-1, 1);
        if (m_view->flippedV()) orientation.scale(1, -1);
    }
    const auto full = ensureFullCurrentImage();
    if (!self || !full.fullAvailable || full.image.isNull()) return {};
    QImage image = orientation.isIdentity()
        ? full.image : full.image.transformed(orientation, Qt::FastTransformation);
    const bool available = !image.isNull();
    return {std::move(image), available, full.version};
}

// R1/T2.5:喂解码视口提示(物理像素=视口×DPR;高 DPI 下不糊)。降采样
// 行为在此启用——「放大/1:1 回清晰」联动(m_zoomSharpenTimer)已就位:
// zoom>1 于降采样帧上防抖触发 requestFullResolution,替换帧经 P13
// restoreViewState 保持视图。触发点:构造尾/resize/DPR 变化。
void MainWindow::updateViewportHint() {
    if (!m_ctx || !m_ctx->document() || !m_view || !m_view->viewport()) return;
    const qreal dpr = m_view->viewport()->devicePixelRatioF();
    const QSize phys = (QSizeF(m_view->viewport()->size()) * dpr).toSize();
    m_ctx->document()->setViewportHint(phys);
}

bool MainWindow::event(QEvent* e) {
    // DevicePixelRatioChange 不经 changeEvent 派发(QWidget::event 内部消化后 break),
    // 须在 event() 拦截:运行期热插更高 DPI 屏 / 系统缩放调高时重渲顶栏快捷条图标,
    // 令 IconRepository 按新最高屏 DPR 供给保持锐利(F16/P58;悬浮条/窗控/徽标各自
    // 覆写 event() 独立自愈,此处只补 MainWindow 直属的 qbar QToolButton)。
    const bool handled = QMainWindow::event(e);
    if (e->type() == QEvent::DevicePixelRatioChange) {
        retintQuickBar();
        retintDockToggle();     // S-MAIN 复核修正(中2):浏览入口图标按新 DPR 重打
        updateViewportHint();   // R1/T2.3:DPR 变化 → 物理像素预算随之更新
    }
    return handled;
}

void MainWindow::setupFramelessWindow() {
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(winId());
    if (!hwnd) return;
    // 不改窗口样式(保留 WS_THICKFRAME 原生缩放 / WS_CAPTION 吸附与动画):
    // 由 WM_NCCALCSIZE 抹掉非客户区(标题栏),WM_NCHITTEST 还原拖拽/缩放交互。
    const MARGINS shadow{0, 0, 0, 1};           // 延伸 1px 触发 DWM 投影
    DwmExtendFrameIntoClientArea(hwnd, &shadow);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
#endif
}

bool MainWindow::isInTitleBar(const QPoint& local) const {
    if (!menuBar()) return false;
    if (!menuBar()->geometry().contains(local)) return false;   // 仅菜单栏纵向带
    QWidget* w = const_cast<MainWindow*>(this)->childAt(local);
    if (!w || w == menuBar()) {
        // 空白菜单栏区可拖;但菜单项位置让出(以便点开菜单)。
        const QPoint mbLocal = menuBar()->mapFrom(const_cast<MainWindow*>(this), local);
        return menuBar()->actionAt(mbLocal) == nullptr;
    }
    // 交互按钮(qbar/winctrls)不可拖;品牌等非交互可拖。
    return qobject_cast<QAbstractButton*>(w) == nullptr;
}

bool MainWindow::nativeEvent(const QByteArray& eventType, void* message, qintptr* result) {
#ifdef Q_OS_WIN
    if (eventType == "windows_generic_MSG" && message) {
        MSG* msg = static_cast<MSG*>(message);
        switch (msg->message) {
        case WM_NCCALCSIZE: {
            if (msg->wParam == FALSE) break;
            auto* p = reinterpret_cast<NCCALCSIZE_PARAMS*>(msg->lParam);
            WINDOWPLACEMENT wp{}; wp.length = sizeof(wp);
            if (GetWindowPlacement(msg->hwnd, &wp) && wp.showCmd == SW_SHOWMAXIMIZED) {
                // 最大化:按该窗口所在显示器 DPI 的 frame 内缩,避免溢出任务栏/相邻屏
                // (混合 DPI 多屏下 GetSystemMetrics 取系统 DPI 会算错)。
                const UINT dpi = GetDpiForWindow(msg->hwnd);
                const int fx = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi)
                             + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                const int fy = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi)
                             + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                p->rgrc[0].left += fx; p->rgrc[0].right -= fx;
                p->rgrc[0].top  += fy; p->rgrc[0].bottom -= fy;
            }
            *result = 0;   // 客户区覆盖整窗 → 无标题栏
            return true;
        }
        case WM_NCHITTEST: {
            // 客户区逻辑坐标:按客户区原点换算。最大化时客户区相对窗口矩形内缩一圈
            // 边框,按窗口矩形算会偏出 ~8px(混合 DPI 多屏为近似)。
            POINT pt{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
            ScreenToClient(msg->hwnd, &pt);
            const qreal dpr = devicePixelRatioF();
            const QPoint local(qFloor(pt.x / dpr), qFloor(pt.y / dpr));
            TitleHitQuery query;
            query.local = local;
            query.size = size();
            query.border = std::max(1, qRound(std::max(4.0, 8 * dpr) / dpr));
            query.resizable = !isMaximized() && !isFullScreen();
            // 全屏(菜单栏收起)时窗控不可见,不报最大化键。
            if (m_winControls && menuBar()->isVisible())
                query.maxButton = m_winControls->maxButtonRect(this);
            query.onButton = qobject_cast<QAbstractButton*>(childAt(local)) != nullptr;
            query.inCaption = isInTitleBar(local);
            switch (titleBarHit(query)) {
            case TitleHit::MaxButton:   *result = HTMAXBUTTON; break;   // Win11 悬停弹贴靠布局
            case TitleHit::Caption:     *result = HTCAPTION; break;
            case TitleHit::Left:        *result = HTLEFT; break;
            case TitleHit::Right:       *result = HTRIGHT; break;
            case TitleHit::Top:         *result = HTTOP; break;
            case TitleHit::Bottom:      *result = HTBOTTOM; break;
            case TitleHit::TopLeft:     *result = HTTOPLEFT; break;
            case TitleHit::TopRight:    *result = HTTOPRIGHT; break;
            case TitleHit::BottomLeft:  *result = HTBOTTOMLEFT; break;
            case TitleHit::BottomRight: *result = HTBOTTOMRIGHT; break;
            case TitleHit::Client:      *result = HTCLIENT; break;
            }
            return true;
        }
        // 最大化键报的是 HTMAXBUTTON,鼠标消息走非客户区:悬停 / 按下外观与点击在这里接管。
        // 移动不吞(交给系统,Win11 据此弹贴靠布局);按下 / 抬起吞掉,免得系统跑经典按钮的
        // 跟踪循环、画出旧式标题按钮。
        case WM_NCMOUSEMOVE:
            if (m_winControls) {
                const bool overMax = msg->wParam == HTMAXBUTTON;
                m_winControls->setMaxHover(overMax);
                if (overMax) {
                    TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE | TME_NONCLIENT,
                                          msg->hwnd, 0};
                    TrackMouseEvent(&track);
                }
            }
            break;
        case WM_NCMOUSELEAVE:
        case WM_MOUSEMOVE:
            if (m_winControls) m_winControls->setMaxHover(false);
            break;
        case WM_NCLBUTTONDOWN:
        case WM_NCLBUTTONDBLCLK:
            if (msg->wParam == HTMAXBUTTON && m_winControls) {
                m_winControls->setMaxPressed(true);
                *result = 0;
                return true;
            }
            break;
        case WM_NCLBUTTONUP:
            if (msg->wParam == HTMAXBUTTON && m_winControls) {
                const bool pressed = m_winControls->maxPressed();
                m_winControls->setMaxPressed(false);
                if (pressed) m_winControls->triggerMax();
                *result = 0;
                return true;
            }
            break;
        default: break;
        }
    }
#endif
    return QMainWindow::nativeEvent(eventType, message, result);
}

void MainWindow::toggleThemeMode() {
    if (!m_ctx || !m_ctx->services()) return;
    auto* ts = m_ctx->services()->get<janus::plugin::IThemeService>();
    if (!ts) return;
    setThemeChoice(ts->mode() == janus::plugin::ThemeMode::Dark ? ThemeChoice::Light
                                                                : ThemeChoice::Dark);
}

void MainWindow::setThemeChoice(ThemeChoice choice) {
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

void MainWindow::syncThemeMenu() {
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

bool MainWindow::themeFollowsUsageMode() const {
    // 旧配置没有这个键:一律按跟随模式(用户 2026-10-29 定的新默认,也压过以前选的跟随系统);
    // 之后手选绿白 / 红黑 / 跟随系统才写 false。
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    return cfg && cfg->get(QStringLiteral("ui/theme/followMode"), true).toBool();
}

void MainWindow::applyUsageModeTheme() {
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

void MainWindow::buildFindBar() {
    // 不进 QMainWindow 布局(也就不进 saveState / restoreState):浮在画布顶上,
    // 开关查找时画布尺寸不变,图片不重新适应。centralWidget() 仍是 ImageView。
    m_findBar = new FindBar(this);
    m_findEdit = m_findBar->edit();
    m_findModeSeg = m_findBar->modes();
    m_findCountLabel = m_findBar->countLabel();
    if (m_ctx && m_ctx->config()) {
        const int mode = m_ctx->config()->get(QStringLiteral("ui/findMode"), 0).toInt();
        m_findModeSeg->setCurrentIndex(qBound(0, mode, 2));   // 连接前设值,不触发过滤
    }
    connect(m_findEdit, &QLineEdit::textChanged, this, &MainWindow::onFindTextChanged);
    connect(m_findBar, &FindBar::stepRequested, this, &MainWindow::onFindStep);
    connect(m_findBar, &FindBar::closeRequested, this, &MainWindow::onFindClose);
    connect(m_findModeSeg, &SegmentedControl::currentIndexChanged, this,
            [this](int idx) {
                if (m_ctx && m_ctx->config())
                    m_ctx->config()->set(QStringLiteral("ui/findMode"), idx);
                applyNameSearch();   // 模式切换即时重过滤
            });
}

void MainWindow::placeFindBar() {
    if (m_findBar && centralWidget()) m_findBar->placeOver(centralWidget()->geometry());
}

void MainWindow::onFindToggle() {
    if (!m_findBar || !m_findEdit) return;
    placeFindBar();
    m_findBar->show();
    m_findEdit->setFocus();
    m_findEdit->selectAll();
    updateFindCount();
    updateHud();
}

void MainWindow::onFindTextChanged() { applyNameSearch(); }

void MainWindow::applyNameSearch() {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    if (!nav || !m_findEdit || !m_findModeSeg) return;
    const auto mode = static_cast<janus::core::IDirectoryNavigator::NameFilterMode>(
        m_findModeSeg->currentIndex());
    nav->setNameFilter(m_findEdit->text(), mode);
    syncThumbnails();
    updateStatus();
    updateFindCount();
}

void MainWindow::updateFindCount() {
    if (!m_findBar) return;
    // 语义色走全局主题令牌(动态属性 + 重抛样式),不硬编码颜色。
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    const QString text = m_findEdit ? m_findEdit->text().trimmed() : QString();
    if (!nav || text.isEmpty()) {
        m_findBar->setCount(QString());
        return;
    }
    const int mode = m_findModeSeg ? m_findModeSeg->currentIndex() : 0;
    if (mode == 2 /*Regex*/ && !QRegularExpression(text).isValid()) {
        m_findBar->setCount(qtTrId("无效正则"), FindBar::Tone::Danger);
        return;
    }
    const int cnt   = nav->count();
    const int total = nav->unfilteredCount();
    if (cnt == 0)
        m_findBar->setCount(qtTrId("无匹配"), FindBar::Tone::Warning);
    else
        m_findBar->setCount(QStringLiteral("%1 / %2").arg(cnt).arg(total));
}

void MainWindow::onFindStep(int direction) {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    auto* doc = m_ctx ? m_ctx->document()  : nullptr;
    if (!nav || !doc || nav->count() == 0) return;
    if (!confirmLeaveEditedImage()) return;
    // 正显示的就是当前匹配:前后跳一个(首尾环绕);否则先打开当前匹配。
    if (!doc->currentPath().isEmpty() &&
        QString::compare(nav->currentPath(), doc->currentPath(), Qt::CaseInsensitive) == 0)
        direction < 0 ? nav->previous() : nav->next();
    openCurrent(true);
}

void MainWindow::onFindClose() {
    if (!m_findBar) return;
    if (m_findEdit) {
        QSignalBlocker b(m_findEdit);
        m_findEdit->clear();
    }
    if (auto* nav = m_ctx ? m_ctx->navigator() : nullptr) {
        nav->setNameFilter(QString());   // 恢复完整列表（子串空过滤）
        syncThumbnails();
        updateStatus();
    }
    m_findBar->setCount(QString());
    m_findBar->hide();
    m_findBeforeFs = false;   // 全屏里关掉的,退出全屏时不再还原
    updateHud();
    if (m_view) m_view->setFocus();
}

QMenu* MainWindow::ensureMenuForAnchor(const QString& anchor) {
    if (anchor.isEmpty()) return m_pluginMenu;
    if (auto it = m_anchorMenus.constFind(anchor); it != m_anchorMenus.constEnd())
        return *it;

    const QStringList parts = anchor.split('/', Qt::SkipEmptyParts);
    if (parts.isEmpty() || parts.first() != QStringLiteral("main_menu"))
        return m_pluginMenu;

    QMenu* parent = nullptr;
    QString runningPath;
    for (int i = 0; i < parts.size(); ++i) {
        if (i == 0) { runningPath = parts.first(); continue; }
        runningPath += QLatin1Char('/');
        runningPath += parts.at(i);
        if (auto it = m_anchorMenus.constFind(runningPath); it != m_anchorMenus.constEnd()) {
            parent = *it;
        } else {
            QMenu* base = parent ? parent : m_pluginMenu;
            QMenu* sub  = addMenuBarSubmenu(base, parts.at(i));
            m_anchorMenus.insert(runningPath, sub);
            parent = sub;
        }
    }
    return parent ? parent : m_pluginMenu;
}

void MainWindow::rebuildRecentMenu() {
    if (!m_recentMenu) return;
    m_recentMenu->clear();
    const QStringList items = m_recent ? m_recent->items() : QStringList{};
    if (m_stateView) m_stateView->setRecentFiles(items);   // 同步欢迎屏 chips（含清空路径）
    if (items.isEmpty()) {
        auto* empty = m_recentMenu->addAction(qtTrId("(无)"));
        empty->setEnabled(false);
        return;
    }
    int i = 1;
    for (const QString& path : items) {
        if (i > kRecentMenuMax) break;   // 超出部分走"浏览历史"
        auto* act = m_recentMenu->addAction(
            QStringLiteral("&%1  %2").arg(i++).arg(QFileInfo(path).fileName()));
        act->setToolTip(path);
        connect(act, &QAction::triggered, this, [this, path]() { openPath(path); });
    }
    m_recentMenu->addSeparator();
    auto* clearAct = m_recentMenu->addAction(qtTrId("清除最近记录"));
    connect(clearAct, &QAction::triggered, this, [this]() {
        if (m_recent) m_recent->clear();
        rebuildRecentMenu();
    });
}

void MainWindow::onRecentHistory() { openInfoManager(1); }

void MainWindow::buildTabBar() {
    m_tabToolbar = new QToolBar(qtTrId("标签页"), this);
    m_tabToolbar->setObjectName(QStringLiteral("viewerTabToolbar"));
    m_tabToolbar->setMovable(false);
    m_tabToolbar->setFloatable(false);
    m_tabToolbar->setContextMenuPolicy(Qt::PreventContextMenu);
    m_tabBar = new ViewerTabBar(m_tabToolbar);
    m_tabToolbar->addWidget(m_tabBar);
    addToolBarBreak(Qt::TopToolBarArea);
    addToolBar(Qt::TopToolBarArea, m_tabToolbar);
    m_tabToolbar->ensurePolished();
    QEvent styleChange(QEvent::StyleChange);
    QCoreApplication::sendEvent(m_tabToolbar, &styleChange);
    m_tabToolbar->hide();

    connect(m_tabBar, &ViewerTabBar::tabSelected, this, &MainWindow::activateTab);
    connect(m_tabBar, &ViewerTabBar::tabCloseRequested, this, [this](int index) {
        closeTabAt(index);
    });
    connect(m_tabBar, &ViewerTabBar::tabMoved, this, [this](int from, int to) {
        if (m_tabModel && m_tabModel->moveTab(from, to)) syncTabBarUi();
    });
    connect(m_tabBar, &ViewerTabBar::newTabRequested, this, &MainWindow::onNewTab);
    connect(m_tabBar, &ViewerTabBar::closeOtherTabsRequested, this, &MainWindow::closeOtherTabs);
    connect(m_tabBar, &ViewerTabBar::closeTabsToRightRequested, this, &MainWindow::closeTabsToRight);
    connect(m_tabBar, &ViewerTabBar::copyTabPathRequested, this, [this](int index) {
        const auto* tab = m_tabModel ? m_tabModel->tabAt(index) : nullptr;
        if (!tab) return;
        const QString p = tab->isArchive ? tab->archivePath : tab->path;
        if (p.isEmpty()) return;
        QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(p));
        notify(qtTrId("已复制路径"));
    });

    for (int n = 1; n <= 9; ++n) {
        auto* sc = new QShortcut(QKeySequence(Qt::ALT | static_cast<Qt::Key>(Qt::Key_0 + n)), this);
        connect(sc, &QShortcut::activated, this, [this, n] { switchToTabNumber(n); });
    }

    retintQuickBar();
    syncTabBarUi();
}

void MainWindow::syncTabBarUi() {
    if (!m_tabModel) return;
    const int count = m_tabModel->count();
    const int active = m_tabModel->activeIndex();
    if (m_tabBar) {
        QStringList titles;
        QStringList tooltips;
        QStringList paths;
        titles.reserve(count);
        tooltips.reserve(count);
        paths.reserve(count);
        for (int i = 0; i < count; ++i) {
            const auto* tab = m_tabModel->tabAt(i);
            titles << ViewerTabModel::displayTitleFor(*tab);
            tooltips << ViewerTabModel::tooltipFor(*tab);
            paths << (tab->isArchive ? tab->archivePath : tab->path);
        }
        m_tabBar->syncTabs(titles, tooltips, paths, active);
    }
    if (m_tabToolbar) m_tabToolbar->setVisible(count > 1 && !isFullScreen());

    const bool docOpen = m_ctx && m_ctx->document() && m_ctx->document()->isOpen();
    if (m_closeTabAct) m_closeTabAct->setEnabled(count > 1 || docOpen);
    if (m_closeOtherTabsAct) m_closeOtherTabsAct->setEnabled(count > 1);
    if (m_nextTabAct) m_nextTabAct->setEnabled(count > 1);
    if (m_prevTabAct) m_prevTabAct->setEnabled(count > 1);
}

void MainWindow::captureActiveTabState(bool stashEditor) {
    if (!m_tabModel) return;
    auto& tab = m_tabModel->activeTab();
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    const bool inArchive = nav && nav->isArchiveContext();
    const bool docOpen = doc && doc->isOpen();

    if (inArchive) {
        tab.isArchive = true;
        if (!m_lastOpenPath.isEmpty()) tab.archivePath = m_lastOpenPath;
        tab.path = tab.archivePath;
        if (docOpen) tab.activeFilePath = doc->currentPath();
        if (auto lease = nav->archiveSessionHandle()) tab.archiveLease = std::move(lease);
        QString entryName = QFileInfo(tab.activeFilePath).fileName();
        static const QRegularExpression kIdxPrefix(QStringLiteral("^(\\d{5})_"));
        const auto match = kIdxPrefix.match(entryName);
        if (match.hasMatch()) {
            tab.archiveNaturalId = match.captured(1).toInt();
            entryName.remove(0, match.capturedLength());
        } else if (nav->index() >= 0) {
            tab.archiveNaturalId = nav->index();
        }
        tab.archiveEntryDisplayPath = entryName;
        const QString pkgName = nav->archiveDisplayName().isEmpty()
            ? QFileInfo(tab.archivePath).fileName() : nav->archiveDisplayName();
        tab.title = entryName.isEmpty()
            ? pkgName : QStringLiteral("%1 — %2").arg(pkgName, entryName);
    } else if (docOpen) {
        tab.isArchive = false;
        tab.archivePath.clear();
        tab.archiveEntryDisplayPath.clear();
        tab.archiveNaturalId = -1;
        tab.archiveLease.reset();
        tab.path = doc->currentPath();
        tab.activeFilePath = tab.path;
        tab.title = QFileInfo(tab.path).fileName();
    } else if (!tab.path.isEmpty() && nav && nav->isScanning()) {
        // Keep in-flight scan target so switching away mid-scan does not blank the tab.
    }

    if (nav) {
        tab.sortMode = nav->sortMode();
        tab.sortDescending = nav->sortDescending();
        tab.nameFilter = nav->nameFilter();
        tab.nameFilterMode = static_cast<int>(nav->nameFilterMode());
    }

    if (docOpen && !doc->currentImage().isNull() && m_view && !m_view->imageSize().isEmpty()) {
        tab.page = doc->currentPage();
        tab.hasViewState = true;
        tab.zoom = m_view->zoom();
        tab.rotation = m_view->rotation();
        tab.flipH = m_view->flippedH();
        tab.flipV = m_view->flippedV();
        tab.floatPreview = m_view->floatPreviewOptions();
        const QRectF sr = m_view->sceneRect();
        if (sr.width() > 0.0 && sr.height() > 0.0) {
            const QPointF c = m_view->center();
            tab.normalizedCenter = QPointF(
                std::clamp((c.x() - sr.left()) / sr.width(), 0.0, 1.0),
                std::clamp((c.y() - sr.top()) / sr.height(), 0.0, 1.0));
        }
    }

    if (!tab.stashedEditor) {
        const bool unpersistedDirty = m_editorSession && m_editorSession->isModified()
            && !(m_editHistory && m_editHistory->persisting());
        tab.dirty = unpersistedDirty;
        if (stashEditor) {
            if (m_pixelResidency) m_pixelResidency->cancel();
            const bool hasLiveHistory = m_editorSession
                && (m_editorSession->isModified()
                    || m_editorSession->canUndo()
                    || m_editorSession->canRedo());
            if (hasLiveHistory) {
                const auto stats = m_editorSession->storageStats();
                auto fresh = std::make_unique<janus::core::EditorSession>(
                    stats.historyBudgetBytes > 0 ? stats.historyBudgetBytes : 512LL * 1024 * 1024);
                if (stats.backingBudgetBytes > 0) fresh->setBackingBudget(stats.backingBudgetBytes);
                m_editorSession->swapState(*fresh);
                tab.stashedEditor = std::move(fresh);
                if (m_editHistory) tab.stashedHistory = m_editHistory->takeTabSnapshot();
                const QFileInfo fi(tab.activeFilePath);
                tab.stashedFileSize = fi.exists() ? fi.size() : -1;
                tab.stashedFileMtime = fi.exists() ? fi.lastModified() : QDateTime();
            } else {
                if (m_editHistory) m_editHistory->flush();
            }
        }
    }
}

void MainWindow::restoreActiveTabState() {
    if (!m_tabModel) return;
    const QScopedValueRollback switching(m_switchingTabs, true);
    if (m_pixelResidency) m_pixelResidency->cancel();
    invalidateApngCandidate();
    m_pendingScanActions.clear();
    m_pendingArchiveLocateId = -1;
    m_pendingArchiveLocateDp.clear();
    if (m_loadingDelayTimer) m_loadingDelayTimer->stop();
    if (m_editRestoreCancel) m_editRestoreCancel->store(true);
    if (m_view) m_view->cancelGesture();

    auto& tab = m_tabModel->activeTab();
    if (auto* nav = m_ctx ? m_ctx->navigator() : nullptr) {
        if (!tab.sortMode.isEmpty()) nav->setSortMode(tab.sortMode, tab.sortDescending);
        const auto filterMode = static_cast<janus::core::IDirectoryNavigator::NameFilterMode>(
            std::clamp(tab.nameFilterMode, 0, 2));
        nav->setNameFilter(tab.nameFilter, filterMode);
    }
    if (m_findEdit) {
        QSignalBlocker b(m_findEdit);
        m_findEdit->setText(tab.nameFilter);
    }
    if (m_findModeSeg) {
        QSignalBlocker b(m_findModeSeg);
        m_findModeSeg->setCurrentIndex(std::clamp(tab.nameFilterMode, 0, 2));
    }
    if (m_findBar && tab.nameFilter.isEmpty()) m_findBar->hide();

    if (tab.isBlank()) {
        m_pendingTabRestoreId = 0;
        m_pendingTabTargetPage = -1;
        m_lastOpenPath.clear();
        if (auto* nav = m_ctx ? m_ctx->navigator() : nullptr) nav->reset();
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        if (doc && doc->isOpen()) {
            doc->close();
        } else {
            if (m_view) m_view->clearImage();
            if (m_proFormatBar) m_proFormatBar->hide();
            clearThumbnails();
            m_currentMeta = janus::core::ImageMetadata{};
            if (m_editHistory) m_editHistory->documentClosed();
            refreshUndoActions();
            setWindowTitle(QStringLiteral("JanusPic[*]"));
            setStatusInfo(qtTrId("就绪 — 打开图片或文件夹 (Ctrl+O)"));
            if (m_stateView) m_stateView->showWelcome();
        }
        syncTabBarUi();
        return;
    }

    m_pendingTabRestoreId = tab.id;
    m_pendingTabTargetPage = tab.page > 0 ? tab.page : -1;
    if (tab.isArchive && !tab.archivePath.isEmpty()) {
        // Locate by naturalId only (temp filename omits inner archive subfolder path).
        openPathInArchive(tab.archivePath, tab.archiveNaturalId, QString());
    } else if (!tab.path.isEmpty()) {
        openPath(tab.path, /*knownDirIntent=*/QFileInfo(tab.path).isDir(), /*leaveConfirmed=*/true);
    }
    syncTabBarUi();
}

void MainWindow::activateTab(int index) {
    if (!m_tabModel || m_switchingTabs || m_editPromptActive || m_saveInProgress) return;
    if (index < 0 || index >= m_tabModel->count() || index == m_tabModel->activeIndex()) return;
    captureActiveTabState(/*stashEditor=*/true);
    m_tabModel->setActiveIndex(index);
    restoreActiveTabState();
}

bool MainWindow::confirmDiscardBackgroundTab(int index) {
    const auto* tab = m_tabModel ? m_tabModel->tabAt(index) : nullptr;
    if (!tab || !tab->dirty) return true;
    if (m_editPromptActive || m_saveInProgress) return false;
    const QPointer<MainWindow> self(this);
    const bool previous = std::exchange(m_editPromptActive, true);
    if (m_pixelResidency) m_pixelResidency->cancel();
    const auto promptGuard = qScopeGuard([self, previous] {
        if (self) {
            self->m_editPromptActive = previous;
            self->updatePixelResidency();
        }
    });

    enum { Cancel = 0, SwitchToView = 1, Discard = 2 };
    BrandDialog::Frame frame;
    frame.title = qtTrId("保留编辑结果");
    frame.heading = qtTrId("标签页「%1」有未保存的编辑。关闭前要切换到该标签页查看吗？")
                        .arg(tab->title.isEmpty() ? QFileInfo(tab->path).fileName() : tab->title);
    frame.iconId = QStringLiteral("save");
    frame.tone = BrandDialog::Tone::Accent;
    frame.width = 500;
    frame.part = QStringLiteral("unsavedTabEdits");
    QPointer<ChoiceDialog> box = new ChoiceDialog(
        frame,
        {{qtTrId("放弃编辑"), BrandDialog::ButtonKind::Danger, QStringLiteral("discardTabEdits"),
          Discard, true},
         {qtTrId("取消"), BrandDialog::ButtonKind::Secondary, QStringLiteral("cancelTabClose"),
          Cancel},
         {qtTrId("切换查看"), BrandDialog::ButtonKind::Primary, QStringLiteral("switchToDirtyTab"),
          SwitchToView}},
        chromeThemeMode(), this,
        QFileInfo(tab->isArchive ? tab->archivePath : tab->path).fileName());
    const auto deleteBox = qScopeGuard([box] { if (box) delete box.data(); });
    box->setObjectName(QStringLiteral("unsavedTabEditsBox"));
    const int choice = box->exec();
    if (!self || !box) return false;
    if (choice == Discard) return true;
    if (choice == SwitchToView) {
        QTimer::singleShot(0, this, [this, index] { activateTab(index); });
    }
    return false;
}

bool MainWindow::closeTabAt(int index) {
    if (!m_tabModel || m_editPromptActive || m_saveInProgress) return false;
    if (index < 0 || index >= m_tabModel->count()) return false;

    if (m_tabModel->count() == 1) {
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        if (doc && doc->isOpen()) {
            if (!confirmLeaveEditedImage()) return false;
            doc->close();
            if (auto* nav = m_ctx ? m_ctx->navigator() : nullptr) nav->reset();
            m_tabModel->removeTab(0);
            syncTabBarUi();
        }
        return true;
    }

    const bool closingActive = (index == m_tabModel->activeIndex());
    if (closingActive) {
        if (!confirmLeaveEditedImage()) return false;
        if (m_pixelResidency) m_pixelResidency->cancel();
        m_tabModel->removeTab(index);
        restoreActiveTabState();
        return true;
    }

    if (!confirmDiscardBackgroundTab(index)) return false;
    m_tabModel->removeTab(index);
    syncTabBarUi();
    return true;
}

void MainWindow::closeOtherTabs(int keepIndex) {
    if (!m_tabModel || keepIndex < 0 || keepIndex >= m_tabModel->count()) return;
    const quint64 keepId = m_tabModel->tabAt(keepIndex)->id;
    for (int i = m_tabModel->count() - 1; i >= 0; --i) {
        if (m_tabModel->tabAt(i)->id == keepId) continue;
        if (!closeTabAt(i)) break;
    }
}

void MainWindow::closeTabsToRight(int pivotIndex) {
    if (!m_tabModel || pivotIndex < 0 || pivotIndex + 1 >= m_tabModel->count()) return;
    for (int i = m_tabModel->count() - 1; i > pivotIndex; --i) {
        if (!closeTabAt(i)) break;
    }
}

void MainWindow::switchToTabNumber(int oneBased) {
    if (!m_tabModel || m_tabModel->count() <= 1 || oneBased < 1) return;
    const int target = (oneBased == 9)
        ? (m_tabModel->count() - 1)
        : std::min(oneBased - 1, m_tabModel->count() - 1);
    activateTab(target);
}

void MainWindow::onNewTab() {
    if (!m_tabModel || m_editPromptActive || m_saveInProgress) return;
    if (m_tabModel->atCapacity()) {
        notify(qtTrId("最多同时打开 %1 个标签页").arg(ViewerTabModel::kMaxTabs));
        return;
    }
    captureActiveTabState(/*stashEditor=*/true);
    m_tabModel->addTab({}, /*activate=*/true);
    restoreActiveTabState();
}

void MainWindow::onOpenInNewTab() {
    if (!m_ctx || m_editPromptActive || m_saveInProgress) return;
    QStringList pats;
    if (auto* reg = m_ctx->imageSources())
        for (const QString& e : reg->supportedExtensions())
            pats << (QStringLiteral("*.") + e);
    pats.removeDuplicates();
    const QString filter =
        qtTrId("图片 (%1);;压缩包 (*.zip *.cbz *.rar *.cbr *.7z *.cb7);;所有文件 (*)")
            .arg(pats.join(' '));
    const QString path = QFileDialog::getOpenFileName(this, qtTrId("在新标签页中打开"), {}, filter);
    if (!path.isEmpty()) openImageInNewTab(path);
}

void MainWindow::onCloseCurrentTab() {
    if (!m_tabModel) return;
    closeTabAt(m_tabModel->activeIndex());
}

void MainWindow::onCloseOtherTabs() {
    if (!m_tabModel) return;
    closeOtherTabs(m_tabModel->activeIndex());
}

void MainWindow::onNextTab() {
    if (!m_tabModel || m_tabModel->count() <= 1) return;
    activateTab((m_tabModel->activeIndex() + 1) % m_tabModel->count());
}

void MainWindow::onPrevTab() {
    if (!m_tabModel || m_tabModel->count() <= 1) return;
    activateTab((m_tabModel->activeIndex() - 1 + m_tabModel->count()) % m_tabModel->count());
}

void MainWindow::openImageInNewTab(const QString& path) {
    if (path.isEmpty() || !m_ctx || !m_tabModel || m_editPromptActive || m_saveInProgress) return;
    const int existing = m_tabModel->findByPath(path);
    if (existing >= 0) {
        if (existing != m_tabModel->activeIndex()) activateTab(existing);
        return;
    }
    const bool activeBlank = m_tabModel->activeTab().isBlank()
        && !(m_ctx->document() && m_ctx->document()->isOpen())
        && !(m_ctx->navigator() && m_ctx->navigator()->isScanning());
    if (activeBlank) {
        openPath(path);
        return;
    }
    if (m_tabModel->atCapacity()) {
        notify(qtTrId("最多同时打开 %1 个标签页").arg(ViewerTabModel::kMaxTabs));
        return;
    }
    captureActiveTabState(/*stashEditor=*/true);
    ViewerTabState next;
    next.path = path;
    next.activeFilePath = path;
    next.title = QFileInfo(path).fileName();
    m_tabModel->addTab(std::move(next), /*activate=*/true);
    restoreActiveTabState();
}

int MainWindow::tabCountForTest() const { return m_tabModel ? m_tabModel->count() : 0; }
int MainWindow::activeTabIndexForTest() const { return m_tabModel ? m_tabModel->activeIndex() : -1; }
QString MainWindow::tabTitleForTest(int index) const {
    const auto* tab = m_tabModel ? m_tabModel->tabAt(index) : nullptr;
    return tab ? ViewerTabModel::displayTitleFor(*tab) : QString();
}
bool MainWindow::tabDirtyForTest(int index) const {
    const auto* tab = m_tabModel ? m_tabModel->tabAt(index) : nullptr;
    return tab && tab->dirty;
}
bool MainWindow::tabBarVisibleForTest() const {
    return m_tabToolbar && m_tabToolbar->isVisible();
}
void MainWindow::activateTabForTest(int index) { activateTab(index); }
bool MainWindow::closeTabForTest(int index) { return closeTabAt(index); }

void MainWindow::openImage(const QString& path) { openPath(path); }

void MainWindow::openPath(const QString& path, bool knownDirIntent, bool leaveConfirmed) {
    if (path.isEmpty() || !m_ctx) return;
    if (m_editPromptActive || m_saveInProgress
        || (!leaveConfirmed && !confirmLeaveEditedImage())) return;
    // 复核修正(中3):任何显式打开请求都标记在案——启动三选分支(singleShot
    // 0ms)以此让位。压缩包/目录 seed 异步扫描期间文档未打开,不能靠
    // isOpen() 推断;事件循环后置位无害(启动分支已跑完)。
    m_startupOpenRequested = true;

    // 建立浏览上下文（best-effort），但始终打开用户精确请求的文件——避免失效的
    // 最近文件 / 非图片 seed 被 navigator 的"回退首张"策略静默打开成另一张图。
    // T9.2 复核修正(中1):换目标即作废旧目录的 pending 多图意图。
    // 四轮确认修正(低):目录意图在 setCurrent **前**捕获——目录若在此后
    // 失效,navigator 会按「缺失文件 seed」转扫父目录并照样受理,丢失意图
    // 会让收口逻辑接不到 seedWasDirectory 完成事件(TOCTOU 白屏)。
    m_pendingScanActions.clear();
    const bool dirIntent = knownDirIntent || QFileInfo(path).isDir();
    auto* nav = m_ctx->navigator();
    const bool accepted = nav && nav->setCurrent(path);
    // F21 压缩包直读:seed 为 .zip/.cbz/.rar/... 时 setCurrent 进 archive 模式(异步
    // 抽取)。**勿 eager doc->open**(压缩包非可解码图片,否则误弹「打不开」);首图/
    // 错误由 onDirectoryScanCompleted 接管(与目录 seed 同机制)。
    if (nav && nav->isArchiveContext()) {
        // F21 浏览器片4:普通 openPath 受理 archive seed 即清旧定位意图
        // (跨档残留防——openPathInArchive 自会重挂)。
        m_pendingArchiveLocateId = -1;
        m_pendingArchiveLocateDp.clear();
        if (nav->isScanning()) {
            // 新开压缩包:m_lastOpenPath 记**压缩包路径**(最近文件/会话恢复/重试用);
            // 关旧文档 + 清缩略图(否则抽取窗口内旧图仍开着,其删除/改名/移动作用于
            // 上一张**真实文件**,片3复审高1);首图/错误由 onDirectoryScanCompleted 接管。
            m_lastOpenPath = path;
            if (m_tabModel) {
                auto& tab = m_tabModel->activeTab();
                tab.path = path;
                tab.isArchive = true;
                tab.archivePath = path;
                tab.title = QFileInfo(path).fileName();
                syncTabBarUi();
            }
            if (auto* d = m_ctx->document(); d && d->isOpen()) {
                // 五轮修正(低):先登记再 close()——closed 同步发布,插件订阅
                // 者嵌套事件循环时 queued closed 可能在 close() 返回前被消费。
                ++m_seedClosesInFlight;
                d->close();
            }
            clearThumbnails();
            statusBar()->showMessage(
                qtTrId("正在打开压缩包: %1").arg(QFileInfo(path).fileName()), 2000);
        } else {
            // 已加载压缩包内跳页(缩略图点击等,setCurrent 已把游标定到该页)→ 开之。
            // **不改 m_lastOpenPath**:path 是临时页路径,改了会污染最近文件/会话恢复
            //(工作流复审:缩略图跳页后重启压缩包恢复失效、最近文件留死条目)。
            openCurrent(true);
        }
        return;
    }
    // 确认轮修正(中):目录 seed 与压缩包同级收口——不得落入 doc->open
    //(把目录当图片异步解码必败,晚到的失败/closed 事件还会盖掉扫描终态)。
    // 同步关旧文档并计入收口令牌(closed 处理器据此让位扫描终态),首图/
    // 空目录/不可读错误由 onDirectoryScanCompleted 接管。
    if (dirIntent) {
        // 三/四轮确认修正(低):两证齐全才收口——受理契约(setCurrent 返回)
        // + 目录仍在(TOCTOU 复验:受理后目录被删/断连时,navigator 已按缺失
        // 文件转扫父目录,完成事件无 seedWasDirectory,关档会留无人接管的
        // 白屏)。任一不满足:不关旧档、不清缩略图、不改 m_lastOpenPath。
        if (!accepted || !QFileInfo(path).isDir()) {
            // 六/七轮修正(低,替代五轮弃养标记):setCurrent 已改写导航上下
            // 文(entries 清空、dirPath 指向消失目录或其被转扫的父目录),
            // 且旧档若来自压缩包,archive 会话已被退出释放。
            // - 旧档仍开:重 seed 恢复上下文——当前显示页仍是真实文件则按
            //   它(普通文件原目录 Next/Prev 归位);已失效(压缩包临时页随
            //   会话清理)则回落 m_lastOpenPath(压缩包真身,重进 archive
            //   模式,F21 会话恢复同口径回到首页)。代际推进使弃养扫描的
            //   完成事件不发布(名匹配隔离会误吞同目录合法后继,已弃用)。
            // - 无档可回:navigator reset——不留隐藏的父目录上下文,方向键
            //   不得意外打开父目录图片;在飞扫描同被代际作废。
            auto* d = m_ctx->document();
            const bool docOpen = d && d->isOpen();
            const QString cur = docOpen ? d->currentPath() : QString();
            const bool curUsable = !cur.isEmpty() && QFileInfo(cur).isFile();
            const QString target = curUsable ? cur : m_lastOpenPath;
            if (nav) {
                if (docOpen && !target.isEmpty() && QFileInfo(target).exists())
                    nav->setCurrent(target);
                else
                    nav->reset();
            }
            QMessageBox::warning(this, qtTrId("打开失败"),
                                 qtTrId("无法打开文件夹: %1").arg(path));
            return;
        }
        m_lastOpenPath = path;
        if (m_tabModel) {
            auto& tab = m_tabModel->activeTab();
            tab.path = path;
            tab.activeFilePath = path;
            tab.isArchive = false;
            tab.title = QFileInfo(path).fileName();
            syncTabBarUi();
        }
        if (auto* d = m_ctx->document(); d && d->isOpen()) {
            ++m_seedClosesInFlight;   // 五轮修正(低):登记先于 close()
            d->close();
        }
        clearThumbnails();
        statusBar()->showMessage(qtTrId("正在扫描: %1").arg(path), 2000);
        return;
    }
    m_lastOpenPath = path;   // 普通打开:记路径(错误态「重试」复用)
    if (m_tabModel) {
        auto& tab = m_tabModel->activeTab();
        tab.path = path;
        tab.activeFilePath = path;
        tab.isArchive = false;
        tab.title = QFileInfo(path).fileName();
        syncTabBarUi();
    }
    if (nav && !accepted) clearThumbnails();
    auto* doc = m_ctx->document();
    if (doc && !doc->open(path)) {
        clearThumbnails();
        QMessageBox::warning(this, qtTrId("打开失败"),
                             qtTrId("无法打开: %1").arg(path));
    }
}

void MainWindow::openCurrent(bool leaveConfirmed) {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    auto* doc = m_ctx ? m_ctx->document()  : nullptr;
    if (!nav || !doc) return;
    const QString path = nav->currentPath();
    if (path.isEmpty()) return;
    if (m_editPromptActive || m_saveInProgress
        || (!leaveConfirmed && !confirmLeaveEditedImage())) return;
    if (!doc->open(path))
        QMessageBox::warning(this, qtTrId("打开失败"),
                             qtTrId("无法解码: %1").arg(path));
}

void MainWindow::watchCurrentDir() {
    if (!m_dirWatcher) return;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const QString path = doc ? doc->currentPath() : QString();
    if (path.isEmpty()) return;
    const QString dir = QFileInfo(path).absolutePath();
    if (dir.isEmpty() || dir == m_watchedDir) return;
    if (!m_watchedDir.isEmpty()) m_dirWatcher->removePath(m_watchedDir);
    m_watchedDir = dir;
    m_dirWatcher->addPath(dir);
}

void MainWindow::onDirectoryChanged() {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    if (!nav) return;
    // F21(工作流复审低):archive 模式内容不变、不靠文件监控;抽取期旧普通目录的
    // 残留监控若被外部改动触发,refresh 早退→count()==0→误报「文件已删除,目录已空」。
    // archive 上下文一律忽略目录变更。
    if (nav->isArchiveContext()) return;
    if (m_editPromptActive || m_saveInProgress) return;
    if (m_editorSession->isModified() && !QFileInfo::exists(m_editorSession->path())) {
        // B3-10 警告:常驻到问题解决(另存 / 放弃编辑 / 换图,见 updateStatus)。
        const QString warning = qtTrId("源文件已被移除，未保存的编辑仍保留；请另存副本。");
        if (m_statusBar) m_statusBar->setWarning(warning);
        if (m_sourceBanner)
            m_sourceBanner->present(warning, QDir::toNativeSeparators(m_editorSession->path()));
        return;
    }
    const bool stillThere = nav->refresh();
    syncThumbnails();
    updateFindCount();   // 文件夹里增删了文件:查找计数跟着变
    if (m_ctx && m_ctx->eventBus())
        m_ctx->eventBus()->publish(QString::fromUtf8(janus::core::topics::kDirectoryChanged), {});

    if (stillThere) {
        updateStatus();   // N/M 计数可能变了
        return;
    }
    if (nav->count() == 0) {
        if (m_view) m_view->setPlaceholder(qtTrId("当前文件已删除，目录已空"));
        if (auto* doc = m_ctx ? m_ctx->document() : nullptr) doc->close();
        statusBar()->showMessage(qtTrId("当前文件已删除，目录已空"));
    } else {
        // refresh 已把 index 钳到原位置（邻居）→ 异步打开它
        openCurrent();
    }
}

void MainWindow::onActionOpen() {
    if (!m_ctx || m_editPromptActive || m_saveInProgress) return;
    QStringList pats;
    if (auto* reg = m_ctx->imageSources())
        for (const QString& e : reg->supportedExtensions())
            pats << (QStringLiteral("*.") + e);
    pats.removeDuplicates();
    // F21:压缩包扩展名独立成过滤组(不混入 supportedExtensions——否则文件夹扫描
    // 会把压缩包当图片、registry.open 必失败)。清单与 ArchiveExtractor::archiveExtensions
    // 一致(core 私有,此处 UI 就近硬列;v1 取舍)。
    const QString filter =
        qtTrId("图片 (%1);;压缩包 (*.zip *.cbz *.rar *.cbr *.7z *.cb7);;所有文件 (*)")
            .arg(pats.join(' '));
    const QString path = QFileDialog::getOpenFileName(this, qtTrId("打开图片或压缩包"), {}, filter);
    if (!path.isEmpty()) openPath(path);
}

void MainWindow::onActionOpenFolder() {
    if (!m_ctx || m_editPromptActive || m_saveInProgress) return;
    const QString dir = QFileDialog::getExistingDirectory(this, qtTrId("打开文件夹"));
    if (dir.isEmpty()) return;
    // 四轮确认修正(低):与拖放/粘贴/CLI 同链走 openPath 目录分支——意图
    // 捕获、受理契约、TOCTOU 复验、收口令牌单点维护,不再自铺副本。
    // 五轮修正(低):选择器权威知道这是目录,显式传意图——目录在入口
    // stat 前消失也不回退成「当文件开」。
    openPath(dir, /*knownDirIntent=*/true);
}

void MainWindow::applyFontScale(int percent) {
    // 基准字号首次记录,避免相对缩放累乘漂移。
    static const qreal kBasePt = []() {
        const qreal pt = QApplication::font().pointSizeF();
        return pt > 0 ? pt : 9.0;
    }();
    QFont f = QApplication::font();
    f.setPointSizeF(kBasePt * percent / 100.0);
    QApplication::setFont(f);
    // 应用级 QSS 的 QWidget{font-size} 会钉死全部部件字号(样式表字体压过
    // setFont,真机实证滑块曾 no-op)——须让主题服务按 config 重生成缩放
    // QSS(设置页/重置路径均先落键再到这里;启动路径键本就已持久化)。
    // 具体类内聚在 ui 模块,测试注册的 Fake 主题 cast 落空则只走 setFont。
    if (m_ctx && m_ctx->services()) {
        if (auto* theme = dynamic_cast<ThemeService*>(
                m_ctx->services()->get<janus::plugin::IThemeService>()))
            theme->apply();
    }
}

void MainWindow::onNavNext()  {
    auto* n = m_ctx ? m_ctx->navigator() : nullptr;
    if (!n) return;
    // 循环浏览关:到末张停(P25 常规)。
    if (!m_wrapAround && n->count() > 0 && n->index() >= n->count() - 1) return;
    if (!confirmLeaveEditedImage()) return;
    n->next();
    openCurrent(true);
}
void MainWindow::onNavPrev()  {
    auto* n = m_ctx ? m_ctx->navigator() : nullptr;
    if (!n) return;
    if (!m_wrapAround && n->index() <= 0) return;
    if (!confirmLeaveEditedImage()) return;
    n->previous();
    openCurrent(true);
}
void MainWindow::onNavFirst() {
    if (auto* n = m_ctx ? m_ctx->navigator() : nullptr; n && confirmLeaveEditedImage()) {
        n->first(); openCurrent(true);
    }
}
void MainWindow::onNavLast() {
    if (auto* n = m_ctx ? m_ctx->navigator() : nullptr; n && confirmLeaveEditedImage()) {
        n->last(); openCurrent(true);
    }
}

// ---- 片U1:全局编辑撤销/重做 ----
// 撤销/重做经 m_view->setImage 直写显示帧(不走 applyImage,不污染栈);
// isOpen 守卫:文档被关闭/删除后残留历史不得回写到无文档视图。

void MainWindow::onEditUndo() {
    moveEditorHistory(false);
}

void MainWindow::onEditRedo() {
    moveEditorHistory(true);
}

bool MainWindow::moveEditorHistory(bool redo) {
    if (m_editorSourceChanging || m_editPromptActive || m_saveInProgress) return false;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen() || !m_view) return false;
    const auto request = redo ? m_editorSession->prepareRedo(doc->stateRevision())
                              : m_editorSession->prepareUndo(doc->stateRevision());
    if (!request.isValid()) return false;
    const QPointer<MainWindow> self(this);
    const bool previous = std::exchange(m_editorSourceChanging, true);
    if (m_pixelResidency) m_pixelResidency->cancel();
    const auto presenting = qScopeGuard([self, previous] {
        if (self) {
            self->m_editorSourceChanging = previous;
            self->updatePixelResidency();
        }
    });
    const auto restored = request.snapshot().image.isNull()
        ? restorePixelLease(this, currentFileName(), [request](const std::atomic_bool* cancel) { return request.restore(cancel); })
        : std::optional<core::EditorStateResult>(request.restore());
    if (!self || !restored) return false;
    auto* currentDoc = m_ctx ? m_ctx->document() : nullptr;
    if (currentDoc != doc || !currentDoc || !currentDoc->isOpen()
        || !m_editorSession->commitHistoryMove(*restored, currentDoc->stateRevision())) return false;
    const QImage image = restored->image();
    if (m_editHistory) m_editHistory->setCurrentState(currentEditorStateId());
    invalidateApngCandidate();
    m_view->setImage(image);
    refreshUndoActions();
    updateStatus();
    return true;
}

bool MainWindow::applyEditorImage(const QImage& image, const janus::core::EditorVersion& expected,
                                  const janus::core::EditStep* step) {
    if (m_editorSourceChanging || m_editPromptActive || m_saveInProgress) return false;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const quint64 before = currentEditorStateId();
    if (!doc || !doc->isOpen() || !m_view
        || !m_editorSession->tryApply(image, expected, doc->stateRevision())) return false;
    const QScopedValueRollback presenting(m_editorSourceChanging, true);
    if (m_pixelResidency) m_pixelResidency->cancel();
    if (m_editHistory) {   // B7-T4:新状态 = 上一状态的步骤 + 这一步
        janus::core::EditStep added = step ? *step : janus::core::EditStep{};
        if (!step) {
            added.kind = janus::core::EditStep::Kind::Raster;
            added.title = qtTrId("编辑");
        }
        QVector<janus::core::EditStep> steps = m_editHistory->stepsFor(before);
        steps.append(added);
        QHash<QUuid, QImage> pixels;
        if (added.kind == janus::core::EditStep::Kind::Raster) pixels.insert(added.id, image);
        m_editHistory->recordState(currentEditorStateId(), steps, pixels);
    }
    invalidateApngCandidate();
    m_view->setImage(image);
    refreshUndoActions();
    updateStatus();
    return true;
}

quint64 MainWindow::currentEditorStateId() const {
    return m_editorSession ? m_editorSession->storageStats().currentStateId : 0;
}

void MainWindow::restoreEditRecord(const janus::core::EditRecord& record, bool userRequested) {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !m_editHistory || record.isEmpty()) return;
    const auto snapshot = m_editorSession->recoverableSnapshot(doc->stateRevision());
    if (!snapshot.isValid() || snapshot.animated || snapshot.image.isNull()) return;
    const int count = int(record.steps.size());
    const bool autoRestore = userRequested || !m_ctx->config()
        || m_ctx->config()->get(QStringLiteral("edit/autoRestore"), true).toBool();
    if (!snapshot.fullResolution || !autoRestore) {
        // 超大图打开时只解了预览(要先完整解码原图才能重算),或关了自动套用:点「恢复」再做。
        m_editToastRestores = true;
        m_editRecordToast->popup(count > 0 ? qtTrId("这张图有上次的 %1 步编辑").arg(count)
                                           : qtTrId("这张 RAW 有上次的显影参数"),
                                 qtTrId("恢复"));
        return;
    }
    // B7-T5:RAW 显影过:先按参数显影出底图,再把步骤叠上去。
    if (!record.source.isEmpty() && janus::core::isRawPath(doc->currentPath())) {
        developDocument(janus::core::RawDevelopParams::fromMap(record.source), record.steps, true);
        return;
    }
    if (record.steps.isEmpty()) return;
    if (m_editRestoreCancel) m_editRestoreCancel->store(true);
    m_editRestoreCancel = std::make_shared<std::atomic_bool>(false);
    const auto cancel = m_editRestoreCancel;
    const auto context = m_editHistory->renderContext();
    const auto steps = record.steps;
    const QImage input = snapshot.image;
    const auto version = snapshot.version;
    auto* watcher = new QFutureWatcher<EditRenderResult>(this);
    connect(watcher, &QFutureWatcher<EditRenderResult>::finished, this, [this, watcher, cancel, steps, version, count] {
        watcher->deleteLater();
        const EditRenderResult rendered = watcher->result();
        const QImage result = rendered.image;
        auto* currentDoc = m_ctx ? m_ctx->document() : nullptr;
        if (cancel->load() || result.isNull() || !currentDoc || !currentDoc->isOpen()
            || m_editorSourceChanging || m_editPromptActive || m_saveInProgress
            || !m_editorSession->tryApply(result, version, currentDoc->stateRevision()))
            return;   // 换图了、用户已经动手编辑了,或重算被取消:不再套用
        const QScopedValueRollback presenting(m_editorSourceChanging, true);
        m_editHistory->recordState(currentEditorStateId(), steps);
        m_editHistory->storeOutputs(steps, rendered.from, rendered.outputs);
        invalidateApngCandidate();
        m_view->setImage(result);
        refreshUndoActions();
        updateStatus();
        m_editToastRestores = false;
        m_editRecordToast->popup(qtTrId("重新打开后，上次的 %1 步编辑仍可调整").arg(count), qtTrId("查看编辑记录"));
    });
    watcher->setFuture(QtConcurrent::run([context, steps, input, cancel] {
        EditRenderResult r;
        r.image = context.run(steps, 0, input, cancel.get(), nullptr, &r.outputs);
        return r;
    }));
}

void MainWindow::refreshRawDevelopAction() {
    if (!m_rawDevelopAct) return;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const bool raw = doc && doc->isOpen() && janus::core::isRawPath(doc->currentPath())
        && m_editorSession->recoverableSnapshot(doc->stateRevision()).isValid();
    m_rawDevelopAct->setEnabled(raw && !m_developCancel);
}

void MainWindow::onRawDevelop() {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen() || !m_editHistory || !janus::core::isRawPath(doc->currentPath())) return;
    const auto snapshot = m_editorSession->recoverableSnapshot(doc->stateRevision());
    if (!snapshot.isValid() || snapshot.image.isNull()) return;
    const auto params = janus::core::RawDevelopParams::fromMap(m_editHistory->source());
    // 显影过的底图就是全尺寸;没显影过时只知道内嵌预览的尺寸,全尺寸在对话框解码后才确定。
    const QImage original = editorOriginalImage();
    RawDevelopDialog dlg(doc->currentPath(), original.isNull() ? snapshot.image : original,
                         original.isNull() ? snapshot.image.size() : original.size(), params, this);
    if (dlg.exec() != QDialog::Accepted) return;
    developDocument(dlg.params(), m_editHistory->currentSteps(), false);
}

void MainWindow::developDocument(const janus::core::RawDevelopParams& params,
                                 const QVector<janus::core::EditStep>& steps, bool fromRecord) {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen() || !m_editHistory) return;
    const auto snapshot = m_editorSession->recoverableSnapshot(doc->stateRevision());
    if (!snapshot.isValid()) return;
    if (m_developCancel) m_developCancel->store(true);
    m_developCancel = std::make_shared<std::atomic_bool>(false);
    const auto cancel = m_developCancel;
    auto progress = std::make_shared<std::atomic_int>(0);
    const QString path = doc->currentPath();
    const QSize oldSize = editorOriginalImage().size();
    // 显影过的底图都是全尺寸,在它上面做的编辑换参数后照样能叠;没显影过时的编辑叠在内嵌预览上,
    // 只有尺寸碰巧一样才能保留。
    const bool stepsFit = !m_editHistory->source().isEmpty();
    const auto version = snapshot.version;
    const auto context = m_editHistory->renderContext();
    refreshRawDevelopAction();
    auto* poll = new QTimer(this);
    connect(poll, &QTimer::timeout, this, [this, progress] {
        statusBar()->showMessage(qtTrId("正在显影 RAW… %1%").arg(progress->load() / 10), 1000);
    });
    poll->start(200);
    struct Developed { QImage base; EditRenderResult rendered; };
    auto* watcher = new QFutureWatcher<Developed>(this);
    connect(watcher, &QFutureWatcher<Developed>::finished, this,
            [this, watcher, poll, cancel, params, steps, fromRecord, oldSize, stepsFit, version] {
        watcher->deleteLater();
        poll->deleteLater();
        if (m_developCancel == cancel) m_developCancel.reset();
        refreshRawDevelopAction();
        const Developed done = watcher->result();
        auto* currentDoc = m_ctx ? m_ctx->document() : nullptr;
        if (cancel->load() || !currentDoc || !currentDoc->isOpen()) return;
        if (done.base.isNull()) {
            statusBar()->showMessage(qtTrId("这张 RAW 无法按参数显影"), 5000);
            return;
        }
        QVector<janus::core::EditStep> kept = steps;
        if (!kept.isEmpty() && !stepsFit && done.base.size() != oldSize) {
            if (!fromRecord
                && QMessageBox::question(this, qtTrId("RAW 显影"),
                       qtTrId("已有的 %1 步编辑是在内嵌预览上做的，显影后换成全尺寸，这些编辑会清除。").arg(kept.size()),
                       QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Ok) != QMessageBox::Ok)
                return;
            kept.clear();
        }
        if (m_editorSourceChanging || m_editPromptActive || m_saveInProgress
            || !m_editorSession->rebase(done.base, version, currentDoc->stateRevision())) {
            statusBar()->showMessage(qtTrId("图片已经变了，这次显影没有套用"), 5000);
            return;
        }
        const QScopedValueRollback presenting(m_editorSourceChanging, true);
        m_editHistory->rebased(currentEditorStateId(), params.isDefault() ? QVariantMap() : params.toMap(), {});
        QImage shown = done.base;
        if (!kept.isEmpty() && !done.rendered.image.isNull()) {
            const auto baseVersion = m_editorSession->version();
            if (m_editorSession->tryApply(done.rendered.image, baseVersion, currentDoc->stateRevision())) {
                m_editHistory->recordState(currentEditorStateId(), kept);
                m_editHistory->storeOutputs(kept, done.rendered.from, done.rendered.outputs);
                shown = done.rendered.image;
            }
        }
        invalidateApngCandidate();
        if (m_view) {
            m_view->captureReplaceState();
            m_view->setImage(shown);
            m_view->restoreReplaceState();
        }
        refreshUndoActions();
        updateStatus();
        statusBar()->showMessage(qtTrId("RAW 显影完成"), 3000);
        if (fromRecord) {
            m_editToastRestores = false;
            m_editRecordToast->popup(qtTrId("已按上次的参数显影"), qtTrId("查看编辑记录"));
        }
    });
    // 步骤在同一个后台任务里叠:尺寸不变时直接得到最终图,省一次往返。
    watcher->setFuture(QtConcurrent::run([path, params, cancel, progress, context, steps, oldSize, stepsFit] {
        Developed out;
        out.base = janus::core::decodeRaw(path, params, false, cancel.get(), progress.get());
        if (!out.base.isNull()) out.base = janus::core::developDecoded(out.base, params, 1.0, cancel.get());
        if (!out.base.isNull() && !steps.isEmpty() && (stepsFit || out.base.size() == oldSize))
            out.rendered.image = context.run(steps, 0, out.base, cancel.get(), nullptr, &out.rendered.outputs);
        return out;
    }));
}

void MainWindow::showEditHistoryPanel(bool show) {
    if (show && !m_editPanel && m_view) {
        m_editPanel = new EditHistoryPanel(m_view->viewport());
        connect(m_editPanel, &EditHistoryPanel::closeRequested, this, [this] { showEditHistoryPanel(false); });
        connect(m_editPanel, &EditHistoryPanel::adjustRequested, this, &MainWindow::adjustEditStep);
        connect(m_editPanel, &EditHistoryPanel::toggleRequested, this, &MainWindow::toggleEditStep);
        connect(m_editPanel, &EditHistoryPanel::deleteRequested, this, &MainWindow::deleteEditStep);
        connect(m_editPanel, &EditHistoryPanel::revertRequested, this, [this] {
            if (m_editHistory && !m_editHistory->currentSteps().isEmpty()) commitEditSteps({});
        });
    }
    if (m_editPanelAct && m_editPanelAct->isChecked() != show) {
        const QSignalBlocker block(m_editPanelAct);
        m_editPanelAct->setChecked(show);
    }
    if (!m_editPanel) return;
    m_editPanel->setVisible(show);
    if (show) {
        refreshEditHistoryPanel();
        placeEditHistoryPanel();
        m_editPanel->raise();
    }
}

void MainWindow::refreshEditHistoryPanel() {
    if (!m_editPanel || !m_editPanel->isVisible() || !m_editHistory) return;
    const auto steps = m_editHistory->currentSteps();
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const QString name = doc && doc->isOpen() ? QFileInfo(doc->currentPath()).fileName() : QString();
    m_editPanel->setSteps(steps, name,
        [this, steps](int i) {
            const auto* op = m_editHistory->operation(steps.at(i).opId);
            return steps.at(i).kind == janus::core::EditStep::Kind::Parametric && op && op->canEdit();
        },
        [this, steps](int i) {
            return steps.at(i).kind == janus::core::EditStep::Kind::Parametric
                && m_editHistory->operation(steps.at(i).opId) == nullptr;
        });
}

void MainWindow::placeEditHistoryPanel() {
    if (!m_editPanel || !m_view) return;
    const QRect vp = m_view->viewport()->rect();
    const int w = qMin(vp.width(), qRound(fontMetrics().height() * 19.0));   // 设计 340 px @ 13 px 字号
    m_editPanel->setGeometry(vp.right() + 1 - w, 0, w, vp.height());
}

QImage MainWindow::editorOriginalImage() const {
    QImage original = m_editorSession->originalImage();
    if (original.isNull()) {
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        if (doc) original = m_editorSession->originalSnapshot(doc->stateRevision()).materialize().image;
    }
    return original;
}

bool MainWindow::confirmDropRasterSteps(const QVector<janus::core::EditStep>& steps, int index) {
    QStringList names;
    for (int i = index + 1; i < steps.size(); ++i)
        if (steps.at(i).kind == janus::core::EditStep::Kind::Raster) names << steps.at(i).title;
    if (names.isEmpty()) return true;
    // 决策 3:后面的像素步骤是按旧输入算的,不能原样叠上去;确认后丢弃,撤销可找回。
    return QMessageBox::question(this, qtTrId("编辑记录"),
               qtTrId("改动第 %1 步会丢弃之后的 %2 个像素级步骤（%3）。可以用撤销找回。")
                   .arg(index + 1).arg(names.size()).arg(names.join(QStringLiteral("、"))),
               QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Ok) == QMessageBox::Ok;
}

namespace {
QVector<janus::core::EditStep> withoutRasterAfter(QVector<janus::core::EditStep> steps, int index) {
    for (int i = steps.size() - 1; i > index; --i)
        if (steps.at(i).kind == janus::core::EditStep::Kind::Raster) steps.removeAt(i);
    return steps;
}
}  // namespace

void MainWindow::adjustEditStep(int index) {
    if (!m_editHistory) return;
    const auto steps = m_editHistory->currentSteps();
    if (index < 0 || index >= steps.size()) return;
    const janus::core::EditStep step = steps.at(index);
    const IEditOperation* op = m_editHistory->operation(step.opId);
    if (step.kind != janus::core::EditStep::Kind::Parametric || !op) return;
    if (!confirmDropRasterSteps(steps, index)) return;
    // 这一步的输入 = 原图走完前面的步骤;工具按它打开,带出这一步的参数。
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const auto prefix = steps.mid(0, index);
    const auto start = m_editHistory->cachedStart(prefix, editorOriginalImage());
    QVector<QImage> outputs;
    const QImage input = start.from >= prefix.size()
        ? start.input
        : m_editHistory->renderContext().run(prefix, start.from, start.input, nullptr, nullptr, &outputs);
    m_editHistory->storeOutputs(prefix, start.from, outputs);
    QApplication::restoreOverrideCursor();
    if (input.isNull()) return;
    QVariantMap params = step.params;
    if (step.opVersion != op->version()) params = op->upgrade(params, step.opVersion);
    const auto version = m_editorSession->version();
    op->edit(input, params, this, [this, steps, index, op, version](const QVariantMap& changed) {
        if (m_editorSession->version() != version) return;   // 编辑期间图换了
        auto next = withoutRasterAfter(steps, index);
        next[index].params = changed;
        next[index].opVersion = op->version();
        next[index].title = op->titleFor(changed);
        next[index].detail = op->summarize(changed);
        commitEditSteps(next);
    });
}

void MainWindow::toggleEditStep(int index) {
    if (!m_editHistory) return;
    const auto steps = m_editHistory->currentSteps();
    if (index < 0 || index >= steps.size() || !confirmDropRasterSteps(steps, index)) return;
    auto next = withoutRasterAfter(steps, index);
    next[index].enabled = !next[index].enabled;
    commitEditSteps(next);
}

void MainWindow::deleteEditStep(int index) {
    if (!m_editHistory) return;
    const auto steps = m_editHistory->currentSteps();
    if (index < 0 || index >= steps.size() || !confirmDropRasterSteps(steps, index)) return;
    auto next = withoutRasterAfter(steps, index);
    next.removeAt(index);
    commitEditSteps(next);
}

void MainWindow::commitEditSteps(const QVector<janus::core::EditStep>& steps) {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen() || !m_editHistory) return;
    const auto start = m_editHistory->cachedStart(steps, editorOriginalImage());
    if (start.input.isNull()) return;
    if (m_editRestoreCancel) m_editRestoreCancel->store(true);
    m_editRestoreCancel = std::make_shared<std::atomic_bool>(false);
    const auto cancel = m_editRestoreCancel;
    const auto context = m_editHistory->renderContext();
    const auto version = m_editorSession->version();
    QApplication::setOverrideCursor(Qt::BusyCursor);
    auto* watcher = new QFutureWatcher<EditRenderResult>(this);
    connect(watcher, &QFutureWatcher<EditRenderResult>::finished, this, [this, watcher, cancel, steps, version] {
        watcher->deleteLater();
        QApplication::restoreOverrideCursor();
        const EditRenderResult rendered = watcher->result();
        const QImage result = rendered.image;
        auto* currentDoc = m_ctx ? m_ctx->document() : nullptr;
        if (cancel->load() || result.isNull() || !currentDoc || !currentDoc->isOpen()
            || m_editorSourceChanging || m_editPromptActive || m_saveInProgress
            || !m_editorSession->tryApply(result, version, currentDoc->stateRevision()))
            return;
        const QScopedValueRollback presenting(m_editorSourceChanging, true);
        m_editHistory->recordState(currentEditorStateId(), steps);
        m_editHistory->storeOutputs(steps, rendered.from, rendered.outputs);
        invalidateApngCandidate();
        m_view->setImage(result);
        refreshUndoActions();
        updateStatus();
    });
    // 从缓存里能命中的最长前缀接着算(改第 k 步只重算 k 之后;像素步骤直接换成它存下的结果)。
    watcher->setFuture(QtConcurrent::run([context, steps, start, cancel] {
        EditRenderResult r;
        r.from = start.from;
        r.image = start.from >= steps.size()
            ? start.input
            : context.run(steps, start.from, start.input, cancel.get(), nullptr, &r.outputs);
        return r;
    }));
}

void MainWindow::noteSavedTo(const QString& path) {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!m_editHistory || !doc) return;
    const QFileInfo target(path), source(doc->currentPath());
    if (target.canonicalFilePath().isEmpty()
        || target.canonicalFilePath().compare(source.canonicalFilePath(), Qt::CaseInsensitive) != 0)
        return;
    m_editHistory->resetAfterOverwrite(currentEditorStateId());   // 新内容就是新的原图
}

void MainWindow::refreshUndoActions() {
    setWindowModified(m_editorSession->isModified());
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const bool ready = doc && m_editorSession->recoverableSnapshot(doc->stateRevision()).isValid();
    if (m_undoAct) m_undoAct->setEnabled(ready && m_editorSession->canUndo());
    if (m_redoAct) m_redoAct->setEnabled(ready && m_editorSession->canRedo());
    refreshBeforeAfterAction();   // 片F5:对比可用性随编辑历史/文档态同步联动
    refreshRawDevelopAction();
    refreshQuickEditActions();
    refreshDailyActions();
    updatePixelResidency();
    if (m_tabModel) {
        const bool unpersistedDirty = m_editorSession && m_editorSession->isModified()
            && !(m_editHistory && m_editHistory->persisting());
        auto& active = m_tabModel->activeTab();
        if (active.dirty != unpersistedDirty) {
            active.dirty = unpersistedDirty;
            syncTabBarUi();
        }
    }
}

void MainWindow::configurePixelResidency(qint64 minimumSourceBytes, int idleDelayMs) {
    delete std::exchange(m_pixelResidency, nullptr);
    if (!m_editorSession || !m_view || !m_ctx || !m_ctx->document()) return;
    PixelResidencyController::Options options;
    options.minimumSourceBytes = minimumSourceBytes;
    options.idleDelayMs = idleDelayMs;
    m_pixelResidency = new PixelResidencyController(m_editorSession.get(), m_ctx->document(),
        m_view, [this] { return pixelResidencyEligible(); }, options, this);
    connect(m_pixelResidency, &PixelResidencyController::storageChanged, this, [this] {
        // Storage changes do not create an edit, reopen a document or refill
        // the released owners. Readiness and metadata remain query-only.
        refreshUndoActions();
        updateStatus();
        updateHud();
    });
    const auto recheck = [this] { updatePixelResidency(); };
    connect(m_view, &ImageView::compareChanged, m_pixelResidency, recheck);
    connect(m_view, &ImageView::cropSelected, m_pixelResidency, recheck);
    connect(m_view, &ImageView::cropCanceled, m_pixelResidency, recheck);
    new PixelResidencyWindowObserver([this](bool openingModal) {
        if (openingModal) m_pixelResidency->cancel();
        updatePixelResidency();
    }, m_pixelResidency);
    updatePixelResidency();
}

bool MainWindow::pixelResidencyEligible() const {
    return isVisible() && !isMinimized() && !m_quitting && !m_editorSourceChanging
        && !m_editPromptActive && !m_saveInProgress && !QApplication::activeModalWidget()
        && m_view && !m_view->compareEnabled() && !m_view->cropSelectionActive();
}

void MainWindow::updatePixelResidency() {
    if (!m_pixelResidency) return;
    const auto update = [this] {
        bool enabled = false;
#ifdef Q_OS_WIN
        enabled = m_ctx && m_ctx->config()
            && m_ctx->config()->get(QStringLiteral("perf/gpuCanvas"), false).toBool()
            && m_view && m_view->rhiCanvasEnabled();
#endif
        m_pixelResidency->setEnabled(enabled);
    };
    update();
    // Many callers still hold a source/save/prompt scope guard. Recheck once
    // after it unwinds, including zero-delay test options and canceled dialogs.
    if (m_pixelResidencyRetryQueued) return;
    m_pixelResidencyRetryQueued = true;
    QTimer::singleShot(0, this, [this, update] {
        m_pixelResidencyRetryQueued = false;
        if (m_pixelResidency) update();
    });
}

// 片F5(P24):前后对比开关。开=取撤销栈基态(打开时原图)喂入看图画布并启用叠加;
// 关=停用。可用性由 refreshBeforeAfterAction 把关(此槽仅在动作可用时才可能触发,
// 但仍守卫基态非空,避免竞态下喂空图)。
void MainWindow::onBeforeAfterToggled(bool on) {
    if (!m_view) return;
    if (on) {
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        if (m_editorSourceChanging || !doc || !doc->isOpen()) {
            const QSignalBlocker block(m_beforeAfterAct);
            if (m_beforeAfterAct) m_beforeAfterAct->setChecked(m_view->compareEnabled());
            return;
        }
        const auto snapshot = m_editorSession->originalSnapshot(doc->stateRevision());
        const QPointer<MainWindow> self(this);
        const bool previous = std::exchange(m_editorSourceChanging, true);
        if (m_pixelResidency) m_pixelResidency->cancel();
        const auto presenting = qScopeGuard([self, previous] {
            if (self) {
                self->m_editorSourceChanging = previous;
                self->updatePixelResidency();
            }
        });
        const auto restored = snapshot.image.isNull()
            ? restorePixelLease(this, currentFileName(), [snapshot](const std::atomic_bool* cancel) { return snapshot.materialize(cancel); })
            : std::optional<core::ExactImageBacking::ImageResult>(snapshot.materialize());
        if (!self) return;
        auto* currentDoc = m_ctx ? m_ctx->document() : nullptr;
        const bool current = currentDoc == doc && currentDoc && currentDoc->isOpen()
            && m_beforeAfterAct && m_beforeAfterAct->isChecked()
            && m_editorSession->isCurrent(snapshot.version, currentDoc->stateRevision())
            && m_editorSession->originalSnapshot(currentDoc->stateRevision()).stateId == snapshot.stateId;
        const QImage before = current && restored && restored->succeeded() ? restored->image : QImage{};
        if (before.isNull()) {
            QSignalBlocker block(m_beforeAfterAct);
            if (m_beforeAfterAct) m_beforeAfterAct->setChecked(false);
            m_view->setCompareEnabled(false);
            m_view->setCompareBefore({});
            return;
        }
        m_view->setCompareBefore(before);
        m_view->setCompareEnabled(true);
    } else {
        m_view->setCompareEnabled(false);
        m_view->setCompareBefore({});
    }
}

// 可用 = 有可撤销的编辑历史(游标>0 ⟺ 当前帧≠基态) 且 开图原帧仍在栈底(未被预算逐出,
// 否则拿不到真原图) 且 文档打开。不可用且当前处于对比态时静默退出(撤到底/换图/关文档/
// 原图逐出),并释放看图画布持有的原图缓存。
void MainWindow::refreshBeforeAfterAction() {
    if (!m_beforeAfterAct) return;
    const bool avail = m_editorSession->canUndo()
                       && m_editorSession->originalAvailable()
                       && m_ctx && m_ctx->document() && m_ctx->document()->isOpen();
    m_beforeAfterAct->setEnabled(avail);
    if (!avail && (m_beforeAfterAct->isChecked() ||
                   (m_view && m_view->compareEnabled()))) {
        QSignalBlocker block(m_beforeAfterAct);
        m_beforeAfterAct->setChecked(false);
        if (m_view) {
            m_view->setCompareEnabled(false);
            m_view->setCompareBefore(QImage());   // 释放旧图,避免跨图残留
        }
    }
}

void MainWindow::onActionFullScreen() {
    if (isFullScreen()) {
        const QRect normalBeforeFullscreen = m_lastNormalWindowGeometry;
        if (std::exchange(m_maximizedBeforeFs, false)) {
            showMaximized();   // 进全屏前是最大化的,原样回到最大化
        } else {
            showNormal();
            if (!normalBeforeFullscreen.isEmpty())
                setGeometry(fitPersistedWindowGeometry({normalBeforeFullscreen, false},
                    minimumSizeHint().expandedTo(minimumSize()), availableScreenGeometries())
                    .normalGeometry);
        }
        menuBar()->show();
        if (m_dailyToolbar) m_dailyToolbar->show();
        syncTabBarUi();
        statusBar()->show();
        // 还原进入前的坞(全屏中 Ctrl+T 的临时切换不持久:退出=恢复进入前布局)。
        if (m_thumbDock && m_dockBeforeFs) m_thumbDock->show();
        if (m_fsBar) m_fsBar->leaveFullScreen();
        // 进全屏前开着的查找栏原样回来(过滤一直生效,全屏里只是让位)。
        if (m_findBar && std::exchange(m_findBeforeFs, false) && !m_findBar->isVisible()) {
            placeFindBar();
            m_findBar->show();
        }
        updateHud();
        refreshFloatToolbar();   // 退出全屏:按条件恢复窗口悬浮工具栏
        refreshCompareBar();     // 片F6b:退出全屏,对比激活则恢复控制条
        refreshPlaybackBar();    // F18 联审:退出全屏恢复 playbar
    } else {
        menuBar()->hide();
        if (m_dailyToolbar) m_dailyToolbar->hide();
        if (m_tabToolbar) m_tabToolbar->hide();
        statusBar()->hide();
        // 设计稿 .app.fs:chrome(菜单/状态/缩略图坞)全部让位沉浸。
        m_dockBeforeFs = m_thumbDock && m_thumbDock->isVisible();
        if (m_thumbDock) m_thumbDock->hide();
        // F18 联审:playbar 与 fs-bar 同占底部,全屏期互斥让位(键位仍可控)。
        if (m_playbackBar) m_playbackBar->syncFrom(nullptr);
        // 查找栏浮在画布顶上,全屏时让位(过滤保留,页码按过滤后的列表数);
        // 全屏里再按 Ctrl+F 照样能打开。退出时回到进全屏前的最大化 / 普通窗口。
        m_maximizedBeforeFs = isMaximized();
        m_findBeforeFs = m_findBar && m_findBar->isVisible();
        if (m_findBeforeFs) {
            m_findBar->hide();
            if (m_view) m_view->setFocus();
        }
        showFullScreen();
        refreshFloatToolbar();   // 进入全屏:窗口悬浮工具栏让位 fs-bar(互斥)
        refreshCompareBar();     // 片F6b:进入全屏,对比控制条让位 fs-bar(互斥)
        updateHud();
        if (m_fsBar) {
            updateStatus();      // 同步页码后再亮相
            // 设计稿 B2-08:控制条淡入,3 秒无操作收起,鼠标移到底部唤回。
            m_fsBar->enterFullScreen();
        }
    }
}

void MainWindow::onActionAbout() {
    // B1-04 关于页:品牌页对话框。版本行取 applicationVersion(与更新检查同源),
    // 内核行取运行时 Qt 版本;许可文件在发行包根目录(开发构建没有则置灰)。
    AboutInfo info;
    info.version = QCoreApplication::applicationVersion();
    QString arch = QSysInfo::buildCpuArchitecture();
    if (arch == QLatin1String("x86_64")) arch = QStringLiteral("x64");
#ifdef Q_OS_WIN
    info.platform = QStringLiteral("Windows ") + arch;
#else
    info.platform = arch;
#endif
    info.qtVersion = QString::fromLatin1(qVersion());
    if (m_pluginManager) {
        const auto entries = m_pluginManager->entries();
        info.pluginsScanned = int(entries.size());
        info.pluginsEnabled = int(std::count_if(entries.cbegin(), entries.cend(),
            [](const janus::plugin::PluginEntry& e) { return e.enabled; }));
    }
    info.licenseDir = QCoreApplication::applicationDirPath();
    auto* dialog = new AboutDialog(info, chromeThemeMode(), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &AboutDialog::checkUpdatesRequested, this, [this, dialog] {
        dialog->close();
        onManualUpdateCheck();   // B11-04:在线更新面板(检查中 → 最新 / 发现新版本 / 失败)
    });
    dialog->open();
}

void MainWindow::onDiagnostics() {
    int scanned = -1;
    int enabled = 0;
    if (m_pluginManager) {
        const auto entries = m_pluginManager->entries();
        scanned = int(entries.size());
        enabled = int(std::count_if(entries.cbegin(), entries.cend(),
            [](const janus::plugin::PluginEntry& e) { return e.enabled; }));
    }
    // 修复走设置页「文件关联」同一条注册函数:保留原来关联的扩展名,只换程序路径。
    auto reregister = [](const QStringList& exts, const QString& exePath) {
        return SettingsDialog::registerFileAssociations(exts, fileassoc::allFormats(), exePath);
    };
    auto* dialog = new DiagnosticsDialog(collectDiagnosticsInfo(scanned, enabled), reregister,
                                         chromeThemeMode(), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

void MainWindow::onPluginManager() { openInfoManager(2); }

void MainWindow::onPluginHub() {
    if (m_pluginHub) { m_pluginHub->raise(); m_pluginHub->activateWindow(); return; }
    m_pluginHub = new PluginHubWindow(m_pluginManager, this, m_ctx ? m_ctx->config() : nullptr);
    m_pluginHub->setAttribute(Qt::WA_DeleteOnClose);
    connect(m_pluginHub, &PluginHubWindow::restartRequested, this, &MainWindow::requestRestart,
            Qt::QueuedConnection);
    connect(m_pluginHub, &QObject::destroyed, this, [this] { m_pluginHub = nullptr; });
    m_pluginHub->show();
}

void MainWindow::applyMemoryBudgetFromConfig() {
    if (!m_ctx || !m_ctx->config() || !m_ctx->document()) return;
    const int mb = m_ctx->config()->get(QStringLiteral("memory/cacheBudgetMB"), 256).toInt();
    const int mp = m_ctx->config()->get(QStringLiteral("memory/maxFrameMP"), 32).toInt();
    // 16d:单帧上限按最深工作位深换算(RGBA64 8B/px)——原 4B/px 会让
    // 32MP 的 16-bit 帧(约 256MB)超限不缓存,预读/切图劣化(设计阻断项 3);
    // 8-bit 帧等效上限放宽一倍,总预算 maxBytes 仍封顶,无害。
    m_ctx->document()->setCacheBudget(
        qint64(mb) * 1048576, qint64(mp) * janus::core::kFrameBudgetBytesPerMegapixel);
    // A6:解码线程数(当前图+预读并发)。启动读定,设置改键后重启生效。
    m_ctx->document()->setDecodeThreads(
        qBound(1, m_ctx->config()->get(QStringLiteral("perf/decodeThreads"), 2).toInt(), 8));
}

void MainWindow::applyOverlayFromConfig() {
    if (!m_view || !m_overlayAct) return;
    bool enabled = true;
    if (m_ctx && m_ctx->config())
        enabled = m_ctx->config()->get(QStringLiteral("ui/overlayEnabled"), true).toBool();
    QSignalBlocker block(m_overlayAct);
    m_overlayAct->setChecked(enabled);
    m_view->setOverlayEnabled(enabled);
}

void MainWindow::onHudToggled(bool on) {
    if (m_ctx && m_ctx->config())
        m_ctx->config()->set(QString::fromLatin1(kHudEnabledKey), on);
    if (!on) { if (m_hudLabel) m_hudLabel->hide(); return; }
    updateHud();
}

void MainWindow::onPickerToggled(bool on) {
    if (m_view) m_view->setColorPickerMode(on);
    if (!on) {
        if (m_pickReadout) m_pickReadout->hide();       // 退出取色收浮层
        if (m_statusBar) m_statusBar->clearReadout();   // 退出取色清右侧读出
        updateStatus();   // 退出取色模式时恢复正常状态栏
    }
}

void MainWindow::onMagnifierToggled(bool on) {
    if (m_view) m_view->setMagnifierEnabled(on);   // 片G1(F04):画中画放大面板开关
    // F04 片3:P/G 裸键随面板启停;左上让位随启停重算。
    if (m_magnifierPinAct) m_magnifierPinAct->setEnabled(on);
    if (m_magnifierGridAct) m_magnifierGridAct->setEnabled(on);
    updateHud();
}

namespace {
// EXIF 时间「2026:10:12 07:35:18」→「2026-10-12 07:35」(withTime=false 只要日期);
// 认不出的格式原样返回。
QString exifDate(const QString& raw, bool withTime) {
    const QDateTime t = QDateTime::fromString(raw.trimmed(), QStringLiteral("yyyy:MM:dd HH:mm:ss"));
    if (!t.isValid()) return raw;
    return t.toString(withTime ? QStringLiteral("yyyy-MM-dd HH:mm") : QStringLiteral("yyyy-MM-dd"));
}

QString byteSize(qint64 bytes) {
    if (bytes < 0) return {};
    if (bytes < 1024 * 1024) return QStringLiteral("%1 KB").arg(std::max<qint64>(1, bytes / 1024));
    if (bytes < 1024LL * 1024 * 1024)
        return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
    return QStringLiteral("%1 GB").arg(bytes / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
}
}  // namespace

QString MainWindow::exifSummary() const {
    if (!m_currentMeta.hasExif) return {};
    QStringList parts;
    if (!m_currentMeta.cameraModel.isEmpty())
        parts << m_currentMeta.cameraModel;
    else if (!m_currentMeta.cameraMake.isEmpty())
        parts << m_currentMeta.cameraMake;
    if (!m_currentMeta.dateTimeOriginal.isEmpty())
        parts << exifDate(m_currentMeta.dateTimeOriginal, false);
    return parts.join(QStringLiteral(" · "));
}

void MainWindow::updateHud() {
    // 画布顶部居中的页码胶囊 / 提示条:查找栏开着时让到它下面。
    const int findInset = (m_findBar && m_findBar->isVisible() && m_view)
        ? std::max(0, m_view->viewport()->mapFrom(this, m_findBar->geometry().bottomLeft()).y())
        : 0;
    if (m_pagePill) m_pagePill->setTopInset(findInset);
    if (m_sourceBanner) m_sourceBanner->setTopInset(findInset);
    refreshProFormatBar();
    if (!m_hudLabel || !m_hudAct || !m_hudAct->isChecked()) return;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen() || doc->currentImage().isNull()) {
        m_hudLabel->hide();
        return;
    }
    // F04 片3:画中画面板停靠左上时让位(设计防冲突规则;离开即恢复)。
    if (m_view && m_view->magnifierOccupiesTopLeft()) {
        m_hudLabel->hide();
        return;
    }
    // B3-01:标题行文件名(等宽加粗),键列 40px 弱色,值等宽;同类信息并成一行
    // (尺寸 · 文件大小、格式 · 帧率、帧数 · 时长 · 循环)。设计稿底部的「视图 ▸ 信息浮层
    // Ctrl+H」说明不放(规则 6)。
    const QString path = doc->currentPath();
    if (path != m_hudSizePath) {   // 文件大小按路径缓存,刷新缩放时不反复 stat
        m_hudSizePath = path;
        m_hudSizeBytes = QFileInfo(path).size();
    }
    QString rows;
    const auto addRow = [&rows](const QString& k, const QString& v) {
        rows += QStringLiteral(
            "<tr><td width='40' style='color:#A9ACB5;padding:2px 10px 2px 0'>%1</td>"
            "<td style='padding:2px 0'>%2</td></tr>").arg(k, v.toHtmlEscaped());
    };
    const QSize px = documentPixelSize(doc);
    const int pages = doc->pageCount();
    QString size = QStringLiteral("%1 × %2").arg(px.width()).arg(px.height());
    if (pages > 1) size += QStringLiteral(" · ") + qtTrId("第 %1 页").arg(doc->currentPage() + 1);
    else if (m_hudSizeBytes > 0) size += QStringLiteral(" · ") + byteSize(m_hudSizeBytes);
    addRow(qtTrId("尺寸"), size);
    const QString ext = QFileInfo(path).suffix().toUpper();
    AnimPlaybackController* anim = m_view ? m_view->animPlayback() : nullptr;
    if (anim) {
        // 动图:格式 · 帧率 / 帧数 · 时长 · 循环(数据全取统一控制器,静态图零开销)。
        const QString fmt = ext == QLatin1String("GIF") ? QStringLiteral("GIF")
                          : ext == QLatin1String("WEBP") ? QStringLiteral("WebP")
                                                         : QStringLiteral("APNG");
        const int delay = anim->currentDelayMs();
        addRow(qtTrId("格式"), delay > 0
            ? QStringLiteral("%1 · %2 fps").arg(fmt).arg(qBound(1, qRound(1000.0 / delay), 999))
            : fmt);
        QStringList frame;
        const int frames = anim->frameCount();
        frame << (frames > 0 ? qtTrId("%1 帧").arg(frames) : qtTrId("未知"));
        const int dur = anim->totalDurationMs();
        if (dur > 0) frame << QStringLiteral("%1 s").arg(dur / 1000.0, 0, 'f', 1);
        frame << (anim->loopEnabled() ? qtTrId("无限循环") : qtTrId("单次"));
        addRow(qtTrId("帧"), frame.join(QStringLiteral(" · ")));
    } else if (pages > 1) {
        addRow(qtTrId("格式"), qtTrId("多页 %1 · 共 %2 页").arg(ext).arg(pages));
    }
    if (!m_currentMeta.cameraModel.isEmpty())
        addRow(qtTrId("相机"), m_currentMeta.cameraModel);
    else if (!m_currentMeta.cameraMake.isEmpty())
        addRow(qtTrId("相机"), m_currentMeta.cameraMake);
    // 曝光「快门 · 光圈 · ISO · 焦距」(无 EXIF 时整行省略)。
    QStringList expo;
    if (!m_currentMeta.exposureTime.isEmpty())
        expo << QString(m_currentMeta.exposureTime).replace(QStringLiteral(" sec."), QStringLiteral(" s"));
    if (!m_currentMeta.fNumber.isEmpty()) expo << m_currentMeta.fNumber;
    if (!m_currentMeta.isoSpeed.isEmpty()) expo << QStringLiteral("ISO ") + m_currentMeta.isoSpeed;
    if (!m_currentMeta.focalLength.isEmpty()) expo << m_currentMeta.focalLength;
    if (!expo.isEmpty()) addRow(qtTrId("曝光"), expo.join(QStringLiteral(" · ")));
    if (!m_currentMeta.dateTimeOriginal.isEmpty()) {
        QString shot = exifDate(m_currentMeta.dateTimeOriginal, true);
        if (!m_currentMeta.gpsLatitude.isEmpty() && !m_currentMeta.gpsLongitude.isEmpty())
            shot += QStringLiteral(" · ") + qtTrId("含位置");
        addRow(qtTrId("拍摄"), shot);
    }
    addRow(qtTrId("缩放"), QStringLiteral("%1%").arg(qRound(m_zoom * 100)));
    const QString newText = QStringLiteral(
        "<div style=\"font-family:'JetBrains Mono','Cascadia Mono','Consolas','Microsoft YaHei UI';\">"
        "<div style='font-size:12px;font-weight:600;padding-bottom:6px'>%1</div>"
        "<table cellspacing='0' cellpadding='0' style='font-size:11px'>%2</table></div>")
        .arg(QFileInfo(path).fileName().toHtmlEscaped(), rows);
    // 查找栏浮在画布顶上:开着时读数让到它下面。
    int top = 16;
    if (m_findBar && m_findBar->isVisible())
        top = std::max(top, m_view->viewport()->mapFrom(
                                this, m_findBar->geometry().bottomLeft()).y() + 10);
    m_hudLabel->move(16, top);
    if (m_hudLabel->text() == newText && m_hudLabel->isVisible()) return;   // 避免重复刷新
    m_hudLabel->setText(newText);
    m_hudLabel->adjustSize();
    m_hudLabel->raise();
    m_hudLabel->show();
}

void MainWindow::restoreWindowSession() {
    auto* cfg = (m_ctx ? m_ctx->config() : nullptr);
    if (!cfg) return;

    // Validate first: applying a legacy fullscreen blob just to inspect its
    // state would create native state-change events before the normal restore.
    const auto document = QJsonDocument::fromJson(
        cfg->get(QString::fromLatin1(kWindowGeometryPolicyKey)).toByteArray());
    auto persisted = parseWindowGeometry(document.object());
    if (!persisted) {
        const QByteArray geometryBytes =
            cfg->get(QString::fromLatin1(kWindowGeometryKey)).toByteArray();
        if (!geometryBytes.isEmpty() && restoreGeometry(geometryBytes)) {
            const QRect normal = normalGeometry().isEmpty() ? geometry() : normalGeometry();
            persisted = PersistedWindowGeometry{normal, isMaximized(), isFullScreen()};
        }
    }
    if (persisted) {
        const auto fitted = fitPersistedWindowGeometry(*persisted,
            minimumSizeHint().expandedTo(minimumSize()), availableScreenGeometries());
        m_pendingWindowGeometry = fitted.normalGeometry;
        m_pendingWindowState = fitted.maximized ? Qt::WindowMaximized : Qt::WindowNoState;
        if (fitted.fullscreen) m_pendingWindowState |= Qt::WindowFullScreen;
        // Apply state after the first Show, when Qt has a native normal rect.
        // Setting maximized before Show loses that rect on some platforms.
        setWindowState(Qt::WindowNoState);
        setGeometry(fitted.normalGeometry);
    }

    // 复核修正(中4):恢复期间阻断坞位置回写,恢复后按 config 重施——
    // windowState 只在正常关闭时保存,异常退出后是陈旧快照;若任其回写,
    // 用户在设置页刚改的 ui/thumbStripArea 会被旧 state 覆盖回去。
    m_restoringLayout = true;
    const QByteArray state = cfg->get(QString::fromLatin1(kWindowStateKey)).toByteArray();
    if (!state.isEmpty()) restoreState(state, kWindowStateVersion);
    m_restoringLayout = false;
    if (m_thumbDock) {
        const bool top =
            cfg->get(QStringLiteral("ui/thumbStripArea"),
                     QStringLiteral("bottom")).toString() == QLatin1String("top");
        const Qt::DockWidgetArea want =
            top ? Qt::TopDockWidgetArea : Qt::BottomDockWidgetArea;
        if (dockWidgetArea(m_thumbDock) != want)
            addDockWidget(want, m_thumbDock);   // 重施仅在背离时,避免无谓重排
        // 确认轮修正(中):可见性同为 config 真源(ui/thumbStripVisible)——
        // 陈旧 windowState 同样会盖掉它;回写侧本有 isVisible() 闸不污染
        // config,此处补「视觉跟 config」的另一半。无条件 setVisible:构造期
        // 主窗未 show,isVisible() 恒 false,不可用作差异判断(幂等无副作用)。
        m_thumbDock->setVisible(
            cfg->get(QStringLiteral("ui/thumbStripVisible"), true).toBool());
    }
    syncTabBarUi();
}

void MainWindow::showEvent(QShowEvent* e) {
    QMainWindow::showEvent(e);
    if (QWindow* wh = windowHandle(); wh && m_watchedWindow != wh) {
        m_watchedWindow = wh;
        connect(wh, &QWindow::screenChanged, this,
                [this](QScreen*) { refreshDisplayColorProfile(); });
    }
    refreshDisplayColorProfile();
    updatePixelResidency();
    if (m_pendingWindowGeometry.isEmpty()) {
        if (!(windowState() & (Qt::WindowMinimized | Qt::WindowMaximized | Qt::WindowFullScreen)))
            m_lastNormalWindowGeometry = geometry();
        return;
    }
    // A tray-only startup may wait hours before Show; screens can change meanwhile.
    const QRect normal = fitPersistedWindowGeometry(
        {std::exchange(m_pendingWindowGeometry, QRect()), false},
        minimumSizeHint().expandedTo(minimumSize()), availableScreenGeometries())
        .normalGeometry;
    // Explicit launch intent (e.g. --fullscreen) wins over a saved normal state.
    const Qt::WindowStates state = m_pendingWindowState
        | (windowState() & (Qt::WindowFullScreen | Qt::WindowMaximized));
    setWindowState(Qt::WindowNoState);
    setGeometry(normal);
    m_lastNormalWindowGeometry = normal;
    if (state.testFlag(Qt::WindowMaximized))
        setWindowState(Qt::WindowMaximized);
    if (state.testFlag(Qt::WindowFullScreen))
        onActionFullScreen(); // Restore the fullscreen chrome as well as its flag.
}

bool MainWindow::restoreLastDocument() {
    auto* cfg = (m_ctx ? m_ctx->config() : nullptr);
    if (!cfg) return false;

    // 片H1 顺修:命令行带图冷启动(main.cpp 同步 openImage 在先,本函数经
    // singleShot(0) 在后)必须让位——否则上次会话盖掉用户双击的文件。
    // 返回 true:文档已在,不落欢迎屏。
    if (m_ctx->document() && m_ctx->document()->isOpen()) return true;

    // F45: restore multi-tab session when >= 2 valid files were persisted.
    // Background tabs stay lazy (zero eager decode on startup); only the active tab decodes.
    if (m_tabModel) {
        const QByteArray tabsBytes = cfg->get(QString::fromLatin1(kOpenTabsKey)).toByteArray();
        if (!tabsBytes.isEmpty()) {
            const QJsonDocument tabsDoc = QJsonDocument::fromJson(tabsBytes);
            if (tabsDoc.isObject()) {
                const PersistedTabSession parsed = ViewerTabModel::fromSessionJson(tabsDoc.object());
                QList<PersistedTabEntry> existing;
                int mappedActive = 0;
                bool activeFound = false;
                for (int i = 0; i < parsed.tabs.size(); ++i) {
                    const auto& entry = parsed.tabs.at(i);
                    if (!QFileInfo(entry.path).isFile()) continue;
                    if (i == parsed.activeIndex) {
                        mappedActive = existing.size();
                        activeFound = true;
                    }
                    existing.append(entry);
                }
                if (existing.size() >= 2) {
                    m_tabModel = std::make_unique<ViewerTabModel>();
                    for (int i = 0; i < existing.size(); ++i) {
                        const auto& entry = existing.at(i);
                        ViewerTabState state;
                        state.path = entry.path;
                        state.activeFilePath = entry.path;
                        state.title = QFileInfo(entry.path).fileName();
                        state.page = entry.page;
                        if (entry.zoom > 0.0) {
                            state.hasViewState = true;
                            state.zoom = entry.zoom;
                            state.rotation = entry.rotation;
                            state.flipH = entry.flipH;
                            state.flipV = entry.flipV;
                        }
                        if (i == 0) {
                            state.id = m_tabModel->activeId();
                            m_tabModel->activeTab() = std::move(state);
                        } else {
                            m_tabModel->addTab(std::move(state), false);
                        }
                    }
                    m_tabModel->setActiveIndex(activeFound ? mappedActive : 0);
                    restoreActiveTabState();
                    return true;
                }
            }
        }
    }

    const QString path = cfg->get(QString::fromLatin1(kLastDocumentKey)).toString();
    if (path.isEmpty()) return false;

    if (!QFileInfo(path).isFile()) {
        cfg->remove(QString::fromLatin1(kLastDocumentKey));
        cfg->sync();
        // B3-11:上次的图片找不到了——说清楚并给去向,而不是默默回到欢迎页。
        if (!m_stateView) return false;
        m_stateView->showMissing(path);
        setStatusInfo(qtTrId("上次打开的文件不存在 — 已保留在最近列表，可手动移除"));
        return true;
    }
    // 暂存视图状态，待该文档在 kDocumentOpened 中实际加载后施加一次（fitInView
    // 会先覆盖缩放，所以恢复必须发生在 setImage 之后）。
    const qreal savedZoom = cfg->get(QString::fromLatin1(kLastZoomKey), 0.0).toReal();
    if (savedZoom > 0.0) {
        m_pendingRestorePath = path;
        m_pendingZoom        = savedZoom;
        m_pendingRotation    = cfg->get(QString::fromLatin1(kLastRotationKey), 0).toInt();
        m_pendingFlipH       = cfg->get(QString::fromLatin1(kLastFlipHKey), false).toBool();
        m_pendingFlipV       = cfg->get(QString::fromLatin1(kLastFlipVKey), false).toBool();
    }
    openPath(path);
    return true;
}

void MainWindow::saveWindowSession() {
    auto* cfg = (m_ctx ? m_ctx->config() : nullptr);
    if (!cfg) return;

    // Do not replace an unshown tray startup's saved max/fullscreen session
    // with the temporary normal state used while restoration is pending.
    if (m_pendingWindowGeometry.isEmpty()) {
        const bool maximized = isMaximized();
        // Custom Windows non-client frames can distort Qt's normalGeometry()
        // while maximized. Keep the last actual normal move/resize snapshot.
        QRect normal = (windowState() & (Qt::WindowMinimized | Qt::WindowMaximized | Qt::WindowFullScreen))
            ? m_lastNormalWindowGeometry : geometry();
        if (normal.isEmpty()) normal = normalGeometry();
        if (normal.isEmpty()) normal = geometry();
        cfg->set(QString::fromLatin1(kWindowGeometryKey), saveGeometry());
        cfg->set(QString::fromLatin1(kWindowGeometryPolicyKey),
                 QJsonDocument(windowGeometryToJson(normal, maximized, isFullScreen()))
                     .toJson(QJsonDocument::Compact));
        cfg->set(QString::fromLatin1(kWindowStateKey), saveState(kWindowStateVersion));
    }
    captureActiveTabState(/*stashEditor=*/false);
    saveCurrentViewState();
    if (m_tabModel && m_tabModel->count() > 1) {
        const QJsonObject tabsObj = m_tabModel->toSessionJson();
        if (tabsObj.value(QStringLiteral("tabs")).toArray().size() >= 2) {
            cfg->set(QString::fromLatin1(kOpenTabsKey),
                     QJsonDocument(tabsObj).toJson(QJsonDocument::Compact));
        } else {
            cfg->remove(QString::fromLatin1(kOpenTabsKey));
        }
    } else {
        cfg->remove(QString::fromLatin1(kOpenTabsKey));
    }
    cfg->sync();
}

void MainWindow::saveCurrentViewState() {
    auto* cfg = (m_ctx ? m_ctx->config() : nullptr);
    auto* doc = (m_ctx ? m_ctx->document() : nullptr);
    if (!cfg || !m_view || !doc || !doc->isOpen()) return;   // 无图时不覆盖既有记录
    // isOpen() 只表示 open() 已受理，不代表解码成功。加载中/解码失败时关窗会把
    // 目标 path 配上空视图或上一张图残留的 zoom 写进存档，恢复时就会错位。
    // 仅当确有已解码图像、且视图确有像素尺寸时才保存这份快照。
    if (doc->currentImage().isNull() || m_view->imageSize().isEmpty()) return;
    // 路径与视图状态作为一个快照原子写入：任何持久化的 lastDocument 一定配套
    // 同一文档的 zoom/rotation/flip，杜绝"A 的缩放配 B 的路径"错位。
    // F21:archive 模式 currentPath 是临时页——记**压缩包路径**,重启恢复重开压缩包
    // 首页(否则记临时路径,下次启动即失效,片3复审高2)。
    const bool inArchive =
        m_ctx && m_ctx->navigator() && m_ctx->navigator()->isArchiveContext();
    cfg->set(QString::fromLatin1(kLastDocumentKey),
             inArchive ? m_lastOpenPath : doc->currentPath());
    cfg->set(QString::fromLatin1(kLastZoomKey), m_view->zoom());
    cfg->set(QString::fromLatin1(kLastRotationKey), m_view->rotation());
    cfg->set(QString::fromLatin1(kLastFlipHKey), m_view->flippedH());
    cfg->set(QString::fromLatin1(kLastFlipVKey), m_view->flippedV());
}

void MainWindow::onOverlayToggled(bool on) {
    if (m_view) m_view->setOverlayEnabled(on);
    if (m_ctx && m_ctx->config()) {
        m_ctx->config()->set(QStringLiteral("ui/overlayEnabled"), on);
        m_ctx->config()->sync();
    }
}

void MainWindow::onSettings() { openSettingsPage(QString()); }

void MainWindow::openSettingsPage(const QString& pageTitle) {
    if (!m_ctx) return;
    SettingsDialog dlg(m_ctx, this);
    dlg.setUpdateInstallCallbacks([this] { return beginUpdateInstall(); },
                                  [this](bool launched) { finishUpdateInstall(launched); });
    // 注入看图窗视图态初值
    const int size = thumbnailSize();
    const bool hud = m_hudAct ? m_hudAct->isChecked() : false;
    const bool strip = m_thumbDock ? m_thumbDock->isVisible() : true;
    dlg.setViewerState(size, hud, strip);
    // 片9:缩略图内存查询注入(用量条第二段;模型缺席=0)。
    dlg.setThumbnailUsageProvider([this]() -> qint64 {
        return m_thumbModel ? m_thumbModel->approxMemoryBytes() : 0;
    });
    // 视图态变更即时应用(各自既有路径已负责持久化)
    connect(&dlg, &SettingsDialog::thumbnailSizeChanged, this, [this](int px){ setThumbnailSize(px); });
    connect(&dlg, &SettingsDialog::hudDefaultChanged, this, [this](bool on){
        if (m_hudAct) m_hudAct->setChecked(on);   // 触发 onHudToggled → 应用 + 写 ui/hudEnabled
    });
    connect(&dlg, &SettingsDialog::thumbStripVisibleChanged, this, [this](bool v){
        if (m_thumbDock) m_thumbDock->setVisible(v);   // visibilityChanged → 写 ui/thumbStripVisible
    });
    // 片2:缩略图栏位置(对话框已写 config;重停靠触发 dockLocationChanged
    // 幂等回写同值)+ 透明棋盘格即时应用。
    connect(&dlg, &SettingsDialog::thumbStripAreaChanged, this,
            [this](Qt::DockWidgetArea area) {
        if (m_thumbDock) addDockWidget(area, m_thumbDock);
    });
    connect(&dlg, &SettingsDialog::checkerboardChanged, this, [this](bool on) {
        if (m_view) m_view->setCheckerboardEnabled(on);
    });
    connect(&dlg, &SettingsDialog::displayColorChanged, this, [this] {
        applyDisplayColorConfig();
    });
    // F14 片6:ui/tray/* 变更转发给 app 装配层(applyTrayConfig:qOLWC/
    // 图标显隐/热键注销重注)。
    connect(&dlg, &SettingsDialog::trayConfigChanged, this,
            &MainWindow::trayConfigChanged);
    // F35 片5:手势配置/映射变更即时应用(装配就在本窗,直接重读)。
    connect(&dlg, &SettingsDialog::gestureConfigChanged, this,
            &MainWindow::applyGestureConfig);
    // P25 扩容项即时应用(config 写入由对话框完成)。
    connect(&dlg, &SettingsDialog::fontScalePercentChanged, this,
            [this](int percent) { applyFontScale(percent); });
    if (!pageTitle.isEmpty()) dlg.showPage(pageTitle);   // F34 片4:定页直达
    connect(&dlg, &SettingsDialog::statusBarVisibleChanged, this,
            [this](bool on) { statusBar()->setVisible(on); });
    // F34 片3(复核修正 M1):toast 暂存,设置窗(模态)关闭后再显示——
    // 交接期间主窗被模态框/前台系统设置遮挡,立即计时的消息用户看不到。
    QString pendingToast;
    connect(&dlg, &SettingsDialog::statusToastRequested, this,
            [&pendingToast](const QString& msg) { pendingToast = msg; });
    // 「立即重启」:先合上设置窗(模态循环里不走退出流程),回到事件循环再重启。
    bool restartAfter = false;
    connect(&dlg, &SettingsDialog::restartRequested, this, [&restartAfter, &dlg] {
        restartAfter = true;
        dlg.accept();
    });
    connect(&dlg, &SettingsDialog::wheelNavigatesChanged, this, [this](bool nav) {
        if (m_view) m_view->setWheelNavigatesImages(nav);
    });
    connect(&dlg, &SettingsDialog::wrapAroundChanged, this,
            [this](bool wrap) { m_wrapAround = wrap; });
    connect(&dlg, &SettingsDialog::lockZoomChanged, this, [this](bool on) {
        if (m_view) m_view->setLockZoom(on);
    });
    connect(&dlg, &SettingsDialog::lockPanChanged, this, [this](bool on) {
        if (m_view) m_view->setLockPan(on);
    });
    connect(&dlg, &SettingsDialog::upscaleSmallChanged, this, [this](bool on) {
        if (m_view) m_view->setUpscaleSmallFit(on);
    });
    connect(&dlg, &SettingsDialog::perImageViewChanged, this, [this](bool on) {
        if (m_view) m_view->setViewMemoryEnabled(on);
    });
    // B10-02 使用模式:换模式走同一入口(工具栏重建);各模式布局回出厂由这里重读。
    connect(&dlg, &SettingsDialog::usageModeChangeRequested, this, [this](const QString& id) {
        if (const auto mode = usageModeFromConfigId(id)) setUsageMode(*mode);
        else setCustomUsageMode(id);
    });
    connect(&dlg, &SettingsDialog::modeLayoutsResetRequested, this, [this] {
        m_dailyToolbarLayout = DailyToolbarLayoutModel::defaults();
        if (m_customModeId.isEmpty()) rebuildQuickBar();
    });
    // B10-08:快捷键页「常用快捷键」读当前真实绑定(只读;改在管理器里)。
    {
        QList<QPair<QString, QString>> common;
        QList<QAction*> actions{m_paletteAct};
        for (const char* key : {"saveCopy", "open", "history", "fullscreen", "slideshow", "find"})
            actions << m_dailyActions.value(QLatin1String(key));
        for (auto it = m_commandActions.constBegin(); it != m_commandActions.constEnd(); ++it)
            if (it.key().startsWith(QLatin1String("com.janus.screenshot"))
                || it.key().startsWith(QLatin1String("com.janus.favorites")))
                actions << it.value();
        for (QAction* action : std::as_const(actions)) {
            if (!action || action->shortcut().isEmpty()) continue;
            const QPair<QString, QString> item{cleanCommandTitle(action->text()),
                                               action->shortcut().toString(QKeySequence::NativeText)};
            if (!common.contains(item)) common << item;
            if (common.size() >= 6) break;
        }
        dlg.setCommonShortcuts(common);
    }
    dlg.setPaletteSearchAvailable(true);
    dlg.setCommandHint([this](const QString& q) { return settingsCommandHint(q); });
    dlg.exec();
    if (restartAfter) {
        QTimer::singleShot(0, this, &MainWindow::requestRestart);
        return;
    }
    // 复核修正 M1:用户合上设置窗才开始计时,消息可见(状态栏隐藏时
    // showMessage 无害静默)。
    if (!pendingToast.isEmpty()) statusBar()->showMessage(pendingToast, 8000);
    // B10-10:设置里搜不到、转去「全部功能」接着搜。
    // 下一轮事件再开:模态窗关闭后的焦点归还会把刚弹出的面板当成失焦关掉。
    if (const QString query = dlg.paletteQuery(); !query.isEmpty())
        QTimer::singleShot(0, this, [this, query] { showCommandPalette(query); });
}

// F34 片4:首运行默认查看器引导。仅 app 入口在 show 后调用一次:
// 「不再提示」优先彻底静默(连探测标记都不写,用户清掉后引导可恢复)。
// 复核修正 M1:firstRunProbeDone 不在调度时消耗——2s 内关窗(定时器随
// 窗销毁取消)或状态栏不可见时机会保留,下次启动再试;标记只在探测
// 实际执行且提示渠道可见后落盘。调度防重走内存位,回调复查延迟期间
// 可能更新的 dismissed。
void MainWindow::scheduleAssocOnboardingHint() {
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    if (!cfg) return;
    // F14 片6(三审中2):TrayStart 驻留期不做首运行引导(探测+状态栏提示
    // 无人看见还烧一次 COM)——挂起,首次呼出补跑。
    if (m_startupIntent == StartupIntent::TrayStart && m_resident) {
        m_deferredLaunchChecks = true;
        return;
    }
    if (m_assocHintScheduled) return;   // 本窗已排过,防重复调度
    if (!fileassoc::shouldOfferOnboarding(
            cfg->get(QStringLiteral("ui/assoc/onboardDismissed"), false)
                .toBool(),
            cfg->get(QStringLiteral("ui/assoc/firstRunProbeDone"), false)
                .toBool()))
        return;
    m_assocHintScheduled = true;
    QTimer::singleShot(2000, this, [this]() {
        auto* c = m_ctx ? m_ctx->config() : nullptr;
        if (!c) return;
        // 延迟期间可能已在设置窗点了「不再提示」:复查,不消耗机会。
        if (c->get(QStringLiteral("ui/assoc/onboardDismissed"), false)
                .toBool())
            return;
        // 复查一次性标记(确认轮):并存窗口/多进程重叠排定时,先到的
        // 回调已消耗机会,后到者静默退出,防重复探测与重复提示。最坏
        // 竞态残余是一条重复的瞬态状态栏消息,不值得跨进程互斥。
        if (c->get(QStringLiteral("ui/assoc/firstRunProbeDone"), false)
                .toBool())
            return;
        // 提示渠道不可见(状态栏被关/窗未显示)→ 机会保留,下次再试。
        if (!statusBar()->isVisible()) return;
        const fileassoc::AssocSummary s = fileassoc::computeAssocSummary(
            QStringList{}, [](const QString& e) {
                return fileassoc::DefaultAppProbe().isDefaultFor(e);
            });
        // 探测确已执行且渠道可见:此刻才消耗一次性标记。
        c->set(QStringLiteral("ui/assoc/firstRunProbeDone"), true);
        if (s.commonNotDefault.isEmpty()) return;   // 已全接管:静默
        // 确认轮修正(低):「N 种常用图片格式」按格式族计数(与设置页横幅
        // 同 helper 同口径),JPEG 双扩展不再数成 2。
        statusBar()->showMessage(
            qtTrId("提示:%1 种常用图片格式尚未默认用 JanusPic 打开,"
                           "可在 帮助→设为默认看图器… 中设置")
                .arg(fileassoc::pendingFamilyCount(s.commonNotDefault)),
            8000);
    });
}

void MainWindow::buildPaletteCommands() {
    if (m_palette) m_palette->setCommands(paletteCommands());
}

QList<PaletteCommand> MainWindow::paletteCommands() {
    refreshQuickEditActions();
    // 插件命令 QAction*→id 反向表（内置动作不在表内，靠合成 id 兜底）。
    QHash<QAction*, QString> idByAction;
    for (auto it = m_commandActions.constBegin(); it != m_commandActions.constEnd(); ++it)
        idByAction.insert(it.value(), it.key());
    QSet<QMenu*> exMenus;
    if (m_recentMenu)       exMenus.insert(m_recentMenu);
    if (m_quickSaveDirMenu) exMenus.insert(m_quickSaveDirMenu);
    if (m_themeMenu)        exMenus.insert(m_themeMenu);
    QSet<QAction*> exActions;
    if (m_paletteAct) exActions.insert(m_paletteAct);
    auto commands = collectCommandsFromMenuBar(menuBar(), idByAction, exMenus, exActions);
    const struct { const char* key; const char* keywords; } aliases[] = {
        {"open", "打开 图片 open image file"},
        {"openFolder", "打开文件夹 open folder directory"},
        {"browse", "浏览 文件夹 browser folder"},
        {"history", "最近 历史 recent history"},
        {"fit", "适应窗口 fit window"}, {"actual", "实际大小 原尺寸 actual size 100%"},
        {"zoomIn", "放大 zoom in"}, {"zoomOut", "缩小 zoom out"},
        {"rotateLeft", "左旋转 rotate left"}, {"rotateRight", "右旋转 rotate right"},
        {"find", "查找 文件名 search find filename"},
        {"prev", "上一张 previous image"}, {"next", "下一张 next image"},
        {"first", "第一张 first image"}, {"last", "最后一张 last image"},
        {"fullscreen", "全屏 fullscreen"}, {"slideshow", "幻灯片 放映 slideshow play"},
        {"theme", "主题 深色 浅色 theme dark light"},
        {"saveCopy", "保存 副本 安全另存 save copy export"},
        {"properties", "属性 信息 拍摄参数 properties info exif metadata"},
        {"metadataPrivacy", "隐私 擦除 GPS EXIF 元数据 编辑 privacy strip metadata gps exif"},
        {"duplicates", "重复 相似 清理 去重 duplicate similar cleaner dedupe"},
        {"restoreDaily", "日常看图 恢复布局 daily view restore layout"},
    };
    QList<PaletteAction> extra;
    for (const auto& entry : aliases)
        extra.append({QStringLiteral("builtin/") + QLatin1String(entry.key),
                      m_dailyActions.value(QLatin1String(entry.key)),
                      // 「切换深/浅主题」不在菜单栏里,面板里仍归「视图」组
                      qstrcmp(entry.key, "theme") == 0 ? qtTrId("视图") : QString(),
                      QString::fromUtf8(entry.keywords)});
    // Reuse the registered plugin action, not the quick-menu proxy. This keeps
    // its shortcut, lifecycle and one execution route across all entry points.
    const struct { const char* id; const char* keywords; } editAliases[] = {
        {"com.janus.geometry.crop-rotate", "裁剪 剪裁 crop trim"},
        {"com.janus.resize.dialog", "调整尺寸 改大小 缩放尺寸 resize size"},
        {"com.janus.annotation.workbench", "标注 文字 箭头 annotate annotation text arrow"},
        {"com.janus.mosaic.workbench", "马赛克 打码 模糊 mosaic redact blur"},
        {"com.janus.ocr.extract", "提取文字 识别文字 OCR text recognize"},
    };
    for (const auto& entry : editAliases)
        extra.append({QString::fromLatin1(entry.id),
                      m_commandActions.value(QString::fromLatin1(entry.id)), {},
                      QString::fromUtf8(entry.keywords)});
    extra.append({QStringLiteral("builtin/animationToggle"), m_animToggleAct, qtTrId("视图"),
                  QString::fromUtf8("动图 播放 暂停 animation play pause")});
    extra.append({QStringLiteral("builtin/animationPreviousFrame"), m_animStepBackAct, qtTrId("视图"),
                  QString::fromUtf8("动图 上一帧 animation previous frame")});
    extra.append({QStringLiteral("builtin/animationNextFrame"), m_animStepFwdAct, qtTrId("视图"),
                  QString::fromUtf8("动图 下一帧 animation next frame")});
    appendPaletteActions(commands, extra);
    // The menu stays reachable for recovery. The per-tool proxy guards only
    // availability; command execution and shortcut ownership stay unchanged.
    for (auto& command : commands) {
        if (auto* availability = m_quickEditActions.value(command.id))
            command.enabledActions.append(availability);
    }
    // B10-01:插件没加载(已禁用 / 待重启 / 加载失败 / 找不到)的编辑工具也列出来,
    // 写明原因;执行 = 打开插件中心并定位到那个插件。
    {
        const auto plugins = m_pluginManager ? toHubItems(m_pluginManager->entries())
                                             : QVector<HubItem>{};
        QSet<QString> seen;
        for (const auto tools : {std::span<const QuickEditTool>(kQuickEditTools),
                                 std::span<const QuickEditTool>(kCreateEditTools)})
            for (const auto& tool : tools) {
                const QString id = QString::fromLatin1(tool.commandId);
                if (seen.contains(id) || m_commandActions.value(id)) continue;
                seen.insert(id);
                const HubItem* plugin = nullptr;
                for (const auto& item : plugins)
                    if (item.id == QLatin1String(tool.pluginId)) { plugin = &item; break; }
                const auto availability =
                    editToolAvailability(plugin, EditDocumentState::Ready, false, false);
                if (availability.available()) continue;
                QAction*& fix = m_paletteFixActions[id];
                if (!fix) {
                    fix = new QAction(this);
                    const QString pluginId = QString::fromLatin1(tool.pluginId);
                    connect(fix, &QAction::triggered, this, [this, pluginId, fix] {
                        if (fix->property("janusRestartFix").toBool())
                            QTimer::singleShot(0, this, &MainWindow::requestRestart);
                        else
                            openQuickEditToolManager(pluginId);
                    });
                }
                // B10-01:已设为启用、只差重启的,下一步就是重启本身。
                const bool restartFix = availability.blocker == EditToolBlocker::RestartRequired;
                fix->setProperty("janusRestartFix", restartFix);
                fix->setText(qtTrId(tool.title));
                PaletteCommand c;
                c.id = id;
                c.action = fix;
                c.title = cleanCommandTitle(fix->text());
                c.category = mapCategory(id, {});
                designMetaFor(c.title, &c.keywords, &c.pluginCode);
                c.unavailableReason = availability.summary;
                c.fixLabel = restartFix ? qtTrId("立即重启") : qtTrId("去插件中心");
                c.followsActionState = true;
                refreshCommandActionState(c);
                commands.append(c);
            }
    }
    return commands;
}

// 设计 B10-10:「「水印」不是偏好设置。……在 编辑 ▸ 添加水印；这个插件现在已禁用。」
// 位置取动作所在的菜单链(不在菜单里的取面板分类);不可用时接上原因。
QString MainWindow::settingsCommandHint(const QString& query) {
    if (query.isEmpty()) return {};
    for (const PaletteCommand& c : paletteCommands()) {
        if (!c.title.contains(query, Qt::CaseInsensitive)
            && !c.keywords.contains(query, Qt::CaseInsensitive))
            continue;
        QStringList path;
        QAction* inner = c.action;
        for (int depth = 0; depth < 4 && inner; ++depth) {
            QMenu* holder = nullptr;
            for (QObject* o : inner->associatedObjects())
                if ((holder = qobject_cast<QMenu*>(o))) break;
            if (!holder) break;
            path.prepend(cleanCommandTitle(holder->title()));
            inner = holder->menuAction();
        }
        path.removeAll(QString());
        const QString where = path.isEmpty()
            ? qtTrId("全部功能 ▸ %1").arg(c.category)
            : path.join(QStringLiteral(" ▸ ")) + QStringLiteral(" ▸ ") + c.title;
        QString text = qtTrId("「%1」不是偏好设置。「%2」在 %3。").arg(query, c.title, where);
        if (!c.unavailableReason.isEmpty())
            text += qtTrId("现在不可用：%1。").arg(c.unavailableReason);
        return text;
    }
    return {};
}

void MainWindow::onCommandPalette() { showCommandPalette({}); }

void MainWindow::showCommandPalette(const QString& query) {
    if (!m_ctx) return;
    if (!m_palette) {
        m_palette = new CommandPalette(m_ctx, this);
        connect(m_palette, &CommandPalette::commandExecuted, this, [this](const QString& id) {
            auto* cfg = m_ctx ? m_ctx->config() : nullptr;
            if (!cfg) return;
            const QStringList mru =
                cfg->get(QStringLiteral("ui/palette/recentIds"), QStringList{}).toStringList();
            cfg->set(QStringLiteral("ui/palette/recentIds"), pushRecent(mru, id, 8));
        });
    }
    buildPaletteCommands();
    auto* cfg = m_ctx->config();
    const QStringList mru = cfg
        ? cfg->get(QStringLiteral("ui/palette/recentIds"), QStringList{}).toStringList()
        : QStringList{};
    m_palette->setRecentIds(mru);
    m_palette->popup(query);
}

// T9.2:扫描窗口的多图入口排队——entries() 此期只含 seed 单条,直接
// 消费会把放映/对比/批处理建在部分列表上(设计门一审高2);排队到
// scanCompleted 统一执行(窗口=后台扫描耗时,用户感知为略迟弹出)。
bool MainWindow::deferIfScanning(std::function<void()> retry) {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    if (!nav || !nav->isScanning()) return false;
    m_pendingScanActions << std::move(retry);
    statusBar()->showMessage(qtTrId("目录扫描中,稍候…"), 2000);
    return true;
}

void MainWindow::onSlideshow() {
    if (deferIfScanning([this]() { onSlideshow(); })) return;
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    const QStringList paths = nav ? nav->entries() : QStringList{};
    if (paths.isEmpty()) {
        statusBar()->showMessage(qtTrId("没有可放映的图片"), 3000);
        return;
    }
    // F5 重复触发 = 回到已开放映窗;指定列表的事件请求走 startSlideshow 关旧开新。
    if (m_slideshow) { m_slideshow->raise(); m_slideshow->activateWindow(); return; }
    startSlideshow(paths, nav->index());
}

void MainWindow::startSlideshow(const QStringList& paths, int startIndex) {
    if (paths.isEmpty()) {
        statusBar()->showMessage(qtTrId("没有可放映的图片"), 3000);
        return;
    }
    if (m_slideshow) {   // 新请求携带明确列表:关旧开新
        m_slideshow->close();   // WA_DeleteOnClose → destroyed 置空 m_slideshow
        m_slideshow = nullptr;
    }

    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    SlideshowSettings settings;
    if (cfg) {
        // 损坏/越界配置入口归一化:间隔钳设计范围 2-15,转场钳 0-3。
        settings.intervalSec = qBound(1,
            cfg->get(QStringLiteral("ui/slideshow/intervalSec"), 5).toInt(), 30);
        settings.loop        = cfg->get(QStringLiteral("ui/slideshow/loop"), true).toBool();
        settings.transition  = qBound(0,
            cfg->get(QStringLiteral("ui/slideshow/transition"), 1).toInt(), 3);
        settings.kenBurns    = cfg->get(QStringLiteral("ui/slideshow/kenBurns"), true).toBool();
        settings.shuffle     = cfg->get(QStringLiteral("ui/slideshow/shuffle"), false).toBool();
        settings.showInfo    = cfg->get(QStringLiteral("ui/slideshow/showInfo"), true).toBool();
        settings.musicFiles = cfg->get(QStringLiteral("ui/slideshow/musicFiles")).toStringList().mid(0, 64);
        settings.musicEnabled = cfg->get(QStringLiteral("ui/slideshow/musicEnabled"), true).toBool();
        settings.musicVolume = qBound(0, cfg->get(QStringLiteral("ui/slideshow/musicVolume"), 35).toInt(), 100);
        settings.musicMuted = cfg->get(QStringLiteral("ui/slideshow/musicMuted"), false).toBool();
        settings.musicLoop = cfg->get(QStringLiteral("ui/slideshow/musicLoop"), true).toBool();
    }

    m_slideshow = new SlideshowWindow(m_ctx->imageSources(), paths,
                                      qBound(0, startIndex, int(paths.size()) - 1),
                                      settings, this);
    // D9:注入收藏服务供应器——放映窗每次使用现查 ServiceLocator,
    // favorites 插件运行时装卸随之生效,不持悬空指针。
    m_slideshow->setFavoritesProvider(
        [ctx = m_ctx]() -> janus::plugin::IFavoritesService* {
            return (ctx && ctx->services())
                ? ctx->services()->get<janus::plugin::IFavoritesService>()
                : nullptr;
        });
    m_slideshow->setAttribute(Qt::WA_DeleteOnClose);
    // 关旧开新时旧窗的 destroyed 可能晚于新窗创建才送达:按捕获指针判等,
    // 避免旧窗的清空回调误清新窗指针(Codex 审核中级项)。
    SlideshowWindow* created = m_slideshow;
    connect(m_slideshow, &SlideshowWindow::closing, this,
            [this, created](const SlideshowSettings& s) {
        // Closing may hide the old window until its decoder drains. A new
        // F5 request must create a fresh slideshow immediately.
        if (m_slideshow == created) m_slideshow = nullptr;
        if (auto* c = m_ctx ? m_ctx->config() : nullptr) {
            c->set(QStringLiteral("ui/slideshow/intervalSec"), s.intervalSec);
            c->set(QStringLiteral("ui/slideshow/loop"), s.loop);
            c->set(QStringLiteral("ui/slideshow/transition"), s.transition);
            c->set(QStringLiteral("ui/slideshow/kenBurns"), s.kenBurns);
            c->set(QStringLiteral("ui/slideshow/shuffle"), s.shuffle);
            c->set(QStringLiteral("ui/slideshow/showInfo"), s.showInfo);
            c->set(QStringLiteral("ui/slideshow/musicFiles"), s.musicFiles);
            c->set(QStringLiteral("ui/slideshow/musicEnabled"), s.musicEnabled);
            c->set(QStringLiteral("ui/slideshow/musicVolume"), s.musicVolume);
            c->set(QStringLiteral("ui/slideshow/musicMuted"), s.musicMuted);
            c->set(QStringLiteral("ui/slideshow/musicLoop"), s.musicLoop);
        }
    });
    connect(m_slideshow, &QObject::destroyed, this, [this, created] {
        if (m_slideshow == created) m_slideshow = nullptr;
        m_derivedArchiveLeases.remove(created);   // F21:释放 archive lease
    });
    // F21(片3复审高3):archive 上下文启动 → 持会话 lease,临时目录存活至本窗关闭。
    if (auto* n = m_ctx ? m_ctx->navigator() : nullptr; n && n->isArchiveContext())
        m_derivedArchiveLeases.insert(created, n->archiveSessionHandle());
    m_slideshow->showFullScreen();
}

void MainWindow::onCompare() {
    if (m_quitting) return;
    if (m_compare && m_compare->isClosing()) {
        // Keep a single command, not a snapshot of the old selection. The old
        // window still owns decoder work until its deferred destruction.
        m_compareReopenRequested = true;
        return;
    }
    m_compareReopenRequested = false;
    if (deferIfScanning([this]() { onCompare(); })) return;   // T9.2
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    const QStringList paths = nav ? nav->entries() : QStringList{};
    if (paths.size() < 2) {
        statusBar()->showMessage(qtTrId("需要至少两张图片才能对比"), 3000);
        return;
    }
    if (m_compare) { m_compare->raise(); m_compare->activateWindow(); return; }

    m_compare = new CompareWindow(m_ctx->imageSources(), paths, nav ? nav->index() : 0,
                                  m_ctx ? m_ctx->config() : nullptr, this);
    m_compare->setAttribute(Qt::WA_DeleteOnClose);
    CompareWindow* createdCmp = m_compare;
    connect(m_compare, &QObject::destroyed, this, [this, createdCmp] {
        if (m_compare == createdCmp) m_compare = nullptr;
        m_derivedArchiveLeases.remove(createdCmp);   // F21:释放 archive lease
        if (m_compareReopenRequested && !m_compare) {
            // Wait until the whole old object has finished destruction. Binding
            // the callback to this also cancels it if the owning window dies.
            QTimer::singleShot(0, this, [this] {
                if (std::exchange(m_compareReopenRequested, false) && !m_quitting)
                    onCompare();
            });
        }
    });
    if (nav && nav->isArchiveContext())              // F21:持会话 lease(片3复审高3)
        m_derivedArchiveLeases.insert(createdCmp, nav->archiveSessionHandle());
    m_compare->show();
}

void MainWindow::onDuplicateCleaner() {
    if (m_quitting) return;
    QString initialDir;
    if (auto* doc = m_ctx ? m_ctx->document() : nullptr; doc && doc->isOpen()) {
        auto* nav = m_ctx->navigator();
        if (!nav || !nav->isArchiveContext()) {
            const QFileInfo fi(doc->currentPath());
            if (fi.exists()) initialDir = fi.absolutePath();
        }
    }
    if (m_duplicateCleaner) {
        if (!initialDir.isEmpty() && !m_duplicateCleaner->isScanning()) {
            m_duplicateCleaner->setDirectory(initialDir);
        }
        m_duplicateCleaner->raise();
        m_duplicateCleaner->activateWindow();
        return;
    }

    m_duplicateCleaner = new DuplicateCleanerWindow(m_ctx, initialDir, this);
    m_duplicateCleaner->setAttribute(Qt::WA_DeleteOnClose);
    DuplicateCleanerWindow* created = m_duplicateCleaner;
    connect(created, &QObject::destroyed, this, [this, created] {
        if (m_duplicateCleaner == created) m_duplicateCleaner = nullptr;
    });
    connect(created, &DuplicateCleanerWindow::openImageRequested, this, [this](const QString& path) {
        openImage(path);
        raise();
        activateWindow();
    });
    m_duplicateCleaner->show();
}

void MainWindow::onDualPage() {
    const int requestedStart = std::exchange(m_dualPageStart, -1);   // 书册卡「从第 N 页继续」
    if (m_dualPage) { m_dualPage->raise(); m_dualPage->activateWindow(); return; }
    if (deferIfScanning([this, requestedStart]() { m_dualPageStart = requestedStart; onDualPage(); }))
        return;   // T9.2
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    const QStringList paths = nav ? nav->entries() : QStringList{};
    if (paths.isEmpty()) {
        statusBar()->showMessage(qtTrId("没有可阅读的图片"), 3000);
        return;
    }
    const int start = requestedStart >= 0 && requestedStart < paths.size() ? requestedStart
                                                                           : (nav ? nav->index() : 0);
    m_dualPage = new DualPageWindow(m_ctx->imageSources(), paths, start,
                                    m_ctx ? m_ctx->config() : nullptr, this);
    m_dualPage->setAttribute(Qt::WA_DeleteOnClose);
    m_dualPage->setThemeMode(chromeThemeMode());
    // 压缩包:标题 / 格式取包名,关窗时按包记「上次读到」(B8-04 书册信息卡读它)。
    if (nav && nav->isArchiveContext()) m_dualPage->setBookSource(m_lastOpenPath);
    DualPageWindow* createdDp = m_dualPage;
    connect(m_dualPage, &QObject::destroyed, this, [this, createdDp] {
        if (m_dualPage == createdDp) m_dualPage = nullptr;
        refreshReaderActions();   // 阅读窗里按 D / C 改的方向 / 封面在关窗时落盘
        m_bookInfoSig.clear();    // 「上次读到」刚更新:书册卡重读
        refreshBookInfo();
        m_derivedArchiveLeases.remove(createdDp);   // F21:释放 archive lease
    });
    if (nav && nav->isArchiveContext())             // F21:持会话 lease(片3复审高3)
        m_derivedArchiveLeases.insert(createdDp, nav->archiveSessionHandle());
    refreshBookInfo();                     // 阅读窗开着时书册卡收起
    m_dualPage->showFullScreen();          // 漫画/绘本阅读：全屏沉浸
}

void MainWindow::refreshBookInfo() {
    if (!m_bookInfo) return;
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const QImage cover = doc && doc->isOpen() ? doc->currentImage() : QImage();
    const bool onCover = nav && nav->isArchiveContext() && !nav->isScanning() && nav->count() > 1
        && nav->index() == 0 && !cover.isNull() && !m_dualPage && !m_lastOpenPath.isEmpty();
    if (!onCover) {
        m_bookInfoSig.clear();
        if (!m_bookInfo->isHidden()) m_bookInfo->dismiss();
        return;
    }
    auto* cfg = m_ctx->config();
    const bool rtl = cfg && cfg->get(QStringLiteral("dualPage/direction"), QStringLiteral("ltr")).toString()
                                == QLatin1String("rtl");
    const bool coverAlone = !cfg || cfg->get(QStringLiteral("dualPage/coverAlone"), true).toBool();
    const bool single = cfg && cfg->get(QStringLiteral("dualPage/singlePage"), false).toBool();
    // 状态栏刷新(缩放等)很频繁:内容没变就不重填、不重读「上次读到」。
    const QString sig = QStringLiteral("%1|%2|%3|%4%5%6|%7").arg(m_lastOpenPath).arg(nav->count())
        .arg(cover.cacheKey()).arg(int(rtl)).arg(int(coverAlone)).arg(int(single)).arg(int(chromeThemeMode()));
    if (sig == m_bookInfoSig && !m_bookInfo->isHidden()) return;
    m_bookInfoSig = sig;
    BookInfoCard::Info info;
    info.archivePath = m_lastOpenPath;
    info.pageCount = nav->count();
    info.currentPage = 0;
    info.currentSize = documentPixelSize(doc);
    info.cover = cover;
    info.readingLine = (rtl ? qtTrId("右 → 左") : qtTrId("左 → 右")) + QStringLiteral(" · ")
        + (single ? qtTrId("单页") : coverAlone ? qtTrId("封面单页") : qtTrId("双页"));
    const auto last = DualPageWindow::lastRead(cfg, m_lastOpenPath);
    if (last.page > 0 && last.page < info.pageCount) {
        const auto spreads = buildSpreads(info.pageCount, coverAlone, single);
        const Spread sp = spreads.value(spreadIndexOfPage(spreads, last.page));
        info.lastPage = last.page;
        info.lastLabel = sp.right >= 0 ? QStringLiteral("%1–%2").arg(sp.left + 1).arg(sp.right + 1)
                                       : QString::number(last.page + 1);
        info.lastWhen = last.when;
    }
    m_bookInfo->present(info, janus::core::chromeColor(janus::core::ChromeToken::AccentInk, chromeThemeMode()));
}

void MainWindow::refreshLongImageUi() {
    if (!m_longModes || !m_view) return;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const bool longImage = doc && doc->isOpen() && !doc->currentImage().isNull() && m_view->isLongImage()
        && (!m_stateView || m_stateView->isHidden());
    if (!longImage) {
        if (!m_longModes->isHidden()) m_longModes->hide();
        if (m_longHint && !m_longHint->isHidden()) m_longHint->hide();
        if (m_statusBar) m_statusBar->clearPosition();
        return;
    }
    const auto kind = m_view->fitKind();
    m_longFitWidth->setChecked(kind == ImageView::FitKind::Width);
    m_longFitWindow->setChecked(kind == ImageView::FitKind::Window);
    m_longActual->setChecked(kind == ImageView::FitKind::Actual);   // 自由缩放时三个都不亮
    const QRect vp = m_view->viewport()->rect();
    m_longModes->adjustSize();
    m_longModes->move((vp.width() - m_longModes->width()) / 2, 16);
    if (m_longModes->isHidden()) { m_longModes->show(); m_longModes->raise(); }
    if (m_statusBar) m_statusBar->setPositionInfo(qRound(m_view->verticalPosition() * 100));
    if (!m_longHintShown) {
        m_longHintShown = true;
        showLongImageHint(QStringLiteral("<b>%1</b> %2 · <b>%3</b> %4 · <b>%5</b> %6")
                              .arg(qtTrId("滚轮"), qtTrId("上下平移"), qtTrId("Ctrl+滚轮"), qtTrId("缩放"),
                                   qtTrId("拖动"), qtTrId("平移")));
    } else if (m_longHint && !m_longHint->isHidden()) {
        m_longHint->move((vp.width() - m_longHint->width()) / 2, vp.height() - m_longHint->height() - 18);
    }
}

void MainWindow::showLongImageHint(const QString& html) {
    if (!m_longHint || !m_view) return;
    m_longHint->setText(html);
    m_longHint->adjustSize();
    const QRect vp = m_view->viewport()->rect();
    m_longHint->move((vp.width() - m_longHint->width()) / 2, vp.height() - m_longHint->height() - 18);
    m_longHint->show();
    m_longHint->raise();
    m_longHintTimer->start();
}

void MainWindow::applyExrPreviewControls() {
    if (!m_view || !m_proChannelCombo || !m_proExposureSlider) return;
    core::FloatPreviewOptions opts = m_view->floatPreviewOptions();
    opts.channel = static_cast<core::PreviewChannel>(m_proChannelCombo->currentData().toInt());
    opts.exposureEv = float(m_proExposureSlider->value()) / 10.0f;
    if (m_proExposureLabel) {
        const QString sign = opts.exposureEv > 0.05f ? QStringLiteral("+") : QString();
        m_proExposureLabel->setText(
            QStringLiteral("%1%2 EV").arg(sign, QString::number(double(opts.exposureEv), 'f', 1)));
    }
    m_view->setFloatPreviewOptions(opts);
}

void MainWindow::refreshProFormatBar() {
    if (!m_proFormatBar || !m_view) return;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const QImage img = (doc && doc->isOpen()) ? doc->currentImage() : QImage{};
    const QString fmt = img.isNull() ? QString() : img.text(QStringLiteral("janus:proFormat"));
    const bool show = !fmt.isEmpty() && (!m_stateView || m_stateView->isHidden());
    if (!show) {
        if (!m_proFormatBar->isHidden()) m_proFormatBar->hide();
        return;
    }
    const bool isExr = (fmt == QLatin1String("EXR"));
    const bool isPsd = (fmt == QLatin1String("PSD") || fmt == QLatin1String("PSB"));
    if (!isExr && !isPsd) {
        if (!m_proFormatBar->isHidden()) m_proFormatBar->hide();
        return;
    }
    if (m_proChannelCombo) m_proChannelCombo->setVisible(isExr);
    if (m_proExposureSlider) m_proExposureSlider->setVisible(isExr);
    if (m_proExposureLabel) m_proExposureLabel->setVisible(isExr);
    if (m_proResetBtn) m_proResetBtn->setVisible(isExr);
    if (isPsd) {
        const QString colorMode = img.text(QStringLiteral("janus:psdColorMode"));
        const QString depth = img.text(QStringLiteral("janus:psdDepth"));
        const int layers = img.text(QStringLiteral("janus:psdLayerCount")).toInt();
        const QString text = layers > 0
            ? qtTrId("%1 合成预览 · %2 %3 位 · %4 图层 · 仅预览合并结果（不支持图层编辑）")
                  .arg(fmt, colorMode, depth).arg(layers)
            : qtTrId("%1 合成预览 · %2 %3 位 · 仅预览合并结果（不支持图层编辑）")
                  .arg(fmt, colorMode, depth);
        if (m_proFormatLabel) m_proFormatLabel->setText(text);
    } else {
        const QString ptype = img.text(QStringLiteral("janus:exrPixelType"));
        const QString comp = img.text(QStringLiteral("janus:exrCompression"));
        if (m_proFormatLabel)
            m_proFormatLabel->setText(qtTrId("EXR 浮点预览 · %1 · %2").arg(ptype, comp));
    }
    const int findInset = (m_findBar && m_findBar->isVisible())
        ? std::max(0, m_view->viewport()->mapFrom(this, m_findBar->geometry().bottomLeft()).y())
        : 0;
    const QRect vp = m_view->viewport()->rect();
    m_proFormatBar->adjustSize();
    m_proFormatBar->move(std::max(8, (vp.width() - m_proFormatBar->width()) / 2), findInset + 14);
    if (m_proFormatBar->isHidden()) { m_proFormatBar->show(); m_proFormatBar->raise(); }
}

void MainWindow::setDisplayProfileForTest(const janus::core::DisplayProfileInfo& profile) {
    m_displayProfileOverride = true;
    m_displayProfile = profile;
    if (m_view) m_view->setDisplayColorProfile(m_displayProfile);
    updateColorStatusSegment();
}

void MainWindow::refreshDisplayColorProfile() {
    if (m_displayProfileOverride) return;
    const QScreen* scr = screen();
    if (!scr && windowHandle()) scr = windowHandle()->screen();
    if (!scr) scr = QGuiApplication::primaryScreen();
    const QString screenName = scr ? scr->name() : QString();
    if (screenName == m_displayProfile.screenName && !screenName.isEmpty()) return;
    m_displayProfile = janus::core::detectMonitorProfile(scr);
    if (m_view) m_view->setDisplayColorProfile(m_displayProfile);
    updateColorStatusSegment();
}

void MainWindow::applyDisplayColorConfig() {
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    janus::core::DisplayColorSettings s;
    if (cfg) {
        s.iccEnabled = cfg->get(QStringLiteral("ui/display/iccEnabled"), true).toBool();
        s.hdrToneMapToSdr = cfg->get(QStringLiteral("ui/display/hdrToneMap"), true).toBool();
        const QString modeKey = cfg->get(QStringLiteral("ui/display/hdrToneMapMode"),
                                         QStringLiteral("aces")).toString();
        s.hdrToneMapMode = (modeKey == QLatin1String("reinhard"))
            ? janus::core::ToneMapMode::Reinhard
            : janus::core::ToneMapMode::Aces;
    }
    if (m_view) m_view->setDisplayColorSettings(s);
    updateColorStatusSegment();
}

void MainWindow::updateColorStatusSegment() {
    if (!m_statusBar) return;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen() || doc->currentImage().isNull()) {
        m_statusBar->clearColorInfo();
        return;
    }
    const auto hdr = janus::core::inspectHdrImage(doc->currentImage());
    const auto settings = m_view ? m_view->displayColorSettings()
                                 : janus::core::DisplayColorSettings{};
    const QString badge = janus::core::formatDisplayColorBadge(hdr, m_displayProfile, settings);
    QString tip;
    if (m_displayProfile.fallback) {
        tip = m_displayProfile.fallbackReason;
    } else if (!settings.iccEnabled) {
        tip = qtTrId("显示器 ICC 色彩管理已关闭");
    } else if (m_displayProfile.customIcc) {
        tip = qtTrId("当前屏幕 ICC：%1").arg(m_displayProfile.description);
    } else {
        tip = qtTrId("当前屏幕：sRGB");
    }
    m_statusBar->setColorInfo(badge, tip);
}

void MainWindow::openNextSiblingOf(const QString& path) {
    const QFileInfo fi(path);
    const QDir dir = fi.dir();
    QStringList patterns;
    if (auto* reg = m_ctx ? m_ctx->imageSources() : nullptr)
        for (const QString& e : reg->supportedExtensions()) patterns << QStringLiteral("*.") + e;
    for (const QString& e : janus::core::ArchiveBrowseSession::archiveExtensions())
        patterns << QStringLiteral("*.") + e;
    patterns.removeDuplicates();
    QStringList names = dir.entryList(patterns, QDir::Files | QDir::Readable);
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(names.begin(), names.end(),
              [&collator](const QString& a, const QString& b) { return collator.compare(a, b) < 0; });
    qsizetype here = names.indexOf(fi.fileName(), 0);
    // 大小写不同(或已被移走):按排序位置,取排在它之后的第一个(upper_bound,
    // 不会落回它自己——跳到下一个不能重开同一个坏包)。
    if (here < 0)
        here = std::upper_bound(names.cbegin(), names.cend(), fi.fileName(),
                                [&collator](const QString& a, const QString& b) {
                                    return collator.compare(a, b) < 0;
                                }) - names.cbegin() - 1;
    if (here + 1 >= names.size()) {
        notify(qtTrId("已经是这个文件夹里的最后一个"));
        return;
    }
    openPath(dir.absoluteFilePath(names.at(here + 1)));
}

void MainWindow::onImageProperties() { openInfoManager(0); }

// B5-10「按原图精确计算」:从当前图的原尺寸像素逐块读。编辑过的图读编辑会话的像素后备,
// 否则读文档的金字塔第 0 层;都没有(整图已在内存,直方图本来就是原图)时返回空。
namespace {
InfoManagerDialog::ExactHistogramJob exactHistogramJob(
    janus::core::IDocumentSession* doc,
    const std::shared_ptr<const janus::core::ExactImageBacking>& backing, QSize fullSize) {
    using janus::core::ExactImageBacking;
    if (backing && backing->descriptor().size == fullSize) {
        return [backing, fullSize](const std::atomic_bool* cancel, const std::function<void(int)>& progress)
                   -> std::optional<RgbHistogram> {
            auto opened = backing->openReader(cancel);
            if (!opened.succeeded()) return std::nullopt;
            ExactImageBacking::Reader* reader = opened.reader.get();
            return computeRgbHistogramTiled(fullSize, [reader](const QRect& r, const std::atomic_bool* c) {
                return reader->readRegion(r, c).image;
            }, cancel, progress);
        };
    }
    auto* tiled = dynamic_cast<janus::core::IPyramidDocumentSession*>(doc);
    const auto pyramid = tiled ? tiled->currentPyramid() : nullptr;
    if (!pyramid || pyramid->levelSizes().value(0) != fullSize) return {};
    return [pyramid, fullSize](const std::atomic_bool* cancel, const std::function<void(int)>& progress) {
        return computeRgbHistogramTiled(fullSize, [pyramid](const QRect& r, const std::atomic_bool* c) {
            return pyramid->readRegion(0, r, c);
        }, cancel, progress);
    };
}
}  // namespace

void MainWindow::openInfoManager(int initialPage) {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    QString filePath;
    QImage  image;
    QSize sourcePixelSize;
    InfoManagerDialog::ExactHistogramJob exactHistogram;
    if (doc && doc->isOpen()) {
        // 压缩包里的页是临时文件:只给文件名,不列临时目录的位置 / 大小。
        const bool inArchive = m_ctx->navigator() && m_ctx->navigator()->isArchiveContext();
        filePath = inArchive ? QFileInfo(doc->currentPath()).fileName() : doc->currentPath();
        const auto snapshot = m_editorSession->recoverableSnapshot(doc->stateRevision());
        if (snapshot.isValid() && snapshot.fullResolution) {
            sourcePixelSize = snapshot.backing ? snapshot.backing->descriptor().size : snapshot.image.size();
            image = snapshot.image;
            if (image.isNull() && m_view) image = m_view->currentSourceImage();
        } else {
            image = doc->currentImage();
            sourcePixelSize = documentPixelSize(doc);
        }
        if (sourcePixelSize.isEmpty()) sourcePixelSize = documentPixelSize(doc);
        exactHistogram = exactHistogramJob(doc, snapshot.backing, sourcePixelSize);
    }
    const QList<janus::core::RecentEntry> recent =
        m_recent ? m_recent->entries() : QList<janus::core::RecentEntry>{};

    InfoManagerDialog dlg(filePath, m_currentMeta, image, recent, m_pluginManager,
                          static_cast<InfoManagerDialog::Page>(initialPage), this, sourcePixelSize,
                          m_ctx && m_ctx->config()
                              ? m_ctx->config()->get(QStringLiteral("plugins/known")).toMap()
                              : QVariantMap{});
    if (exactHistogram && image.size() != sourcePixelSize)
        dlg.setExactHistogramJob(std::move(exactHistogram));
    connect(&dlg, &InfoManagerDialog::openRequested, this,
            [this](const QString& p) { openPath(p); });
    connect(&dlg, &InfoManagerDialog::removeHistoryRequested, this, [this](const QString& p) {
        if (m_recent) m_recent->remove(p);
        rebuildRecentMenu();
    });
    connect(&dlg, &InfoManagerDialog::revealRequested, this, [](const QString& p) {
        (void)WindowsFileExplorerController::open(p);   // 后台打开资源管理器并选中
    });
    bool openFileAfter = false;
    connect(&dlg, &InfoManagerDialog::openFileRequested, this, [&openFileAfter] { openFileAfter = true; });
    bool openHubAfter = false;   // S17:模态循环里开插件中心会被压在对话框后面
    connect(&dlg, &InfoManagerDialog::manageInHubRequested, this, [&openHubAfter] { openHubAfter = true; });
    bool openPrivacyAfter = false;
    connect(&dlg, &InfoManagerDialog::metadataPrivacyRequested, this,
            [&openPrivacyAfter] { openPrivacyAfter = true; });
    connect(&dlg, &InfoManagerDialog::clearHistoryRequested, this, [this]() {
        if (m_recent) m_recent->clear();
        rebuildRecentMenu();
    });
    connect(&dlg, &InfoManagerDialog::showInFolderRequested,
            this, &MainWindow::onRevealCurrentInExplorer);
    dlg.exec();
    if (openFileAfter) onActionOpen();   // B5-10 无打开图像页的「打开文件…」
    if (openHubAfter) onPluginHub();
    if (openPrivacyAfter) onMetadataPrivacy();
}

void MainWindow::onMetadataPrivacy() {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    auto* nav = m_ctx->navigator();
    if (nav && nav->isArchiveContext()) {
        statusBar()->showMessage(qtTrId("压缩包内图片不支持原位元数据编辑，请先另存或导出"), 3500);
        return;
    }
    const QString path = doc->currentPath();
    if (path.isEmpty() || !QFileInfo::exists(path)) return;
    if (!janus::core::isLosslessMetadataFormat(path)) {
        statusBar()->showMessage(qtTrId("当前格式不支持无损元数据编辑（支持 JPEG / PNG / WebP）"), 3500);
        return;
    }
    if (m_editorSession && m_editorSession->isModified()) {
        statusBar()->showMessage(qtTrId("当前图片有未保存的像素编辑，请先保存后再执行无损元数据修改"), 3500);
        return;
    }

    MetadataPrivacyDialog dlg(path, this);
    dlg.exec();
    if (dlg.modifiedInPlace()) {
        doc->invalidate(path);
        openPath(path);
        statusBar()->showMessage(qtTrId("已无损更新元数据并重新加载当前图片"), 3000);
    } else if (!dlg.lastSavedPath().isEmpty()) {
        statusBar()->showMessage(
            qtTrId("已无损保存副本：%1").arg(QFileInfo(dlg.lastSavedPath()).fileName()), 3000);
    }
}

bool MainWindow::beginUpdateInstall() {
    if (!confirmLeaveEditedImage()) return false;
    // No document changes may land between approval and asynchronous launch.
    m_updateExitApproved = true;
    m_editPromptActive = true;
    updatePixelResidency();
    return true;
}

void MainWindow::finishUpdateInstall(bool launched) {
    if (!m_updateExitApproved) return;
    m_editPromptActive = false;
    updatePixelResidency();
    if (launched) requestQuit();
    m_updateExitApproved = false;
}

bool MainWindow::confirmLeaveEditedImage(const QString& targetName) {
    if (m_editPromptActive || m_saveInProgress || m_editorSourceChanging) return false;
    if (!m_editorSession->isModified()) return true;
    // B7-T4:编辑记录会自动存下,重开仍在,离开时不用再问(只有不落盘的临时文件才问)。
    if (m_editHistory && m_editHistory->persisting()) {
        m_editHistory->flush();
        return true;
    }
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc) return false;
    const auto expected = m_editorSession->version();
    const QPointer<MainWindow> self(this);
    const bool previous = std::exchange(m_editPromptActive, true);
    if (m_pixelResidency) m_pixelResidency->cancel();
    const auto promptGuard = qScopeGuard([self, previous] {
        if (self) {
            self->m_editPromptActive = previous;
            self->updatePixelResidency();
        }
    });
    // B3-12:品牌对话框 + 文件名卡片;放弃编辑靠左(危险描边),保存副本是主按钮。
    // 设计稿的「保存副本不会自动覆盖原文件。」不写(规则 6,按钮已说是副本)。
    enum { Cancel = 0, SaveCopy = 1, Discard = 2 };
    BrandDialog::Frame frame;
    frame.title = qtTrId("保留编辑结果");
    frame.heading = qtTrId("当前图片有未保存的编辑。离开前要保存副本吗？");
    frame.iconId = QStringLiteral("save");
    frame.tone = BrandDialog::Tone::Accent;
    frame.width = 500;
    frame.part = QStringLiteral("unsavedEdits");
    QPointer<ChoiceDialog> box = new ChoiceDialog(
        frame,
        {{qtTrId("放弃编辑"), BrandDialog::ButtonKind::Danger, QStringLiteral("discardEdits"),
          Discard, true},
         {qtTrId("取消"), BrandDialog::ButtonKind::Secondary,
          QStringLiteral("cancelLeaveEditedImage"), Cancel},
         {qtTrId("保存副本…"), BrandDialog::ButtonKind::Primary, QStringLiteral("saveEditedCopy"),
          SaveCopy}},
        chromeThemeMode(), this,
        targetName.isEmpty() ? QFileInfo(m_editorSession->path()).fileName() : QString());
    const auto deleteBox = qScopeGuard([box] { if (box) delete box.data(); });
    if (!targetName.isEmpty()) {
        // B4-08:去向明确(截图)时两行字段:当前图片 / 将打开。
        box->addField(qtTrId("当前图片"), QFileInfo(m_editorSession->path()).fileName(),
                      QStringLiteral("unsavedEditsCurrent"));
        box->addField(qtTrId("将打开"), targetName, QStringLiteral("unsavedEditsTarget"));
    }
    box->setObjectName(QStringLiteral("unsavedEditsBox"));
    const int choice = box->exec();
    if (!self || !box || !m_editorSession->isCurrent(expected, doc->stateRevision())) return false;
    if (choice == Discard) return true;
    return choice == SaveCopy && saveCurrentCopy();
}

void MainWindow::onSafeSaveAs() {
    if (m_editPromptActive) return;
    saveCurrentCopy();
}

bool MainWindow::saveCurrentCopy() {
    if (m_saveInProgress) return false;
    const QPointer<MainWindow> self(this);
    const bool previous = std::exchange(m_saveInProgress, true);
    if (m_pixelResidency) m_pixelResidency->cancel();
    const auto saveGuard = qScopeGuard([self, previous] {
        if (self) {
            self->m_saveInProgress = previous;
            self->updatePixelResidency();
        }
    });
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return false;
    // R1/T2.4:像素外流入口先过全尺寸保证(降采样帧不得静默落盘)。
    const auto full = ensureFullCurrentImage();
    if (!full.fullAvailable) return false;   // 已提示,零降级输出
    const QImage img = full.image;
    if (img.isNull()) return false;
    const auto expected = full.version;
    const QString sourcePath = m_editorSession->path();

    // Suggest a save path next to the original with "_safe" suffix. A pasted
    // clipboard image lives in the clipboard cache, which is reclaimed after the
    // retention period: suggest the Pictures library instead, so accepting the
    // default never lands the copy in a folder that will be deleted.
    const QFileInfo fi(sourcePath);
    QDir suggestDir = fi.dir();
    if (ClipboardFileCache::shared().contains(sourcePath)) {
        const QString pictures = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
        if (!pictures.isEmpty()) suggestDir = QDir(pictures);
    }
    const QString suggested = suggestDir.absoluteFilePath(
        fi.baseName() + QStringLiteral("_safe.png"));

    const bool hasTransparency = core::imageHasActualTransparency(img);
    // Transparent edits (notably background removal) must not be flattened by
    // an alpha-incapable writer. Keep the normal choices for opaque images;
    // transparent images get a PNG-first, PNG-only safe-save contract.
    const QString filter = hasTransparency
        ? qtTrId("PNG 图像 (*.png)")
        : qtTrId("PNG 图像 (*.png);;JPEG 图像 (*.jpg *.jpeg);;BMP 图像 (*.bmp)");
    const QString path = QFileDialog::getSaveFileName(
        this, qtTrId("安全另存为 — 清除隐私信息"), suggested, filter);
    if (path.isEmpty() || !m_editorSession->isCurrent(expected, doc->stateRevision())) return false;
    if (!core::canExportWithoutDroppingAlpha(img, QFileInfo(path).suffix())) {
        QMessageBox::warning(
            this, qtTrId("格式不支持透明背景"),
            qtTrId("当前图片包含透明背景，所选格式会丢失透明度。请改用 PNG。"));
        return false;
    }

    // P07：按配置策略擦除元数据，SafeSaver 原子写盘（失败不触碰既有目标文件）。
    // 提示以 save 返回的实际结果为准：keepShooting 在非 JPEG 输出/源无 EXIF/
    // 无 libexif 时会退化为全擦除，不能按请求的策略误报"已保留"。
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    const bool wantKeep = core::SafeSaver::keepShootingSupported()
        && cfg
        && cfg->get(QStringLiteral("ui/safeSaveStrategy"), QStringLiteral("all"))
               .toString() == QLatin1String("keepShooting");
    const auto result = core::SafeSaver::save(
        img, sourcePath, path,
        wantKeep ? core::SafeSaver::Strategy::KeepShooting
                 : core::SafeSaver::Strategy::EraseAll);
    if (result == core::SafeSaver::Result::SavedKeptShooting
        || result == core::SafeSaver::Result::SavedClean)
        m_lastCopyPath = path;   // 「保存副本后分享…」分享的就是这份
    switch (result) {
    case core::SafeSaver::Result::SavedKeptShooting:
        notify(
            qtTrId("已保存（保留拍摄参数，隐私元数据已清除）: %1")
                .arg(QFileInfo(path).fileName()));
        break;
    case core::SafeSaver::Result::SavedClean:
        notify(
            qtTrId("已保存（隐私元数据已清除）: %1")
                .arg(QFileInfo(path).fileName()));
        break;
    case core::SafeSaver::Result::Failed:
        QMessageBox::warning(this, qtTrId("保存失败"),
                             qtTrId("无法写入文件：%1").arg(path));
        return false;
    }
    const bool savedCurrent = m_editorSession->markSaved(expected, doc->stateRevision());
    noteSavedTo(path);
    refreshUndoActions();
    return savedCurrent;
}

void MainWindow::onPrint() {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    if (deferIfScanning([this]() { onPrint(); })) return;   // T9.2:多版/联系表要全量清单
    // P23 自绘打印工作台：单张=每页一图；多版/联系表填充当前浏览清单
    // （navigator 有序快照，含排序/过滤）。
    QStringList paths = m_ctx->navigator() ? m_ctx->navigator()->entries()
                                           : QStringList{};
    int currentIndex = m_ctx->navigator() ? m_ctx->navigator()->index() : 0;
    if (paths.isEmpty()) {
        paths = {doc->currentPath()};
        currentIndex = 0;
    }
    // 当前图使用完整编辑结果和显示朝向（含动画当前帧），其余从文件读。
    const auto full = ensureFullOrientedCurrentImage();
    if (!full.fullAvailable) return;
    const QImage shown = full.image;
    // F06：优先级「上次值(print/last) > 设置页默认(print/default) > 出厂」。
    // baseline 同时作为工作台「恢复默认」的回退基线（片2）。
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    PrintPreviewDialog::Options baseline =
        cfg ? loadPrintOptions(*cfg, QStringLiteral("print/default/"))
            : PrintPreviewDialog::Options{};
    PrintPreviewDialog::Options initial =
        cfg ? loadPrintOptions(*cfg, QStringLiteral("print/last/"), baseline)
            : baseline;
    PrintPreviewDialog dlg(paths, std::max(0, currentIndex), shown,
                           initial, baseline, this);
    if (dlg.exec() == QDialog::Accepted && cfg)
        savePrintOptions(*cfg, dlg.options());   // 存回 print/last/
}

void MainWindow::onShareCurrent() {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen() || !m_editorSession || m_editorSession->path().isEmpty())
        return;
    if (m_editPromptActive || m_saveInProgress) return;
    if (!m_editorSession->isModified()) {
        shareFile(m_editorSession->path());
        return;
    }
    // B3-12:分享走的是磁盘上的原文件,编辑不会跟着走——先说清楚,给三个去向。
    // 设计稿正文与「想带上编辑…」附注不写(规则 6:三个按钮已经说明)。
    enum { Cancel = 0, ShareOriginal = 1, CopyImage = 2, SaveThenShare = 3 };
    BrandDialog::Frame frame;
    frame.title = qtTrId("分享");
    frame.heading = qtTrId("分享的是磁盘上的原文件");
    frame.iconId = QStringLiteral("share");
    frame.tone = BrandDialog::Tone::Warning;
    frame.width = 560;
    frame.part = QStringLiteral("shareEdited");
    ChoiceDialog dialog(
        frame,
        {{qtTrId("仍分享原文件"), BrandDialog::ButtonKind::Secondary,
          QStringLiteral("shareOriginal"), ShareOriginal, true},
         {qtTrId("复制图像"), BrandDialog::ButtonKind::Secondary, QStringLiteral("shareCopyImage"),
          CopyImage},
         {qtTrId("保存副本后分享…"), BrandDialog::ButtonKind::Primary,
          QStringLiteral("shareSavedCopy"), SaveThenShare}},
        chromeThemeMode(), this);
    dialog.setObjectName(QStringLiteral("shareEditedDialog"));
    switch (dialog.exec()) {
    case ShareOriginal: shareFile(m_editorSession->path()); break;
    case CopyImage:     onCopyImage(); break;
    case SaveThenShare:
        if (saveCurrentCopy() && !m_lastCopyPath.isEmpty()) shareFile(m_lastCopyPath);
        break;
    default: break;
    }
}

void MainWindow::shareFile(const QString& path) {
    if (!m_windowsShareController)
        m_windowsShareController = std::make_unique<WindowsShareController>();

    QString errorMessage;
    if (!m_windowsShareController->showShareUI(
            static_cast<quintptr>(winId()), path, &errorMessage)) {
        QMessageBox::warning(this, qtTrId("分享失败"),
                             errorMessage.isEmpty()
                                 ? qtTrId("无法打开 Windows 分享")
                                 : errorMessage);
    }
}

void MainWindow::onOpenWithCurrent() {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const QString path = doc && doc->isOpen() && m_editorSession
        ? m_editorSession->path()
        : m_lastOpenPath;
    if (path.isEmpty()) return;

    QString errorMessage;
    if (!WindowsOpenWithController::show(static_cast<quintptr>(winId()), path,
                                         &errorMessage)) {
        QMessageBox::warning(this, qtTrId("打开方式"),
                             errorMessage.isEmpty()
                                 ? qtTrId("无法打开打开方式窗口")
                                 : errorMessage);
    }
}

void MainWindow::onRevealCurrentInExplorer() {
    if (m_revealInExplorerInFlight) return;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const QString path = doc && doc->isOpen() && m_editorSession
        ? m_editorSession->path()
        : m_lastOpenPath;
    if (path.isEmpty()) return;

    m_revealInExplorerInFlight = true;
    if (m_revealInExplorerAct) m_revealInExplorerAct->setEnabled(false);

    auto* watcher = new QFutureWatcher<WindowsFileExplorerResult>(this);
    m_fileExplorerWatcher = watcher;
    connect(watcher, &QFutureWatcher<WindowsFileExplorerResult>::finished,
            this, [this, watcher]() {
                const WindowsFileExplorerResult result = watcher->result();
                if (m_fileExplorerWatcher == watcher) m_fileExplorerWatcher = nullptr;
                watcher->deleteLater();
                m_revealInExplorerInFlight = false;
                auto* doc = m_ctx ? m_ctx->document() : nullptr;
                if (m_revealInExplorerAct)
                    m_revealInExplorerAct->setEnabled(
                        doc && doc->isOpen() && m_editorSession &&
                        !m_editorSession->path().isEmpty());
                if (!result.opened) {
                    QMessageBox::warning(this, qtTrId("在资源管理器中显示"),
                                         result.errorMessage.isEmpty()
                                             ? qtTrId("无法打开文件资源管理器")
                                             : result.errorMessage);
                }
            });
    watcher->setFuture(WindowsFileExplorerController::open(path));
}

void MainWindow::onSetLockScreenBackground() {
    if (m_lockScreenInFlight) return;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;

    // Lock-screen output is a pixel export, so do not silently use a
    // thumbnail/preview when the full current frame is unavailable.
    const auto full = ensureFullOrientedCurrentImage();
    if (!full.fullAvailable) return;
    QImage image = full.image;
    if (image.isNull()) {
        QMessageBox::warning(this, qtTrId("设置锁屏背景失败"),
                             qtTrId("当前没有可用图像"));
        return;
    }

    if (!m_windowsLockScreenController)
        m_windowsLockScreenController = std::make_unique<WindowsLockScreenController>();

    m_lockScreenInFlight = true;
    if (m_lockScreenAct) m_lockScreenAct->setEnabled(false);
    auto* watcher = new QFutureWatcher<WindowsLockScreenResult>(this);
    m_lockScreenWatcher = watcher;
    connect(watcher, &QFutureWatcher<WindowsLockScreenResult>::finished,
            this, [this, watcher]() {
                const WindowsLockScreenResult result = watcher->result();
                if (m_lockScreenWatcher == watcher) m_lockScreenWatcher = nullptr;
                watcher->deleteLater();
                m_lockScreenInFlight = false;
                if (m_lockScreenAct) {
                    auto* doc = m_ctx ? m_ctx->document() : nullptr;
                    m_lockScreenAct->setEnabled(
                        doc && doc->isOpen() && m_wallpaperMenu && m_wallpaperMenu->isEnabled());
                }
                if (!result.changed) {
                    QMessageBox::warning(
                        this, qtTrId("设置锁屏背景失败"),
                        result.errorMessage.isEmpty()
                            ? qtTrId("无法设置 Windows 锁屏背景")
                            : result.errorMessage);
                    return;
                }
                notify(qtTrId("已设为 Windows 锁屏背景"));
            });
    watcher->setFuture(m_windowsLockScreenController->setImage(std::move(image)));
}

void MainWindow::onQuickSaveTo(const QString& suffix) {
    if (m_editPromptActive || m_saveInProgress) return;
    const QPointer<MainWindow> self(this);
    const bool previous = std::exchange(m_saveInProgress, true);
    if (m_pixelResidency) m_pixelResidency->cancel();
    const auto saveGuard = qScopeGuard([self, previous] {
        if (self) {
            self->m_saveInProgress = previous;
            self->updatePixelResidency();
        }
    });
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    // 与安全另存一致;R1/T2.4:像素外流先过全尺寸保证。
    const auto full = ensureFullCurrentImage();
    if (!full.fullAvailable) return;
    const QImage img = full.image;
    if (img.isNull()) return;
    const auto expected = full.version;

    // Quick-save is intentionally dialog-free. Preserve that contract while
    // preventing JPG from revealing hidden RGB behind a cutout: transparently
    // select PNG and report the format change in the completion message.
    QString outputSuffix = suffix;
    const bool changedToPng = !core::canExportWithoutDroppingAlpha(img, suffix);
    if (changedToPng) outputSuffix = QStringLiteral("png");

    const QFileInfo fi(doc->currentPath());
    QString dirPath = fi.absolutePath();
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    const QString mode = cfg
        ? cfg->get(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("same")).toString()
        : QStringLiteral("same");
    if (mode == QLatin1String("desktop")) {
        const QString desk = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
        if (!desk.isEmpty()) dirPath = desk;
    } else if (mode == QLatin1String("custom")) {
        const QString custom = cfg
            ? cfg->get(QStringLiteral("ui/quickSaveDirPath"), QString{}).toString()
            : QString{};
        if (!custom.isEmpty() && QDir(custom).exists()) dirPath = custom;   // 失效则回退同目录
    }

    // A5 覆盖前确认:目标同名已存在且开关开(默认)→ 三选(覆盖/保留两者/
    // 取消);关闭开关或无同名 → 维持 P10 契约(自动让位,永不覆盖)。
    const QString target = QDir(dirPath).absoluteFilePath(
        fi.completeBaseName() + QLatin1Char('.') + outputSuffix);
    const bool confirmOverwrite = !cfg
        || cfg->get(QStringLiteral("ui/general/confirmOverwrite"), true).toBool();
    QString saved;
    bool cancelled = false;
    if (QFileInfo::exists(target) && confirmOverwrite) {
        // B2-11 同名冲突框:右卡是内存里待保存的这张(编辑结果),不是盘上的原文件。
        ConflictDialog::Spec spec;
        spec.folder = dirPath;
        spec.existing = {qtTrId("目标文件夹中已有"), target, {}, {}};
        spec.incoming = {qtTrId("正在保存"), {}, img, QFileInfo(target).fileName()};
        ConflictDialog box(spec, chromeThemeMode(), this);
        box.setObjectName(QStringLiteral("quickSaveOverwriteBox"));
        box.exec();
        if (!m_editorSession->isCurrent(expected, doc->stateRevision())) return;
        switch (box.choice()) {
        case ConflictDialog::Choice::Overwrite:
            saved = core::QuickSaver::saveTo(img, target);
            break;
        case ConflictDialog::Choice::KeepBoth:
            saved = core::QuickSaver::save(
                img, dirPath, fi.completeBaseName(), outputSuffix);
            break;
        case ConflictDialog::Choice::Cancel:
            cancelled = true;
            break;
        }
    } else {
        saved = core::QuickSaver::save(
            img, dirPath, fi.completeBaseName(), outputSuffix);
    }
    if (cancelled) return;
    if (!saved.isEmpty()) {
        m_editorSession->markSaved(expected, doc->stateRevision());
        noteSavedTo(saved);
        refreshUndoActions();
        notify(
            (changedToPng
                 ? qtTrId("当前图片含透明背景，已改存 PNG: %1")
                 : qtTrId("已快速另存: %1"))
                .arg(QDir::toNativeSeparators(saved)));
    }
    else
        QMessageBox::warning(this, qtTrId("保存失败"),
                             qtTrId("无法写入目录：%1").arg(dirPath));
}

// A5:删除当前图。回收站(默认,可还原)或永久删除按 ui/general/deleteMode;
// 先关文档释放句柄与缓存,删除后 navigator refresh 取最近邻续看,
// 目录已空则停在欢迎屏。失败则重开原图并提示。
void MainWindow::onDeleteCurrent() {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    const QString path = doc->currentPath();
    if (path.isEmpty() || !QFileInfo::exists(path)) return;
    if (m_editPromptActive || m_saveInProgress || m_editorSourceChanging) return;

    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    const bool permanent = cfg
        && cfg->get(QStringLiteral("ui/general/deleteMode"),
                    QStringLiteral("trash")).toString()
               == QLatin1String("permanent");
    // B2-11:永久删除一律确认(默认取消);移到回收站默认确认,可「不再询问」。
    // B3-12:有未保存的编辑时同一个确认里附注「一并丢弃」(不再先弹一次保存提示),
    // 勾过「不再询问」也照样确认。
    const bool edited = m_editorSession->isModified();
    if (!confirmFileDelete(this, chromeThemeMode(), {QFileInfo(path).fileName()},
                           permanent, cfg, edited))
        return;

    doc->close();            // 释放解码器/动画对文件的占用(Windows 删除前提)
    doc->invalidate(path);   // 缓存帧一并作废
    auto complete = [this, path, permanent](bool ok) {
        auto* currentDoc = m_ctx ? m_ctx->document() : nullptr;
        if (!ok) {
            QMessageBox::warning(this, qtTrId("删除失败"),
                                 qtTrId("无法删除：%1")
                                     .arg(QDir::toNativeSeparators(path)));
            // 重试期用户可能已打开别的文档，不覆盖其新选择。
            if (currentDoc && !currentDoc->isOpen() && QFileInfo::exists(path))
                openPath(path);
            return;
        }

        notify(
            permanent ? qtTrId("已永久删除: %1").arg(QFileInfo(path).fileName())
                      : qtTrId("已移入回收站: %1").arg(QFileInfo(path).fileName()));
        // 只在文档仍为本次操作留下的关闭态时自动跳到近邻。
        if (currentDoc && !currentDoc->isOpen()) {
            if (auto* nav = m_ctx ? m_ctx->navigator() : nullptr) {
                nav->refresh();
                const QString next = nav->currentPath();
                if (!next.isEmpty()) openPath(next);
            }
        }
    };

    // 短暂句柄占用最多等待约 1s，期间事件循环仍可响应。
    auto attempt = [path, permanent] {
        return permanent ? QFile::remove(path) : QFile::moveToTrash(path);
    };
    if (attempt()) {
        complete(true);
        return;
    }
    statusBar()->showMessage(qtTrId("正在等待文件释放…"));
    scheduleFileOperationRetries(this, 9, std::move(attempt), std::move(complete));
}

// 片F2a:重命名当前文件(F2)。RenameDialog 预填主干并全选;校验空名/
// 非法字符/同名(P10「永不覆盖」契约:同名一律拒绝,仅大小写调整放行)。
// 执行对齐 A5:先关文档释放句柄,QFile::rename 带短重试,失败重开原图;
// 成功无缝切到新路径——P13d 视图记忆先迁移到新键,opened 事件里
// restoreViewState(新路径) 命中,缩放/朝向跨重命名保持。
void MainWindow::onRenameCurrent() {
    if (m_editPromptActive || m_saveInProgress) return;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    const QString path = doc->currentPath();
    if (path.isEmpty() || !QFileInfo::exists(path)) return;
    const auto expected = m_editorSession->version();

    const QFileInfo fi(path);
    // B2-11:品牌重命名框。只改主干,扩展名固定(改扩展名不会转换格式);空名 / 非法
    // 字符 / 结尾点 / 保留设备名即时提示,同名(含大小写敏感目录)在按「重命名」时查,
    // 不合法就留在框里改——都在关文档前拦下(P10「永不覆盖」契约不变)。
    RenameDialog dlg(path, chromeThemeMode(), this);
    dlg.setObjectName(QStringLiteral("renameInputDialog"));
    if (dlg.exec() != QDialog::Accepted) return;
    const QString newName = dlg.newFileName();
    if (newName == fi.fileName()) return;   // 名字未变:静默返回
    const QString newPath = fi.absolutePath() + QLatin1Char('/') + newName;

    if (!m_editorSession->isCurrent(expected, doc->stateRevision())
        || !confirmLeaveEditedImage()) return;
    // P13d:把当前视图状态先记到新路径键下(记忆迁移;开关关闭时为 no-op)。
    if (m_view) m_view->rememberViewState(newPath);
    doc->close();            // 释放解码器/动画对文件的占用(Windows 改名前提)
    doc->invalidate(path);   // 旧路径缓存帧作废
    auto complete = [this, path, newPath, oldName = fi.fileName(), newName](bool ok) {
        auto* currentDoc = m_ctx ? m_ctx->document() : nullptr;
        if (!ok) {
            QMessageBox::warning(this, qtTrId("重命名失败"),
                                 qtTrId("无法重命名：%1")
                                     .arg(QDir::toNativeSeparators(path)));
            if (currentDoc && !currentDoc->isOpen() && QFileInfo::exists(path))
                openPath(path);
            return;
        }
        notify(
            qtTrId("已重命名: %1 → %2").arg(oldName, newName));
        // 最近文件旧条目由其自然失效，openPath 会记录新路径。
        if (currentDoc && !currentDoc->isOpen())
            openPath(newPath);
    };
    auto attempt = [path, newPath] { return QFile::rename(path, newPath); };
    if (attempt()) {
        complete(true);
        return;
    }
    statusBar()->showMessage(qtTrId("正在等待文件释放…"));
    scheduleFileOperationRetries(this, 9, std::move(attempt), std::move(complete));
}

void MainWindow::onCopyToFolder() { runTransferDialog(false); }

void MainWindow::onMoveToFolder() {
    if (m_editPromptActive || m_saveInProgress) return;
    runTransferDialog(true);
}

// B2-11:复制 / 移动共用一个对话框(分段切换),列出最近目标(轮流整理到同几个相册
// 目录是主用法,存 ui/file/recentTargetDirs)。压缩包内只能复制(当前图是临时副本)。
// 移动的前置条件(没有进行中的编辑提示 / 保存)按确认时选中的操作再查一次:从「复制」
// 打开再切到「移动」也不能绕过。
void MainWindow::runTransferDialog(bool move) {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    const QString src = doc->currentPath();
    if (src.isEmpty()) return;
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    const QFileInfo si(src);
    TransferDialog::Spec spec;
    spec.names = {si.fileName()};
    spec.sourceDir = si.absolutePath();
    spec.allowMove = m_moveToAct && m_moveToAct->isEnabled();
    spec.move = move;
    spec.targets = recentTransferTargets(cfg, spec.sourceDir);
    TransferDialog dlg(spec, chromeThemeMode(), this);
    if (dlg.exec() != QDialog::Accepted) return;
    // 对话框开着时当前图可能已换(外部删除 / 监视刷新):不对另一张图动手。
    if (!doc->isOpen() || doc->currentPath() != src) return;
    const QString dir = dlg.targetDir();
    rememberTransferTarget(cfg, dir);
    if (dlg.isMove()) {
        if (m_editPromptActive || m_saveInProgress || !m_moveToAct || !m_moveToAct->isEnabled())
            return;
        moveCurrentTo(dir);
    } else {
        copyCurrentTo(dir);
    }
}

// 片F2b:目标目录守卫——不存在或就是源所在目录时提示并拒绝,复制/移动
// 共用。Codex 中级修正:用 canonicalFilePath 比较真实目录(解析符号链接/
// junction/短路径别名),canonical 失败保守拒绝;目标为源的子目录是合法
// 场景(移动到子相册),不禁。
bool MainWindow::guardTransferDir(const QString& dirPath, const QFileInfo& srcInfo,
                                  const QString& opTitle) {
    if (dirPath.isEmpty() || !QDir(dirPath).exists()) {
        QMessageBox::warning(this, opTitle,
            qtTrId("目标文件夹不存在：%1").arg(QDir::toNativeSeparators(dirPath)));
        return false;
    }
    const QString dstCanon    = QFileInfo(dirPath).canonicalFilePath();
    const QString srcDirCanon = QFileInfo(srcInfo.absolutePath()).canonicalFilePath();
    if (dstCanon.isEmpty() || srcDirCanon.isEmpty()
        || QString::compare(dstCanon, srcDirCanon, Qt::CaseInsensitive) == 0) {
        QMessageBox::warning(this, opTitle,
            qtTrId("目标就是当前图片所在的文件夹。"));
        return false;
    }
    return true;
}

namespace {

// 片F2b(Codex 高危修正):覆盖前把旧目标让位为同目录临时备份,返回备份
// 路径,失败空串。新内容写成后调用方删备份;写失败则还原,旧目标全程不丢。
// 备份名带非图片后缀,不会被目录导航/缩略图收录。
QString backupAside(const QString& target) {
    const QFileInfo ti(target);
    QString bak;
    for (int n = 0; ; ++n) {
        bak = ti.absolutePath() + QStringLiteral("/.") + ti.fileName()
              + QStringLiteral(".janus-bak") + (n ? QString::number(n) : QString{});
        if (!QFileInfo::exists(bak)) break;
    }
    return QFile::rename(target, bak) ? bak : QString{};
}

}  // namespace

// 片F2b:同名冲突解析,复用 P10/A5 语义。无冲突直接返回目标;有冲突且
// confirmOverwrite 开(默认)→ 三选:覆盖(置 *overwrite,盘面动作由调用方
// 以备份让位方式执行)/保留两者(QuickSaver 让位命名)/取消;开关关 →
// 自动让位,维持「永不覆盖」契约。看图窗打开的文件必有注册后缀,
// resolveOutputPath 的 baseName+"."+suffix 拼接前提成立。
QString MainWindow::resolveTransferTarget(const QString& dirPath,
                                          const QFileInfo& srcInfo,
                                          bool move, bool* overwrite) {
    if (overwrite) *overwrite = false;
    const QString target = QDir(dirPath).absoluteFilePath(srcInfo.fileName());
    if (!QFileInfo::exists(target)) return target;
    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    const bool confirmOverwrite = !cfg
        || cfg->get(QStringLiteral("ui/general/confirmOverwrite"), true).toBool();
    if (!confirmOverwrite)
        return core::QuickSaver::resolveOutputPath(
            dirPath, srcInfo.completeBaseName(), srcInfo.suffix());
    // B2-11 同名冲突:两张卡片对照已有文件与正在复制 / 移动的文件(缩略、尺寸、
    // 大小、时间),默认保留两者。单个文件没有「全部」两键。
    ConflictDialog::Spec spec;
    spec.folder = dirPath;
    spec.existing = {qtTrId("目标文件夹中已有"), target, {}, {}};
    spec.incoming = {move ? qtTrId("正在移动") : qtTrId("正在复制"), srcInfo.filePath(), {}, {}};
    ConflictDialog box(spec, chromeThemeMode(), this);
    box.setObjectName(QStringLiteral("fileOpsOverwriteBox"));
    box.exec();
    switch (box.choice()) {
    case ConflictDialog::Choice::Overwrite:
        if (overwrite) *overwrite = true;
        return target;
    case ConflictDialog::Choice::KeepBoth:
        return core::QuickSaver::resolveOutputPath(
            dirPath, srcInfo.completeBaseName(), srcInfo.suffix());
    case ConflictDialog::Choice::Cancel:
        break;
    }
    return {};   // 取消
}

// 片F2b:复制当前图到 dirPath。源不动,看图窗停留在原图,仅状态栏提示。
// 覆盖走「备份让位→copy→成功删备份/失败还原」,任何失败旧目标不丢
// (Codex 高危修正:此前先删目标,copy 失败即数据丢失)。
bool MainWindow::copyCurrentTo(const QString& dirPath) {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return false;
    const QString src = doc->currentPath();
    if (src.isEmpty() || !QFileInfo::exists(src)) return false;
    const QFileInfo si(src);
    if (!guardTransferDir(dirPath, si, qtTrId("复制到文件夹"))) return false;
    bool overwrite = false;
    const QString target = resolveTransferTarget(dirPath, si, false, &overwrite);
    if (target.isEmpty()) return false;   // 取消
    QString backup;
    if (overwrite) {
        backup = backupAside(target);
        if (backup.isEmpty()) {
            QMessageBox::warning(this, qtTrId("覆盖失败"),
                qtTrId("无法覆盖：%1").arg(QDir::toNativeSeparators(target)));
            return false;
        }
    }
    const bool ok = QFile::copy(src, target);
    if (ok) {
        // 删不掉备份也无数据风险(备份仍在盘上),静默留给用户处理。
        if (!backup.isEmpty()) QFile::remove(backup);
    } else if (!backup.isEmpty()) {
        QFile::rename(backup, target);   // 还原旧目标
    }
    if (!ok) {
        QMessageBox::warning(this, qtTrId("复制失败"),
            qtTrId("无法复制到：%1").arg(QDir::toNativeSeparators(target)));
        return false;
    }
    notify(
        qtTrId("已复制到: %1").arg(QDir::toNativeSeparators(target)));
    return true;
}

// 片F2b:移动当前图到 dirPath。冲突解析同复制,覆盖走备份让位(见
// copyCurrentTo,Codex 高危修正);执行对齐 A5 删除:先关文档释放句柄,
// 同卷 QFile::rename 原子秒完,跨卷/占用回退 copy+remove(删源带短重试,
// 仍失败回滚副本并验证结果,回滚也失败时明示两处并存;Codex 中级修正);
// 失败还原备份并重开原图,成功 navigator refresh 取最近邻续看(目录空则
// 停欢迎屏)。
bool MainWindow::moveCurrentTo(const QString& dirPath) {
    if (m_editPromptActive || m_saveInProgress) return false;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return false;
    const QString src = doc->currentPath();
    if (src.isEmpty() || !QFileInfo::exists(src)) return false;
    const auto expected = m_editorSession->version();
    const QFileInfo si(src);
    if (!guardTransferDir(dirPath, si, qtTrId("移动到文件夹"))) return false;
    bool overwrite = false;
    const QString target = resolveTransferTarget(dirPath, si, true, &overwrite);
    if (target.isEmpty()) return false;
    if (!m_editorSession->isCurrent(expected, doc->stateRevision())
        || !confirmLeaveEditedImage()) return false;
    QString backup;
    if (overwrite) {
        // 备份让位在关文档前做(纯目标侧操作):失败即中止,源侧零扰动。
        backup = backupAside(target);
        if (backup.isEmpty()) {
            QMessageBox::warning(this, qtTrId("覆盖失败"),
                qtTrId("无法覆盖：%1").arg(QDir::toNativeSeparators(target)));
            return false;
        }
    }

    // P13d:视图记忆迁移到新位置键(之后从新路径打开可还原;开关关闭 no-op)。
    if (m_view) m_view->rememberViewState(target);
    doc->close();            // 释放解码器/动画对文件的占用(Windows 移动前提)
    doc->invalidate(src);    // 旧路径缓存帧作废
    auto complete = [this, src, target, backup](bool ok, bool rollbackCopy) {
        // 跨卷 copy 已成但删源失败：回滚我们刚创建的副本。
        const bool strayCopy = !ok && rollbackCopy && !QFile::remove(target);
        auto* currentDoc = m_ctx ? m_ctx->document() : nullptr;
        if (!ok) {
            if (!backup.isEmpty() && !strayCopy)
                QFile::rename(backup, target);   // 还原被让位的旧目标
            QMessageBox::warning(this, qtTrId("移动失败"),
                strayCopy
                    ? qtTrId("源文件未能删除，且目标处已留下副本：%2%1%2"
                             "请手动清理其一。")
                          .arg(QDir::toNativeSeparators(target),
                               QStringLiteral("\n"))
                    : qtTrId("无法移动到：%1")
                          .arg(QDir::toNativeSeparators(target)));
            if (currentDoc && !currentDoc->isOpen() && QFileInfo::exists(src))
                openPath(src);
            return;
        }

        if (!backup.isEmpty()) QFile::remove(backup);   // 删不掉也无数据风险,静默
        notify(
            qtTrId("已移动到: %1").arg(QDir::toNativeSeparators(target)));
        if (currentDoc && !currentDoc->isOpen()) {
            if (auto* nav = m_ctx ? m_ctx->navigator() : nullptr) {
                nav->refresh();   // 重扫源目录,游标取最近邻
                const QString next = nav->currentPath();
                if (!next.isEmpty()) openPath(next);
            }
        }
    };

    if (QFile::rename(src, target)) {
        complete(true, false);
        return true;
    }

    // 跨卷或短暂占用：copy 走读共享通常可成，再删源。
    if (!QFile::copy(src, target)) {
        complete(false, false);
        return false;
    }
    if (QFile::remove(src)) {
        complete(true, false);
        return true;
    }

    statusBar()->showMessage(qtTrId("正在等待文件释放…"));
    scheduleFileOperationRetries(
        this, 9, [src] { return QFile::remove(src); },
        [complete = std::move(complete)](bool removed) mutable {
            complete(removed, !removed);
        });
    return true;   // 操作已接受，最终结果由异步回调报告
}

void MainWindow::wireBusSubscriptions() {
    auto* bus = m_ctx ? m_ctx->eventBus() : nullptr;
    if (!bus) return;
    QPointer<MainWindow> self(this);
    auto forward = [self](const QString& topic) {
        return [self, topic](const QVariantMap& payload) {
            if (!self) return;
            QMetaObject::invokeMethod(self.data(), "onDocumentEvent", Qt::QueuedConnection,
                                      Q_ARG(QString, topic), Q_ARG(QVariantMap, payload));
        };
    };
    bus->subscribe(QString::fromUtf8(janus::core::topics::kDocumentOpened),
                   forward(QString::fromUtf8(janus::core::topics::kDocumentOpened)));
    bus->subscribe(QString::fromUtf8(janus::core::topics::kDocumentLoading),
                   forward(QString::fromUtf8(janus::core::topics::kDocumentLoading)));
    bus->subscribe(QString::fromUtf8(janus::core::topics::kDocumentClosed),
                   forward(QString::fromUtf8(janus::core::topics::kDocumentClosed)));
    bus->subscribe(QString::fromUtf8(janus::core::topics::kDocumentError),
                   forward(QString::fromUtf8(janus::core::topics::kDocumentError)));

    // B2:跨层放映请求(收藏夹「放映收藏」/浏览器「放映选中」)。
    // payload: {paths: QStringList, startIndex: int 可选}。
    bus->subscribe(QString::fromUtf8(janus::core::topics::kSlideshowRequested),
                   [self](const QVariantMap& payload) {
                       if (!self) return;
                       const QStringList paths =
                           payload.value(QStringLiteral("paths")).toStringList();
                       const int start =
                           payload.value(QStringLiteral("startIndex"), 0).toInt();
                       QMetaObject::invokeMethod(self.data(), [self, paths, start] {
                           if (!self) return;
                           self->startSlideshow(paths, start);
                       }, Qt::QueuedConnection);
                   });

    // B1/D9:收藏变化(含插件卸载时的清空广播)→ 放映窗 ★ 态即时刷新。
    bus->subscribe(QStringLiteral("favorites.changed"),
                   [self](const QVariantMap&) {
                       if (!self) return;
                       QMetaObject::invokeMethod(self.data(), [self] {
                           if (self && self->m_slideshow)
                               self->m_slideshow->refreshFavoritesState();
                       }, Qt::QueuedConnection);
                   });

    // T9.2:目录后台扫描完成 → 全量刷新/pending 多图动作/预读补做/
    // 目录 seed 开首图(navigator 在 GUI 线程发布,仍走 queued 与其余
    // 订阅同规防重入)。
    bus->subscribe(QString::fromUtf8(janus::core::topics::kDirectoryScanCompleted),
                   [self](const QVariantMap& payload) {
                       if (!self) return;
                       QMetaObject::invokeMethod(self.data(), [self, payload] {
                           if (self) self->onDirectoryScanCompleted(payload);
                       }, Qt::QueuedConnection);
                   });

    // B3:编辑对话框「应用并另存为…」→ 对当前(已应用)图走安全另存为。
    bus->subscribe(QString::fromUtf8(janus::core::topics::kSaveAsRequested),
                   [self](const QVariantMap& payload) {
                       if (!self) return;
                       const auto version = payload.value(QStringLiteral("editorVersion"))
                                                .value<janus::core::EditorVersion>();
                       QMetaObject::invokeMethod(self.data(), [self, version] {
                           if (!self) return;
                           auto* doc = self->m_ctx ? self->m_ctx->document() : nullptr;
                           if (doc && self->m_editorSession->isCurrent(version, doc->stateRevision()))
                               self->onSafeSaveAs();
                       }, Qt::QueuedConnection);
                   });

    // B2-10:后台任务(批量处理)进度——运行中切换模式时的任务卡与状态栏。
    bus->subscribe(QString::fromUtf8(janus::core::topics::kTaskProgress),
                   [self](const QVariantMap& payload) {
                       if (!self) return;
                       QMetaObject::invokeMethod(self.data(), [self, payload] {
                           if (self) self->onTaskProgress(payload);
                       }, Qt::QueuedConnection);
                   });

    // P08：运行时重绑命令快捷键。payload: {id, shortcut}，shortcut 空串=移除绑定。
    bus->subscribe(QStringLiteral("keybindings.changed"),
                   [self](const QVariantMap& payload) {
                       if (!self) return;
                       const QString id = payload.value(QStringLiteral("id")).toString();
                       const QString sc = payload.value(QStringLiteral("shortcut")).toString();
                       QMetaObject::invokeMethod(self.data(), [self, id, sc]() {
                           if (!self) return;
                           if (QAction* act = self->m_commandActions.value(id))
                               act->setShortcut(sc.isEmpty() ? QKeySequence()
                                                             : QKeySequence::fromString(sc));
                       }, Qt::QueuedConnection);
                   });
}

// 插件命令归组:落在 main_menu/plugins 顶层的命令按 com.janus.<插件> 前缀
// 查表映射到分类子锚点(动作段不参与);不在表内的(如第三方插件)保持顶层
// 直接可见。插件也可直接声明 main_menu/plugins/<组> 锚点命中同一分类。
// 分类子菜单在 buildMenus 预建。
static QString groupedPluginAnchor(const QString& commandId) {
    static const QHash<QString, QString> kGroupByPlugin = {
        {QStringLiteral("auto-enhance"), QStringLiteral("adjust")},
        {QStringLiteral("ai-matting"),   QStringLiteral("adjust")},
        {QStringLiteral("ai-upscale"),   QStringLiteral("adjust")},
        {QStringLiteral("ai-inpaint"),   QStringLiteral("adjust")},
        {QStringLiteral("ai-models"),    QStringLiteral("tools")},   // B7-T1
        {QStringLiteral("lens-correction"), QStringLiteral("adjust")},   // B7-T6
        {QStringLiteral("color-adjust"), QStringLiteral("adjust")},
        {QStringLiteral("filters"),      QStringLiteral("adjust")},
        {QStringLiteral("redeye"),       QStringLiteral("adjust")},
        {QStringLiteral("annotation"),   QStringLiteral("decorate")},
        {QStringLiteral("watermark"),    QStringLiteral("decorate")},
        {QStringLiteral("mosaic"),       QStringLiteral("decorate")},
        {QStringLiteral("frame"),        QStringLiteral("decorate")},
        {QStringLiteral("geometry"),     QStringLiteral("transform")},
        {QStringLiteral("resize"),       QStringLiteral("transform")},
        {QStringLiteral("convert"),      QStringLiteral("transform")},
        {QStringLiteral("magnifier"),    QStringLiteral("tools")},
        {QStringLiteral("keybindings"),  QStringLiteral("tools")},
        {QStringLiteral("batch"),        QStringLiteral("tools")},
        {QStringLiteral("screenshot"),   QStringLiteral("tools")},
        {QStringLiteral("ocr"),          QStringLiteral("tools")},
        {QStringLiteral("qrcode"),       QStringLiteral("tools")},
        {QStringLiteral("image-to-pdf"), QStringLiteral("tools")},
        {QStringLiteral("long-image-split"), QStringLiteral("tools")},   // F09/P26
        {QStringLiteral("collage"),          QStringLiteral("tools")},   // F10/P27
        {QStringLiteral("palette"),          QStringLiteral("tools")},   // B2-04:插件菜单顶层只留四组
    };
    const QStringList parts = commandId.split(QLatin1Char('.'));
    if (parts.size() < 3 || parts.at(0) != QLatin1String("com")
        || parts.at(1) != QLatin1String("janus"))
        return QStringLiteral("main_menu/plugins");
    const QString group = kGroupByPlugin.value(parts.at(2));
    if (group.isEmpty()) return QStringLiteral("main_menu/plugins");
    return QStringLiteral("main_menu/plugins/") + group;
}

void MainWindow::wireCommandRegistry() {
    auto* reg = m_ctx ? m_ctx->commands() : nullptr;
    if (!reg) return;
    QPointer<MainWindow> self(this);
    reg->onCommandRegistered([self](const janus::plugin::Command& cmd) {
        if (!self) return;
        const QString id       = cmd.id;
        const QString title    = cmd.title.isEmpty() ? cmd.id : cmd.title;
        QString anchor = cmd.anchor.isEmpty() ? QStringLiteral("main_menu/plugins") : cmd.anchor;
        if (anchor == QLatin1String("main_menu/plugins"))
            anchor = groupedPluginAnchor(cmd.id);   // 归组收纳,降低顶层密度
        const QString shortcut = cmd.shortcut;
        QMetaObject::invokeMethod(self.data(), [self, id, title, anchor, shortcut]() {
            if (!self) return;
            QMenu* menu = self->ensureMenuForAnchor(anchor);
            auto* act = new QAction(title, menu);
            if (QAction* slot = self->m_anchorSlots.value(menu))
                menu->insertAction(slot, act);
            else
                menu->addAction(act);
            // P08：配置覆盖优先于命令声明的快捷键（keybindings/overrides/<id>）。
            auto* cfg = self->m_ctx ? self->m_ctx->config() : nullptr;
            const QString effective = cfg
                ? cfg->get(QStringLiteral("keybindings/overrides/") + id, shortcut).toString()
                : shortcut;
            if (!effective.isEmpty())
                act->setShortcut(QKeySequence::fromString(effective));
            // 同 historyAct 先例：挂到主窗口，快捷键不依赖菜单弹出；无条件挂上，
            // 这样后续 keybindings.changed 重绑（含从无到有）也能生效。
            self->addAction(act);
            self->m_commandActions.insert(id, act);
            self->refreshModeTools();   // 模式专属工具按命令 id 后绑定
            if (self->m_quickEditActions.contains(id)) {
                QObject::connect(act, &QAction::changed, self.data(),
                                 &MainWindow::refreshQuickEditActions);
                self->refreshQuickEditActions();
            }
            QObject::connect(act, &QAction::triggered, self.data(),
                             [self, id]() { self->onPluginCommand(id); });
        }, Qt::QueuedConnection);
    });
    // 注销即清理菜单项:插件运行时卸载后不残留死项(点击会打到已卸载的
    // trigger)。与注册同为 queued,同一事件队列保序,先卸后装不串扰。
    // 已知窗口:若注销通知尚在队列时同 id 被重注册,take(id) 会摘到新 action。
    // 实际插件重载(unload→register)隔着完整 DLL 装卸,不会同批次交错;若未来
    // 支持热重载需引入注册代计数校验。
    reg->onCommandUnregistered([self](const QString& id) {
        if (!self) return;
        QMetaObject::invokeMethod(self.data(), [self, id]() {
            if (!self) return;
            if (QAction* act = self->m_commandActions.take(id)) {
                self->removeAction(act);   // 摘除窗口级快捷键挂载
                act->deleteLater();        // 析构时自动退出所有菜单
            }
            self->refreshQuickEditActions();
            self->refreshModeTools();
        }, Qt::QueuedConnection);
    });
}

void MainWindow::onPluginCommand(QString commandId) {
    if (m_ctx && m_ctx->commands()) m_ctx->commands()->trigger(commandId);
}

// R1/T3.1:延迟视觉块——150ms 到期(或画布本无帧时立即)才清屏+显示加载
// 指示。清屏用 ForReload 变体暂存视图前态(P13 锁定缩放在未预读命中路径
// 的既有语义,原样保留);读出/缩放%随旧帧一起保留到此刻才清。
void MainWindow::applyDeferredLoadingVisuals() {
    if (m_pendingLoadingPath.isEmpty()) return;
    if (m_statusBar) { m_statusBar->clearReadout(); m_statusBar->clearZoom(); }
    if (m_view) m_view->clearImageForReload();
    if (m_stateView)
        // S-STATES 片1:传全路径供加载卡统计行取真实文件大小。
        m_stateView->showLoading(QFileInfo(m_pendingLoadingPath).fileName(),
                                 m_pendingLoadingPath);
}

bool MainWindow::loadingStateVisibleForTest() const {
    return m_stateView && m_stateView->isVisible() &&
           m_stateView->currentKindForTest() == StateView::Kind::Loading;
}

bool MainWindow::canvasHasImageForTest() const {
    return m_view && !m_view->imageSize().isEmpty();
}

// ---- F18 片3c:APNG 异步解码单槽状态机(设计 §3.1,四审契约定案) ----
// 语义:opened 时静态首帧已显示(qpng 解默认图),全帧组帧投递 worker;
// 严格一个 active 任务 + 一个 latest-wins pending;所有世代失效点
// (opened/loading/closed/error/编辑冻结)自增计数并取消 active+清 pending;
// 完成回主线程按 世代+(size,mtime) 快照复核后才安装,安装即清撤销历史
// (动画不参与编辑撤销,与 QMovie 通道一致)。

namespace { std::atomic<int> s_apngDecodeDelayMs{0}; }   // E2E 世代用例注入

void MainWindow::setApngDecodeDelayForTest(int ms) {
    s_apngDecodeDelayMs.store(ms > 0 ? ms : 0, std::memory_order_relaxed);
}

void MainWindow::invalidateApngCandidate() {
    if (m_apngCancel) m_apngCancel->store(true);   // 取消 active(资源尽早让出)
    m_apngPending = ApngRequest{};                 // pending 一并作废
}

void MainWindow::startApngDecode(const QString& path) {
    // 快照一致性(二审中5 + 六审中1):(size,mtime) 在**请求时**一次捕获,
    // pending 排水沿用——延后捕获会让「首帧与动画同文件版本」在整个旧任务
    // 时长内失守。
    const QFileInfo fi(path);
    const ApngRequest req{path, fi.size(), fi.lastModified(), m_editorSession->version()};
    if (m_apngWatcher) {                 // active 在飞:latest-wins pending
        if (m_apngCancel) m_apngCancel->store(true);
        m_apngPending    = req;
        return;
    }
    launchApngTask(req);
}

void MainWindow::launchApngTask(const ApngRequest& req) {
    const auto version = req.version;
    const QString path = req.path;
    // 令牌每任务独立、worker 闭包共同持有(关窗后 worker 读令牌不悬挂,
    // 永不复位复用故旧任务不会错过取消)。
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    m_apngCancel = cancel;
    const qint64    size0  = req.size;
    const QDateTime mtime0 = req.mtime;
    const int delayMs = s_apngDecodeDelayMs.load(std::memory_order_relaxed);
    auto future = QtConcurrent::run(
        [path, cancel, delayMs]() -> janus::core::ApngResult {
            if (delayMs > 0) QThread::msleep(ulong(delayMs));
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) return {};
            // 读取前门禁(二审高2):限量读 64MB+1 判超限,不单信 size()
            // (防查后增长);GUI 线程不构造整文件快照。
            constexpr qint64 kMaxRead = 64LL * 1024 * 1024 + 1;
            const QByteArray data = f.read(kMaxRead);
            if (qint64(data.size()) >= kMaxRead) return {};
            return janus::core::decodeApng(data, cancel.get());
        });
    auto* watcher = new QFutureWatcher<janus::core::ApngResult>(this);
    m_apngWatcher = watcher;
    connect(watcher, &QFutureWatcher<janus::core::ApngResult>::finished, this,
            [this, watcher, version, path, size0, mtime0] {
        // takeResult 取走共享态里的结果(六审中2:result() 只拷贝,future
        // 驻留要等 deleteLater 才释放——pending 起飞前旧输出会与新任务
        // 分配重叠,突破单槽内存假设)。
        janus::core::ApngResult result = watcher->future().takeResult();
        watcher->deleteLater();
        if (m_apngWatcher == watcher) { m_apngWatcher = nullptr; m_apngCancel.reset(); }
        // pending 排水:其请求世代仍为当前才起飞(期间任何失效点都清过
        // pending);有 pending 即说明本结果已被更新请求取代,先释放再飞。
        if (!m_apngPending.path.isEmpty()) {
            const ApngRequest next = m_apngPending;
            m_apngPending = ApngRequest{};
            result = janus::core::ApngResult{};        // 旧驻留先归还(六审中2)
            auto* doc = m_ctx ? m_ctx->document() : nullptr;
            if (doc && m_editorSession->isCurrent(next.version, doc->stateRevision()))
                launchApngTask(next);
            return;
        }
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        if (!doc || !m_editorSession->isCurrent(version, doc->stateRevision())) return;
        if (!result.valid()) return;                   // 失败/超限:维持静显首帧
        const QFileInfo now(path);                     // 快照复核(请求时基准)
        if (now.size() != size0 || now.lastModified() != mtime0) return;
        if (!m_view) return;
        const QScopedValueRollback presenting(m_editorSourceChanging, true);
        if (m_pixelResidency) m_pixelResidency->cancel();
        m_view->setFrameSequence(std::move(result));
        // 与 QMovie 通道同语义:动画不参与编辑撤销,清空使动作置灰。
        m_editorSession->startAnimation(m_view->currentSourceImage(), version, doc->stateRevision());
        refreshUndoActions();
    });
    watcher->setFuture(future);
}

void MainWindow::onDocumentEvent(QString topic, QVariantMap payload) {
    using namespace janus::core;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const bool isClosed = topic == QString::fromUtf8(topics::kDocumentClosed);
    // Seed close accounting is event bookkeeping, including superseded events.
    const bool seedClosed = isClosed && m_seedClosesInFlight > 0;
    if (seedClosed) --m_seedClosesInFlight;
    const quint64 revision = payload.value(QStringLiteral("revision")).toULongLong();
    if (!doc || revision == 0 || revision != doc->stateRevision()) return;
    if (m_pixelResidency) m_pixelResidency->cancel();
    const auto residency = qScopeGuard([self = QPointer<MainWindow>(this)] {
        if (self) self->updatePixelResidency();
    });
    if (topic == QString::fromUtf8(topics::kDocumentOpened)) {
        // B11-03:托盘剪贴板卡的后续动作只认它自己那张图;先开了别的图(或没开成)就作废。
        if (!m_clipboardFollowUp.isEmpty()) {
            const QString opened = QDir::cleanPath(payload.value(QStringLiteral("path")).toString());
            const QString wanted = QDir::cleanPath(std::exchange(m_clipboardFollowUpPath, QString()));
            const QString followUp = std::exchange(m_clipboardFollowUp, QString());
            if (opened.compare(wanted, Qt::CaseInsensitive) == 0) {
                QTimer::singleShot(0, this, [this, followUp] {
                    if (followUp == QLatin1String("saveAs")) {
                        onSafeSaveAs();
                    } else if (QAction* annotate = m_commandActions.value(
                                   QStringLiteral("com.janus.annotation.workbench"))) {
                        annotate->trigger();
                    }
                });
            }
        }
        if (m_editorSession->version().document == revision
            && m_editorSession->state() == EditorSession::State::Ready) return;
        if (m_loadingDelayTimer) m_loadingDelayTimer->stop();   // R1/T3.1:到帧停表
        const QString path = payload.value(QStringLiteral("path")).toString();
        const janus::base::PerfContext perfContext{
            payload.value(QStringLiteral("perfOperationId")).toULongLong(),
            payload.value(QStringLiteral("perfParentId")).toULongLong()};
        janus::base::PerfScope presentScope("ui.document.present", perfContext);
        if (m_view) m_view->setPerfContextForDiagnostics(perfContext);
        // F18 片3c:世代失效点——换图后旧 APNG 解码结果不得安装。
        invalidateApngCandidate();
        // P13d:换图前记录旧图视图状态。缓存命中路径没有 kDocumentLoading,须在
        // 此兜底;未缓存路径由 loading 记录,此处视图已清、捕获无效自动跳过。
        const QString previouslyShown = m_editorSession->path();
        if (m_view) m_view->rememberViewState(previouslyShown);
        // F18 片1:动画探测抽出为可测函数(后缀过滤+格式分派细节见
        // AnimationProbe.cpp;qgif 去 imageCount 全文件扫描)。
        const AnimProbe probe = probeAnimation(path);
        const bool animated = probe == AnimProbe::QMovieBacked;
        bool restoredFromStash = false;
        int deferredTabPage = -1;
        {
            // Playback destruction and view replacement emit synchronous Qt
            // callbacks. Do not expose an editable half-installed source there.
            const QScopedValueRollback presenting(m_editorSourceChanging, true);
            if (m_pixelResidency) m_pixelResidency->cancel();
            if (m_view && previouslyShown != path) {
                if (m_proChannelCombo) { QSignalBlocker b(m_proChannelCombo); m_proChannelCombo->setCurrentIndex(0); }
                if (m_proExposureSlider) { QSignalBlocker b(m_proExposureSlider); m_proExposureSlider->setValue(0); }
                if (m_proExposureLabel) m_proExposureLabel->setText(QStringLiteral("0.0 EV"));
                m_view->setFloatPreviewOptions({}, false);
            }
            const auto presentDecoded = [this, doc] {
                if (auto* tiled = doc->currentIsDownscaled() ? dynamic_cast<IPyramidDocumentSession*>(doc) : nullptr) {
                    if (const auto pyramid = tiled->currentPyramid()) {
                        m_view->setPyramidImage(doc->currentImage(), pyramid);
                        return;
                    }
                }
                m_view->setImage(doc->currentImage(), !doc->currentIsDownscaled());
            };

            const bool restoringActiveTab =
                m_tabModel && m_pendingTabRestoreId != 0
                && m_tabModel->activeId() == m_pendingTabRestoreId;
            if (restoringActiveTab && m_pendingTabTargetPage > 0
                && doc->pageCount() > m_pendingTabTargetPage
                && doc->currentPage() != m_pendingTabTargetPage) {
                deferredTabPage = std::exchange(m_pendingTabTargetPage, -1);
            } else if (restoringActiveTab && m_pendingTabTargetPage >= 0) {
                m_pendingTabTargetPage = -1;
            }

            if (restoringActiveTab && deferredTabPage < 0) {
                auto& tab = m_tabModel->activeTab();
                if (tab.stashedEditor) {
                    const bool samePage = tab.stashedEditor->page() == doc->currentPage();
                    const bool sameFile = ViewerTabModel::normalizedPathKey(tab.stashedEditor->path())
                        == ViewerTabModel::normalizedPathKey(path);
                    const QFileInfo fi(path);
                    const bool diskUnchanged = tab.stashedEditor->isModified()
                        || (fi.exists() && fi.size() == tab.stashedFileSize
                            && fi.lastModified() == tab.stashedFileMtime);
                    if (samePage && sameFile && diskUnchanged
                        && tab.stashedEditor->adoptDocumentRevision(revision)) {
                        const auto snap = tab.stashedEditor->recoverableSnapshot(revision);
                        QImage restoredPixels = snap.image;
                        if (restoredPixels.isNull() && snap.backing) {
                            const auto mat = snap.materialize();
                            if (mat.succeeded()) restoredPixels = mat.image;
                        }
                        if (!restoredPixels.isNull()) {
                            m_editorSession->swapState(*tab.stashedEditor);
                            tab.stashedEditor.reset();
                            m_view->setImage(restoredPixels, snap.fullResolution);
                            if (tab.stashedHistory) {
                                if (m_editHistory) m_editHistory->restoreTabSnapshot(std::move(*tab.stashedHistory));
                                tab.stashedHistory.reset();
                            }
                            restoredFromStash = true;
                        }
                    }
                    if (!restoredFromStash) {
                        tab.stashedEditor.reset();
                        tab.stashedHistory.reset();
                    }
                }
            }

            if (!restoredFromStash) {
                if (animated) {
                    auto* movie = new QMovie(path);
                    if (movie->isValid())
                        m_view->setMovie(movie);
                    else {
                        delete movie;
                        presentDecoded();
                    }
                } else {
                    presentDecoded();
                }
                m_editorSession->opened(path, doc->currentPage(), doc->currentImage(),
                                        !doc->currentIsDownscaled(), revision);
                // Animation frames are tracked, but playback has no pixel history.
                if (animated && m_view->animPlayback())
                    m_editorSession->startAnimation(m_view->currentSourceImage(),
                                                    m_editorSession->version(), revision);
                // B7-T4:找上次的编辑记录。压缩包里的页是临时文件、动图没有像素编辑,只在本次会话里记。
                if (m_editHistory && deferredTabPage < 0) {
                    const bool persistable = !animated
                        && !(m_ctx->navigator() && m_ctx->navigator()->isArchiveContext());
                    if (m_editRestoreCancel) m_editRestoreCancel->store(true);
                    if (const auto record = m_editHistory->documentOpened(path, doc->currentPage(),
                                                                           currentEditorStateId(), persistable))
                        restoreEditRecord(*record);
                    else if (m_editHistory->staleRecord())
                        notify(qtTrId("这张图在外部被修改过，上次的编辑记录没有套用"));
                }
            }
        }
        refreshUndoActions();
        // F18 片3c:APNG 候选——静态首帧已显示(qpng 解默认图,无视觉
        // 空窗),全帧组帧投递 worker;完成按世代+文件快照复核后安装。
        // 安装前该图与普通静态图同语义(可编辑;编辑冻结会失效本候选)。
        if (probe == AnimProbe::ApngBacked && !restoredFromStash && deferredTabPage < 0)
            startApngDecode(path);
        if (m_stateView) m_stateView->clear();   // 露出画布
        // 会话恢复：仅当这是启动时记录的"最后文档"时施加一次。setOrientation 必须
        // 在 setZoom 之前——非 Fit 模式下 applyOrientation 会用当前缩放重排，先定朝向
        // 再定缩放才能得到正确结果。
        if (m_view && !m_pendingRestorePath.isEmpty() && path == m_pendingRestorePath) {
            m_view->setOrientation(m_pendingRotation, m_pendingFlipH, m_pendingFlipV);
            m_view->setZoom(m_pendingZoom);
            m_pendingRestorePath.clear();
        }
        // P13d:回看时还原该图记录的视图状态(优先于锁定沿用;无记录则维持
        // setImage 的锁定/默认结果)。启动首图记忆为空,不与会话恢复冲突。
        if (m_view) m_view->restoreViewState(path);
        if (m_tabModel && m_pendingTabRestoreId != 0
            && m_tabModel->activeId() == m_pendingTabRestoreId
            && deferredTabPage < 0) {
            m_pendingTabRestoreId = 0;
            const auto& tab = m_tabModel->activeTab();
            if (m_view && tab.hasViewState) {
                m_view->setOrientation(tab.rotation, tab.flipH, tab.flipV);
                if (tab.zoom > 0.0) m_view->setZoom(tab.zoom);
                const QRectF sr = m_view->sceneRect();
                if (sr.width() > 0.0 && sr.height() > 0.0) {
                    m_view->setCenter(QPointF(
                        sr.left() + tab.normalizedCenter.x() * sr.width(),
                        sr.top() + tab.normalizedCenter.y() * sr.height()));
                }
                if (tab.floatPreview.channel != PreviewChannel::Rgb
                    || std::abs(tab.floatPreview.exposureEv) > 1e-6) {
                    if (m_proChannelCombo) {
                        QSignalBlocker b(m_proChannelCombo);
                        const int cidx = m_proChannelCombo->findData(int(tab.floatPreview.channel));
                        if (cidx >= 0) m_proChannelCombo->setCurrentIndex(cidx);
                    }
                    if (m_proExposureSlider) {
                        QSignalBlocker b(m_proExposureSlider);
                        m_proExposureSlider->setValue(qRound(tab.floatPreview.exposureEv * 10.0));
                    }
                    if (m_proExposureLabel)
                        m_proExposureLabel->setText(
                            QStringLiteral("%1 EV").arg(tab.floatPreview.exposureEv, 0, 'f', 1));
                    m_view->setFloatPreviewOptions(tab.floatPreview, true);
                }
            }
        }
        // F35(§6-6):换图取消在途手势(清态不派发;派发侧快照比对是第二道)。
        if (m_view && previouslyShown != path) m_view->cancelGesture();
        updatePageUi();
        refreshProFormatBar();
        // T9.2 复核修正(中2):scanCompleted 时文档尚无有效帧而未排水的
        // pending 多图动作,在首图 opened 落定后排(画布已是新图)。
        drainPendingScanActions();
        // 原子持久化：path 与 zoom/rotation/flip 一起写，避免崩溃时两者错位。
        if (m_ctx && m_ctx->config()) {
            saveCurrentViewState();
            m_ctx->config()->sync();
        }
        // F21:archive 模式当前 path 是临时抽取文件。以 navigator 是否 archive 上下文
        // 判定(下用于最近文件/破坏性动作护栏/标题)。
        const bool inArchive =
            m_ctx && m_ctx->navigator() && m_ctx->navigator()->isArchiveContext();
        if (m_recent) {
            // 最近文件记**压缩包路径**(m_lastOpenPath)而非临时页——否则记的临时
            // 路径下次会话即失效(片3复审高)。
            m_recent->add(inArchive ? m_lastOpenPath : path);
            rebuildRecentMenu();
        }
        m_zoom = m_view->zoom();
        m_currentMeta = readImageMetadata(path);   // 打开时解析一次，状态栏/属性对话框复用
        // F21:archive 模式下当前图是**临时抽取副本**——删除/改名/移动/覆盖式保存
        // 作用于副本语义错误(设计 §6.4),禁用;复制到文件夹(导出包外)/另存为
        // (新文件)/复制文件/设壁纸仍允许。inArchive 已于上文最近文件处求得。
        if (m_propertiesAct)  m_propertiesAct->setEnabled(true);
        if (m_safeSaveAct)    m_safeSaveAct->setEnabled(true);
        if (m_metadataPrivacyAct)
            m_metadataPrivacyAct->setEnabled(!inArchive && janus::core::isLosslessMetadataFormat(path));
        if (m_quickSaveMenu)  m_quickSaveMenu->setEnabled(!inArchive);
        if (m_printAct)       m_printAct->setEnabled(true);
        if (m_shareAct)       m_shareAct->setEnabled(true);
        if (m_openWithAct)    m_openWithAct->setEnabled(true);
        if (m_revealInExplorerAct)
            m_revealInExplorerAct->setEnabled(!m_revealInExplorerInFlight);
        if (m_deleteAct)      m_deleteAct->setEnabled(!inArchive);
        if (m_renameAct)      m_renameAct->setEnabled(!inArchive);
        if (m_copyToAct)      m_copyToAct->setEnabled(true);
        if (m_moveToAct)      m_moveToAct->setEnabled(!inArchive);
        if (m_copyImageAct)   m_copyImageAct->setEnabled(true);   // 片F3
        if (m_copyFileAct)    m_copyFileAct->setEnabled(true);
        if (m_wallpaperMenu)  m_wallpaperMenu->setEnabled(true);  // 片F4
        if (m_lockScreenAct) m_lockScreenAct->setEnabled(!m_lockScreenInFlight);
        updateStatus();
        updateHud();
        syncThumbnails();
        // F21:archive 临时目录不可变,监控无意义,且其被清理时误触 refresh——跳过。
        if (!inArchive) watchCurrentDir();   // 任何方式打开文档都重新对齐目录监控
        if (inArchive) {
            // 标题「包名 — 原条目名」;去逻辑索引前缀 NNNNN_(§3.3:不暴露安全落盘
            // 前缀,片3复审中2)。
            QString entryName = QFileInfo(path).fileName();
            static const QRegularExpression kIdxPrefix(QStringLiteral("^\\d{5}_"));
            entryName.remove(kIdxPrefix);
            setWindowTitle(QStringLiteral("%1[*] — %2 — JanusPic")
                               .arg(m_ctx->navigator()->archiveDisplayName(), entryName));
        } else {
            setWindowTitle(QStringLiteral("%1[*] — JanusPic").arg(QFileInfo(path).fileName()));
        }
        if (deferredTabPage >= 0 && doc->isOpen()) {
            syncTabBarUi();
            doc->setCurrentPage(deferredTabPage);
        } else {
            captureActiveTabState(/*stashEditor=*/false);
            syncTabBarUi();
        }
        // 预读相邻帧，使后续 ←/→ 翻页瞬间显示。T9.2:扫描窗口 entries()
        // 只含 seed,预读无意义——跳过,scanCompleted 事件补做(一审高2
        // 「首轮错过」)。
        if (auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
            nav && !nav->isScanning())
            prefetchNeighbors();
    } else if (topic == QString::fromUtf8(topics::kDocumentLoading)) {
        const QString path = payload.value(QStringLiteral("path")).toString();
        // F18 片3c:世代失效点——新加载意图使在途 APNG 候选作废并取消。
        invalidateApngCandidate();
        m_editorSession->loading(revision, payload.contains(QStringLiteral("page")));
        // T8.2:翻页 loading(payload 带 page)走轻量分支——同文件换页,
        // 旧页画面保留(不走 150ms 清屏/加载指示/视图状态记录),仅关闭
        // 危险动作与撤销基态(防跨页污染);opened/error 收口(设计 §2.4)。
        if (payload.contains(QStringLiteral("page"))) {
            if (m_propertiesAct) m_propertiesAct->setEnabled(false);
            if (m_safeSaveAct)   m_safeSaveAct->setEnabled(false);
            if (m_metadataPrivacyAct) m_metadataPrivacyAct->setEnabled(false);
            if (m_quickSaveMenu) m_quickSaveMenu->setEnabled(false);
            if (m_printAct)      m_printAct->setEnabled(false);
            if (m_shareAct)      m_shareAct->setEnabled(false);
            if (m_openWithAct)   m_openWithAct->setEnabled(false);
            if (m_revealInExplorerAct) m_revealInExplorerAct->setEnabled(false);
            if (m_deleteAct)     m_deleteAct->setEnabled(false);
            if (m_renameAct)     m_renameAct->setEnabled(false);
            if (m_copyToAct)     m_copyToAct->setEnabled(false);
            if (m_moveToAct)     m_moveToAct->setEnabled(false);
            if (m_copyImageAct)  m_copyImageAct->setEnabled(false);
            if (m_copyFileAct)   m_copyFileAct->setEnabled(false);
            if (m_wallpaperMenu) m_wallpaperMenu->setEnabled(false);
            if (m_lockScreenAct) m_lockScreenAct->setEnabled(false);
            refreshUndoActions();
            statusBar()->showMessage(qtTrId("正在加载第 %1 页…")
                .arg(payload.value(QStringLiteral("page")).toInt() + 1));
            if (m_pagePill && m_ctx && m_ctx->document())   // 胶囊先写目标页(弱色)
                m_pagePill->setPage(payload.value(QStringLiteral("page")).toInt() + 1,
                                    m_ctx->document()->pageCount(), true);
            return;
        }
        // 切换/加载新文档时立即作废旧元数据并禁用属性入口，避免在加载完成前
        // 用新文件名展示上一张图的 EXIF（仅 kDocumentOpened 解析成功后再启用）。
        m_currentMeta = janus::core::ImageMetadata{};
        if (m_propertiesAct) m_propertiesAct->setEnabled(false);
        if (m_safeSaveAct)   m_safeSaveAct->setEnabled(false);
        if (m_metadataPrivacyAct) m_metadataPrivacyAct->setEnabled(false);
        if (m_quickSaveMenu) m_quickSaveMenu->setEnabled(false);
        if (m_printAct)      m_printAct->setEnabled(false);
        if (m_shareAct)      m_shareAct->setEnabled(false);
        if (m_openWithAct)   m_openWithAct->setEnabled(false);
        if (m_revealInExplorerAct) m_revealInExplorerAct->setEnabled(false);
        if (m_deleteAct)     m_deleteAct->setEnabled(false);
        if (m_renameAct)     m_renameAct->setEnabled(false);
        if (m_copyToAct)     m_copyToAct->setEnabled(false);
        if (m_moveToAct)     m_moveToAct->setEnabled(false);
        if (m_copyImageAct)  m_copyImageAct->setEnabled(false);   // 片F3
        if (m_copyFileAct)   m_copyFileAct->setEnabled(false);
        if (m_wallpaperMenu) m_wallpaperMenu->setEnabled(false);  // 片F4
        if (m_lockScreenAct) m_lockScreenAct->setEnabled(false);
        if (m_hudLabel)      m_hudLabel->hide();
        if (m_pickerAct && m_pickerAct->isChecked()) {
            QSignalBlocker b(m_pickerAct);
            m_pickerAct->setChecked(false);
            m_view->setColorPickerMode(false);
        }
        if (m_view) m_view->rememberViewState(m_editorSession->path());
        // 片U1(Codex 复核高危项):loading 期 DocumentSession::isOpen() 已为真
        // (currentPath 已设)但新帧未到,旧图撤销历史必须立即作废——否则此刻
        // Ctrl+Z 会把上一文档历史帧回写到正在加载的新图视图(跨文档污染)。
        // 新基态待 kDocumentOpened 解码成功后重建。
        refreshUndoActions();
        statusBar()->showMessage(qtTrId("正在解码 %1…").arg(QFileInfo(path).fileName()));
        // R1/T3.1:视觉动作(清屏/加载指示/读出清理)延迟 150ms——短解码期间
        // 旧帧保留,消除连按翻页的白屏闪烁;画布本无帧(首开/错误后重试)则
        // 立即显示,不空等。正确性动作(上方禁用/撤销作废/状态记录)仍即时。
        m_pendingLoadingPath = path;
        if (m_view && !m_view->imageSize().isEmpty())
            m_loadingDelayTimer->start();
        else
            applyDeferredLoadingVisuals();
    } else if (topic == QString::fromUtf8(topics::kDocumentClosed)) {
        // F18 片3c:世代失效点——关档后旧 APNG 解码不得复活画布。
        invalidateApngCandidate();
        if (m_loadingDelayTimer) m_loadingDelayTimer->stop();   // R1/T3.1:关文档停表
        if (m_view) m_view->rememberViewState(m_editorSession->path());
        m_editorSession->closed(revision);
        if (m_editRestoreCancel) m_editRestoreCancel->store(true);
        if (m_editHistory) m_editHistory->documentClosed();
        updatePageUi();
        m_view->clearImage();
        clearThumbnails();
        m_currentMeta = janus::core::ImageMetadata{};
        // 片U1:关文档作废撤销历史(动作置灰,释放最多 512MB 快照驻留)。
        refreshUndoActions();
        if (m_propertiesAct) m_propertiesAct->setEnabled(false);
        if (m_safeSaveAct)   m_safeSaveAct->setEnabled(false);
        if (m_metadataPrivacyAct) m_metadataPrivacyAct->setEnabled(false);
        if (m_quickSaveMenu) m_quickSaveMenu->setEnabled(false);
        if (m_printAct)      m_printAct->setEnabled(false);
        if (m_shareAct)      m_shareAct->setEnabled(false);
        if (m_openWithAct)   m_openWithAct->setEnabled(false);
        if (m_revealInExplorerAct) m_revealInExplorerAct->setEnabled(false);
        if (m_deleteAct)     m_deleteAct->setEnabled(false);
        if (m_renameAct)     m_renameAct->setEnabled(false);
        if (m_copyToAct)     m_copyToAct->setEnabled(false);
        if (m_moveToAct)     m_moveToAct->setEnabled(false);
        if (m_copyImageAct)  m_copyImageAct->setEnabled(false);   // 片F3
        if (m_copyFileAct)   m_copyFileAct->setEnabled(false);
        if (m_wallpaperMenu) m_wallpaperMenu->setEnabled(false);  // 片F4
        if (m_lockScreenAct) m_lockScreenAct->setEnabled(false);
        if (m_hudLabel)      m_hudLabel->hide();
        if (m_pickerAct && m_pickerAct->isChecked()) {
            QSignalBlocker b(m_pickerAct);
            m_pickerAct->setChecked(false);
            m_view->setColorPickerMode(false);
        }
        if (m_statusBar) { m_statusBar->clearReadout(); m_statusBar->clearZoom(); }   // 关文档:清读出+缩放%
        setWindowTitle(QStringLiteral("JanusPic[*]"));
        setStatusInfo(qtTrId("就绪 — 打开图片或文件夹 (Ctrl+O)"));
        // 三/四轮确认修正:seed 收口的 closed 按待消费计数识别归属——全局
        // isScanning 会把「普通开图的邻接扫描在飞 + 用户主动关档」误判吞掉
        // 欢迎屏;布尔令牌又盖不住同批多路径的多个 seed closed(目录→文件→
        // 目录)。计数在 seed close() 时递增,每个 closed 消费一次。
        if (m_stateView) {
            if (!seedClosed) {
                m_stateView->showWelcome();
            } else if (m_stateView->currentKindForTest() == StateView::Kind::Welcome) {
                // Earlier opened/loading events may have been superseded before
                // reaching the UI. Do not leave the startup welcome page covering
                // an accepted scan, but preserve any completed empty/error state.
                m_stateView->clear();
            }
        }
        if (m_tabModel && !m_switchingTabs && !seedClosed) {
            auto& tab = m_tabModel->activeTab();
            tab.path.clear();
            tab.activeFilePath.clear();
            tab.title.clear();
            tab.isArchive = false;
            tab.archivePath.clear();
            tab.archiveEntryDisplayPath.clear();
            tab.archiveNaturalId = -1;
            tab.archiveLease.reset();
            tab.page = 0;
            tab.dirty = false;
            tab.hasViewState = false;
            tab.stashedEditor.reset();
            tab.stashedHistory.reset();
            syncTabBarUi();
        }
    } else if (topic == QString::fromUtf8(topics::kDocumentError)) {
        // F18 片3c:世代失效点(防御:错误态不安装任何在途动画)。
        invalidateApngCandidate();
        m_editorSession->failed(revision, payload.contains(QStringLiteral("page")));
        if (m_loadingDelayTimer) m_loadingDelayTimer->stop();   // R1/T3.1:失败停表
        const QString message = payload.value(QStringLiteral("message")).toString();
        const QString errPath = payload.value(QStringLiteral("path")).toString();
        // T8.2:页级失败(payload 带 page)——会话已停留旧页,UI 同步轻量
        // 处理:仅状态栏提示,不清画布/缩略图/不置错误态,恢复危险动作与
        // 撤销基态(旧页仍是有效文档,设计 §2.4 二审高1)。
        if (payload.contains(QStringLiteral("page"))) {
            statusBar()->showMessage(
                qtTrId("第 %1 页解码失败: %2")
                    .arg(payload.value(QStringLiteral("page")).toInt() + 1)
                    .arg(message),
                5000);
            // F21:页级失败恢复动作时仍须尊重 archive 护栏(片3复审高4:否则坏页
            // 解除删除/改名/移动/覆盖保存,作用于临时副本)。
            const bool pageInArchive =
                m_ctx && m_ctx->navigator() && m_ctx->navigator()->isArchiveContext();
            if (m_propertiesAct) m_propertiesAct->setEnabled(true);
            if (m_safeSaveAct)   m_safeSaveAct->setEnabled(true);
            if (m_metadataPrivacyAct) {
                const QString curP = (m_ctx && m_ctx->document()) ? m_ctx->document()->currentPath() : QString();
                m_metadataPrivacyAct->setEnabled(!pageInArchive && janus::core::isLosslessMetadataFormat(curP));
            }
            if (m_quickSaveMenu) m_quickSaveMenu->setEnabled(!pageInArchive);
            if (m_printAct)      m_printAct->setEnabled(true);
            if (m_shareAct)      m_shareAct->setEnabled(true);
            if (m_openWithAct)   m_openWithAct->setEnabled(true);
            if (m_revealInExplorerAct)
                m_revealInExplorerAct->setEnabled(!m_revealInExplorerInFlight);
            if (m_deleteAct)     m_deleteAct->setEnabled(!pageInArchive);
            if (m_renameAct)     m_renameAct->setEnabled(!pageInArchive);
            if (m_copyToAct)     m_copyToAct->setEnabled(true);
            if (m_moveToAct)     m_moveToAct->setEnabled(!pageInArchive);
            if (m_copyImageAct)  m_copyImageAct->setEnabled(true);
            if (m_copyFileAct)   m_copyFileAct->setEnabled(true);
            if (m_wallpaperMenu) m_wallpaperMenu->setEnabled(true);
            if (m_lockScreenAct) m_lockScreenAct->setEnabled(!m_lockScreenInFlight);
            // 撤销基态重建为**画布真值**(复核修正中2):applyImage 只改
            // 视图不回写会话,doc->currentImage() 是未编辑原帧——画布若
            // 带旧页编辑,用它作基态会让后续撤销回错帧;
            // currentSourceImage 才是用户此刻所见。
            refreshUndoActions();
            updatePageUi();
            return;
        }
        // 「重试」复用失败文件。片4 确认轮(中):archive 模式下 errPath 是
        // 临时抽取页——写入会把 m_lastOpenPath 从包路径污染成临时路径,
        // 击穿同档快路(openPathInArchive 对档失败→全量重抽);归档态保持
        // 包路径不动(重试语义=重开压缩包,亦更合理)。
        {
            auto* navErr = m_ctx ? m_ctx->navigator() : nullptr;
            if (!errPath.isEmpty() && !(navErr && navErr->isArchiveContext()))
                m_lastOpenPath = errPath;
        }
        m_view->clearImage();   // 失败：清旧图，别让上一张残留在错误覆盖层之下
        if (m_proFormatBar) m_proFormatBar->hide();
        if (m_statusBar) {
            m_statusBar->clearReadout();
            m_statusBar->clearZoom();
            m_statusBar->clearColorInfo();
        }   // 失败:清残留读出+缩放%+色彩段
        clearThumbnails();
        // 片U1(Codex 复核高危项):解码失败后 currentPath 仍保留、isOpen 为真,
        // 旧图历史必须作废,否则可长期回写到错误态界面。
        refreshUndoActions();
        m_currentMeta = janus::core::ImageMetadata{};
        if (m_propertiesAct) m_propertiesAct->setEnabled(false);
        if (m_safeSaveAct)   m_safeSaveAct->setEnabled(false);
        if (m_metadataPrivacyAct) m_metadataPrivacyAct->setEnabled(false);
        if (m_quickSaveMenu) m_quickSaveMenu->setEnabled(false);
        if (m_printAct)      m_printAct->setEnabled(false);
        if (m_shareAct)      m_shareAct->setEnabled(false);
        if (m_openWithAct)   m_openWithAct->setEnabled(false);
        if (m_revealInExplorerAct) m_revealInExplorerAct->setEnabled(false);
        if (m_deleteAct)     m_deleteAct->setEnabled(false);
        if (m_renameAct)     m_renameAct->setEnabled(false);
        if (m_copyToAct)     m_copyToAct->setEnabled(false);
        if (m_moveToAct)     m_moveToAct->setEnabled(false);
        if (m_copyImageAct)  m_copyImageAct->setEnabled(false);   // 片F3
        if (m_copyFileAct)   m_copyFileAct->setEnabled(false);
        if (m_wallpaperMenu) m_wallpaperMenu->setEnabled(false);  // 片F4
        if (m_lockScreenAct) m_lockScreenAct->setEnabled(false);
        if (m_hudLabel)      m_hudLabel->hide();
        // B3-11:扩展名不在任何图片源的支持列表里 → 「格式不受支持」页;否则是解码失败页
        //(带路径与原因 / 格式 / 大小)。状态栏常驻说明,不再 5 秒后消失。
        const QString ext = QFileInfo(errPath).suffix();
        const QStringList supported = m_ctx && m_ctx->imageSources()
            ? m_ctx->imageSources()->supportedExtensions() : QStringList{};
        const bool unsupported = !ext.isEmpty() && !supported.isEmpty()
            && !supported.contains(ext, Qt::CaseInsensitive)
            && !supported.contains(QLatin1Char('.') + ext, Qt::CaseInsensitive);
        if (m_stateView) {
            if (unsupported) m_stateView->showUnsupported(errPath);
            else m_stateView->showError(QFileInfo(errPath).fileName(), message, errPath);
        }
        setStatusInfo(QStringLiteral("%1 — %2").arg(
            QFileInfo(errPath).fileName(),
            unsupported ? qtTrId("格式不受支持") : qtTrId("无法解码")));
        m_pendingTabRestoreId = 0;
        m_pendingTabTargetPage = -1;
        if (m_tabModel) {
            if (!errPath.isEmpty()) {
                auto& tab = m_tabModel->activeTab();
                if (!tab.isArchive) {
                    tab.path = errPath;
                    tab.activeFilePath = errPath;
                    tab.title = QFileInfo(errPath).fileName();
                }
            }
            syncTabBarUi();
        }
    }
}

// T9.2:邻居预读(P25)——opened(非扫描窗口)与 scanCompleted 两挂点。
void MainWindow::prefetchNeighbors() {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!nav || !doc || !doc->isOpen()) return;
    const QString path = doc->currentPath();
    const QStringList all = nav->entries();
    const int n = all.size();
    if (n <= 1) return;
    const int idx = nav->index();
    // P25 预加载相邻:前后各 N 张(0=关)。
    const int reach = m_ctx->config()
        ? qBound(0, m_ctx->config()->get(
              QStringLiteral("ui/perf/prefetchNeighbors"), 1).toInt(), 8)
        : 1;
    QStringList around;
    for (int d = 1; d <= reach; ++d) {
        around << all.at((idx - d + n * d) % n)
               << all.at((idx + d) % n);
    }
    around.removeAll(path);
    around.removeDuplicates();
    if (reach > 0) doc->prefetch(around);
}

// T9.2:目录扫描完成——①全量刷新(缩略图/状态栏);②执行扫描窗口
// 排队的多图动作;③补做邻居预读(opened 时跳过的首轮);④目录 seed
// 完成后开首图/空目录态(设计门二审高1:「打开文件夹/拖放目录」的
// openCurrent 在异步下无 currentPath,首图打开移到此处)。
// F21 浏览器片4(设计 §4.4):工作台请求以 archive 上下文打开并定位。抽取中
// 挂 pending 由 scanCompleted 消费。片4 复核中2:**同档判定必须先于
// openPath**——openPath(包路径) 对已开的同一压缩包也会重建会话全量重抽
// (关档+清缩略图+数秒空窗);同档已加载时直接原子定位,零重抽。定位失败
// (id/displayPath 失配=档案可能已变)才回落重开路径。
void MainWindow::openPathInArchive(const QString& archivePath, int naturalId,
                                   const QString& displayPath) {
    if (!confirmLeaveEditedImage()) return;
    m_pendingArchiveLocateId = -1;
    m_pendingArchiveLocateDp.clear();
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    if (nav && nav->isArchiveContext() && !nav->isScanning()
        && !m_lastOpenPath.isEmpty()
        && QString::compare(QFileInfo(m_lastOpenPath).absoluteFilePath(),
                            QFileInfo(archivePath).absoluteFilePath(),
                            Qt::CaseInsensitive) == 0) {
        if (nav->setCurrentArchiveEntry(naturalId, displayPath)) {
            openCurrent(true);
            return;
        }
    }
    openPath(archivePath, false, true);
    if (!nav || !nav->isArchiveContext()) return;   // seed 未受理(非档/失败)
    if (nav->isScanning()) {
        m_pendingArchiveLocateId = naturalId;
        m_pendingArchiveLocateDp = displayPath;
    }
}

void MainWindow::onDirectoryScanCompleted(QVariantMap payload) {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!nav) return;
    // 复核修正(实现门中1):事件绑定校验——新扫描在飞=本事件必属被作废
    // 的旧扫描(payload 代际消费侧拿不到 nav 现值,以 isScanning 判);
    // 已完成但 dirPath 与现定位目录不符=晚到的旧目录事件,同丢。
    if (nav->isScanning()) return;
    const QString evDir = payload.value(QStringLiteral("dirPath")).toString();
    if (!nav->currentPath().isEmpty() && !evDir.isEmpty() &&
        QString::compare(QFileInfo(nav->currentPath()).absolutePath(), evDir,
                         Qt::CaseInsensitive) != 0)
        return;

    const bool seedWasDirectory =
        payload.value(QStringLiteral("seedWasDirectory")).toBool();
    // F21:压缩包抽取完成——开首图或报错(加密/损坏/无图/磁盘满)。archiveStatus
    // 整数值镜像 janus::core::ArchiveOpenStatus(core/src/ArchiveExtractor.h;v1 就近
    // 硬映射,枚举顺序稳定)。
    if (nav->isArchiveContext()) {
        const int st = payload.value(QStringLiteral("archiveStatus")).toInt();
        const QString name = payload.value(QStringLiteral("archiveDisplayName")).toString();
        if (nav->count() > 0 && st == 0 /*Ok*/) {
            // F21 浏览器片4:工作台定位意图消费(id+displayPath 双凭原子定位;
            // 失败=回退首图,不报错——设计 §3.2)。
            if (m_pendingArchiveLocateId >= 0) {
                nav->setCurrentArchiveEntry(m_pendingArchiveLocateId,
                                            m_pendingArchiveLocateDp);
                m_pendingArchiveLocateId = -1;
                m_pendingArchiveLocateDp.clear();
            }
            openCurrent();   // 开定位页/首图(异步,opened 事件收口)
        } else {
            m_pendingArchiveLocateId = -1;    // 错误终态:意图不跨档残留
            m_pendingArchiveLocateDp.clear();
            // 四轮确认修正(备忘):完成侧防御 close 同计收口——标准 seed 链
            // 已提前关档时此处 no-op;TOCTOU 等旁路留档到此才关时,晚到
            // closed 不得盖掉即将设置的错误终态。五轮:登记先于 close()。
            if (doc && doc->isOpen()) { ++m_seedClosesInFlight; doc->close(); }
            clearThumbnails();
            QString why;
            StateView::ArchiveProblem problem = StateView::ArchiveProblem::CantOpen;
            switch (st) {
                case 3:  why = qtTrId("压缩包已加密,暂不支持"); problem = StateView::ArchiveProblem::Encrypted; break;
                case 2:                                                    // NotAnArchive:扩展名像、内容读不出
                case 4:  why = qtTrId("压缩包已损坏或不完整"); problem = StateView::ArchiveProblem::Corrupt; break;
                case 5:                                                    // Empty
                case 6:  why = qtTrId("压缩包内没有可显示的图片"); problem = StateView::ArchiveProblem::NoImages; break;
                case 7:  why = qtTrId("压缩包超出可读取的上限"); problem = StateView::ArchiveProblem::TooLarge; break;
                case 8:  why = qtTrId("磁盘空间不足,无法解压"); problem = StateView::ArchiveProblem::DiskFull; break;
                default: why = qtTrId("无法打开压缩包"); break;
            }
            // 片3复审/工作流高:用**常驻错误页**(showError)而非误导的「空文件夹」页
            //(带格式chips+打开文件夹按钮),否则 5s 状态栏消失后用户看不到真因。
            setStatusInfo(QStringLiteral("%1 — %2").arg(name, why));
            if (m_stateView) {
                const QString archive = payload.value(QStringLiteral("archivePath")).toString();
                const StateView::ArchiveDetail detail{
                    payload.value(QStringLiteral("archiveBrokenAt")).toInt(),
                    payload.value(QStringLiteral("archiveOtherFiles")).toInt(),
                    payload.value(QStringLiteral("archiveFolders")).toInt()};
                m_stateView->showArchiveError(archive.isEmpty() ? name : archive, problem, detail);
            }
            return;
        }
    } else if (seedWasDirectory) {
        if (!nav->currentPath().isEmpty()) {
            openCurrent();   // 目录 seed:扫描完成后打开首图(替换旧文档)
        } else {
            // 空目录:关旧文档避免残留,切整页空态(原同步分支语义——
            // 不论此前是否开着文档,「打开/拖入空文件夹」都收敛到空态)。
            // 四轮确认修正(备忘):防御 close 同计收口(同压缩包错误分支);
            // 五轮:登记先于 close()。
            if (doc && doc->isOpen()) { ++m_seedClosesInFlight; doc->close(); }
            clearThumbnails();
            const QString dirPath =
                payload.value(QStringLiteral("dirPath")).toString();
            // 复核修正(低3):枚举为空 ≠ 目录为空——目录在校验后被删除/
            // 卸载时误报「空文件夹」会误导(F21 压缩包同教训:错因须可见)。
            // 缺键(旧事件)按可达处理,行为不回退。
            if (!payload.value(QStringLiteral("dirAccessible"), true).toBool()) {
                statusBar()->showMessage(
                    qtTrId("文件夹不可访问或已被移除: %1").arg(dirPath),
                    8000);
                if (m_stateView) m_stateView->showError(
                    QFileInfo(dirPath).fileName(),
                    qtTrId("文件夹不可访问或已被移除"));
            } else if (m_stateView) {
                m_stateView->showEmptyFolder(dirPath);
                setStatusInfo(qtTrId("%1 — 0 张图片").arg(QFileInfo(dirPath).fileName()));
            }
        }
    } else if (nav->count() == 0) {
        // 文件 seed 但目录扫描后无可显示项(seed 已失效/被过滤):
        // 缩略图清理(openPath 原「setCurrent 失败清缩略图」的异步等价)。
        clearThumbnails();
    }

    // 错误态守卫:doc 打不开(error 分支已 clearThumbnails 置错误态)时
    // 不回填缩略图——否则「开坏图」的清屏被完成事件拆台(旧行为锁定)。
    // 复核修正(实现门中2):pending 排水同受此守卫——目录 seed 完成时
    // openCurrent 仅受理(currentImage 空),此刻排水 pending 打印会拿旧
    // 画布;留待 opened 处理器末尾排水(画布已是新首图)。
    if (doc && doc->isOpen() && !doc->currentImage().isNull()) {
        syncThumbnails();
        prefetchNeighbors();   // 补做 opened 时跳过的首轮预读
        drainPendingScanActions();
    }
    updateStatus();
    updateFindCount();   // 扫描期间输入的查找词:列表到齐后计数才准
}

// T9.2 复核修正(中2):pending 多图动作排水点——scanCompleted(文档
// 有效态)与 opened(目录 seed 开首图落定后)两处,谁后到谁排。
void MainWindow::drainPendingScanActions() {
    if (m_pendingScanActions.isEmpty()) return;
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    if (nav && nav->isScanning()) return;   // 新扫描又开始:等下一轮完成
    const auto pending = std::exchange(m_pendingScanActions, {});
    for (const auto& act : pending) act();
}

// T8.2:翻页动作启停 + 状态栏「页 x/N」段。挂点:opened/closed/页级
// error(pending 复位后)。单页/未开:两动作禁用、页段隐藏。
void MainWindow::updatePageUi() {
    auto* doc = (m_ctx && m_ctx->document() && m_ctx->document()->isOpen())
                    ? m_ctx->document()
                    : nullptr;
    const int pc   = doc ? doc->pageCount() : 1;
    const int page = doc ? doc->currentPage() : 0;
    if (m_prevPageAct) m_prevPageAct->setEnabled(pc > 1 && page > 0);
    if (m_nextPageAct) m_nextPageAct->setEnabled(pc > 1 && page < pc - 1);
    if (m_statusBar) {
        if (pc > 1)
            m_statusBar->setPageInfo(page + 1, pc);
        else
            m_statusBar->clearPage();
    }
    if (m_pagePill) m_pagePill->setPage(page + 1, pc);   // 单页时自己收起
}

void MainWindow::onZoomChanged(qreal factor) {
    m_zoom = factor;
    updateStatus();   // 内部据 m_view->zoom() 刷新 sbZoom
    updateHud();
    // R1/T2.5:放大回清晰——视图倍率超过降采样帧原生分辨率(zoom>1:
    // 屏幕像素多于帧像素,继续放大只会糊)时,防抖后异步全尺寸重解。
    // 1:1(原始大小)命令同经此路(降采样帧上 zoom≥1 即触发);替换帧经
    // opened→P13 restoreViewState 保持缩放/旋转,zoom 语义相对新帧即真
    // 1:1(记忆值 1.0 应用于全尺寸帧=原图 100%)。
    if (m_zoomSharpenTimer && factor > 1.0 && m_view && !m_view->hasPyramid() && m_ctx && m_ctx->document() &&
        m_ctx->document()->currentIsDownscaled())
        m_zoomSharpenTimer->start();
}

// B3-10:一次性成功反馈(复制、保存、评分…)用状态栏临时消息:✓ 加粗,约 2 秒后换回信息行。
// B3-04 取色卡片:40px 色块 + X · Y / RGB / HEX(加粗)/ HSL;16 位图换成 RGB16 原值(加粗)/
// 近似 HEX / 色彩空间。单击复制后底行写「✓ 已复制」。设计稿悬停时底行的说明不写(规则 6)。
void MainWindow::showPickCard(bool copied) {
    if (!m_pickReadout || !m_view) return;
    const QColor c = m_pickColor;
    const QPoint p = m_pickPixel;
    const QString hex = QStringLiteral("#%1").arg(c.rgba() & 0xFFFFFF, 6, 16, QLatin1Char('0')).toUpper();
    const QImage source = m_view->currentSourceImage();
    const bool deep = janus::core::isDeepColor(source);
    const auto row = [](const QString& k, const QString& v, bool bold) {
        return QStringLiteral("<tr><td width='44' style='color:#A9ACB5'>%1</td>"
                              "<td style='%2'>%3</td></tr>")
            .arg(k, bold ? QStringLiteral("font-weight:600") : QString(), v);
    };
    QString html = QStringLiteral(
        "<table cellspacing='0' cellpadding='0'><tr>"
        "<td width='40' height='40' bgcolor='%1' style='border-radius:6px'>&nbsp;</td>"
        "<td width='10'></td><td><table cellspacing='0' cellpadding='1'"
        " style=\"font-family:'JetBrains Mono','Consolas';font-size:11px\">")
        .arg(c.name());
    html += row(QStringLiteral("X · Y"), QStringLiteral("%1 · %2").arg(p.x()).arg(p.y()), false);
    if (deep) {
        html += row(QStringLiteral("RGB16"),
                    QStringLiteral("%1 %2 %3").arg(c.rgba64().red()).arg(c.rgba64().green()).arg(c.rgba64().blue()), true);
        html += row(QStringLiteral("HEX"), qtTrId("≈ %1（8 位）").arg(hex), false);
        const QString space = source.colorSpace().isValid() ? source.colorSpace().description()
                                                            : QString();
        html += row(qtTrId("色彩"),
                    space.isEmpty() ? qtTrId("16 位原值") : qtTrId("%1 · 16 位原值").arg(space).toHtmlEscaped(),
                    false);
    } else {
        html += row(QStringLiteral("RGB"),
                    QStringLiteral("%1 %2 %3").arg(c.red()).arg(c.green()).arg(c.blue()), false);
        html += row(QStringLiteral("HEX"), hex, true);
        html += row(QStringLiteral("HSL"),
                    QStringLiteral("%1° %2% %3%").arg(qMax(0, c.hslHue()))
                        .arg(qRound(c.hslSaturationF() * 100)).arg(qRound(c.lightnessF() * 100)),
                    false);
    }
    html += QStringLiteral("</table></td></tr></table>");
    if (copied) {
        const QColor accent = janus::core::chromeColor(janus::core::ChromeToken::OverlayAccent,
                                                       chromeThemeMode());
        html += QStringLiteral("<div style='margin-top:7px;font-size:11px;color:%1'>✓ %2</div>")
                    .arg(accent.name(),
                         qtTrId("已复制 %1").arg(m_pickCopied.isEmpty() ? hex : m_pickCopied).toHtmlEscaped());
    }
    m_pickReadout->setText(html);
    m_pickReadout->adjustSize();
    // 事件视口坐标定位(与光标全局态解耦),右/下越界翻转后双向夹取。
    const QPoint viewPos = m_pickViewPos;
    QWidget* vp = m_view->viewport();
    QPoint pos = viewPos + QPoint(20, 20);
    if (pos.x() + m_pickReadout->width() > vp->width())
        pos.setX(viewPos.x() - m_pickReadout->width() - 20);
    if (pos.y() + m_pickReadout->height() > vp->height())
        pos.setY(viewPos.y() - m_pickReadout->height() - 20);
    pos.setX(qBound(0, pos.x(), qMax(0, vp->width() - m_pickReadout->width())));
    pos.setY(qBound(0, pos.y(), qMax(0, vp->height() - m_pickReadout->height())));
    m_pickReadout->move(pos);
    m_pickReadout->raise();
    m_pickReadout->show();
}

void MainWindow::notify(const QString& text) {
    if (m_statusBar) m_statusBar->flash(text);
    else statusBar()->showMessage(text, 2000);
}

// 常驻信息行(文件名 — 尺寸 — 序号 …):别的定时消息到期后由状态栏自动换回。
void MainWindow::setStatusInfo(const QString& text) {
    if (m_statusBar) m_statusBar->setInfoLine(text);
    else statusBar()->showMessage(text);
}

void MainWindow::updateStatus() {
    refreshDailyActions();
    refreshReaderActions();
    refreshBookInfo();
    refreshLongImageUi();
    auto* doc = m_ctx ? m_ctx->document()  : nullptr;
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    // 「源文件已被移除」警告在问题解决后撤下:编辑已保存 / 放弃,或换到了别的图。
    if (((m_statusBar && !m_statusBar->warning().isEmpty())
         || (m_sourceBanner && m_sourceBanner->isVisible()))
        && !(m_editorSession->isModified() && !QFileInfo::exists(m_editorSession->path()))) {
        if (m_statusBar) m_statusBar->setWarning(QString());
        if (m_sourceBanner) m_sourceBanner->dismiss();
    }
    if (!doc || !doc->isOpen()) {
        setStatusInfo(qtTrId("就绪 — 打开图片或文件夹 (Ctrl+O)"));
        if (m_statusBar) {
            m_statusBar->clearReadout();
            m_statusBar->clearZoom();
            m_statusBar->clearColorInfo();
        }   // 无图:清读出+缩放%+色彩段
        if (m_fsBar) m_fsBar->setCount(0, 0);
        refreshFloatToolbar();   // 无图:悬浮工具栏隐藏(边缘箭头随之隐藏)
        return;
    }
    updateColorStatusSegment();
    const QImage img = doc->currentImage();
    if (m_view && !img.isNull()) m_zoom = m_view->zoom();   // 仅有解码图时同步真实缩放
    const QString name = QFileInfo(doc->currentPath()).fileName();
    const int idx = nav ? nav->index() : -1;
    const int cnt = nav ? nav->count() : 0;
    const int total = nav ? nav->unfilteredCount() : 0;
    if (m_fsBar) m_fsBar->setCount(idx + 1, cnt);   // 全屏悬浮条页码同步
    refreshFloatToolbar();                          // 有图:亮相悬浮工具栏+边缘箭头
    QString pos = (idx >= 0 && cnt > 0)
        ? qtTrId("第 %1/%2").arg(idx + 1).arg(cnt) : QString();
    // B8-04:压缩包里的页是临时文件名,状态栏写包名;首页注明是封面。
    QString shownName = name;
    if (nav && nav->isArchiveContext()) {
        if (!nav->archiveDisplayName().isEmpty()) shownName = nav->archiveDisplayName();
        if (idx == 0 && cnt > 1) pos = qtTrId("封面") + QStringLiteral(" — ") + pos;
    }
    QString dims = QStringLiteral("%1×%2")
        .arg(documentPixelSize(doc).width()).arg(documentPixelSize(doc).height());
    if (const QString size = statusFileSize(); !size.isEmpty())
        dims += QStringLiteral(" — ") + size;
    // EXIF 摘要（相机型号 · 拍摄时间）插在缩放百分比之前；末尾必须保持 "<zoom>%"，
    // 会话测试用末尾锚定正则 (\d+)%\s*$ 断言缩放，勿在其后追加内容。
    const QString exifPart = exifSummary();
    const QString exifInfo = exifPart.isEmpty() ? QString{}
                                                : exifPart + QStringLiteral(" — ");
    QString line;
    // 过滤跟着查找框的文字走(全屏时查找栏让位,过滤照样生效);查找框空着时取缩略条
    // 「筛选文件名」落在导航上的过滤词(B3-09 筛选计数)。
    QString query = m_findEdit ? m_findEdit->text().trimmed() : QString();
    if (query.isEmpty() && nav) query = nav->nameFilter().trimmed();
    if (!query.isEmpty() && total > cnt) {
        // B3-10 第 03 行:有筛选时先说筛选与命中数。
        line = qtTrId("筛选「%1」— 命中 %2/%3").arg(query).arg(cnt).arg(total)
             + QStringLiteral(" — %1 — %2 — ").arg(shownName, dims);
    } else {
        line = QStringLiteral("%1 — %2 — %3 — ").arg(shownName, dims, pos);
        line += exifInfo;                                   // 无 EXIF 时为空
    }
    line += QStringLiteral("%1%").arg(qRound(m_zoom * 100));
    setStatusInfo(line);
    // 无解码图(异步加载中/解码失败但 isOpen 仍真)等同无图:不显示缩放%/读出,避免残留。
    if (m_statusBar) {
        if (img.isNull()) { m_statusBar->clearZoom(); m_statusBar->clearReadout(); }
        else              m_statusBar->setZoomPercent(m_zoom * 100.0);
    }
    // 「相机 · 日期」常驻组独立刷新:不依赖 HUD 开关,打开/切换/关闭/
    // 错误路径均经 updateStatus 收敛(Codex review 高级项)。
    if (m_statusBar) m_statusBar->setCameraInfo(exifSummary());
}

QString MainWindow::statusFileSize() {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    // 压缩包里的页是临时文件,状态栏写的是包名,配页的大小会误导。
    if (!doc || (nav && nav->isArchiveContext())) return {};
    // 缩放时 updateStatus 每步都会跑:同一张图只 stat 一次(网络盘上 stat 可能要几毫秒)。
    const QString path = doc->currentPath();
    if (path != m_sizePath || doc->stateRevision() != m_sizeRevision) {
        m_sizePath = path;
        m_sizeRevision = doc->stateRevision();
        const QFileInfo info(path);
        m_sizeText = info.isFile()
            ? QLocale().formattedDataSize(info.size(), 1, QLocale::DataSizeTraditionalFormat)
            : QString();
    }
    return m_sizeText;
}

void MainWindow::clearThumbnails() {
    if (!m_thumbModel || !m_thumbView) return;
    m_thumbModel->setPaths({});
    m_thumbView->clearSelection();
    m_thumbView->setCurrentIndex({});
}

void MainWindow::setThumbnailSize(int px) {
    if (!m_thumbView || !m_thumbDelegate) return;
    px = qBound(kThumbSizeMin, px, kThumbSizeMax);
    if (m_thumbSizeSel) m_thumbSizeSel->setSize(px);   // 回灌步进器显示(静默,不回环)
    static_cast<ThumbnailDelegate*>(m_thumbDelegate)->setCellSize(px);

    // iconEdge 与 delegate 的 imageR 高度保持一致（fix #5）。textH 与 delegate
    // paint() 同式按视图字体度量派生,随字号缩放锁步(否则 iconEdge 与文件名条错位)。
    const int textH    = (px >= 56)
        ? qMin(m_thumbView->fontMetrics().height() + 2, px / 2) : 0;
    const int vpad     = (textH > 0) ? 5 : 3;
    const int iconEdge = qMax(8, px - textH - 2 * vpad);

    m_thumbView->setIconSize(QSize(iconEdge, iconEdge));
    m_thumbView->setGridSize(QSize(px, px));
    m_thumbView->setFixedHeight(px + 16);

    // 通知 ThumbnailModel 以新尺寸重新解码缩略图（fix #1）
    if (m_thumbModel) m_thumbModel->setEdge(iconEdge);

    // 保持滚动位置（fix #7 副产品）后再 reset
    const int prevScroll = m_thumbView->horizontalScrollBar()
                           ? m_thumbView->horizontalScrollBar()->value() : 0;
    m_thumbView->reset();
    if (m_thumbView->horizontalScrollBar())
        QMetaObject::invokeMethod(m_thumbView, [this, prevScroll]() {
            if (m_thumbView && m_thumbView->horizontalScrollBar())
                m_thumbView->horizontalScrollBar()->setValue(prevScroll);
        }, Qt::QueuedConnection);

    // 持久化 debounce：Ctrl+Scroll 停止 400ms 后才写 config（fix #7）
    if (m_thumbSizePersistTimer) m_thumbSizePersistTimer->start();
}

int MainWindow::thumbnailSize() const noexcept {
    if (!m_thumbDelegate) return kThumbSizeDefault;
    return static_cast<const ThumbnailDelegate*>(m_thumbDelegate)->cellSize();
}

bool MainWindow::addThumbnailControl(const QString& id, QWidget* widget) {
    if (id.isEmpty() || !widget || !m_thumbControlsLayout || m_thumbControlWidgets.contains(id))
        return false;

    widget->setParent(m_thumbControls);
    widget->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    // 插件排序控件插在 stretch 左侧(stretch 右侧是常驻的缩略图大小组)。
    // S-MAIN 复核修正(低1):index 0 是领字「缩略图栏」——插件控件锚在其后
    // (+1),领字保持行首。
    const int insertAt = 1 + int(m_thumbControlWidgets.size());
    m_thumbControlsLayout->insertWidget(insertAt, widget);
    m_thumbControlWidgets.insert(id, widget);
    connect(widget, &QObject::destroyed, this, [this, id, widget] {
        auto it = m_thumbControlWidgets.find(id);
        if (it != m_thumbControlWidgets.end() && it.value() == widget)
            m_thumbControlWidgets.erase(it);
    });
    if (m_thumbControls) m_thumbControls->setVisible(true);
    return true;
}

bool MainWindow::removeThumbnailControl(const QString& id) {
    auto it = m_thumbControlWidgets.find(id);
    if (it == m_thumbControlWidgets.end()) return false;

    QWidget* widget = it.value();
    m_thumbControlWidgets.erase(it);
    if (m_thumbControlsLayout && widget) m_thumbControlsLayout->removeWidget(widget);
    if (widget) {
        // Destroy synchronously so plugin-owned widgets cannot outlive
        // PluginManager::unloadAll() after QApplication::exec() has returned.
        widget->hide();
        widget->setParent(nullptr);
        delete widget;
    }
    if (m_thumbControls) m_thumbControls->setVisible(true);   // 常驻尺寸选择器在,始终可见
    return true;
}

void MainWindow::syncThumbnails() {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    if (!nav || !m_thumbModel || !m_thumbView) return;
    m_thumbModel->setPaths(nav->entries());
    const int idx = nav->index();
    if (idx >= 0 && idx < m_thumbModel->rowCount()) {
        const QModelIndex mi = m_thumbModel->index(idx);
        m_thumbView->setCurrentIndex(mi);
        m_thumbView->scrollTo(mi, QAbstractItemView::PositionAtCenter);
    }
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    // 菜单栏换字号 / 换主题(含首次 QSS polish 设字体)/ 增删菜单:同步重算窗控高度。
    if (watched == m_dailyToolbar && event->type() == QEvent::Resize)
        updateModeToolOverflow();
    if (m_winControls && watched == menuBar()) {
        switch (event->type()) {
        case QEvent::FontChange:
        case QEvent::StyleChange:
        case QEvent::ActionAdded:
        case QEvent::ActionChanged:
        case QEvent::ActionRemoved:
            syncWindowControlsHeight();
            break;
        default:
            break;
        }
    }
    // 片2:坞尺寸/位置变化(拖分隔条等)、central 布局收敛(坞显隐后的
    // 扩张/收缩)→ 折叠手柄跟随重定位;查找栏贴着画布顶边跟随。
    if ((watched == m_thumbDock || watched == centralWidget())
        && (event->type() == QEvent::Resize || event->type() == QEvent::Move)) {
        if (watched == centralWidget()) placeThumbPeek();
        refreshDockToggle();
        if (watched == centralWidget()) placeFindBar();
    }
    // 收起的缩略图栏:指针进手柄 → 稍后浮出;离开手柄和浮层 → 稍后收回。
    if (m_dockHandle && (watched == m_dockHandle || (m_thumbPeek && watched == m_thumbPeek))) {
        const bool peeking = m_thumbPeek && m_thumbPeek->isVisible();
        if (event->type() == QEvent::Enter) {
            m_peekHideTimer->stop();
            if (watched == m_dockHandle && !peeking && m_thumbDock && !m_thumbDock->isVisible())
                m_peekShowTimer->start();
        } else if (event->type() == QEvent::Leave) {
            if (watched == m_dockHandle) m_peekShowTimer->stop();
            if (peeking) m_peekHideTimer->start();
        }
    }
    // P03 完成：Ctrl+滚轮调节缩略图大小
    if (watched == m_thumbView && event->type() == QEvent::Wheel) {
        auto* we = static_cast<QWheelEvent*>(event);
        if (we->modifiers() & Qt::ControlModifier) {
            const int delta = we->angleDelta().y() > 0 ? 16 : -16;
            setThumbnailSize(thumbnailSize() + delta);
            we->accept();
            return true;
        }
    }
    if (m_editPanel && m_editPanel->isVisible() && watched == m_view->viewport()
        && event->type() == QEvent::Resize)
        placeEditHistoryPanel();
    if (m_stateView && watched == m_view->viewport() && event->type() == QEvent::Resize)
        m_stateView->setGeometry(m_view->viewport()->rect());
    // R1/T2.5:hint 以 viewport 自身 Resize 为准——MainWindow::resizeEvent
    // 先于子布局完成会读到旧 viewport 尺寸(构造期极小值曾把 4000×3000
    // 降到 125×94,AerialOverlayE2E 实证);此处是 viewport 实际尺寸变化点。
    if (m_view && watched == m_view->viewport() && event->type() == QEvent::Resize)
        updateViewportHint();
    if (m_floatBar && m_floatBar->isVisible() && watched == m_view->viewport()
        && event->type() == QEvent::Resize)
        m_floatBar->relayout();   // 画布尺寸变化按比例位置重排
    if (m_compareBar && m_compareBar->isVisible() && watched == m_view->viewport()
        && event->type() == QEvent::Resize)
        m_compareBar->relayout();   // 片F6b:对比控制条随画布尺寸变化贴底居中
    if (m_playbackBar && !m_playbackBar->isHidden()
        && watched == m_view->viewport() && event->type() == QEvent::Resize)
        m_playbackBar->relayout();   // F18 片3:playbar 随画布尺寸贴底居中
                                     //(显式态口径:隐藏窗内 resize 也重排)
    if (watched == m_view->viewport() && event->type() == QEvent::Resize) {
        refreshNavArrows();         // 画布尺寸变化(含全屏进出)箭头跟随居中
        refreshLongImageUi();       // 长图胶囊居中 / 提示贴底
        refreshProFormatBar();      // B3-T2 专业格式浮条居中
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasUrls()) {
        e->acceptProposedAction();
        // S-STATES 片4:欢迎屏 dropzone 拖入高亮(纯视觉;落地仍走 dropEvent)。
        if (m_stateView) m_stateView->setDropHover(true);
    }
}

void MainWindow::dragLeaveEvent(QDragLeaveEvent* e) {
    if (m_stateView) m_stateView->setDropHover(false);
    QMainWindow::dragLeaveEvent(e);
}

void MainWindow::dropEvent(QDropEvent* e) {
    if (m_stateView) m_stateView->setDropHover(false);   // 片4:落下即恢复
    const auto urls = e->mimeData()->urls();
    if (urls.isEmpty()) return;
    QStringList localPaths;
    for (const QUrl& url : urls) {
        const QString local = url.toLocalFile();
        if (!local.isEmpty()) localPaths << local;
    }
    if (localPaths.isEmpty()) return;
    if (localPaths.size() == 1) {
        openIncomingTarget(localPaths.first());
        return;
    }
    const bool activeBlank = m_tabModel && m_tabModel->activeTab().isBlank()
        && !(m_ctx && m_ctx->document() && m_ctx->document()->isOpen())
        && !(m_ctx && m_ctx->navigator() && m_ctx->navigator()->isScanning());
    qsizetype startIdx = 0;
    if (activeBlank) {
        openIncomingTarget(localPaths.first());
        startIdx = 1;
    }
    for (qsizetype i = startIdx; i < localPaths.size(); ++i)
        openImageInNewTab(localPaths.at(i));
}

// 片F3:拖放与粘贴共用的落地入口——目录建浏览上下文开首图,文件直开。
// 三轮确认修正(中):目录不再自铺 setCurrent——统一走 openPath 的目录
// 分支,收口语义(关旧文档防晚到 closed 盖终态、清缩略图、受理契约)单点
// 维护,拖放/粘贴不再是漏网入口。
void MainWindow::openIncomingTarget(const QString& localPath) {
    if (localPath.isEmpty()) return;
    openPath(localPath);
}

// 片F3a(Codex 低级修正):焦点文本编辑控件让位判定,统一覆盖 QLineEdit
// 与多行 QTextEdit/QPlainTextEdit(插件/对话框可能引入)。主窗快捷键
// (WindowShortcut)优先于控件按键处理,不让位会抢走文本控件的 Ctrl+C/V。
static bool copyFromFocusedEditorIfSelected() {
    QWidget* fw = QApplication::focusWidget();
    if (auto* le = qobject_cast<QLineEdit*>(fw); le && le->hasSelectedText()) {
        le->copy();
        return true;
    }
    if (auto* te = qobject_cast<QTextEdit*>(fw); te && te->textCursor().hasSelection()) {
        te->copy();
        return true;
    }
    if (auto* pe = qobject_cast<QPlainTextEdit*>(fw);
        pe && pe->textCursor().hasSelection()) {
        pe->copy();
        return true;
    }
    return false;
}

static bool pasteIntoFocusedEditor() {
    QWidget* fw = QApplication::focusWidget();
    if (auto* le = qobject_cast<QLineEdit*>(fw)) { le->paste(); return true; }
    if (auto* te = qobject_cast<QTextEdit*>(fw)) { te->paste(); return true; }
    if (auto* pe = qobject_cast<QPlainTextEdit*>(fw)) { pe->paste(); return true; }
    return false;
}

// 片F3:复制当前显示图。焦点在文本编辑控件且有选中文本时让位给文本复制;
// 无选中则复制图像(复制空文本无意义,且避免焦点恰在步进器内嵌编辑框时
// 静默吞掉动作)。
void MainWindow::onCopyImage() {
    if (copyFromFocusedEditorIfSelected()) return;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    // 完整编辑结果按视图朝向输出，不依赖画布保留 CPU 像素。
    const auto full = ensureFullOrientedCurrentImage();
    if (!full.fullAvailable) return;
    QImage img = full.image;
    if (img.isNull()) {
        statusBar()->showMessage(qtTrId("当前没有可复制的图像"), 4000);
        return;
    }
    // 8-bit 化:接收方(聊天/办公软件)普遍按 DIB 读取,16-bit 帧直接上
    // 剪贴板会被部分应用拒读;有 alpha 保 ARGB32,否则 RGB32。
    img = img.convertToFormat(img.hasAlphaChannel() ? QImage::Format_ARGB32
                                                    : QImage::Format_RGB32);
    QGuiApplication::clipboard()->setImage(img);
    notify(
        qtTrId("已复制图像 %1×%2").arg(img.width()).arg(img.height()));
}

// 片F3:复制当前文件 URL(资源管理器粘贴为文件,聊天工具粘贴为附件)。
// 携带的是盘上原文件——未另存的编辑效果不在其中,文案以「文件」明示语义。
void MainWindow::onCopyFile() {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    const QString path = doc->currentPath();
    if (path.isEmpty() || !QFile::exists(path)) {
        statusBar()->showMessage(qtTrId("原文件已不存在，无法复制文件"), 4000);
        return;
    }
    auto* mime = new QMimeData;   // 所有权移交剪贴板
    mime->setUrls({QUrl::fromLocalFile(path)});
    mime->setText(path);          // 顺带纯文本路径:贴到文本框即为路径
    QGuiApplication::clipboard()->setMimeData(mime);
    notify(
        qtTrId("已复制文件：%1").arg(QFileInfo(path).fileName()));
}

// 片F3:粘贴打开。本地文件/目录 URL 优先(语义最完整),其次位图(截图);
// 焦点在文本编辑控件且剪贴板带文本时让位给文本粘贴(同 onCopyImage 的
// 抢键理由;纯位图对文本框无意义,不让位——注:剪贴板完全不可粘贴时本
// 动作已置灰,快捷键自然落回控件默认处理,无需在此兜底)。
void MainWindow::onPasteClipboard() {
    const QMimeData* mime = QGuiApplication::clipboard()->mimeData();
    if (mime && mime->hasText() && pasteIntoFocusedEditor()) return;
    if (mime) {
        if (mime->hasUrls()) {
            const auto urls = mime->urls();
            for (const QUrl& url : urls) {   // 先本地文件/目录(语义最完整)
                const QString local = url.toLocalFile();
                if (!local.isEmpty() && QFileInfo::exists(local)) {
                    openIncomingTarget(local);
                    return;
                }
            }
            // F11(Codex 复核低级项):本地都不命中时,可能是浏览器「复制图片
            // 地址」给的 http(s) URL MIME——按网络图片下载打开,避免「粘贴可用
            // 却无处理」的不一致。
            for (const QUrl& url : urls) {
                const QString sc = url.scheme().toLower();
                if ((sc == QLatin1String("http") || sc == QLatin1String("https"))
                    && openImageFromUrl(url.toString()))
                    return;
            }
        }
        if (mime->hasImage()) {
            const QImage img = qvariant_cast<QImage>(mime->imageData());
            if (!img.isNull() && pasteImageData(img)) return;
        }
        // F11:剩下的可能是网络图片链接。本地文件/位图都不匹配才走此路——
        // 焦点在文本框时上面的让位已 return,不会误把正在编辑的 URL 抢去下载。
        if (mime->hasText()) {
            const QString text = mime->text().trimmed();
            if (UrlImageFetcher::looksLikeSupportedUrl(QUrl(text, QUrl::StrictMode))
                && openImageFromUrl(text))
                return;
        }
    }
    statusBar()->showMessage(qtTrId("剪贴板中没有可打开的图像或文件"), 4000);
}

// 片F3:剪贴板位图(截图)落成临时 PNG 再走常规打开——文档会话基于文件,
// 落盘后另存/撤销/翻页(同目录即粘贴历史)全链路自然可用。导出目录由
// ClipboardFileCache 加锁并按保留期回收,不污染用户图片库。
bool MainWindow::pasteImageData(const QImage& image) {
    QString error;
    auto directory = ClipboardFileCache::shared().createDirectory(&error);
    if (!directory) {
        QMessageBox::warning(this, qtTrId("粘贴失败"),
                             qtTrId("无法创建临时目录: %1")
                                 .arg(error.isEmpty()
                                          ? QDir::tempPath() : error));
        return false;
    }
    const QString path = QDir(directory->path()).filePath(
        QStringLiteral("pasted.png"));
    if (!image.save(path, "PNG")) {
        QMessageBox::warning(this, qtTrId("粘贴失败"),
                             qtTrId("无法写入临时文件: %1").arg(path));
        return false;
    }
    // The opened document may outlive this function; retain the completed
    // export while the cache's expiry pass owns eventual cleanup.
    directory->retain();
    m_lastPastedPath = path;
    openPath(path);
    return true;
}

void MainWindow::openClipboardImageThen(const QString& followUp) {
    const QMimeData* mime = QGuiApplication::clipboard()->mimeData();
    const QImage img = mime && mime->hasImage() ? qvariant_cast<QImage>(mime->imageData()) : QImage();
    if (img.isNull()) {
        statusBar()->showMessage(qtTrId("剪贴板中没有可打开的图像或文件"), 4000);
        return;
    }
    m_lastPastedPath.clear();
    if (!pasteImageData(img) || m_lastPastedPath.isEmpty()) return;
    m_clipboardFollowUp = followUp;
    m_clipboardFollowUpPath = m_lastPastedPath;
}

QString MainWindow::commandShortcutText(const QString& commandId) const {
    const QAction* action = m_commandActions.value(commandId);
    return action ? action->shortcut().toString(QKeySequence::NativeText) : QString();
}

// 片F3a(Codex 中级修正):粘贴可用态只做轻量格式探测——hasImage/hasUrls
// 仅查 formats 列表,不取 urls 数据、不探文件存在性。OLE 延迟渲染、远程
// 桌面剪贴板、网络路径场景下取数据/探盘会在 UI 线程阻塞(dataChanged 可能
// 高频到达)。URL 本地性与存在性校验留给粘贴触发时,失败有状态栏兜底提示。
void MainWindow::refreshPasteAction() {
    if (!m_pasteAct) return;
    const QMimeData* mime = QGuiApplication::clipboard()->mimeData();
    // 可用态只做轻量格式探测(片F3a 边界,Codex 复核重申):绝不在高频
    // dataChanged 上取任何剪贴板数据——含文本。有文本即乐观启用,真正能否
    // 打开(网址 vs 无意义文本)推迟到触发时(onPasteClipboard,用户主动,
    // 取数据可接受)判定;避免 OLE 延迟渲染/远程桌面剪贴板取数阻塞 UI 线程。
    m_pasteAct->setEnabled(
        mime && (mime->hasImage() || mime->hasUrls() || mime->hasText()));
}

// F11(P42)片1:文件菜单「打开网络图片…」。自绘 UrlOpenDialog 替换
// QInputDialog(剪贴板是链接时预填);非阻塞 open()(可测),accepted 后
// 转 openImageFromUrl 下载并打开。对话框成员懒建复用。
void MainWindow::onOpenFromUrl() {
    QString preset;
    const QMimeData* mime = QGuiApplication::clipboard()->mimeData();
    if (mime && mime->hasText()) {
        const QString text = mime->text().trimmed();
        if (UrlImageFetcher::looksLikeSupportedUrl(QUrl(text, QUrl::StrictMode)))
            preset = text;   // 剪贴板是链接:预填省得手打
    }
    if (!m_urlOpenDialog) {
        m_urlOpenDialog = new UrlOpenDialog(m_ctx ? m_ctx->config() : nullptr,
                                            this);
        // 片4:成功关框 toast「已打开 · 文件名」+ 副本落盘提示(设计 §11)。
        connect(m_urlOpenDialog, &QDialog::accepted, this, [this]() {
            const QString name = m_urlOpenDialog->successFileName();
            if (!name.isEmpty())
                notify(
                    qtTrId("已打开 · %1").arg(name));
        });
        connect(m_urlOpenDialog, &UrlOpenDialog::copyKept, this,
                [this](const QString& dest) {
            notify(
                qtTrId("已保留副本：%1").arg(dest));
        });
        connect(m_urlOpenDialog, &UrlOpenDialog::copyFailed, this,
                [this](const QString& dest) {
            statusBar()->showMessage(
                qtTrId("保留副本失败：%1").arg(dest), 5000);
        });
        // 片2:主钮发 downloadRequested → 缝 openImageFromUrl 受理后进
        // 加载态;fetcher 惰性建成后把 progress/fetched/failed 回喂对话框
        // (UniqueConnection,复用对话框不重复接线)。
        connect(m_urlOpenDialog, &UrlOpenDialog::downloadRequested, this,
                [this](const QString& url) {
            // 复核修正(高):fetcher 在飞时 openImageFromUrl 返回 true=
            // 「已受理(排队被拒)」——旧下载不归本框,不进加载态,免把
            // 旧请求的进度/结果认领成新 URL(状态栏已提示排队)。
            const bool wasBusy = m_urlFetcher && m_urlFetcher->isBusy();
            if (!openImageFromUrl(url)) {
                statusBar()->showMessage(
                    qtTrId("无效的图片网址：%1").arg(url), 4000);
                return;   // 对话框留输入态改 URL
            }
            if (wasBusy) return;
            if (m_urlFetcher) {
                connect(m_urlFetcher, &UrlImageFetcher::progress,
                        m_urlOpenDialog, &UrlOpenDialog::setProgress,
                        Qt::UniqueConnection);
                // 片3:完成→成功卡停留;失败→按分型出卡(取消静默回输入)。
                connect(m_urlFetcher, &UrlImageFetcher::fetched,
                        m_urlOpenDialog, &UrlOpenDialog::showSuccess,
                        Qt::UniqueConnection);
                connect(m_urlFetcher, &UrlImageFetcher::failedWithKind,
                        m_urlOpenDialog, &UrlOpenDialog::showFailure,
                        Qt::UniqueConnection);
            }
            m_urlOpenDialog->enterLoading();
        });
        connect(m_urlOpenDialog, &UrlOpenDialog::cancelRequested, this,
                [this]() {
            if (m_urlFetcher) m_urlFetcher->cancel();
        });
    }
    // 片1复核中1:对话框已显示时重触发只前置,不清用户正在编辑的内容
    // (剪贴板无链接时 preset 为空,盲 setUrl 会清空输入)。
    if (m_urlOpenDialog->isVisible()) {
        m_urlOpenDialog->raise();
        m_urlOpenDialog->activateWindow();
        return;
    }
    m_urlOpenDialog->setUrl(preset);
    m_urlOpenDialog->open();
}

// F11:网络 URL 直接打开执行体(Q_INVOKABLE 测试缝)。校验协议后惰性起
// UrlImageFetcher:fetched→openPath 接现有打开流程,failed→状态栏提示。
// 返回值:URL 协议不受支持→false(调用方另作处理/提示);已受理(发起下载
// 或因在飞排队被拒并提示)→true。
bool MainWindow::openImageFromUrl(const QString& url) {
    const QUrl parsed(url.trimmed(), QUrl::StrictMode);
    if (!UrlImageFetcher::looksLikeSupportedUrl(parsed)) return false;

    if (!m_urlFetcher) {
        m_urlFetcher = new UrlImageFetcher(this);
        m_urlFetcher->setObjectName(QStringLiteral("urlImageFetcher"));
        connect(m_urlFetcher, &UrlImageFetcher::fetched, this,
                [this](const QString& localPath) {
            notify(
                qtTrId("已下载：%1").arg(QFileInfo(localPath).fileName()));
            openPath(localPath);   // 临时区文件走常规打开(同片F3 粘贴落盘)
        });
        // 复核修正(中):状态栏提示走分型口——用户取消不再报「失败」。
        connect(m_urlFetcher, &UrlImageFetcher::failedWithKind, this,
                [this](int kind, const QString& err, const QString&) {
            if (kind == int(UrlImageFetcher::FailKind::Cancelled)) {
                statusBar()->showMessage(qtTrId("已取消下载"), 2000);
                return;
            }
            statusBar()->showMessage(
                qtTrId("下载图片失败：%1").arg(err), 5000);
        });
    }
    if (m_urlFetcher->isBusy()) {
        statusBar()->showMessage(qtTrId("已有图片正在下载，请稍候"), 3000);
        return true;   // 链接有效、已受理,只是排队被拒
    }
    statusBar()->showMessage(
        qtTrId("正在下载：%1").arg(parsed.toString()), 0);
    m_urlFetcher->fetch(parsed);
    return true;
}

// 片F4:设为壁纸执行体。取完整编辑结果并应用旋转/翻转
// →按窗口所在屏物理像素降采样→落 AppData 时间戳唯一名(旧壁纸源
// 可能仍被系统引用,不就地覆盖)→注册表样式键 + SPI 广播→成功后清旧产物。
// ui/wallpaper/dryRun(测试缝,不进设置 UI):跳过真实系统调用,其余路径
// 原样执行,供自动化验证取帧/落盘/样式绑定而不改测试机桌面。
void MainWindow::setWallpaperWithStyle(WallpaperStyle style) {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen()) return;
    const auto full = ensureFullOrientedCurrentImage();
    if (!full.fullAvailable) return;
    QImage img = full.image;
    if (img.isNull()) {
        statusBar()->showMessage(qtTrId("当前没有可用图像"), 4000);
        return;
    }
    const QString baseDir =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (baseDir.isEmpty()) {   // 片F4a(Codex 低级修正):异常环境显式报错
        QMessageBox::warning(this, qtTrId("设为壁纸失败"),
                             qtTrId("无法定位应用数据目录"));
        return;
    }
    const QScreen* scr = screen() ? screen() : QGuiApplication::primaryScreen();
    const QSize screenPx = scr ? scr->size() * scr->devicePixelRatio() : QSize();
    const QString wallpaperDir = baseDir + QStringLiteral("/wallpaper");
    const QString target = WallpaperSetter::uniqueTargetPath(
        wallpaperDir, QDateTime::currentDateTime());
    const bool dryRun =
        m_ctx->config() && m_ctx->config()
            ->get(QStringLiteral("ui/wallpaper/dryRun"), false).toBool();

    QString err;
    if (!WallpaperSetter::prepareImageFile(img, screenPx, style, target, &err)
        || (!dryRun && !WallpaperSetter::applySystem(target, style, &err))) {
        QMessageBox::warning(this, qtTrId("设为壁纸失败"), err);
        return;
    }
    WallpaperSetter::cleanupOldWallpapers(wallpaperDir, target);
    const QStringList kStyleNames = {
        qtTrId("填充"), qtTrId("居中"), qtTrId("平铺")};
    statusBar()->showMessage(
        qtTrId("已设为桌面壁纸（%1）")
            .arg(kStyleNames[static_cast<int>(style)]),
        4000);
}

}  // namespace janus::ui
