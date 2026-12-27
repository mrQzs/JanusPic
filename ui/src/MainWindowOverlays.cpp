#include <QCoreApplication>
#include "MainWindowImpl.h"
#include "janus/base/ByteSizeFormat.h"
#include "janus/core/ImageAttributes.h"
#include "janus/uikit/IHostUiService.h"
#include "janus/uikit/ICanvasViewportService.h"
#include "janus/plugin/IThemeService.h"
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

#include "janus/uikit/DisplayScreenBridge.h"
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

namespace mw_detail {
using janus::ui::mw_detail::kThumbSizeDefault;
using janus::ui::mw_detail::kThumbSizeMin;
using janus::ui::mw_detail::kThumbSizeMax;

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
        const QString suffix = QFileInfo(name).suffix().toLower();
        const QString badge = janus::core::isRawExtension(suffix) ? QStringLiteral("RAW")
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
        return janus::plugin::monoFont(10, bold ? QFont::DemiBold : QFont::Normal);
    }

    int m_size = kThumbSizeDefault;
    Colors m_colors;
    QFont m_nameFont = nameFont(false);
    QFont m_nameFontBold = nameFont(true);
    QFontMetrics m_nameFm{m_nameFont};
    QFontMetrics m_nameFmBold{m_nameFontBold};
};

QStyledItemDelegate* createThumbnailDelegate(QObject* parent) {
    return new ThumbnailDelegate(parent);
}
}  // namespace mw_detail



QLabel* MainWindow::Impl::ensureHudLabel() {
    if (m_hudLabel || !m_view) return m_hudLabel;
    m_hudLabel = new QLabel(m_view->viewport());
    m_hudLabel->setObjectName(QStringLiteral("hudLabel"));
    m_hudLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_hudLabel->setWordWrap(false);
    m_hudLabel->setTextFormat(Qt::RichText);
    m_hudLabel->setStyleSheet(QStringLiteral(
        "QLabel#hudLabel { color:#F2F2F4; background:rgba(18,20,23,204);"
        " padding:12px 14px; border-radius:10px; }"));
    m_hudLabel->move(16, 16);
    m_hudLabel->hide();
    m_hudLabel->raise();
    return m_hudLabel;
}


PlaybackBar* MainWindow::Impl::ensurePlaybackBar() {
    if (m_playbackBar || !m_view) return m_playbackBar;
    m_playbackBar = new PlaybackBar(m_view->viewport());
    using janus::uikit::ChromeToken;
    const auto mode = chromeThemeMode();
    m_playbackBar->setAccent(janus::uikit::chromeColor(ChromeToken::OverlayAccent, mode),
                             janus::uikit::chromeColor(ChromeToken::OverlayAccentInk, mode));
    const auto animCtrl = [this]() -> AnimPlaybackController* {
        return m_view ? m_view->animPlayback() : nullptr;
    };
    connect(m_playbackBar, &PlaybackBar::playToggleRequested, q,
            [animCtrl]() { if (auto* c = animCtrl()) c->togglePlay(); });
    connect(m_playbackBar, &PlaybackBar::seekRequested, q,
            [this, animCtrl](int f) {
        m_pendingSeekFrame = f;
        m_pendingSeekCtrl = animCtrl();
        if (m_seekThrottle.isValid() && m_seekThrottle.elapsed() < 33) {
            if (!m_seekFlushQueued) {
                m_seekFlushQueued = true;
                QTimer::singleShot(33, q, [this, animCtrl]() {
                    m_seekFlushQueued = false;
                    m_seekThrottle.restart();
                    AnimPlaybackController* c = animCtrl();
                    if (c && c == m_pendingSeekCtrl.data())
                        c->seek(m_pendingSeekFrame);
                });
            }
            return;
        }
        m_seekThrottle.restart();
        if (auto* c = animCtrl()) c->seek(f);
    });
    connect(m_playbackBar, &PlaybackBar::scrubPressed, q,
            [animCtrl]() { if (auto* c = animCtrl()) c->pause(); });
    connect(m_playbackBar, &PlaybackBar::stepRequested, q,
            [this, animCtrl](int dir) {
                m_pendingSeekCtrl = nullptr;
                if (auto* c = animCtrl())
                    dir > 0 ? c->stepForward() : c->stepBackward();
            });
    connect(m_playbackBar, &PlaybackBar::firstFrameRequested, q,
            [this, animCtrl]() {
                m_pendingSeekCtrl = nullptr;
                if (auto* c = animCtrl()) { c->pause(); c->seek(0); }
            });
    connect(m_playbackBar, &PlaybackBar::lastFrameRequested, q,
            [this, animCtrl]() {
                m_pendingSeekCtrl = nullptr;
                if (auto* c = animCtrl()) {
                    c->pause();
                    if (c->frameCount() > 0) c->seek(c->frameCount() - 1);
                }
            });
    connect(m_playbackBar, &PlaybackBar::speedPercentRequested, q,
            [animCtrl](int p) { if (auto* c = animCtrl()) c->setSpeedPercent(p); });
    connect(m_playbackBar, &PlaybackBar::loopToggleRequested, q,
            [this, animCtrl](bool on) {
                if (auto* c = animCtrl()) c->setLoopEnabled(on);
                updateHud();
            });
    connect(m_playbackBar, &PlaybackBar::exportFrameRequested, q,
            [this]() { exportCurrentAnimFrame(); });
    return m_playbackBar;
}


CanvasToast* MainWindow::Impl::ensureModeToast() {
    if (m_modeToast || !m_view) return m_modeToast;
    m_modeToast = new CanvasToast(m_view->viewport());
    connect(m_modeToast, &CanvasToast::actionTriggered, q, [this] {
        if (!m_customModeBeforeSwitch.isEmpty())
            setCustomUsageMode(m_customModeBeforeSwitch);
        else
            setUsageMode(m_modeBeforeSwitch);
    });
    auto* ts = (m_ctx && m_ctx->services())
        ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr;
    m_modeToast->setIconColor(ts ? ts->color(janus::plugin::ThemeToken::Success)
                                 : q->palette().color(QPalette::WindowText));
    updateGestureOverlayInset();
    return m_modeToast;
}


TaskCard* MainWindow::Impl::ensureTaskCard() {
    if (m_taskCard || !m_view) return m_taskCard;
    m_taskCard = new TaskCard(m_view->viewport());
    connect(m_taskCard, &TaskCard::viewRequested, q, [this] {
        const QString id = m_backgroundTask.value(QStringLiteral("commandId")).toString();
        if (auto* commands = m_ctx ? m_ctx->commands() : nullptr; commands && !id.isEmpty())
            commands->trigger(id);
    });
    using janus::plugin::ThemeToken;
    const auto mode = chromeThemeMode();
    m_taskCard->setColors(janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentInk, mode),
                          janus::uikit::tokenColor(ThemeToken::SurfaceSunken, mode),
                          janus::uikit::tokenColor(ThemeToken::Hairline, mode),
                          janus::uikit::tokenColor(ThemeToken::AccentCyan, mode));
    return m_taskCard;
}


CanvasToast* MainWindow::Impl::ensureEditRecordToast() {
    if (m_editRecordToast || !m_view) return m_editRecordToast;
    // Keep m_modeToast as the first #canvasToast child in viewport() so unscripted findChild("canvasToast") matches it first.
    ensureModeToast();
    m_editRecordToast = new CanvasToast(m_view->viewport());
    m_editRecordToast->setTopAnchored(true);
    connect(m_editRecordToast, &CanvasToast::actionTriggered, q, [this] {
        if (!m_editToastRestores) {
            showEditHistoryPanel(true);
            return;
        }
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        if (!doc || !m_editHistory) return;
        const auto full = q->ensureFullCurrentImage();
        if (!full.fullAvailable) return;
        janus::core::EditRecordStore store(m_editHistory->renderContext().storeRoot);
        if (const auto record = store.find(doc->currentPath(), doc->currentPage())) restoreEditRecord(*record, true);
    });
    return m_editRecordToast;
}


CanvasToast* MainWindow::Impl::ensureCaptureToast() {
    if (m_captureToast || !m_view) return m_captureToast;
    ensureModeToast();
    m_captureToast = new CanvasToast(m_view->viewport());
    m_captureToast->setProperty("captureToast", true);
    connect(m_captureToast, &CanvasToast::actionTriggered, q, [this] {
        if (QFileInfo(m_keptCapturePath).isFile()) openPath(m_keptCapturePath);
    });
    connect(m_captureToast, &CanvasToast::secondaryTriggered, q, [this] {
        QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(m_keptCapturePath));
        notify(qtTrId("已复制路径"));
    });
    updateGestureOverlayInset();
    return m_captureToast;
}


CanvasToast* MainWindow::Impl::ensureEditToast() {
    if (m_editToast || !m_view) return m_editToast;
    ensureModeToast();
    m_editToast = new CanvasToast(m_view->viewport());
    m_editToast->setProperty("editToast", true);
    m_editToast->setTopAnchored(true);
    connect(m_editToast, &CanvasToast::actionTriggered, q, [this] {
        if (!m_editToastCommand.isEmpty()) {
            if (QAction* command = m_commandActions.value(m_editToastCommand)) command->trigger();
        } else if (m_undoAct && m_undoAct->isEnabled()) {
            m_undoAct->trigger();
        }
    });
    return m_editToast;
}


CanvasBanner* MainWindow::Impl::ensureSourceBanner() {
    if (m_sourceBanner || !m_view) return m_sourceBanner;
    m_sourceBanner = new CanvasBanner(m_view->viewport());
    connect(m_sourceBanner, &CanvasBanner::secondaryTriggered, q, &MainWindow::onCopyImage);
    connect(m_sourceBanner, &CanvasBanner::primaryTriggered, q, &MainWindow::onSafeSaveAs);
    auto* ts = (m_ctx && m_ctx->services())
        ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr;
    m_sourceBanner->setIconColor(ts ? ts->color(janus::plugin::ThemeToken::Warning)
                                    : q->palette().color(QPalette::WindowText));
    const int findInset = (m_findBar && m_findBar->isVisible())
        ? std::max(0, m_view->viewport()->mapFrom(q, m_findBar->geometry().bottomLeft()).y())
        : 0;
    m_sourceBanner->setTopInset(findInset);
    return m_sourceBanner;
}


PagePill* MainWindow::Impl::ensurePagePill() {
    if (m_pagePill || !m_view) return m_pagePill;
    m_pagePill = new PagePill(m_view->viewport());
    connect(m_pagePill, &PagePill::prevRequested, q,
            [this] { if (m_prevPageAct && m_prevPageAct->isEnabled()) m_prevPageAct->trigger(); });
    connect(m_pagePill, &PagePill::nextRequested, q,
            [this] { if (m_nextPageAct && m_nextPageAct->isEnabled()) m_nextPageAct->trigger(); });
    m_pagePill->setAccent(janus::uikit::chromeColor(janus::uikit::ChromeToken::OverlayAccent,
                                                    chromeThemeMode()));
    const int findInset = (m_findBar && m_findBar->isVisible())
        ? std::max(0, m_view->viewport()->mapFrom(q, m_findBar->geometry().bottomLeft()).y())
        : 0;
    m_pagePill->setTopInset(findInset);
    return m_pagePill;
}


BookInfoCard* MainWindow::Impl::ensureBookInfo() {
    if (m_bookInfo || !m_view) return m_bookInfo;
    m_bookInfo = new BookInfoCard(m_view->viewport());
    connect(m_bookInfo, &BookInfoCard::readRequested, q, [this] { q->onDualPage(); });
    connect(m_bookInfo, &BookInfoCard::continueRequested, q, [this](int page) {
        m_dualPageStart = page;
        q->onDualPage();
    });
    return m_bookInfo;
}


void MainWindow::Impl::ensureLongImageUi() {
    if (m_longModes || !m_view) return;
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
        connect(b, &QPushButton::clicked, q, [this, apply] {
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
    m_longHintTimer = new QTimer(q);
    m_longHintTimer->setSingleShot(true);
    m_longHintTimer->setInterval(4000);
    connect(m_longHintTimer, &QTimer::timeout, m_longHint, &QWidget::hide);
}


void MainWindow::Impl::onTaskProgress(const QVariantMap& payload) {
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
    if (auto* card = ensureTaskCard()) card->setTask(title, done, total, eta);
    // 状态栏跟进度(盖过文件信息行,临时消息与警告照常优先;任务结束换回)。
    QString text = qtTrId("正在处理 %1（%2 / %3）")
                       .arg(payload.value(QStringLiteral("current")).toString())
                       .arg(std::min(done + 1, std::max(total, 1)))
                       .arg(total);
    if (eta >= 0 && total > 0)
        text += QStringLiteral(" · ") + qtTrId("剩余 ~%1s · %2%").arg(eta).arg(done * 100 / total);
    if (m_statusBar) m_statusBar->setTaskLine(text);
}


QString MainWindow::Impl::currentFileName() const {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    return doc ? QFileInfo(doc->currentPath()).fileName() : QString();
}


// B3-09 缩略格:格底 / 当前 / 悬停与描边、文件名两级字色随主题。
void MainWindow::Impl::retintThumbDelegate() {
    if (!m_thumbDelegate) return;
    auto* ts = (m_ctx && m_ctx->services())
        ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr;
    mw_detail::ThumbnailDelegate::Colors c;
    if (ts) {
        using janus::plugin::ThemeToken;
        const bool dark = ts->mode() == janus::plugin::ThemeMode::Dark;
        c.cell = dark ? QColor(0x14, 0x14, 0x16) : QColor(0xE9, 0xE9, 0xEC);
        c.current = ts->color(ThemeToken::AccentCyanSoft);
        c.hover = ts->color(ThemeToken::SurfaceRaised);
        c.hair = ts->color(ThemeToken::Hairline);
        c.hairHover = ts->color(ThemeToken::TextFaint);
        c.ring = janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentRing, ts->mode());
        c.text = ts->color(ThemeToken::Text);
        c.text2 = ts->color(ThemeToken::TextMuted);
        c.text3 = ts->color(ThemeToken::TextFaint);
        c.danger = ts->color(ThemeToken::Danger);
    }
    static_cast<mw_detail::ThumbnailDelegate*>(m_thumbDelegate)->setColors(c);
    if (m_thumbView) m_thumbView->viewport()->update();
}


void MainWindow::showKeptCapture(const QString& path) {
    if (path.isEmpty() || !d->ensureCaptureToast()) return;
    d->m_keptCapturePath = path;
    d->m_captureToast->setIconId(QStringLiteral("check"));
    d->m_captureToast->setIconColor(janus::uikit::tokenColor(janus::plugin::ThemeToken::Success,
                                                         d->chromeThemeMode()));
    d->m_captureToast->setTimeout(8000);
    d->m_captureToast->popup(qtTrId("截图已保留，未切换当前图片："), QFileInfo(path).fileName(),
                          qtTrId("打开截图"), qtTrId("复制路径"));
}


void MainWindow::showCaptureBusy() {
    if (!d->ensureCaptureToast()) return;
    d->m_captureToast->setIconId(QStringLiteral("clock"));
    d->m_captureToast->setIconColor(janus::uikit::tokenColor(janus::plugin::ThemeToken::TextMuted,
                                                         d->chromeThemeMode()));
    d->m_captureToast->setTimeout(3000);
    d->m_captureToast->popup(qtTrId("上一张截图正在保存，请稍候。"));
}


void MainWindow::showEditFeedback(const QString& kind, const QString& title,
                                  const QString& detail, const QString& commandId) {
    if (kind == QLatin1String("clear")) {
        d->m_editToastCommand.clear();
        if (d->m_editToast) d->m_editToast->dismiss();
        return;
    }
    if (!d->ensureEditToast()) return;
    const auto mode = d->chromeThemeMode();
    d->m_editToastCommand.clear();
    if (kind == QLatin1String("busy")) {
        d->m_editToast->setBusy(true);
        d->m_editToast->setTimeout(60000);   // 完成 / 失败时由插件换成结果或 clear
        d->m_editToast->popup(qtTrId("正在应用 %1…").arg(title));
        return;
    }
    d->m_editToast->setBusy(false);
    const QString rest = detail.isEmpty() ? QString() : QStringLiteral(" · ") + detail.toHtmlEscaped();
    if (kind == QLatin1String("nochange")) {
        d->m_editToast->setIconId(QStringLiteral("info"));
        d->m_editToast->setIconColor(janus::uikit::tokenColor(janus::plugin::ThemeToken::TextMuted, mode));
        d->m_editToast->setTimeout(6000);
        d->m_editToastCommand = commandId;
        d->m_editToast->popup(QStringLiteral("<b>%1</b>%2").arg(title.toHtmlEscaped(), rest), QString(),
                           commandId.isEmpty() ? QString() : qtTrId("重新框选"), QString());
        d->notify(detail.isEmpty() ? title : title + QStringLiteral(" · ") + detail);
        return;
    }
    if (kind == QLatin1String("error")) {
        d->m_editToast->setIconId(QStringLiteral("alert"));
        d->m_editToast->setIconColor(janus::uikit::tokenColor(janus::plugin::ThemeToken::Danger, mode));
        d->m_editToast->setTimeout(6000);
        d->m_editToast->popup(QStringLiteral("<b>%1</b>%2").arg(title.toHtmlEscaped(), rest));
        d->notify(detail.isEmpty() ? title : title + QStringLiteral(" · ") + detail);
        return;
    }
    d->m_editToast->setIconId(QStringLiteral("check"));
    d->m_editToast->setIconColor(janus::uikit::tokenColor(janus::plugin::ThemeToken::Success, mode));
    d->m_editToast->setTimeout(5000);
    d->m_editToast->popup(QStringLiteral("<b>%1</b> %2%3").arg(qtTrId("已应用"), title.toHtmlEscaped(), rest),
                       qtTrId("Ctrl+Z 撤销"), qtTrId("撤销"), QString());
    d->notify(qtTrId("已应用 %1 · Ctrl+Z 撤销").arg(title));
}


void MainWindow::Impl::retintCanvasToast() {
    auto* ts = (m_ctx && m_ctx->services())
        ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr;
    if (m_taskCard) {
        using janus::plugin::ThemeToken;
        const auto mode = chromeThemeMode();
        m_taskCard->setColors(janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentInk, mode),
                              janus::uikit::tokenColor(ThemeToken::SurfaceSunken, mode),
                              janus::uikit::tokenColor(ThemeToken::Hairline, mode),
                              janus::uikit::tokenColor(ThemeToken::AccentCyan, mode));
    }
    if (m_modeToast)
        m_modeToast->setIconColor(ts ? ts->color(janus::plugin::ThemeToken::Success)
                                     : q->palette().color(QPalette::WindowText));
    if (m_sourceBanner)
        m_sourceBanner->setIconColor(ts ? ts->color(janus::plugin::ThemeToken::Warning)
                                        : q->palette().color(QPalette::WindowText));
    if (m_pagePill)
        m_pagePill->setAccent(janus::uikit::chromeColor(janus::uikit::ChromeToken::OverlayAccent,
                                                       chromeThemeMode()));
}


void MainWindow::Impl::retintFloatToolbar() {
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
        t.accent     = janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentInk, ts->mode());
        t.accentSoft = ts->color(ThemeToken::AccentCyanSoft);
    } else {   // 无主题服务(测试等):调色板近似
        t.surface    = q->palette().color(QPalette::Base);
        t.hairline   = q->palette().color(QPalette::Mid);
        t.icon       = q->palette().color(QPalette::WindowText);
        t.iconHover  = q->palette().color(QPalette::Text);
        t.hoverBg    = q->palette().color(QPalette::Midlight);
        t.accent     = q->palette().color(QPalette::Link);
        t.accentSoft = q->palette().color(QPalette::Highlight).lighter(175);
    }
    m_floatBar->retint(t);
}


void MainWindow::Impl::refreshFloatToolbar() {
    if (!m_floatBar) return;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const bool on = m_floatBarAct && m_floatBarAct->isChecked()
                    && doc && doc->isOpen() && !q->isFullScreen();
    if (on) m_floatBar->relayout();
    m_floatBar->setVisible(on);
    if (on) m_floatBar->raise();
    // 边缘导航箭头避让以工具栏落位为准,凡工具栏显隐/重排后统一重评估
    // (开图/关图/全屏进出/窗口状态变化各路径均经此收敛)。
    refreshNavArrows();
}


void MainWindow::Impl::retintDockToggle() {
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
        t.surface  = q->palette().color(QPalette::Window);
        t.hover    = q->palette().color(QPalette::Midlight);
        t.hairline = q->palette().color(QPalette::Mid);
        t.icon     = q->palette().color(QPalette::WindowText);
    }
    m_dockHandle->retint(t);
    // S-MAIN:坞控制条「文件浏览」入口的文件夹图标同批重打(位图非 QSS,
    // 主题/字号/DPR 变化经本函数收敛)。复核修正(低3):新稿 .minisel .i
    // 用 text-faint,与手柄的 muted 分开取色。
    if (m_dockBrowseBtn) {
        const QColor faint = ts ? ts->color(ThemeToken::TextFaint)
                                : q->palette().color(QPalette::PlaceholderText);
        const int side = std::max(12, m_dockBrowseBtn->fontMetrics().height() - 2);
        m_dockBrowseBtn->setIconSize(QSize(side, side));
        m_dockBrowseBtn->setIcon(
            IconRepository::icon(QStringLiteral("folder"), faint, side));
    }
}


// S-MAIN 复核修正(低2):坞控制条边距按字高派生——构造与 FontChange 级联
// 收尾各算一次(设计 7px/16px @13)。
void MainWindow::Impl::updateDockControlsMetrics() {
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
void MainWindow::Impl::refreshDockToggle() {
    if (!m_dockHandle || !m_thumbDock) return;
    const Qt::DockWidgetArea area = q->dockWidgetArea(m_thumbDock);
    const bool usable = !q->isFullScreen() && !m_thumbDock->isFloating()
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
        QWidget* cw = q->centralWidget();
        y = shown     ? (m_thumbDock->geometry().bottom() + 1)
          : peeking   ? (m_thumbPeek->geometry().bottom() + 1)
                      : (cw ? cw->geometry().top() : 0);
    } else {
        const int bottom = shown
            ? m_thumbDock->y()
            : peeking ? m_thumbPeek->y()
            : (q->centralWidget() ? q->centralWidget()->geometry().bottom() + 1
                               : q->height());
        y = bottom - s.height();
    }
    m_dockHandle->setGeometry((q->width() - s.width()) / 2, y,
                              s.width(), s.height());
    m_dockHandle->show();
    m_dockHandle->raise();
}


void MainWindow::Impl::showThumbPeek() {
    if (!m_thumbDock || !m_thumbHost || m_thumbDock->isVisible() || q->isFullScreen()
        || !m_dockHandle || !m_dockHandle->isVisible())
        return;
    if (!m_thumbPeek) {
        m_thumbPeek = new QFrame(q);
        m_thumbPeek->setObjectName(QStringLiteral("thumbnailPeek"));
        m_thumbPeek->setAttribute(Qt::WA_StyledBackground, true);
        auto* lay = new QVBoxLayout(m_thumbPeek);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(0);
        m_thumbPeek->installEventFilter(q);
    }
    // 内容从坞里借出来(坞收起时它本来就不显示);收回时 setWidget 还回去。
    m_thumbPeek->layout()->addWidget(m_thumbHost);
    m_thumbHost->show();
    placeThumbPeek();
    m_thumbPeek->show();
    m_thumbPeek->raise();
    refreshDockToggle();
}


void MainWindow::Impl::hideThumbPeek() {
    if (!m_thumbPeek || !m_thumbPeek->isVisible()) return;
    m_peekHideTimer->stop();
    m_thumbPeek->hide();
    m_thumbDock->setWidget(m_thumbHost);
    m_thumbHost->show();
    refreshDockToggle();
}


void MainWindow::Impl::placeThumbPeek() {
    if (!m_thumbPeek || !q->centralWidget()) return;
    const QRect c = q->centralWidget()->geometry();
    const int h = qMin(m_thumbHost->sizeHint().height(), c.height());
    const bool onTop = q->dockWidgetArea(m_thumbDock) == Qt::TopDockWidgetArea;
    m_thumbPeek->setGeometry(c.left(), onTop ? c.top() : c.bottom() + 1 - h, c.width(), h);
}


bool MainWindow::Impl::thumbPeekShouldStay() const {
    if (!m_thumbPeek || !m_thumbPeek->isVisible()) return false;
    if (QApplication::activePopupWidget()) return true;   // 排序下拉 / 右键菜单还开着
    if (const QWidget* focus = QApplication::focusWidget(); focus && m_thumbPeek->isAncestorOf(focus))
        return true;                                       // 正在筛选框里输入
    const QPoint cursor = q->mapFromGlobal(QCursor::pos());
    return m_thumbPeek->geometry().contains(cursor) || m_dockHandle->geometry().contains(cursor);
}


void MainWindow::Impl::retintNavArrows() {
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
        t.surface  = q->palette().color(QPalette::Window);
        t.hover    = q->palette().color(QPalette::Midlight);
        t.hairline = q->palette().color(QPalette::Mid);
    }
    m_navPrev->retint(t);
    m_navNext->retint(t);
}


void MainWindow::Impl::retintFullScreenBar() {
    if (!m_fsBar) return;
    using janus::uikit::ChromeToken;
    const auto mode = chromeThemeMode();
    FullScreenBar::Colors colors;
    colors.canvas = janus::uikit::chromeColor(ChromeToken::OverlayCanvas, mode);
    colors.text   = janus::uikit::chromeColor(ChromeToken::OverlayText, mode);
    colors.muted  = janus::uikit::chromeColor(ChromeToken::OverlayTextMuted, mode);
    colors.accent = janus::uikit::chromeColor(ChromeToken::OverlayAccent, mode);
    m_fsBar->retint(colors);
    if (m_playbackBar)   // B3-06 动图播放条同一套浮层强调色
        m_playbackBar->setAccent(colors.accent,
                                 janus::uikit::chromeColor(ChromeToken::OverlayAccentInk, mode));
}


// 边缘导航箭头跟随:显隐(有图才有上下张可切)+ 位置(viewport 左右缘
// 垂直居中,留白由钮径派生随字号/DPI 缩放)。viewport Resize(含全屏进出
// 引发的布局变化)经 eventFilter 收敛到这里。
void MainWindow::Impl::refreshNavArrows() {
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
void MainWindow::Impl::refreshPlaybackBar() {
    q->disconnect(m_animBarIdxConn);
    q->disconnect(m_animBarStateConn);
    AnimPlaybackController* ctrl = m_view ? m_view->animPlayback() : nullptr;
    m_pendingSeekCtrl = nullptr;   // 终轮中2:换控制器即作废在途节流尾巴
    if (ctrl) ensurePlaybackBar();
    if (ctrl && m_playbackBar) {
        const auto resync = [this]() {
            if (!m_playbackBar || !m_view) return;
            if (q->isFullScreen()) return;   // 终轮中3:全屏期不复显(让位 fs-bar)
            AnimPlaybackController* c = m_view->animPlayback();
            m_playbackBar->syncFrom(c);
            if (c && m_statusBar)   // F18 片4:状态栏帧读数同拍(B3-10:· 播放中 / 已暂停)
                m_statusBar->setFrameInfo(c->frameIndex() + 1, c->frameCount(),
                    c->state() == AnimPlaybackController::State::Playing ? 1 : 0);
        };
        m_animBarIdxConn = connect(
            ctrl, &AnimPlaybackController::frameIndexChanged, q, resync);
        m_animBarStateConn = connect(
            ctrl, &AnimPlaybackController::playStateChanged, q, resync);
    }
    if (m_playbackBar)
        m_playbackBar->syncFrom(q->isFullScreen() ? nullptr : ctrl);   // 终轮中3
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
void MainWindow::Impl::exportCurrentAnimFrame() {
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
        q, qtTrId("导出当前帧"), suggested,
        QStringLiteral("PNG (*.png)"));
    if (target.isEmpty()) return;
    const auto result = core::SafeSaver::save(
        frame, doc->currentPath(), target,
        core::SafeSaver::Strategy::EraseAll);
    q->statusBar()->showMessage(
        result == core::SafeSaver::Result::Failed
            ? qtTrId("导出失败:%1").arg(QFileInfo(target).fileName())
            : qtTrId("已导出 · %1").arg(QFileInfo(target).fileName()),
        5000);
}


void MainWindow::Impl::refreshCompareBar() {
    if (!m_compareBar || !m_view) return;
    // 全屏时让位 fs-bar(二者皆贴下缘居中,互斥);对比仍在画布上渲染,仅控制条隐。
    const bool on = m_view->compareActive() && !q->isFullScreen();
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


void MainWindow::Impl::retintCompareBar() {
    if (!m_compareBar) return;
    using janus::plugin::ThemeToken;
    janus::plugin::IThemeService* ts =
        (m_ctx && m_ctx->services())
            ? m_ctx->services()->get<janus::plugin::IThemeService>() : nullptr;
    Q_UNUSED(ts)
    const auto mode = chromeThemeMode();
    m_compareBar->setAccent(janus::uikit::chromeColor(janus::uikit::ChromeToken::OverlayAccent, mode),
                            janus::uikit::chromeColor(janus::uikit::ChromeToken::OverlayAccentInk, mode));
}


void MainWindow::Impl::buildFindBar() {
    // 不进 QMainWindow 布局(也就不进 saveState / restoreState):浮在画布顶上,
    // 开关查找时画布尺寸不变,图片不重新适应。centralWidget() 仍是 ImageView。
    m_findBar = new FindBar(q);
    m_findEdit = m_findBar->edit();
    m_findModeSeg = m_findBar->modes();
    m_findCountLabel = m_findBar->countLabel();
    if (m_ctx && m_ctx->config()) {
        const int mode = m_ctx->config()->get(QStringLiteral("ui/findMode"), 0).toInt();
        m_findModeSeg->setCurrentIndex(qBound(0, mode, 2));   // 连接前设值,不触发过滤
    }
    connect(m_findEdit, &QLineEdit::textChanged, q, &MainWindow::onFindTextChanged);
    connect(m_findBar, &FindBar::stepRequested, q, &MainWindow::onFindStep);
    connect(m_findBar, &FindBar::closeRequested, q, &MainWindow::onFindClose);
    connect(m_findModeSeg, &SegmentedControl::currentIndexChanged, q,
            [this](int idx) {
                if (m_ctx && m_ctx->config())
                    m_ctx->config()->set(QStringLiteral("ui/findMode"), idx);
                applyNameSearch();   // 模式切换即时重过滤
            });
}


void MainWindow::Impl::placeFindBar() {
    if (m_findBar && q->centralWidget()) m_findBar->placeOver(q->centralWidget()->geometry());
}


void MainWindow::onFindToggle() {
    if (!d->m_findBar || !d->m_findEdit) return;
    d->placeFindBar();
    d->m_findBar->show();
    d->m_findEdit->setFocus();
    d->m_findEdit->selectAll();
    d->updateFindCount();
    d->updateHud();
}


void MainWindow::onFindTextChanged() { d->applyNameSearch(); }


void MainWindow::Impl::applyNameSearch() {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    if (!nav || !m_findEdit || !m_findModeSeg) return;
    const auto mode = static_cast<janus::core::IDirectoryNavigator::NameFilterMode>(
        m_findModeSeg->currentIndex());
    nav->setNameFilter(m_findEdit->text(), mode);
    syncThumbnails();
    updateStatus();
    updateFindCount();
}


void MainWindow::Impl::updateFindCount() {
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
    auto* nav = d->m_ctx ? d->m_ctx->navigator() : nullptr;
    auto* doc = d->m_ctx ? d->m_ctx->document()  : nullptr;
    if (!nav || !doc || nav->count() == 0) return;
    if (!d->confirmLeaveEditedImage()) return;
    // 正显示的就是当前匹配:前后跳一个(首尾环绕);否则先打开当前匹配。
    if (!doc->currentPath().isEmpty() &&
        QString::compare(nav->currentPath(), doc->currentPath(), Qt::CaseInsensitive) == 0)
        direction < 0 ? nav->previous() : nav->next();
    d->openCurrent(true);
}


void MainWindow::onFindClose() {
    if (!d->m_findBar) return;
    if (d->m_findEdit) {
        QSignalBlocker b(d->m_findEdit);
        d->m_findEdit->clear();
    }
    if (auto* nav = d->m_ctx ? d->m_ctx->navigator() : nullptr) {
        nav->setNameFilter(QString());   // 恢复完整列表（子串空过滤）
        d->syncThumbnails();
        d->updateStatus();
    }
    d->m_findBar->setCount(QString());
    d->m_findBar->hide();
    d->m_findBeforeFs = false;   // 全屏里关掉的,退出全屏时不再还原
    d->updateHud();
    if (d->m_view) d->m_view->setFocus();
}


void MainWindow::onActionFullScreen() {
    if (isFullScreen()) {
        const QRect normalBeforeFullscreen = d->m_lastNormalWindowGeometry;
        if (std::exchange(d->m_maximizedBeforeFs, false)) {
            showMaximized();   // 进全屏前是最大化的,原样回到最大化
        } else {
            showNormal();
            if (!normalBeforeFullscreen.isEmpty())
                setGeometry(fitPersistedWindowGeometry({normalBeforeFullscreen, false},
                    minimumSizeHint().expandedTo(minimumSize()), availableScreenGeometries())
                    .normalGeometry);
        }
        menuBar()->show();
        if (d->m_macTitleBar) d->m_macTitleBar->show();
        if (d->m_dailyToolbar) d->m_dailyToolbar->show();
        d->syncTabBarUi();
        statusBar()->show();
        // 还原进入前的坞(全屏中 Ctrl+T 的临时切换不持久:退出=恢复进入前布局)。
        if (d->m_thumbDock && d->m_dockBeforeFs) d->m_thumbDock->show();
        if (d->m_fsBar) d->m_fsBar->leaveFullScreen();
        // 进全屏前开着的查找栏原样回来(过滤一直生效,全屏里只是让位)。
        if (d->m_findBar && std::exchange(d->m_findBeforeFs, false) && !d->m_findBar->isVisible()) {
            d->placeFindBar();
            d->m_findBar->show();
        }
        d->updateHud();
        d->refreshFloatToolbar();   // 退出全屏:按条件恢复窗口悬浮工具栏
        d->refreshCompareBar();     // 片F6b:退出全屏,对比激活则恢复控制条
        d->refreshPlaybackBar();    // F18 联审:退出全屏恢复 playbar
    } else {
        menuBar()->hide();
        if (d->m_macTitleBar) d->m_macTitleBar->hide();
        if (d->m_dailyToolbar) d->m_dailyToolbar->hide();
        if (d->m_tabToolbar) d->m_tabToolbar->hide();
        statusBar()->hide();
        // 设计稿 .app.fs:chrome(菜单/状态/缩略图坞)全部让位沉浸。
        d->m_dockBeforeFs = d->m_thumbDock && d->m_thumbDock->isVisible();
        if (d->m_thumbDock) d->m_thumbDock->hide();
        // F18 联审:playbar 与 fs-bar 同占底部,全屏期互斥让位(键位仍可控)。
        if (d->m_playbackBar) d->m_playbackBar->syncFrom(nullptr);
        // 查找栏浮在画布顶上,全屏时让位(过滤保留,页码按过滤后的列表数);
        // 全屏里再按 Ctrl+F 照样能打开。退出时回到进全屏前的最大化 / 普通窗口。
        d->m_maximizedBeforeFs = isMaximized();
        d->m_findBeforeFs = d->m_findBar && d->m_findBar->isVisible();
        if (d->m_findBeforeFs) {
            d->m_findBar->hide();
            if (d->m_view) d->m_view->setFocus();
        }
        showFullScreen();
        d->refreshFloatToolbar();   // 进入全屏:窗口悬浮工具栏让位 fs-bar(互斥)
        d->refreshCompareBar();     // 片F6b:进入全屏,对比控制条让位 fs-bar(互斥)
        d->updateHud();
        if (d->m_fsBar) {
            d->updateStatus();      // 同步页码后再亮相
            // 设计稿 B2-08:控制条淡入,3 秒无操作收起,鼠标移到底部唤回。
            d->m_fsBar->enterFullScreen();
        }
    }
}


void MainWindow::Impl::applyOverlayFromConfig() {
    if (!m_view || !m_overlayAct) return;
    bool enabled = true;
    if (m_ctx && m_ctx->config())
        enabled = m_ctx->config()->get(QStringLiteral("ui/overlayEnabled"), true).toBool();
    QSignalBlocker block(m_overlayAct);
    m_overlayAct->setChecked(enabled);
    m_view->setOverlayEnabled(enabled);
}


void MainWindow::onHudToggled(bool on) {
    if (d->m_ctx && d->m_ctx->config())
        d->m_ctx->config()->set(QString::fromLatin1(kHudEnabledKey), on);
    if (!on) { if (d->m_hudLabel) d->m_hudLabel->hide(); return; }
    d->updateHud();
}


void MainWindow::onPickerToggled(bool on) {
    if (d->m_view) d->m_view->setColorPickerMode(on);
    if (!on) {
        if (d->m_pickReadout) d->m_pickReadout->hide();       // 退出取色收浮层
        if (d->m_statusBar) d->m_statusBar->clearReadout();   // 退出取色清右侧读出
        d->updateStatus();   // 退出取色模式时恢复正常状态栏
    }
}


void MainWindow::onMagnifierToggled(bool on) {
    if (d->m_view) d->m_view->setMagnifierEnabled(on);   // 片G1(F04):画中画放大面板开关
    // F04 片3:P/G 裸键随面板启停;左上让位随启停重算。
    if (d->m_magnifierPinAct) d->m_magnifierPinAct->setEnabled(on);
    if (d->m_magnifierGridAct) d->m_magnifierGridAct->setEnabled(on);
    d->updateHud();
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
    janus::base::BinarySizeFormatOptions opts;
    opts.mbDecimals = 1;
    opts.gbDecimals = 2;
    opts.minUnitKb = true;
    opts.clampMinOneKb = true;
    opts.emptyOnNegative = true;
    return janus::base::formatBinaryDataSize(bytes, opts);
}
}  // namespace


QString MainWindow::Impl::exifSummary() const {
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


void MainWindow::Impl::updateHud() {
    m_pendingZoomHud = false;
    if (!m_pendingZoomStatus && m_zoomUiTimer) m_zoomUiTimer->stop();
    // 画布顶部居中的页码胶囊 / 提示条:查找栏开着时让到它下面。
    const int findInset = (m_findBar && m_findBar->isVisible() && m_view)
        ? std::max(0, m_view->viewport()->mapFrom(q, m_findBar->geometry().bottomLeft()).y())
        : 0;
    if (m_pagePill) m_pagePill->setTopInset(findInset);
    if (m_sourceBanner) m_sourceBanner->setTopInset(findInset);
    refreshProFormatBar();
    if (!m_hudAct || !m_hudAct->isChecked()) {
        m_lastHudZoomPct = -1;
        if (m_hudLabel) m_hudLabel->hide();
        return;
    }
    if (!ensureHudLabel()) {
        m_lastHudZoomPct = -1;
        return;
    }
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen() || doc->currentImage().isNull()) {
        m_lastHudZoomPct = -1;
        m_hudLabel->hide();
        return;
    }
    // F04 片3:画中画面板停靠左上时让位(设计防冲突规则;离开即恢复)。
    if (m_view && m_view->magnifierOccupiesTopLeft()) {
        m_lastHudZoomPct = -1;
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
        "<div style=\"font-family:'JetBrains Mono','SF Mono','Menlo','Cascadia Mono','Consolas','PingFang SC','Microsoft YaHei UI';\">"
        "<div style='font-size:12px;font-weight:600;padding-bottom:6px'>%1</div>"
        "<table cellspacing='0' cellpadding='0' style='font-size:11px'>%2</table></div>")
        .arg(QFileInfo(path).fileName().toHtmlEscaped(), rows);
    // 查找栏浮在画布顶上:开着时读数让到它下面。
    int top = 16;
    if (m_findBar && m_findBar->isVisible())
        top = std::max(top, m_view->viewport()->mapFrom(
                                q, m_findBar->geometry().bottomLeft()).y() + 10);
    m_hudLabel->move(16, top);
    m_lastHudZoomPct = qRound(m_zoom * 100);
    if (m_hudLabel->text() == newText && m_hudLabel->isVisible()) return;   // 避免重复刷新
    m_hudLabel->setText(newText);
    m_hudLabel->adjustSize();
    m_hudLabel->raise();
    m_hudLabel->show();
}


void MainWindow::onOverlayToggled(bool on) {
    if (d->m_view) d->m_view->setOverlayEnabled(on);
    if (d->m_ctx && d->m_ctx->config()) {
        d->m_ctx->config()->set(QStringLiteral("ui/overlayEnabled"), on);
        d->m_ctx->config()->sync();
    }
}


void MainWindow::Impl::refreshBookInfo() {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const QImage cover = doc && doc->isOpen() ? doc->currentImage() : QImage();
    const bool onCover = nav && nav->isArchiveContext() && !nav->isScanning() && nav->count() > 1
        && nav->index() == 0 && !cover.isNull() && !m_dualPage && !m_lastOpenPath.isEmpty();
    if (!onCover) {
        m_bookInfoSig.clear();
        if (m_bookInfo && !m_bookInfo->isHidden()) m_bookInfo->dismiss();
        return;
    }
    if (!ensureBookInfo()) return;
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
    m_bookInfo->present(info, janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentInk, chromeThemeMode()));
}


void MainWindow::Impl::refreshLongImageUi() {
    if (!m_view) return;
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    const bool longImage = doc && doc->isOpen() && !doc->currentImage().isNull() && m_view->isLongImage()
        && (!m_stateView || m_stateView->isHidden());
    if (!longImage) {
        if (m_longModes && !m_longModes->isHidden()) m_longModes->hide();
        if (m_longHint && !m_longHint->isHidden()) m_longHint->hide();
        if (m_statusBar) m_statusBar->clearPosition();
        return;
    }
    ensureLongImageUi();
    if (!m_longModes) return;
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


void MainWindow::Impl::showLongImageHint(const QString& html) {
    if (!m_view) return;
    ensureLongImageUi();
    if (!m_longHint) return;
    m_longHint->setText(html);
    m_longHint->adjustSize();
    const QRect vp = m_view->viewport()->rect();
    m_longHint->move((vp.width() - m_longHint->width()) / 2, vp.height() - m_longHint->height() - 18);
    m_longHint->show();
    m_longHint->raise();
    m_longHintTimer->start();
}


void MainWindow::Impl::applyExrPreviewControls() {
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


void MainWindow::Impl::refreshProFormatBar() {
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
        ? std::max(0, m_view->viewport()->mapFrom(q, m_findBar->geometry().bottomLeft()).y())
        : 0;
    const QRect vp = m_view->viewport()->rect();
    m_proFormatBar->adjustSize();
    m_proFormatBar->move(std::max(8, (vp.width() - m_proFormatBar->width()) / 2), findInset + 14);
    if (m_proFormatBar->isHidden()) { m_proFormatBar->show(); m_proFormatBar->raise(); }
}


void MainWindow::setDisplayProfileForTest(const janus::core::DisplayProfileInfo& profile) {
    d->m_displayProfileOverride = true;
    d->m_displayProfile = profile;
    if (d->m_view) d->m_view->setDisplayColorProfile(d->m_displayProfile);
    d->updateColorStatusSegment();
}


void MainWindow::Impl::refreshDisplayColorProfile() {
    if (m_displayProfileOverride) return;
    const QScreen* scr = q->screen();
    if (!scr && q->windowHandle()) scr = q->windowHandle()->screen();
    if (!scr) scr = QGuiApplication::primaryScreen();
    const QString screenName = scr ? scr->name() : QString();
    if (screenName == m_displayProfile.screenName && !screenName.isEmpty()) return;
    m_displayProfile = janus::core::detectMonitorProfile(janus::uikit::DisplayScreenBridge::fromQScreen(scr));
    if (m_view) m_view->setDisplayColorProfile(m_displayProfile);
    updateColorStatusSegment();
}


void MainWindow::Impl::applyDisplayColorConfig() {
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


void MainWindow::Impl::updateColorStatusSegment() {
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


// T8.2:翻页动作启停 + 状态栏「页 x/N」段。挂点:opened/closed/页级
// error(pending 复位后)。单页/未开:两动作禁用、页段隐藏。
void MainWindow::Impl::updatePageUi() {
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
    if (pc > 1) {
        if (auto* pill = ensurePagePill()) pill->setPage(page + 1, pc);
    } else if (m_pagePill) {
        m_pagePill->setPage(page + 1, pc);   // 单页时自己收起
    }
}


void MainWindow::onZoomChanged(qreal factor) {
    d->m_zoom = factor;
    d->m_pendingZoomStatus = true;
    d->m_pendingZoomHud = true;
    auto* doc = d->m_ctx ? d->m_ctx->document() : nullptr;
    const bool statusCurrent = doc && doc->isOpen()
        && !d->m_statusLinePath.isEmpty()
        && d->m_statusLinePath == doc->currentPath()
        && d->m_statusLineRevision == doc->stateRevision();
    if (!d->m_zoomUiTimer) {
        d->refreshZoomReadouts();
    } else if (statusCurrent
               && (!d->m_zoomUiThrottle.isValid() || d->m_zoomUiThrottle.elapsed() >= 16)) {
        d->m_zoomUiTimer->stop();
        d->refreshZoomReadouts();
    } else if (!d->m_zoomUiTimer->isActive()) {
        const int remaining = (statusCurrent && d->m_zoomUiThrottle.isValid())
            ? std::max(1, 16 - int(d->m_zoomUiThrottle.elapsed()))
            : 16;
        d->m_zoomUiTimer->start(remaining);
    }
    if (d->m_zoomSharpenTimer && factor > 1.0 && d->m_view && !d->m_view->hasPyramid() && d->m_ctx && d->m_ctx->document() &&
        d->m_ctx->document()->currentIsDownscaled())
        d->m_zoomSharpenTimer->start();
}

void MainWindow::Impl::refreshZoomReadouts() {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    if (!doc || !doc->isOpen() || doc->currentImage().isNull()) {
        m_pendingZoomStatus = false;
        m_pendingZoomHud = false;
        return;
    }
    m_zoomUiThrottle.restart();
    if (m_pendingZoomStatus) {
        m_pendingZoomStatus = false;
        if (m_view) m_zoom = m_view->zoom();
        if (m_view && (m_view->isLongImage() || (m_longModes && !m_longModes->isHidden())))
            refreshLongImageUi();
        if (!m_statusLinePath.isEmpty()
            && m_statusLinePath == doc->currentPath()
            && m_statusLineRevision == doc->stateRevision()) {
            setStatusInfo(m_statusLinePrefix + QStringLiteral("%1%").arg(qRound(m_zoom * 100)));
            if (m_statusBar) m_statusBar->setZoomPercent(m_zoom * 100.0);
        } else {
            updateStatus();
        }
    }
    if (m_pendingZoomHud) {
        m_pendingZoomHud = false;
        if (m_hudAct && m_hudAct->isChecked() && qRound(m_zoom * 100) != m_lastHudZoomPct)
            updateHud();
    }
}


// B3-10:一次性成功反馈(复制、保存、评分…)用状态栏临时消息:✓ 加粗,约 2 秒后换回信息行。
// B3-04 取色卡片:40px 色块 + X · Y / RGB / HEX(加粗)/ HSL;16 位图换成 RGB16 原值(加粗)/
// 近似 HEX / 色彩空间。单击复制后底行写「✓ 已复制」。设计稿悬停时底行的说明不写(规则 6)。
void MainWindow::Impl::showPickCard(bool copied) {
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
        " style=\"font-family:'JetBrains Mono','SF Mono','Menlo','Consolas';font-size:11px\">")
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
        const QColor accent = janus::uikit::chromeColor(janus::uikit::ChromeToken::OverlayAccent,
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


void MainWindow::Impl::notify(const QString& text) {
    if (m_statusBar) m_statusBar->flash(text);
    else q->statusBar()->showMessage(text, 2000);
}


// 常驻信息行(文件名 — 尺寸 — 序号 …):别的定时消息到期后由状态栏自动换回。
void MainWindow::Impl::setStatusInfo(const QString& text) {
    if (m_statusBar) m_statusBar->setInfoLine(text);
    else q->statusBar()->showMessage(text);
}


void MainWindow::Impl::updateStatus() {
    m_pendingZoomStatus = false;
    if (!m_pendingZoomHud && m_zoomUiTimer) m_zoomUiTimer->stop();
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
        m_statusLinePrefix.clear();
        m_statusLinePath.clear();
        m_statusLineRevision = 0;
        m_lastHudZoomPct = -1;
        m_pendingZoomHud = false;
        m_zoomUiThrottle.invalidate();
        if (m_zoomUiTimer) m_zoomUiTimer->stop();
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
    m_statusLinePrefix = line;
    m_statusLinePath = doc->currentPath();
    m_statusLineRevision = doc->stateRevision();
    line += QStringLiteral("%1%").arg(qRound(m_zoom * 100));
    setStatusInfo(line);
    // 无解码图(异步加载中/解码失败但 isOpen 仍真)等同无图:不显示缩放%/读出,避免残留。
    if (m_statusBar) {
        if (img.isNull()) {
            m_statusLinePath.clear();
            m_statusBar->clearZoom();
            m_statusBar->clearReadout();
        } else {
            m_statusBar->setZoomPercent(m_zoom * 100.0);
        }
    }
    // 「相机 · 日期」常驻组独立刷新:不依赖 HUD 开关,打开/切换/关闭/
    // 错误路径均经 updateStatus 收敛(Codex review 高级项)。
    if (m_statusBar) m_statusBar->setCameraInfo(exifSummary());
}


QString MainWindow::Impl::statusFileSize() {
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


void MainWindow::Impl::clearThumbnails() {
    if (!m_thumbModel || !m_thumbView) return;
    m_thumbModel->setPaths({});
    m_thumbView->clearSelection();
    m_thumbView->setCurrentIndex({});
}


void MainWindow::Impl::setThumbnailSize(int px) {
    if (!m_thumbView || !m_thumbDelegate) return;
    px = qBound(kThumbSizeMin, px, kThumbSizeMax);
    if (m_thumbSizeSel) m_thumbSizeSel->setSize(px);   // 回灌步进器显示(静默,不回环)
    static_cast<mw_detail::ThumbnailDelegate*>(m_thumbDelegate)->setCellSize(px);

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


int MainWindow::Impl::thumbnailSize() const noexcept {
    if (!m_thumbDelegate) return kThumbSizeDefault;
    return static_cast<const mw_detail::ThumbnailDelegate*>(m_thumbDelegate)->cellSize();
}


bool MainWindow::Impl::addThumbnailControl(const QString& id, QWidget* widget) {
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
    connect(widget, &QObject::destroyed, q, [this, id, widget] {
        auto it = m_thumbControlWidgets.find(id);
        if (it != m_thumbControlWidgets.end() && it.value() == widget)
            m_thumbControlWidgets.erase(it);
    });
    if (m_thumbControls) m_thumbControls->setVisible(true);
    return true;
}


bool MainWindow::Impl::removeThumbnailControl(const QString& id) {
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


void MainWindow::Impl::trimThumbnailsToViewport() {
    if (!m_thumbModel || !m_thumbView || !m_thumbView->isVisible()
        || m_thumbModel->rowCount() <= 0) {
        return;
    }
    QWidget* vp = m_thumbView->viewport();
    const int viewW = (vp && vp->width() > 0) ? vp->width() : 1200;
    const int viewH = (vp && vp->height() > 0) ? vp->height() : qMax(32, thumbnailSize());
    const int cellW = qMax(32, thumbnailSize());
    int centerRow = -1;
    if (vp) {
        const QModelIndex mid = m_thumbView->indexAt(QPoint(viewW / 2, viewH / 2));
        if (mid.isValid()) {
            centerRow = mid.row();
        } else {
            const QModelIndex left = m_thumbView->indexAt(QPoint(8, viewH / 2));
            if (left.isValid()) {
                centerRow = qMin(m_thumbModel->rowCount() - 1,
                                 left.row() + viewW / (2 * cellW));
            }
        }
    }
    if (centerRow < 0) {
        if (auto* sb = m_thumbView->horizontalScrollBar(); sb && sb->maximum() > 0) {
            centerRow = qBound(
                0,
                int((qint64(sb->value()) * (m_thumbModel->rowCount() - 1)) / sb->maximum()),
                m_thumbModel->rowCount() - 1);
        } else {
            return;
        }
    }
    if (auto* sb = m_thumbView->horizontalScrollBar(); sb && sb->isSliderDown()) {
        m_thumbModel->deferDispatch(60);
    }
    const int radius = qMax(14, viewW / cellW + 8);
    m_thumbModel->retainPathWindow(centerRow, radius);
}


void MainWindow::Impl::syncThumbnails() {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    if (!nav || !m_thumbModel || !m_thumbView) return;
    const auto guard = qScopeGuard([this] { m_syncingThumbnails = false; });
    m_syncingThumbnails = true;
    m_thumbModel->deferDispatch(100);
    m_thumbModel->setPaths(nav->entries());
    const int idx = nav->index();
    if (idx >= 0 && idx < m_thumbModel->rowCount()) {
        const QModelIndex mi = m_thumbModel->index(idx);
        m_thumbView->setCurrentIndex(mi);
        m_thumbView->scrollTo(mi, QAbstractItemView::PositionAtCenter);
        const int cellW = qMax(32, thumbnailSize());
        const int viewW = m_thumbView->viewport() ? m_thumbView->viewport()->width() : 1200;
        const int radius = qMax(14, viewW / cellW + 8);
        m_thumbModel->retainPathWindow(idx, radius);
    }
}

}  // namespace janus::ui
