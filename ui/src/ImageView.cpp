#include <QCoreApplication>
#include "ImageView.h"
#include "PyramidRenderer.h"
#include "RhiResidencyWidget.h"
#include "UmaImageAllocator.h"
#include "UiPerf.h"
#include "AerialOverlay.h"
#include "GestureOverlay.h"      // F35 片5:手势反馈层
#include "FrameSequencePlayer.h" // F18 片3b:APNG 播放体
#include "AnimPlaybackController.h"   // F18 HUD 片1:统一播放控制适配
#include "MagnifierPanel.h"      // 片G1(F04):画中画放大面板
#include "janus/core/Precision.h"
#include "janus/core/DisplayColorLut3D.h"
#include "janus/core/ExactImageBackingProof.h"
#include "janus/core/ExactImagePyramid.h"
#include "janus/ui/GpuProbe.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/plugin/IThemeService.h"
#include <QChildEvent>
#include <QColor>
#include <QColorSpace>
#include <QGuiApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <utility>
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QTimer>
#include <QMouseEvent>
#include <QMovie>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPointer>
#include <QPixmap>
#include <QResizeEvent>
#include <QScrollBar>
#include <QPainterPath>
#include <QScopeGuard>
#include <QTransform>
#include <QVarLengthArray>
#include <QVariant>
#include <QWheelEvent>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>

namespace janus::ui {

namespace {
// R1/T1.1:fromImage 耗时观测存储——单一 TU 所有权(见头文件注释)。
std::atomic<qint64> s_lastFromImageMs{-1};

// B3-02 巨图细节加载:画布左下的深色胶囊,静态进度环(就绪 / 总数)+「正在加载细节
// 41 / 48 块」。不转圈:动画会让下面的大图跟着每帧重绘。设计稿的「先显示低清预览」
// 不写(规则 6),低清预览本身就在画面上。
class TileProgressPill final : public QWidget {
public:
    explicit TileProgressPill(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("tileProgressPill"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setStyleSheet(QStringLiteral("background: transparent;"));
        hide();
    }
    void setProgress(int ready, int total, const QColor& accent) {
        m_ready = ready;
        m_total = total;
        m_accent = accent;
        setAccessibleName(text());
        resize(sizeHint());
        update();
    }
    QString text() const {
        return qtTrId("正在加载细节") + QStringLiteral("  ")
             + qtTrId("%1 / %2 块").arg(m_ready).arg(m_total);
    }
    QSize sizeHint() const override {
        const int fh = fontMetrics().height();
        const int ring = fh - 2;
        return {fh + ring + 8 + fontMetrics().horizontalAdvance(text()) + fh,
                fh + int(fh * 0.8)};
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x12, 0x14, 0x17, 219));
        p.drawRoundedRect(QRectF(rect()), height() / 2.0, height() / 2.0);
        const int fh = fontMetrics().height();
        const int ring = fh - 2;
        const QRectF ringRect(fh * 0.8, (height() - ring) / 2.0, ring, ring);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(255, 255, 255, 46), 2));
        p.drawEllipse(ringRect);
        if (m_total > 0) {
            p.setPen(QPen(m_accent, 2, Qt::SolidLine, Qt::RoundCap));
            p.drawArc(ringRect, 90 * 16, -int(360 * 16 * double(m_ready) / m_total));
        }
        const QString head = qtTrId("正在加载细节");
        int x = int(ringRect.right()) + 8;
        p.setPen(QColor(0xF2, 0xF2, 0xF4));
        p.drawText(QRect(x, 0, width() - x, height()), Qt::AlignVCenter | Qt::AlignLeft, head);
        x += fontMetrics().horizontalAdvance(head + QStringLiteral("  "));
        p.setPen(QColor(0xA9, 0xAC, 0xB5));
        p.drawText(QRect(x, 0, width() - x, height()), Qt::AlignVCenter | Qt::AlignLeft,
                   qtTrId("%1 / %2 块").arg(m_ready).arg(m_total));
    }

private:
    int m_ready = 0;
    int m_total = 0;
    QColor m_accent{0x52, 0xE4, 0xFC};
};

// B3-03 画布上的取样标记:跟随取样时是一圈取样框(浮层强调色内圈 + 深色外圈),
// 固定取样点后是一枚图钉。设计稿图钉上方的「P 已固定」小字不写(规则 6)。
// 独立小控件而非重画整张画布:悬停时只重绘新旧两小块。
class SampleMarker final : public QWidget {
public:
    explicit SampleMarker(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("magnifierSampleMarker"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setStyleSheet(QStringLiteral("background: transparent;"));
        hide();
    }
    void setPin(bool pin) { if (m_pin != pin) { m_pin = pin; update(); } }
    void setAccent(const QColor& c) { if (m_accent != c) { m_accent = c; update(); } }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        if (!m_pin) {
            p.setPen(QPen(QColor(0, 0, 0, 153), 1));
            p.drawRect(rect().adjusted(0, 0, -1, -1));
            p.setPen(QPen(m_accent, 1));
            p.drawRect(rect().adjusted(1, 1, -2, -2));
            return;
        }
        // 图钉:圆头 + 尖脚,尖端落在取样点(控件底边正中)。
        p.setRenderHint(QPainter::Antialiasing);
        const qreal w = width(), h = height();
        const qreal r = w / 2.0 - 1.0;
        QPainterPath pin;
        pin.addEllipse(QPointF(w / 2.0, r + 1.0), r, r);
        QPainterPath tail;
        tail.moveTo(w / 2.0 - r * 0.55, r * 1.6);
        tail.lineTo(w / 2.0, h - 1.0);
        tail.lineTo(w / 2.0 + r * 0.55, r * 1.6);
        tail.closeSubpath();
        pin = pin.united(tail);
        p.setPen(QPen(QColor(0, 0, 0, 153), 1));
        p.setBrush(m_accent);
        p.drawPath(pin);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x12, 0x14, 0x17));
        p.drawEllipse(QPointF(w / 2.0, r + 1.0), r * 0.35, r * 0.35);
    }

private:
    bool m_pin = false;
    QColor m_accent{0x52, 0xE4, 0xFC};
};

class ViewportOverlayWatcher final : public QObject {
public:
    ViewportOverlayWatcher(QPointer<QWidget>* trackedViewport,
                           QVector<QPointer<QWidget>>* overlays,
                           qsizetype* childCount,
                           QObject* parent)
        : QObject(parent)
        , m_trackedViewport(trackedViewport)
        , m_overlays(overlays)
        , m_childCount(childCount) {}

    bool eventFilter(QObject* watched, QEvent* event) override {
        if (!*m_trackedViewport || watched != *m_trackedViewport)
            return false;
        if (event->type() == QEvent::ChildAdded) {
            auto* ce = static_cast<QChildEvent*>(event);
            if (QObject* child = ce->child(); child && child->isWidgetType()) {
                auto* w = static_cast<QWidget*>(child);
                if (!m_overlays->contains(w))
                    m_overlays->append(w);
            }
            *m_childCount = (*m_trackedViewport)->children().size();
        } else if (event->type() == QEvent::ChildRemoved) {
            auto* ce = static_cast<QChildEvent*>(event);
            if (QObject* child = ce->child()) {
                m_overlays->removeIf([child](const QPointer<QWidget>& p) {
                    return p.isNull() || static_cast<const QObject*>(p.data()) == child;
                });
            }
            *m_childCount = (*m_trackedViewport)->children().size();
        }
        return false;
    }

private:
    QPointer<QWidget>* m_trackedViewport;
    QVector<QPointer<QWidget>>* m_overlays;
    qsizetype* m_childCount;
};
}  // namespace

qint64 ImageView::lastFromImageMsForTest() {
    return s_lastFromImageMs.load(std::memory_order_relaxed);
}

void ImageView::setPerfContextForDiagnostics(base::PerfContext context) {
    if (!perf::observing()) return;
    if (!context.operationId) context = perf::newContext();
    m_perfContext = context;
    m_perfPendingPaint = true;
    perf::setContext(this, context);
    setProperty("perfPaintedOperationId", QVariant::fromValue(quint64(0)));
    setProperty("perfTargetPaintSteadyNs", QVariant::fromValue(qint64(0)));
    m_renderer->setPerfContextForDiagnostics(context);
    m_compare.setPerfContextForDiagnostics(context);
}

void ImageView::paintEvent(QPaintEvent* event) {
    base::PerfScope scope("ui.image_view.paint", m_perfContext);
    m_exactRasterPainted = false;
    QGraphicsView::paintEvent(event);
    if (perf::observing()) setProperty("perfPaintCount", property("perfPaintCount").toULongLong() + 1);
    if (!m_rhiCandidate) recordTargetPaint();
    // B3-02:细节瓦片还没到齐时左下角提示进度。绘制里只比对计数,真正改胶囊放到节流
    // 定时器里(不在父控件绘制中途增删子控件)。
    const int ready = m_pyramid && !m_rhiCandidate ? m_renderer->visibleTilesReady() : 0;
    const int total = m_pyramid && !m_rhiCandidate ? m_renderer->visibleTilesTotal() : 0;
    if ((ready != m_tileReadyShown || total != m_tileTotalShown) && m_tilePillTimer
        && !m_tilePillTimer->isActive())
        m_tilePillTimer->start();
    if (m_exactPendingToken && !m_rhiCandidate && m_exactRasterPainted
        && event->region().intersects(mapFromScene(QRectF(QPointF(), imageSize())).boundingRect()))
        queueExactPresentation(false);
}

void ImageView::recordTargetPaint() {
    if (perf::observing() && m_perfPendingPaint && !imageSize().isEmpty()) {
        const qint64 paintedNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        m_perfPendingPaint = false;
        setProperty("perfTargetPaintSteadyNs", QVariant::fromValue(paintedNs));
        setProperty("perfPaintedOperationId", QVariant::fromValue(m_perfContext.operationId));
        base::perfInstant("ui.image_view.first_target_paint", m_perfContext);
        // Local QImage holders only. The pixmap/backend and provider storage
        // are separate inventories, not falsely added as private process bytes.
        perf::counter(this, "perfImageHolderBytes", "ui.image_view.qimage_unique_bytes",
            perf::uniqueImageBytes({&m_source, &m_displayBase, &m_pyramidPreview,
                &m_compare.beforeSource(), &m_compare.beforeDisplay()}), m_perfContext);
    }
}

ImageView::ImageView(QWidget* parent, QWidget* viewportWidget)
    : QGraphicsView(parent) {
    // 片8 GPU 画布:注入视口须先于一切 viewport() 消费(子部件/属性)。
    if (viewportWidget) setViewport(viewportWidget);
    attachViewportOverlayTracker();
    m_scene = new QGraphicsScene(this);
    m_item  = m_scene->addPixmap(QPixmap());
    setScene(m_scene);
    m_renderer = new PyramidRenderer(this);
    m_tilePill = new TileProgressPill(viewport());
    m_tilePillTimer = new QTimer(this);
    m_tilePillTimer->setSingleShot(true);
    m_tilePillTimer->setInterval(100);   // 约 10 Hz,瓦片陆续到齐时不逐块刷新
    connect(m_tilePillTimer, &QTimer::timeout, this, [this] {
        const bool gpu = m_rhiCandidate;   // GPU 画布走自己的瓦片路径,这里的计数不作数
        const int ready = m_pyramid && !gpu ? m_renderer->visibleTilesReady() : 0;
        const int total = m_pyramid && !gpu ? m_renderer->visibleTilesTotal() : 0;
        m_tileReadyShown = ready;
        m_tileTotalShown = total;
        auto* pill = static_cast<TileProgressPill*>(m_tilePill);
        if (total <= 0 || ready >= total) {
            pill->hide();
            return;
        }
        pill->setProgress(ready, total,
                          m_theme ? janus::uikit::chromeColor(janus::uikit::ChromeToken::OverlayAccent,
                                                             m_theme->mode())
                                  : QColor(0x52, 0xE4, 0xFC));
        pill->move(kOverlayMargin, viewport()->height() - pill->height() - kOverlayMargin);
        pill->show();
        pill->raise();
    });
    m_compare.init(this, viewport());
    m_renderer->setObjectName(QStringLiteral("imagePyramidRenderer"));
    connect(m_renderer, &PyramidRenderer::updated, this, [this] {
        viewport()->update();
        refreshPyramidSamples();
    });
    connect(m_renderer, &PyramidRenderer::regionFailed, this, [this](QRect region) {
        if (region.contains(m_pendingPick)) m_pendingPick = {-1, -1};
    });

    setRenderHint(QPainter::SmoothPixmapTransform, true);
    setRenderHint(QPainter::Antialiasing, true);
    setDragMode(QGraphicsView::ScrollHandDrag);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setResizeAnchor(QGraphicsView::AnchorViewCenter);
    setAlignment(Qt::AlignCenter);
    setFrameShape(QFrame::NoFrame);
    // QGraphicsView 默认 acceptDrops=true:拖放目标解析自光标下控件上行,
    // 到本视图即停,而场景无人处理 → 整个画布区拖不进图。显式关闭(连同
    // viewport),让拖放继续上行由 MainWindow::dropEvent 兜底开图。
    setAcceptDrops(false);
    viewport()->setAcceptDrops(false);

    m_placeholder = new QLabel(viewport());
    m_placeholder->setAlignment(Qt::AlignCenter);
    m_placeholder->hide();
    applyTheme();   // 设画布底色 + 占位文字色（无主题时为恒深兜底）

    m_overlay = new AerialOverlay(viewport());
    m_overlay->hide();
    connect(m_overlay, &AerialOverlay::centerRequested, this,
            [this](QPointF imagePos) {
                centerOn(imagePos);   // 触发 scrollContentsBy → updateOverlay
            });

    m_magnifier = new MagnifierPanel(viewport());   // 片G1 画中画放大面板(默认隐)
    m_magnifier->hide();
    // F04 片1:面板关闭钮 → 宿主取消勾选菜单动作(经本信号收敛)。
    connect(m_magnifier, &MagnifierPanel::closeRequested, this,
            &ImageView::magnifierCloseRequested);
    // F04 片3:停靠角循环(右上→右下→左下→左上;右下时鸟瞰让位)。
    connect(m_magnifier, &MagnifierPanel::dockCycleRequested, this, [this]() {
        m_magnifierCorner = (m_magnifierCorner + 1) % 4;
        positionMagnifier();
        updateOverlay();
        emit magnifierDockChanged(m_magnifierCorner);
    });
    // F04 片3:倍率变化 → 状态栏「画中画 N×」重发 + 读数不变但档位变。
    connect(m_magnifier, &MagnifierPanel::zoomChanged, this,
            [this](int) {
                if (m_pyramid) refreshPyramidSamples();
                refreshMagnifierReadout();
                updateSampleMarker();
            });
    // B3-03:固定 / 解除 → 画布标记换形,状态栏段补「· 已固定」(载荷没变也重发一次)。
    connect(m_magnifier, &MagnifierPanel::pinnedChanged, this, [this](bool) {
        updateSampleMarker();
        m_lastReadoutSent = false;
        refreshMagnifierReadout();
    });
    m_sampleMarker = new SampleMarker(viewport());

    // F04 片3:快捷键提示丸(设计 #hint,开面板短暂显示)。
    m_magnifierHint = new QLabel(viewport());
    m_magnifierHint->setObjectName(QStringLiteral("magnifierHint"));
    m_magnifierHint->setTextFormat(Qt::RichText);
    m_magnifierHint->setText(qtTrId(
        "移动鼠标取样 · <b style='color:#f2f4f7'>滚轮</b> 调倍率 · "
        "<b style='color:#f2f4f7'>P</b> 固定 · "
        "<b style='color:#f2f4f7'>G</b> 像素网格"));
    m_magnifierHint->setStyleSheet(QStringLiteral(
        "QLabel#magnifierHint{background:rgba(24,26,32,200);"
        "border:1px solid rgba(255,255,255,36);border-radius:%1px;"
        "color:#c0c5ce;padding:%2px %3px;}")
        .arg(qRound(fontMetrics().height() * 0.9))
        .arg(std::max(3, qRound(fontMetrics().height() * 0.3)))
        .arg(std::max(8, qRound(fontMetrics().height() * 0.9))));
    m_magnifierHint->hide();
    // 终轮低2:可重启的成员单发定时器——快速关开面板时,旧 singleShot
    // 不再把新一轮提示丸提前隐掉(start 即重置)。
    m_magnifierHintTimer = new QTimer(this);
    m_magnifierHintTimer->setSingleShot(true);
    connect(m_magnifierHintTimer, &QTimer::timeout, m_magnifierHint,
            &QWidget::hide);
    syncViewportOverlays();
}

ImageView::~ImageView() {
    // Child renderer signals must not run after our presentation state dies.
    m_rhiCandidate = false;
    if (m_rhiCanvas) disconnect(m_rhiCanvas, nullptr, this, nullptr);
    delete m_rhiCanvas; m_rhiCanvas = nullptr;
    // Drain before ImageView members disappear; completion events target the
    // renderer and are discarded when it is deleted.
    delete m_renderer; m_renderer = nullptr;
    m_compare.shutdown();
}

bool ImageView::rhiCanvasSupported() {
#ifdef JANUS_ENABLE_QRHI_WIDGET
    return GpuProbe::preferredRhiBackend() != GpuProbe::RhiBackend::Null;
#else
    return false;
#endif
}

void ImageView::setRhiCanvasEnabled(bool enabled) {
    const GpuProbe::RhiBackend preferred = enabled ? GpuProbe::preferredRhiBackend()
                                                   : GpuProbe::RhiBackend::Null;
    enabled = enabled && preferred != GpuProbe::RhiBackend::Null;
    if (enabled == m_rhiEnabled) return;
    if (enabled && !m_rhiCanvas) {
        // Configure the API before showing the top-level window. All renderer
        // widgets in this window must use the selected RHI backend; never inject QOpenGLWidget.
        if (window()->isVisible()) return;
        m_rhiCanvas = new RhiResidencyWidget(viewport());
        m_rhiCanvas->setObjectName(QStringLiteral("imageRhiCanvas"));
        m_rhiCanvas->setAttribute(Qt::WA_TransparentForMouseEvents);
        m_rhiCanvas->setFocusPolicy(Qt::NoFocus);
        m_rhiCanvas->hide();
        RhiResidencyWidget::Backend targetBackend = RhiResidencyWidget::Backend::Null;
        switch (preferred) {
        case GpuProbe::RhiBackend::Direct3D11: targetBackend = RhiResidencyWidget::Backend::Direct3D11; break;
        case GpuProbe::RhiBackend::Direct3D12: targetBackend = RhiResidencyWidget::Backend::Direct3D12; break;
        case GpuProbe::RhiBackend::Metal: targetBackend = RhiResidencyWidget::Backend::Metal; break;
        case GpuProbe::RhiBackend::Vulkan: targetBackend = RhiResidencyWidget::Backend::Vulkan; break;
        case GpuProbe::RhiBackend::OpenGL: targetBackend = RhiResidencyWidget::Backend::OpenGL; break;
        case GpuProbe::RhiBackend::Null: targetBackend = RhiResidencyWidget::Backend::Null; break;
        }
        if (!m_rhiCanvas->setBackend(targetBackend)) {
            delete m_rhiCanvas; m_rhiCanvas = nullptr;
            return;
        }
        m_rhiPresentTimer = new QTimer(this);
        m_rhiPresentTimer->setSingleShot(true);
        connect(m_rhiPresentTimer, &QTimer::timeout, this, [this] {
            fallBackFromRhi(QStringLiteral("The canvas did not present a frame in time."));
        });
        connect(m_rhiCanvas, &RhiResidencyWidget::frameSubmitted, this,
                [this](quint64 generation, quint64 revision) {
            if (!m_rhiCandidate || generation != m_rhiExpectedGeneration
                || revision != m_rhiCanvas->presentationRevision()) return;
            const bool firstFrame = !m_rhiPresented;
            m_rhiPresentTimer->stop();
            m_rhiPresented = true;
            m_rhiSubmittedRevision = revision;
            if (m_pyramid) {
                const auto tiles = m_rhiCanvas->pyramidDiagnostics();
                setProperty("rhiVisibleTiles", tiles.visibleTiles);
                setProperty("rhiDrawableTiles", tiles.drawableTiles);
                // An overview is a valid first presentation, but is never
                // reported as completed detailed viewport rendering.
                setProperty("rhiVisibleDetailComplete", tiles.visibleTiles > 0
                    && tiles.drawableTiles == tiles.visibleTiles);
            }
            recordTargetPaint();
            if (firstFrame) viewport()->update();
            queueExactPresentation(true);
        });
        connect(m_rhiCanvas, &RhiResidencyWidget::renderFailed, this,
                [this](quint64 generation, const QString& reason) {
            if (m_rhiCandidate && generation == m_rhiExpectedGeneration)
                fallBackFromRhi(reason);
        });
    }
    m_rhiEnabled = enabled;
    if (m_rhiCanvas) m_rhiCanvas->setHighDepthEnabled(m_rhiColorPipeline);
    if (!enabled) ensureCpuDisplayBase();
    if (!sourceSize().isEmpty()) applyOrientation();
    else if (!enabled) clearRhiSource();
}

void ImageView::setRhiColorPipelineEnabled(bool enabled) {
    if (m_rhiColorPipeline == enabled) return;
    m_rhiColorPipeline = enabled;
    if (m_rhiCanvas) {
        m_rhiCanvas->setHighDepthEnabled(enabled);
        if (!enabled) m_rhiCanvas->clearDisplayLut3D();
    }
    if (!enabled) ensureCpuDisplayBase();
    m_rhiSourceKey = 0;
    if (!sourceSize().isEmpty()) applyOrientation();
}

void ImageView::ensureCpuDisplayBase() const {
    if (!m_displayBaseDeferred) return;
    m_displayBaseDeferred = false;
    if (!m_source.isNull()) {
        m_displayBase = janus::core::convertImageForDisplay(
            m_source, m_displayProfile, m_displayColorSettings, m_floatPreview);
    }
}

bool ImageView::canUseRhiCanvas() const {
    if (!m_rhiEnabled || m_rhiFailed || !m_rhiCanvas || !m_fullResolution
        || m_movie || m_player || m_compare.enabled()) return false;
    // Providers retain original precision/ICC for ROI and output. Their
    // bounded display tiles use the same 8-bit conversion as raster paint.
    if (m_pyramid) return m_renderer && !m_renderer->sourceSize().isEmpty();
    if (m_source.isNull()) return false;
    const bool gpuColor = m_rhiColorPipeline && m_rhiCanvas->supportsGpuColorPipeline();
    if (!gpuColor) {
        if (janus::core::isDeepColor(m_source) || janus::core::isFloatImageFormat(m_source.format()))
            return false;
        const QColorSpace colorSpace = m_source.colorSpace();
        if (colorSpace.isValid() && colorSpace != QColorSpace(QColorSpace::SRgb)) return false;
    }
    m_rhiCanvas->setHighDepthEnabled(gpuColor);
    const qint64 pixels = qint64(m_source.width()) * m_source.height();
    return pixels < 16ll * 1024 * 1024
        && m_rhiCanvas->supportsSourceImage(m_source);
}

bool ImageView::rasterPixmapAllocatedForTest() const {
    return m_item && !m_item->pixmap().isNull();
}

bool ImageView::tryReplaceSourceWithExactBacking(const core::ExactImageBackingProof& proof,
        const QImage& boundedPreview, quint64 expectedSourceToken, quint64 presentationToken) {
    if (!isVisible() || !viewport()->isVisible() || window()->isMinimized()
        || expectedSourceToken != m_animInstallGen || !presentationToken || presentationToken <= m_exactLastToken
        || m_exactPendingToken || !m_fullResolution || m_movie || m_player || m_crop.isActive() || m_gestureActive
        || m_compare.enabled() || sourceSize().isEmpty()) return false;
    if (!proof.matchesSource(m_source) && !core::memoryPyramidMatchesBackingProof(m_pyramid, proof)) return false;
    const auto backing = proof.backing();
    if (!backing || backing->descriptor().size != sourceSize()) return false;
    const QImage& preview = boundedPreview.isNull() ? m_pyramidPreview : boundedPreview;
    // No whole-image conversion on this GUI seam. A static source gets a
    // compact worker preview; memory pyramids already have a bounded one.
    if (preview.isNull() || preview.width() > 1024 || preview.height() > 1024
        || preview.sizeInBytes() > 16ll * 1024 * 1024) return false;
    QImage compact = preview.convertToFormat(QImage::Format_ARGB32_Premultiplied).copy();
    compact.setDevicePixelRatio(1); // Provider coordinates always describe physical source pixels.
    const auto provider = core::ExactImagePyramid::create(backing, compact);
    if (!provider || compact.isNull()) return false;
    const QPointer<ImageView> guard(this);
    const QPointF priorCenter = center();
    // This is storage conversion of the same accepted source, not navigation:
    // do not call installPyramidImage/stopMovie or reset orientation/view policy.
    clearRhiSource();
    if (!guard || m_animInstallGen != expectedSourceToken) return false;
    m_source = {}; m_displayBase = {};
    m_overlayThumbDirty = false;
    m_item->setPixmap({});
    m_pendingPick = {-1, -1}; m_pendingHover = {-1, -1};
    m_pyramid = provider;
    m_pyramidPreview = compact;
    m_exactBacking = backing;
    m_renderer->setSource(provider, compact);
    if (!guard || m_animInstallGen != expectedSourceToken || m_pyramid != provider) return false;
    refreshPyramidGeometry(); // Also drops a disabled magnifier's previous full image.
    if (!guard || m_animInstallGen != expectedSourceToken || m_pyramid != provider) return false;
    setCenter(priorCenter);
    if (!guard || m_animInstallGen != expectedSourceToken || m_pyramid != provider) return false;
    if (canUseRhiCanvas()) installRhiSource();
    if (!guard || m_animInstallGen != expectedSourceToken || m_pyramid != provider) return false;
    updateOverlay();
    if (!guard || m_animInstallGen != expectedSourceToken || m_pyramid != provider) return false;
    return beginExactPresentation(expectedSourceToken, presentationToken);
}

bool ImageView::requestExactBackingPresentation(std::shared_ptr<const core::ExactImageBacking> backing,
        quint64 expectedSourceToken, quint64 presentationToken) {
    if (!backing || backing != m_exactBacking) return false;
    return beginExactPresentation(expectedSourceToken, presentationToken);
}

bool ImageView::beginExactPresentation(quint64 expectedSourceToken, quint64 presentationToken) {
    if (!m_exactBacking || !m_pyramid || !isVisible() || !viewport()->isVisible() || window()->isMinimized()
        || expectedSourceToken != m_animInstallGen || !presentationToken || presentationToken <= m_exactLastToken
        || m_exactPendingToken) return false;
    m_exactPendingToken = m_exactLastToken = presentationToken;
    m_exactSourceToken = expectedSourceToken;
    m_exactRendererGeneration = m_renderer->generation();
    m_exactAckQueued = false;
    viewport()->update();
    if (m_rhiCandidate) m_rhiCanvas->update();
    return true;
}

void ImageView::cancelExactBackingPresentation(quint64 presentationToken) {
    if (presentationToken && presentationToken == m_exactPendingToken) cancelExactPresentation();
}

void ImageView::cancelExactPresentation() {
    const quint64 token = std::exchange(m_exactPendingToken, 0);
    m_exactAckQueued = false;
    if (token) QMetaObject::invokeMethod(this, [this, token] {
        emit exactSourceReplacementCanceled(token);
    }, Qt::QueuedConnection);
}

void ImageView::queueExactPresentation(bool gpu) {
    if (!m_exactPendingToken || m_exactAckQueued || !isVisible() || !viewport()->isVisible()
        || window()->isMinimized() || m_exactSourceToken != m_animInstallGen
        || m_exactRendererGeneration != m_renderer->generation()) return;
    const quint64 token = m_exactPendingToken;
    const quint64 revision = gpu ? m_rhiSubmittedRevision : 0;
    const QTransform transform = sourceToDisplay(sourceSize()) * viewportTransform();
    const QSize viewportSize = viewport()->size();
    const qreal dpr = viewport()->devicePixelRatioF();
    m_exactAckQueued = true;
    // Emit outside the native/paint callback. Direct consumers may navigate or
    // destroy the view; revalidate the actual presentation before notifying.
    QMetaObject::invokeMethod(this, [this, token, revision, transform, viewportSize, dpr, gpu] {
        if (token != m_exactPendingToken) return;
        m_exactAckQueued = false;
        if (!isVisible() || !viewport()->isVisible() || window()->isMinimized()
            || m_exactSourceToken != m_animInstallGen || m_exactRendererGeneration != m_renderer->generation()) return;
        if (transform != sourceToDisplay(sourceSize()) * viewportTransform()
            || viewportSize != viewport()->size() || dpr != viewport()->devicePixelRatioF()) return;
        if (gpu ? (!m_rhiCandidate || !m_rhiPresented || revision != m_rhiCanvas->presentationRevision())
                : m_rhiCandidate) return;
        m_exactPendingToken = 0;
        emit exactSourcePresented(token);
    }, Qt::QueuedConnection);
}

void ImageView::clearRhiSource() {
    m_rhiCandidate = false;
    m_rhiPresented = false;
    m_rhiSourceKey = 0;
    m_rhiSubmittedRevision = 0;
    setProperty("rhiVisibleTiles", 0);
    setProperty("rhiDrawableTiles", 0);
    setProperty("rhiVisibleDetailComplete", false);
    if (m_rhiPresentTimer) m_rhiPresentTimer->stop();
    if (m_rhiCanvas) {
        m_rhiCanvas->hide();
        m_rhiCanvas->clearDisplayLut3D();
        if (m_rhiCanvas->pyramidSource() || !m_rhiCanvas->cpuTile().isNull())
            m_rhiCanvas->setTile({});
    }
}

void ImageView::installRhiSource() {
    m_rhiCandidate = true;
    if (m_pyramid) {
        m_rhiCanvas->clearDisplayLut3D();
        if (m_rhiCanvas->pyramidSource() != m_renderer) {
            m_rhiPresented = false;
            if (!m_rhiCanvas->setPyramidSource(m_renderer)) {
                fallBackFromRhi(QStringLiteral("The tile scheduler could not be attached."));
                return;
            }
        }
        m_rhiExpectedGeneration = m_rhiCanvas->generation();
    } else {
        const bool gpuColor = m_rhiColorPipeline && m_rhiCanvas->supportsGpuColorPipeline();
        m_rhiCanvas->setHighDepthEnabled(gpuColor);
        if (gpuColor) {
            const auto hdr = janus::core::inspectHdrImage(m_source);
            m_rhiCanvas->setDisplayLut3D(janus::core::bakeDisplayColorLut3D(
                m_source.colorSpace(), hdr.transfer, m_displayColorSettings,
                m_displayProfile, m_floatPreview));
            QImage gpuTile = UmaImageAllocator::promoteIfEligible(m_source);
            if (m_rhiSourceKey != gpuTile.cacheKey()) {
                m_rhiPresented = false;
                m_rhiSourceKey = gpuTile.cacheKey();
                m_rhiCanvas->setTile(gpuTile);
                m_rhiExpectedGeneration = m_rhiCanvas->generation();
            }
        } else {
            m_rhiCanvas->clearDisplayLut3D();
            ensureCpuDisplayBase();
            if (m_displayBase.constBits() != m_source.constBits())
                m_displayBase = UmaImageAllocator::promoteIfEligible(m_displayBase);
            if (m_rhiSourceKey != m_displayBase.cacheKey()) {
                m_rhiPresented = false;
                m_rhiSourceKey = m_displayBase.cacheKey();
                m_rhiCanvas->setTile(m_displayBase);
                m_rhiExpectedGeneration = m_rhiCanvas->generation();
            }
        }
    }
    syncRhiCanvas();
}

void ImageView::syncRhiCanvas() {
    if (!m_rhiCandidate || !m_rhiCanvas) return;
    if (!canUseRhiCanvas()) {
        fallBackFromRhi(QStringLiteral("The image exceeds the initialized device limits."));
        return;
    }
    m_rhiCanvas->setGeometry(viewport()->rect());
    // QTransform's row-vector product maps source -> display -> viewport.
    const QTransform transform = sourceToDisplay(sourceSize()) * viewportTransform();
    if (!m_rhiCanvas->setSourceToViewportTransform(transform)) {
        fallBackFromRhi(QStringLiteral("The image presentation transform is invalid."));
        return;
    }
    const auto checker = checkerStyle();
    const QPoint origin = mapFromScene(QRectF(QPointF(), imageSize())).boundingRect().topLeft();
    m_rhiCanvas->setCanvasBackground(backgroundBrush().color(), m_checkerboard && m_itemHasAlpha,
        checker.first, checker.second, checker.side, origin);
    if (m_pyramid && m_rhiSubmittedRevision != m_rhiCanvas->presentationRevision())
        setProperty("rhiVisibleDetailComplete", false);
    m_rhiCanvas->lower(); // ordinary QWidget overlays remain above the renderer
    m_rhiCanvas->show();
    if (!m_rhiPresented && isVisible() && !m_rhiPresentTimer->isActive())
        m_rhiPresentTimer->start(2000);
}

void ImageView::fallBackFromRhi(const QString& reason) {
    if (!m_rhiCandidate) return;
    m_rhiFailed = true; // no repeated device retries while browsing this window
    setProperty("rhiFallbackReason", reason);
    clearRhiSource();
    ensureCpuDisplayBase();
    if (m_pyramid) refreshPyramidGeometry();
    else setDisplayImage(orientedCopy(m_displayBase));
    viewport()->update();
}

void ImageView::setThemeService(janus::plugin::IThemeService* theme) {
    m_theme = theme;
    applyTheme();
}

void ImageView::applyTheme() {
    if (m_applyingTheme) return;
    m_applyingTheme = true;
    const auto resetGuard = qScopeGuard([this] { m_applyingTheme = false; });
    using janus::plugin::ThemeToken;
    QColor stage(32, 32, 32), faint(0x88, 0x88, 0x88);   // 兜底：恒深画布 + 灰占位
    if (m_theme) {
        stage = m_theme->color(ThemeToken::Stage);
        faint = m_theme->color(ThemeToken::TextFaint);
    }
    setBackgroundBrush(stage);
    syncRhiCanvas();
    if (m_gestureOverlay && m_theme)   // B3-08 手势轨迹 / 方向块 / 结果图标
        m_gestureOverlay->setAccent(
            janus::uikit::chromeColor(janus::uikit::ChromeToken::OverlayAccent, m_theme->mode()),
            janus::uikit::chromeColor(janus::uikit::ChromeToken::OverlayAccentInk, m_theme->mode()));
    if (m_magnifier && m_theme)   // B3-03:P / G / 倍率选中与中心像素框用浮层强调色
        m_magnifier->setAccent(
            janus::uikit::chromeColor(janus::uikit::ChromeToken::OverlayAccent, m_theme->mode()),
            janus::uikit::chromeColor(janus::uikit::ChromeToken::OverlayAccentInk, m_theme->mode()));
    if (m_placeholder) {
        const QString qss = QStringLiteral("color:%1; background:transparent; font-size:15px;")
            .arg(faint.name());
        if (m_placeholder->styleSheet() != qss) m_placeholder->setStyleSheet(qss);
    }
}

void ImageView::changeEvent(QEvent* e) {
    QGraphicsView::changeEvent(e);
    if (e->type() == QEvent::StyleChange
        || e->type() == QEvent::PaletteChange
        || e->type() == QEvent::ApplicationPaletteChange)
        applyTheme();   // qApp 切主题会派发这些事件 → 重读令牌
    if (e->type() == QEvent::FontChange) syncRhiCanvas();
    // 片1复核低2:字体变化 → 面板 relayout 改尺寸,右上锚定须重算;
    // 子件的 FontChange 在父件之后派发,排队到级联结束后再定位。
    if (e->type() == QEvent::FontChange)
        QMetaObject::invokeMethod(
            this,
            [this]() {
                if (m_magnifier && m_magnifier->isVisible())
                    positionMagnifier();
            },
            Qt::QueuedConnection);
}

void ImageView::setDisplayImage(const QImage& shown) {
    base::PerfScope scope("ui.image_view.install_pixmap", m_perfContext, shown.sizeInBytes());
    if (m_placeholder) m_placeholder->hide();
    // 16d(设计 D5):高位深帧显示前显式降 8——单点覆盖所有显示路径
    // (换图/旋转翻转/动画帧),QPixmap 转换与鸟瞰缩略全在 8-bit 上跑,
    // 交互性能与现状一致;m_source 保留高位深供编辑链取真值。
    const bool useRhi = canUseRhiCanvas();
    if (useRhi) {
        m_item->setPixmap({});
        m_displaySize = m_rotation % 180
            ? QSize(m_source.height(), m_source.width()) : m_source.size();
        m_scene->setSceneRect(QRectF(QPointF(), m_displaySize));
        installRhiSource();
    } else {
        ensureCpuDisplayBase();
        const QImage& cpuShown = (&shown == &m_displayBase) ? m_displayBase : shown;
        const QImage display = (janus::core::isDeepColor(cpuShown) || janus::core::isFloatImageFormat(cpuShown.format()))
            ? cpuShown.convertToFormat(QImage::Format_ARGB32)
            : cpuShown;
        clearRhiSource();
        QElapsedTimer fromImageTimer;
        fromImageTimer.start();
        m_item->setPixmap(QPixmap::fromImage(display));
        m_displaySize = display.isNull() ? QSize(0, 0) : display.size();
        s_lastFromImageMs.store(fromImageTimer.elapsed(), std::memory_order_relaxed);
        m_scene->setSceneRect(m_item->boundingRect());
    }
    // 片2 棋盘格:Alpha 判定归 updateSourceAndDisplayBase(源语义实测,复核
    // 修正 中5);此处只处理清空路径,不从展示缓冲格式反推。
    if (shown.isNull()) m_itemHasAlpha = false;

    if (!shown.isNull()) {
        m_overlayThumbDirty = true;
    } else {
        m_overlayThumbDirty = false;
        if (m_overlay) m_overlay->setImageData(QImage(), QSize());
    }
    // 片G1:换帧/朝向变化后刷新放大面板采样源(仅激活时,内部按有无图显隐)。
    if (m_magnifier && m_magnifierEnabled) {
        if (!shown.isNull()) {
            ensureCpuDisplayBase();
            const QImage& magBase = useRhi ? m_displayBase : m_item->pixmap().toImage();
            m_magnifier->setSource(useRhi ? orientedCopy(magBase) : magBase);
        } else {
            m_magnifier->setSource(QImage());
        }
        m_magnifier->setVisible(!shown.isNull());
        if (!shown.isNull()) { positionMagnifier(); m_magnifier->raise(); }
        refreshMagnifierReadout();   // F04 片2:换帧后聚焦不动但色值变
    }
}

QImage ImageView::displayedImage() const {
    if (m_rhiCandidate && !m_pyramid) {
        ensureCpuDisplayBase();
        if (!m_displayBase.isNull())
            return orientedCopy(m_displayBase);
    }
    if (m_item && !m_item->pixmap().isNull())
        return m_item->pixmap().toImage();
    return QImage();
}

QImage ImageView::displayedImageForTest() const {
    return m_item ? m_item->pixmap().toImage() : QImage();
}

void ImageView::updateSourceAndDisplayBase(const QImage& img,
                                           bool keepAlphaVerdict,
                                           std::optional<bool> knownHasAlpha) {
    m_source = img;
    const bool gpuColor = m_rhiColorPipeline && m_rhiCanvas && m_rhiCanvas->supportsGpuColorPipeline();
    if (m_rhiCanvas) m_rhiCanvas->setHighDepthEnabled(gpuColor);
    const bool deferCpuDisplay = !img.isNull()
        && gpuColor && m_rhiEnabled && !m_rhiFailed
        && m_fullResolution && !m_movie && !m_player && !m_compare.enabled()
        && qint64(img.width()) * img.height() < 16ll * 1024 * 1024
        && m_rhiCanvas->supportsSourceImage(img);
    if (deferCpuDisplay) {
        m_displayBase = img; // Zero-copy COW handle; CPU conversion deferred until raster fallback
        m_displayBaseDeferred = true;
    } else {
        m_displayBaseDeferred = false;
        // B3-T1/B3-T2: Single-pass display pipeline — controlled HDR->SDR tone map
        // and per-monitor ICC conversion run solely on m_displayBase; m_source stays
        // untouched so pickers, editors, and SafeSaver never see double conversion.
        m_displayBase = janus::core::convertImageForDisplay(
            img, m_displayProfile, m_displayColorSettings, m_floatPreview);
    }
    if (!keepAlphaVerdict) {
        if (!img.hasAlphaChannel()
            || (janus::core::isFloatImageFormat(img.format())
                && m_floatPreview.channel != janus::core::PreviewChannel::Rgb)) {
            m_itemHasAlpha = false;
        } else if (knownHasAlpha.has_value()) {
            m_itemHasAlpha = *knownHasAlpha;
        } else {
            m_itemHasAlpha = janus::core::imageHasNonOpaqueAlpha(deferCpuDisplay ? m_source : m_displayBase);
        }
    }
}

void ImageView::setFloatPreviewOptions(const janus::core::FloatPreviewOptions& options,
                                       bool rerender) {
    if (m_floatPreview == options) return;
    m_floatPreview = options;
    if (!rerender) return;
    if (!m_source.isNull() && janus::core::isFloatImageFormat(m_source.format())) {
        if (m_rhiColorPipeline && canUseRhiCanvas()) {
            m_displayBase = m_source;
            m_displayBaseDeferred = true;
            m_itemHasAlpha = m_source.hasAlphaChannel()
                && m_floatPreview.channel == janus::core::PreviewChannel::Rgb
                && janus::core::imageHasNonOpaqueAlpha(m_source);
            installRhiSource();
        } else {
            m_displayBaseDeferred = false;
            m_displayBase = janus::core::convertImageForDisplay(
                m_source, m_displayProfile, m_displayColorSettings, m_floatPreview);
            m_itemHasAlpha = m_source.hasAlphaChannel()
                && m_floatPreview.channel == janus::core::PreviewChannel::Rgb
                && janus::core::imageHasNonOpaqueAlpha(m_displayBase);
            setDisplayImage(canUseRhiCanvas() ? m_displayBase : orientedCopy(m_displayBase));
            syncRhiCanvas();
        }
        if (m_checkerboard) viewport()->update();
        if (!m_compare.beforeSource().isNull()) rebuildCompareBefore();
    }
}

void ImageView::applyDisplayColorUpdate() {
    if (m_renderer) m_renderer->setDisplayColor(m_displayProfile, m_displayColorSettings);
    m_compare.setDisplayColor(m_displayProfile, m_displayColorSettings);
    if (m_pyramid) {
        m_pyramidPreview = m_renderer ? m_renderer->overview() : QImage();
        refreshPyramidGeometry();
        if (m_rhiCandidate && m_rhiCanvas && m_rhiCanvas->pyramidSource() == m_renderer) {
            m_rhiPresented = false;
            m_rhiSubmittedRevision = 0;
            m_rhiExpectedGeneration = m_rhiCanvas->generation();
            setProperty("rhiVisibleDetailComplete", false);
            syncRhiCanvas();
        }
        if (!m_compare.beforeSource().isNull()) rebuildCompareBefore();
        viewport()->update();
        return;
    }
    if (!m_source.isNull()) {
        if (m_rhiColorPipeline && canUseRhiCanvas()) {
            m_displayBase = m_source;
            m_displayBaseDeferred = true;
            installRhiSource();
        } else {
            m_displayBaseDeferred = false;
            m_displayBase = janus::core::convertImageForDisplay(
                m_source, m_displayProfile, m_displayColorSettings, m_floatPreview);
            setDisplayImage(canUseRhiCanvas() ? m_displayBase : orientedCopy(m_displayBase));
        }
    }
    if (!m_compare.beforeSource().isNull()) rebuildCompareBefore();
}

void ImageView::setDisplayColorProfile(const janus::core::DisplayProfileInfo& profile) {
    const bool transformChanged = !m_displayProfile.sameDisplayTransform(profile);
    m_displayProfile = profile;
    if (!transformChanged) return;
    applyDisplayColorUpdate();
}

void ImageView::setDisplayColorSettings(const janus::core::DisplayColorSettings& settings) {
    if (m_displayColorSettings == settings) return;
    m_displayColorSettings = settings;
    applyDisplayColorUpdate();
}

void ImageView::setImage(const QImage& img, bool fullResolution,
                         std::optional<bool> knownHasAlpha) {
    base::PerfScope scope("ui.image_view.install_image", m_perfContext, img.sizeInBytes());
    if (!img.isNull() && !janus::core::inspectHdrImage(img).isHdr()
        && qint64(img.width()) * img.height() >= 16ll * 1024 * 1024) {
        auto provider = janus::core::makeMemoryPyramid(img);
        if (provider) {
            const QImage preview = img.scaled(1024, 1024, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            const std::optional<bool> alphaHint = knownHasAlpha.has_value()
                ? knownHasAlpha
                : std::optional<bool>(img.hasAlphaChannel() && janus::core::imageHasNonOpaqueAlpha(img));
            installPyramidImage(preview, provider, fullResolution, alphaHint);
            // stopMovie/stopFrameSequence synchronously notify the host. A
            // reentrant replacement may have superseded this installation.
            if (m_pyramid == provider)
                m_source = img; // memory providers retain the decoded original too
            return;
        }
    }
    cancelCropSelection();   // 圈选中换图：取消会话，旧图坐标不可跨图使用
    PriorView prior = capturePriorView();   // P13：须在替换 pixmap 前捕获
    if (!prior.valid) prior = m_transientPrior;   // 加载过渡清屏时的暂存前态
    m_transientPrior = PriorView{};               // 仅消费一次
    const quint64 generation = ++m_animInstallGen;
    stopMovie();
    stopFrameSequence();
    if (generation != m_animInstallGen) return;
    clearPyramid();
    m_fullResolution = fullResolution;
    // Even a cache hit represents a new document presentation and needs a
    // submitted frame for the new operation before reporting it as painted.
    m_rhiSourceKey = 0;
    m_rhiPresented = false;
    updateSourceAndDisplayBase(img, false, knownHasAlpha);
    m_rotation = 0;
    m_flipH    = false;
    m_flipV    = false;
    setDisplayImage(m_displayBase);   // 新图复位朝向，显示图即源图(高位深已降 8)

    // 片F5:换帧(撤销/重做/应用编辑)会复位朝向,before 显示缓存须随之重建到 0°,
    // 否则「旋转→撤销」后 after 已回正而 before 缓存仍旧朝向 → 错位(Codex 复核高危 2)。
    if (!m_compare.beforeSource().isNull()) rebuildCompareBefore();

    applyViewPolicy(prior, img.size());
    updateOverlay();
}

void ImageView::setPyramidImage(const QImage& proxy,
                               std::shared_ptr<const janus::core::IImagePyramid> provider,
                               std::optional<bool> knownHasAlpha) {
    installPyramidImage(proxy, std::move(provider), true, knownHasAlpha);
}

void ImageView::installPyramidImage(const QImage& proxy,
                                   std::shared_ptr<const janus::core::IImagePyramid> provider,
                                   bool fullResolution,
                                   std::optional<bool> knownHasAlpha) {
    if (!provider) { setImage(proxy, fullResolution, knownHasAlpha); return; }
    const auto levels = provider->levelSizes();
    if (levels.isEmpty() || levels.first().isEmpty()) { clearImage(); return; }
    cancelCropSelection();
    PriorView prior = capturePriorView();
    if (!prior.valid) prior = m_transientPrior;
    m_transientPrior = {};
    const quint64 generation = ++m_animInstallGen;
    stopMovie(); stopFrameSequence();
    if (generation != m_animInstallGen) return;
    clearPyramid();
    m_source = {}; m_displayBase = {};
    m_overlayThumbDirty = false;
    m_rotation = 0; m_flipH = false; m_flipV = false;
    m_pyramid = std::move(provider);
    clearRhiSource();
    m_fullResolution = fullResolution;
    m_renderer->setSource(m_pyramid, proxy);
    m_pyramidPreview = m_renderer->overview();
    if (m_renderer->sourceSize().isEmpty()) { clearImage(); return; }
    m_item->setPixmap(QPixmap());
    if (proxy.isNull()) {
        m_itemHasAlpha = knownHasAlpha.has_value()
            ? *knownHasAlpha
            : (m_pyramidPreview.hasAlphaChannel()
               && janus::core::imageHasNonOpaqueAlpha(m_pyramidPreview));
    } else {
        m_itemHasAlpha = proxy.hasAlphaChannel()
            && (knownHasAlpha.has_value() ? *knownHasAlpha
                                          : janus::core::imageHasNonOpaqueAlpha(m_pyramidPreview));
    }
    if (m_placeholder) m_placeholder->hide();
    refreshPyramidGeometry();
    if (!m_compare.beforeSource().isNull()) rebuildCompareBefore();
    applyViewPolicy(prior, imageSize());
    if (canUseRhiCanvas()) installRhiSource();
    updateOverlay();
    viewport()->update();
}

void ImageView::clearPyramid() {
    cancelExactPresentation();
    m_exactBacking.reset();
    if (m_rhiCanvas && m_rhiCanvas->pyramidSource()) clearRhiSource();
    m_pyramid.reset(); m_pyramidPreview = {};
    m_pendingPick = {-1, -1}; m_pendingHover = {-1, -1};
    if (m_renderer) m_renderer->clear();
}

QSize ImageView::sourceSize() const {
    return m_pyramid && m_renderer ? m_renderer->sourceSize() : m_source.size();
}

QTransform ImageView::sourceToDisplay(QSize size) const {
    QTransform orientation;
    if (m_rotation) orientation.rotate(m_rotation);
    if (m_flipH) orientation.scale(-1, 1);
    if (m_flipV) orientation.scale(1, -1);
    return QImage::trueMatrix(orientation, size.width(), size.height());
}

QPoint ImageView::displayToSource(QPoint point) const {
    // Map pixel centers through the very same matrix as QImage::transformed.
    // Combined rotation/flip on a non-square image cannot be inferred from
    // the overview dimensions or from a simple sequence of inverse flips.
    const QPointF mapped = sourceToDisplay(sourceSize()).inverted()
        .map(QPointF(point) + QPointF(0.5, 0.5));
    return {int(std::floor(mapped.x())), int(std::floor(mapped.y()))};
}

void ImageView::refreshPyramidGeometry() {
    const QSize source = sourceSize();
    m_displaySize = m_rotation % 180 ? QSize(source.height(), source.width()) : source;
    m_scene->setSceneRect(QRectF(QPointF(), imageSize()));
    const QImage shown = orientedCopy(m_pyramidPreview);
    if (m_overlay) m_overlay->setImageData(overlayThumb(shown), imageSize());
    refreshMagnifierSource();
    refreshPyramidSamples();
}

void ImageView::paintPyramid(QPainter* painter, PyramidRenderer* renderer, const QRectF& visible) {
    if (!renderer || renderer->sourceSize().isEmpty()) return;
    const QTransform orientation = sourceToDisplay(renderer->sourceSize());
    painter->save();
    painter->setTransform(orientation, true);
    renderer->paint(painter, orientation.inverted().mapRect(visible),
                    m_scale * viewport()->devicePixelRatioF());
    painter->restore();
    if (m_exactPendingToken && renderer == m_renderer && !m_pyramidPreview.isNull()
        && !visible.intersected(QRectF(QPointF(), imageSize())).isEmpty()) m_exactRasterPainted = true;
}

void ImageView::refreshPyramidSamples() {
    if (!m_pyramid || !m_renderer) return;
    if (m_magnifier && m_magnifierEnabled) {
        const QPoint focus = m_magnifier->focusPoint();
        const int half = std::min(250, std::max(m_magnifier->loupeRectForTest().width(),
            m_magnifier->loupeRectForTest().height()) / (2 * m_magnifier->zoom()) + 2);
        const QRect displayRegion = QRect(focus.x() - half, focus.y() - half, 2 * half, 2 * half)
            .intersected(QRect(QPoint(), imageSize()));
        const QRect sourceRegion = sourceToDisplay(sourceSize()).inverted()
            .mapRect(QRectF(displayRegion)).toAlignedRect().intersected(QRect(QPoint(), sourceSize()));
        m_renderer->requestRegion(sourceRegion, 0);
        const QImage raw = m_renderer->cachedRegion(sourceRegion);
        const QImage patch = orientedCopy(raw).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        m_magnifier->setSourceRegion(patch, displayRegion, imageSize());
        refreshMagnifierReadout();
    }
    QColor color;
    if (m_pickerMode && m_pendingHover.x() >= 0
        && m_renderer->cachedColor(m_pendingHover, color)) {
        const QPoint point = std::exchange(m_pendingHover, QPoint(-1, -1));
        emit colorHovered(color, point, m_pendingHoverViewport);
    }
    if (m_pickerMode && m_pendingPick.x() >= 0
        && m_renderer->cachedColor(m_pendingPick, color)) {
        const QPoint point = std::exchange(m_pendingPick, QPoint(-1, -1));
        m_renderer->requestRegion({}, 2);
        emit colorPicked(color, point);
    }
}

void ImageView::requestPyramidHover(QPoint viewportPoint, bool click) {
    if (!m_pyramid || !m_pickerMode) return;
    const QPoint display = mapToScene(viewportPoint).toPoint();
    if (!QRect(QPoint(), imageSize()).contains(display)) {
        if (!click) { m_pendingHover = {-1, -1}; m_renderer->requestRegion({}, 1); }
        return;
    }
    const QPoint source = displayToSource(display);
    if (click) m_pendingPick = source;
    else { m_pendingHover = source; m_pendingHoverViewport = viewportPoint; }
    m_renderer->requestRegion(QRect(source, QSize(1, 1)), click ? 2 : 1);
    refreshPyramidSamples();
}

qreal ImageView::minimumScale() const {
    if (imageSize().isEmpty()) return kMin;
    const qreal fit = std::min(qreal(std::max(1, viewport()->width() - 4)) / imageSize().width(),
                              qreal(std::max(1, viewport()->height() - 4)) / imageSize().height());
    return std::min(kMin, fit / 2);
}

ImageView::PriorView ImageView::capturePriorView() const {
    PriorView p;
    if (imageSize().isEmpty()) return p;
    p.valid = true;
    p.mode  = m_mode;
    p.scale = m_scale;
    const QSizeF sz = imageSize();
    if (sz.width() > 0.0 && sz.height() > 0.0) {
        const QPointF c = center();
        p.centerRatio = QPointF(c.x() / sz.width(), c.y() / sz.height());
    }
    return p;
}

void ImageView::applyViewPolicy(const PriorView& prior, const QSize& displaySize) {
    if (m_lockZoom && prior.valid && !displaySize.isEmpty()) {
        switch (prior.mode) {
        case Mode::Fit:    fitToWindow();          break;   // 锁定的是模式：各图自适应
        case Mode::Actual: actualSize();           break;
        case Mode::Free:   setZoom(prior.scale);   break;   // 倍率锁定
        case Mode::FitWidth:
            if (isLongImage()) { fitToWidth(); return; }    // 长图从顶端读起,不映射旧平移
            fitToWindow();
            break;
        }
        // 平移：比例映射保持视野区域；不锁平移则显式居中，避免残留旧滚动位置。
        const QPointF ratio = m_lockPan ? prior.centerRatio : QPointF(0.5, 0.5);
        setCenter(QPointF(ratio.x() * displaySize.width(),
                          ratio.y() * displaySize.height()));
        return;
    }
    // B8-05:单张长图默认适应宽度、从顶端开始(缩到整窗只剩一条细线,看不清)。
    if (isLongImage()) { fitToWidth(); return; }
    // 默认策略：大于视口 → 适应窗口，否则 1:1；开启小图放大(P13c)后小图也进
    // 适应窗口（fitInView 会放大铺满）。
    const QSize vp = viewport()->size();
    if (!displaySize.isEmpty() &&
        (m_upscaleSmallFit ||
         displaySize.width() > vp.width() || displaySize.height() > vp.height()))
        fitToWindow();
    else
        actualSize();
}

void ImageView::setMovie(QMovie* movie, std::optional<bool> knownFirstFrameAlpha) {
    cancelCropSelection();   // 圈选中切动画：取消会话
    PriorView prior = capturePriorView();   // P13：须在替换 pixmap 前捕获
    if (!prior.valid) prior = m_transientPrior;   // 加载过渡清屏时的暂存前态
    m_transientPrior = PriorView{};               // 仅消费一次
    clearPyramid();
    // 联审修正:stop* 会发 animationChanged,直连槽若重入装载新播放体,
    // 外层继续装旧参会造成两套播放体并行——世代不符即让位(旧参就地清理)。
    const quint64 gen = ++m_animInstallGen;
    stopMovie();
    stopFrameSequence();
    if (gen != m_animInstallGen) { delete movie; return; }
    if (!movie || !movie->isValid()) { delete movie; clearImage(); return; }

    m_movie = movie;
    m_movie->setParent(this);
    // F18 HUD 片1(复核修正 高2):全帧缓存开向后 seek/scrub,但按文件
    // 体量设预算门——解码帧内存 ≫ 压缩体积,超预算不开(scrub 退化为
    // 只进不退),防长帧/大画布动画全缓存 OOM。
    constexpr qint64 kMovieCacheBudgetBytes = 32ll * 1024 * 1024;
    if (!m_movie->fileName().isEmpty()
        && QFileInfo(m_movie->fileName()).size() <= kMovieCacheBudgetBytes)
        m_movie->setCacheMode(QMovie::CacheAll);

    // Reset orientation like setImage() does
    m_rotation = 0;
    m_flipH    = false;
    m_flipV    = false;

    if (m_placeholder) m_placeholder->hide();

    m_movieAlphaTested.clear();
    m_itemHasAlpha = false;

    // Start QMovie before connecting frameChanged (same pattern as setFrameSequence):
    // QMovie::start() synchronously loads frame 0 and arms nextImageTimer for frame 0's
    // true delay without jumping to frame 1 or triple-installing the pixmap.
    m_movie->start();
    const QImage first = m_movie->currentImage();
    if (!first.isNull()) {
        const int initialFrame = std::max(0, m_movie->currentFrameNumber());
        m_movieAlphaTested.insert(initialFrame);
        updateSourceAndDisplayBase(
            first,
            /*keepAlphaVerdict=*/false,
            initialFrame == 0 ? knownFirstFrameAlpha : std::nullopt);
        setDisplayImage(m_displayBase);
        applyViewPolicy(prior, first.size());
        updateOverlay();
    }

    connect(m_movie, &QMovie::frameChanged, this, [this](int n) {
        const QImage frame = m_movie->currentImage();
        if (frame.isNull()) return;
        const bool fresh = !m_itemHasAlpha && !m_movieAlphaTested.contains(n);
        if (fresh) m_movieAlphaTested.insert(n);
        updateSourceAndDisplayBase(frame, /*keepAlphaVerdict=*/!fresh);
        emit animationFrameChanged(frame);
        applyOrientation();
    });
    m_animCtrl = new QMovieAdapter(m_movie);
    emit animationChanged();
}

// F18 片3b:APNG 帧序列接管——结构对齐 setMovie(前态捕获/互斥停旧/朝向
// 复位/首帧装载走同一策略)。start() 同步发首帧发生在 connect 之前,不会
// 重复装载;后续帧经 frameChanged 与 QMovie 通道同一套换帧路径。
void ImageView::setFrameSequence(janus::core::ApngResult seq) {
    cancelCropSelection();   // 圈选中切动画:取消会话
    PriorView prior = capturePriorView();   // P13:须在替换 pixmap 前捕获
    if (!prior.valid) prior = m_transientPrior;   // 加载过渡清屏时的暂存前态
    m_transientPrior = PriorView{};               // 仅消费一次
    clearPyramid();
    const quint64 gen = ++m_animInstallGen;   // 联审:重入装载世代闸(同上)
    stopMovie();
    stopFrameSequence();
    if (gen != m_animInstallGen) return;
    if (!seq.valid()) { clearImage(); return; }

    const QImage first = seq.frames.first().image;
    // 确认轮修正(动画 Alpha,二轮):「任一帧含透明」由解码 worker 随组帧
    // 实测并随 ApngResult 携带(anyFrameHasAlpha)——GUI 线程不再全帧扫描
    // (1024 帧×大画布的同步扫曾是明确主线程负担);首帧不透明而后帧透明的
    // 合法形态(ApngDecoderTest 已证)自首帧起即垫格,此后换帧恒沿用。
    const bool seqHasAlpha = seq.anyFrameHasAlpha;
    m_player = new FrameSequencePlayer(std::move(seq), this);
    // E2E 观察点:类型不出 DLL,MainWindow 级测试经 objectName 探测。
    m_player->setObjectName(QStringLiteral("apngPlayer"));

    m_rotation = 0;
    m_flipH    = false;
    m_flipV    = false;
    if (m_placeholder) m_placeholder->hide();

    m_itemHasAlpha = seqHasAlpha;
    updateSourceAndDisplayBase(first, /*keepAlphaVerdict=*/true);
    setDisplayImage(m_displayBase);
    applyViewPolicy(prior, first.size());
    updateOverlay();

    m_player->start();
    connect(m_player, &FrameSequencePlayer::frameChanged, this,
            [this](const QImage& f) {
                if (!f.isNull()) {
                    // 装载期已定谳,换帧恒沿用(keep=true)。
                    updateSourceAndDisplayBase(f, /*keepAlphaVerdict=*/true);
                    emit animationFrameChanged(f);
                    applyOrientation();
                }
            });
    // F18 HUD 片1:统一控制适配器(parent=player,随 stopFrameSequence
    // 同死)。复核修正(中9):单帧序列按静态呈现,不暴露控制器(接口
    // 约定 animPlayback()!=null ⇔ 可播动画),播放体保留只为显示帧。
    if (m_player->frameCount() > 1)
        m_animCtrl = new FrameSequenceAdapter(m_player);
    emit animationChanged();
}

void ImageView::setColorPickerMode(bool on) {
    m_pickerMode = on;
    if (on) {
        setCursor(Qt::CrossCursor);
        setDragMode(QGraphicsView::NoDrag);
    } else {
        m_pendingPick = {-1, -1}; m_pendingHover = {-1, -1};
        m_renderer->requestRegion({}, 1); m_renderer->requestRegion({}, 2);
        unsetCursor();
        setDragMode(QGraphicsView::ScrollHandDrag);
    }
    syncMouseTracking();   // 片G1:取色/放大面板共享悬停追踪,任一激活即开
}

// ---- 片G1(F04/P22) 画中画放大面板 ----

void ImageView::syncMouseTracking() {
    const bool track = m_pickerMode || m_magnifierEnabled;
    setMouseTracking(track);
    viewport()->setMouseTracking(track);
}

void ImageView::positionMagnifier() {
    if (!m_magnifier) return;
    const QRect vp = viewport()->rect();
    const QSize sz = m_magnifier->size();
    // F04 片3:四角停靠(默认右上;记录在案偏差:设计默认右下,本仓
    // 右下属鸟瞰,dock 到右下时鸟瞰让位)。
    // 终轮低3/确认轮:小视口钳制——视口窄于面板时右对齐(关闭钮在面板
    // 右上,保它可达优先于露出标题),矮于面板时贴顶(保头部栏可达)。
    const bool tooNarrow = vp.width() < sz.width() + 2 * kOverlayMargin;
    const bool tooShort = vp.height() < sz.height() + 2 * kOverlayMargin;
    // 右对齐坐标:视口过窄时去掉边距贴右(x 可为负,左侧被裁)。
    const int xr = vp.right() - sz.width() + 1 - (tooNarrow ? 0 : kOverlayMargin);
    const int yb = std::max(vp.top(), vp.bottom() - sz.height() - kOverlayMargin + 1);
    const int xl = tooNarrow ? xr : vp.left() + kOverlayMargin;
    const int yt = vp.top() + (tooShort ? 0 : kOverlayMargin);
    m_magnifier->setDockCorner(m_magnifierCorner);
    switch (m_magnifierCorner) {
        case 1:  m_magnifier->move(xr, tooShort ? yt : yb); break;   // 右下
        case 2:  m_magnifier->move(xl, tooShort ? yt : yb); break;   // 左下
        case 3:  m_magnifier->move(xl, yt); break;                   // 左上
        default: m_magnifier->move(xr, yt); break;                   // 右上
    }
}

// F04 片3:提示丸底部居中(设计 #hint:bottom 22px 居中玻璃丸)。
// 收官轮低2:显隐由「4s 窗口是否仍活(定时器)+ 视口装不装得下」共同
// 决定——初始小视口不show半截丸,窗口内放大视口即恢复。
void ImageView::positionMagnifierHint() {
    if (!m_magnifierHint) return;
    m_magnifierHint->adjustSize();
    const QRect vp = viewport()->rect();
    const bool active =
        m_magnifierHintTimer && m_magnifierHintTimer->isActive();
    const bool fits = m_magnifierHint->width() <= vp.width()
                      && m_magnifierHint->height() <= vp.height();
    if (!active || !fits) {
        m_magnifierHint->hide();
        return;
    }
    m_magnifierHint->move(
        std::max(0, (vp.width() - m_magnifierHint->width()) / 2),
        std::max(0, vp.bottom() - m_magnifierHint->height()
                        - kOverlayMargin * 2));   // 终轮低3:小视口钳制
    m_magnifierHint->show();
    m_magnifierHint->raise();
}

void ImageView::updateMagnifierAt(const QPoint& viewportPos) {
    m_lastHoverViewportPos = viewportPos;
    if (!m_magnifier || !m_magnifierEnabled) return;
    if (m_magnifier->isPinned()) return;   // F04 片1:固定取样点,悬停冻结
    // 视口坐标 → 场景(=显示图像素)坐标;越界由面板采样自然裁剪。
    m_magnifier->setFocusPoint(mapToScene(viewportPos).toPoint());
    if (m_pyramid) refreshPyramidSamples();
    refreshMagnifierReadout();
    updateSampleMarker();
}

// 片G1 Codex 复核中 1/2:缩放/换图/恢复视图等改变视图变换后,光标下的显示像素变了,
// 但无鼠标移动;按末次悬停位重算聚焦点,避免面板滞留旧像素直到下次移动。
// pin 期间同样冻结:固定的是图像像素,视图变换不动它。
void ImageView::refreshMagnifierFocus() {
    if (m_magnifierEnabled && m_magnifier && !m_magnifier->isPinned()
        && m_lastHoverViewportPos.x() >= 0) {
        m_magnifier->setFocusPoint(mapToScene(m_lastHoverViewportPos).toPoint());
        if (m_pyramid) refreshPyramidSamples();
        refreshMagnifierReadout();
    }
    updateSampleMarker();   // 缩放 / 平移后标记跟着图走(固定时也要挪)
}

bool ImageView::magnifierPinned() const { return m_magnifier && m_magnifier->isPinned(); }

// B3-03:画布上的取样框 / 图钉跟随取样点;面板关闭、无图时收起。
void ImageView::updateSampleMarker() {
    if (!m_sampleMarker) return;
    auto* marker = static_cast<SampleMarker*>(m_sampleMarker);
    if (!m_magnifierEnabled || !m_magnifier || m_magnifier->isHidden() || imageSize().isEmpty()
        || (m_lastHoverViewportPos.x() < 0 && !m_magnifier->isPinned())) {
        marker->hide();
        return;
    }
    if (m_theme)
        marker->setAccent(janus::uikit::chromeColor(janus::uikit::ChromeToken::OverlayAccent,
                                                   m_theme->mode()));
    const QPointF focus = QPointF(m_magnifier->focusPoint()) + QPointF(0.5, 0.5);
    const QPoint at = mapFromScene(focus);
    const bool pinned = m_magnifier->isPinned();
    marker->setPin(pinned);
    if (pinned) {
        const int fh = fontMetrics().height();
        const int w = std::max(12, qRound(fh * 0.9));
        const int h = qRound(w * 1.45);
        marker->setGeometry(at.x() - w / 2, at.y() - h, w, h);
    } else {
        const QSizeF sample(m_magnifier->sampleSize());
        const QRect area = mapFromScene(QRectF(focus - QPointF(sample.width() / 2.0,
                                                               sample.height() / 2.0),
                                               sample)).boundingRect();
        marker->setGeometry(area.adjusted(-1, -1, 1, 1).united(QRect(at - QPoint(3, 3), QSize(6, 6))));
    }
    marker->show();
    marker->raise();
    m_magnifier->raise();   // 标记在画布上,不压住面板
}

// F04 片2:按聚焦点(显示像素)重算源真值读数——悬停/视图变换/换帧共用;
// pin 期间聚焦不动但换帧色变,亦经此刷新。无效(无图/越界/面板隐)清读数。
// 确认轮低1:载荷去重——动画帧 setDisplayImage+refit 双路都会到此,60fps
// 下同值信号只发一次(状态栏格式化/QLabel 更新是纯浪费)。
void ImageView::refreshMagnifierReadout() {
    if (!m_magnifier) return;
    bool valid = false;
    QColor c;
    QPoint src;
    if (m_magnifierEnabled && !m_magnifier->isHidden()
        && m_magnifier->hasSource())
        valid = sourceProbeAtDisplay(m_magnifier->focusPoint(), c, src);
    if (valid)
        m_magnifier->setReadout(src, c);
    else
        m_magnifier->clearReadout();
    const int zoom = m_magnifier->zoom();
    if (m_lastReadoutSent && valid == m_lastReadoutValid
        && zoom == m_lastReadoutZoom && src == m_lastReadoutSrc
        && c == m_lastReadoutColor)
        return;
    m_lastReadoutSent = true;
    m_lastReadoutValid = valid;
    m_lastReadoutZoom = zoom;
    m_lastReadoutSrc = src;
    m_lastReadoutColor = c;
    emit magnifierReadoutChanged(valid, zoom, src, c);
}

void ImageView::refreshMagnifierSource() {
    if (!m_magnifier) return;
    const bool has = m_magnifierEnabled && !imageSize().isEmpty();
    // 复核中 3:无图分支显式清空采样源,避免关文档/加载失败后仍驻留上一帧(大图数百 MB)。
    if (has && m_pyramid) m_magnifier->setSourceRegion({}, {}, imageSize());
    else {
        if (has && m_rhiCandidate) ensureCpuDisplayBase();
        m_magnifier->setSource(has ? (m_rhiCandidate ? orientedCopy(m_displayBase)
                                    : m_item->pixmap().toImage()) : QImage());
    }
    m_magnifier->setVisible(has);
    if (has) { positionMagnifier(); m_magnifier->raise(); }
}

void ImageView::setMagnifierEnabled(bool on) {
    if (m_magnifierEnabled == on) return;
    m_magnifierEnabled = on;
    if (on) {
        refreshMagnifierSource();
        // 初始聚焦视口中心显示像素,启用即有内容(无需先动鼠标)。
        updateMagnifierAt(viewport()->rect().center());
        // B3-03:不再弹快捷键提示丸(规则 6),键位在 P / G 钮的提示里。
    } else if (m_magnifier) {
        m_renderer->requestRegion({}, 0);
        m_magnifier->setPinned(false);   // F04 片1:关面板即解除固定,重开不带陈旧冻结
        m_magnifier->hide();
        if (m_magnifierHintTimer) m_magnifierHintTimer->stop();
        if (m_magnifierHint) m_magnifierHint->hide();
        refreshMagnifierReadout();       // F04 片2:关面板清状态栏镜像
    }
    updateSampleMarker();
    updateOverlay();     // F04 片3:右下停靠让位随启停重算
    syncMouseTracking();
}

bool ImageView::sourceProbeAtDisplay(const QPoint& disp, QColor& outColor,
                                     QPoint& outSrc) const {
    const QSize dispSz = imageSize();
    if (dispSz.isEmpty() || !QRect(QPoint(0, 0), dispSz).contains(disp))
        return false;
    const QPoint src = displayToSource(disp);
    if (!QRect(QPoint(), sourceSize()).contains(src)) return false;
    if (!m_source.isNull()) outColor = m_source.pixelColor(src);
    else if (!m_renderer || !m_renderer->cachedColor(src, outColor)) return false;
    outSrc = src;
    return true;
}

bool ImageView::pickHitTest(const QPointF& viewportPos,
                            QColor& outColor, QPoint& outImgPos) const {
    if (!m_pickerMode || imageSize().isEmpty()) return false;
    const QPointF scene = mapToScene(viewportPos.toPoint());
    const QPoint  disp(qRound(scene.x()), qRound(scene.y()));
    return sourceProbeAtDisplay(disp, outColor, outImgPos);
}

// ---- P11 切片 3：交互式裁剪圈选 ----

void ImageView::setCropHint(const QString& action, const QString& hint, const QPixmap& icon,
                            int style) {
    m_crop.setHint(action, hint, icon, style);
}

void ImageView::beginCropSelection(double aspectRatio) {
    if (imageSize().isEmpty() || m_crop.isActive()) return;
    m_crop.begin(viewport(), dragMode(), aspectRatio);
    setDragMode(QGraphicsView::NoDrag);   // 圈选期间禁用拖拽平移
}

void ImageView::cancelCropSelection() {
    if (!m_crop.isActive()) return;
    finishCropMode();
    emit cropCanceled();
}

void ImageView::finishCropMode() {
    m_crop.finish(viewport());
    setDragMode(m_crop.dragModeBackup());
}

QRect ImageView::bandToSourceRect(const QRect& band) const {
    return ImageCropController::bandToSourceRect(
        band, imageSize(), sourceSize(),
        [this](const QPoint& pt) { return mapToScene(pt); },
        [this](const QPoint& pt) { return displayToSource(pt); });
}

bool ImageView::handleNativeGesture(QEvent* e) {
    if (!e || e->type() != QEvent::NativeGesture) return false;
    auto* ge = static_cast<QNativeGestureEvent*>(e);
    switch (ge->gestureType()) {
    case Qt::BeginNativeGesture:
    case Qt::EndNativeGesture:
        m_nativeRotateAccum = 0.0;
        ge->accept();
        return true;
    case Qt::ZoomNativeGesture: {
        if (imageSize().isEmpty()) return false;
        const qreal delta = ge->value();
        if (!std::isfinite(delta)) return false;
        const qreal rawFactor = 1.0 + delta;
        if (rawFactor <= 0.05) return false;
        const qreal target = std::clamp(m_scale * rawFactor, minimumScale(), kMax);
        const qreal factor = target / m_scale;
        if (!qFuzzyCompare(factor, qreal(1.0))) {
            m_mode = Mode::Free;
            scale(factor, factor);
            m_scale = transform().m11();
            emit zoomChanged(m_scale);
            updateOverlay();
            refreshMagnifierFocus();
        }
        ge->accept();
        return true;
    }
    case Qt::RotateNativeGesture: {
        if (imageSize().isEmpty()) return false;
        const qreal delta = ge->value();
        if (!std::isfinite(delta)) return false;
        m_nativeRotateAccum += delta;
        while (m_nativeRotateAccum >= 45.0) {
            rotateRight();
            m_nativeRotateAccum -= 90.0;
        }
        while (m_nativeRotateAccum <= -45.0) {
            rotateLeft();
            m_nativeRotateAccum += 90.0;
        }
        ge->accept();
        return true;
    }
    case Qt::SmartZoomNativeGesture:
        if (imageSize().isEmpty()) return false;
        if (m_mode == Mode::Fit) actualSize();
        else fitToWindow();
        ge->accept();
        return true;
    default:
        break;
    }
    return false;
}

bool ImageView::event(QEvent* e) {
    if (handleNativeGesture(e)) return true;
    // 圈选中先认领 Esc 的 ShortcutOverride，否则窗口级"退出全屏"动作会抢走按键
    // （同 P04 搜索栏的处理思路）。
    if (m_crop.isActive() && e->type() == QEvent::ShortcutOverride) {
        if (static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape) {
            e->accept();
            return true;
        }
    }
    // F35(§6-6):失活/隐藏不保证收到 release——取消手势,清态不派发。
    if (e->type() == QEvent::WindowDeactivate || e->type() == QEvent::Hide)
        cancelGesture();
    const bool handled = QGraphicsView::event(e);
    if (e->type() == QEvent::Show || e->type() == QEvent::DevicePixelRatioChange)
        syncRhiCanvas();
    if (e->type() == QEvent::Hide) {
        cancelExactPresentation();
        if (m_rhiPresentTimer) m_rhiPresentTimer->stop();
    }
    return handled;
}

// F35(一审高1):平台 ContextMenu 事件的 receiver 是滚动区 **viewport**
// (qwidgetwindow.cpp:1209 qt_last_mouse_receiver),经本函数 → 基类内
// QFrame::event → 策略 switch 才 emit customContextMenuRequested
// (qwidget.cpp:9186)——拦在这里是 emit 的唯一上游。仅 reason==Mouse 消费
// 旗标(键盘菜单键不误吃);UngrabMouse 作取消挂点(不吞事件)。
bool ImageView::viewportEvent(QEvent* e) {
    if (handleNativeGesture(e)) return true;
    if (e->type() == QEvent::Hide) cancelExactPresentation();
    if (e->type() == QEvent::ContextMenu) {
        auto* ce = static_cast<QContextMenuEvent*>(e);
        if (m_eatNextContextMenu
            && ce->reason() == QContextMenuEvent::Mouse) {
            m_eatNextContextMenu = false;   // 一次性
            e->accept();
            return true;
        }
    } else if (e->type() == QEvent::UngrabMouse) {
        cancelGesture();
    }
    return QGraphicsView::viewportEvent(e);
}

void ImageView::mousePressEvent(QMouseEvent* e) {
    // F35:触发键命中即完整拥有事件流(不调基类,防 scene 不配对序列,
    // 设计 T3);ContextMenu 平台合成不依赖 accept,静态菜单不受影响。
    if (m_gestureEnabled && e->button() == m_gestureTrigger
        && !m_gestureActive) {
        m_gestureInitiator = e->button();
        gestureBeginAt(e->position().toPoint());
        e->accept();
        return;
    }
    // 片4/5 复核修正(低):活动手势中同触发键的重复 press(异常事件流)
    // 也消费——漏给基类会与随后被手势层吃掉的 release 形成不配对序列。
    if (m_gestureActive && e->button() == m_gestureInitiator) {
        e->accept();
        return;
    }
    if (m_crop.isActive() && e->button() == Qt::LeftButton) {
        m_crop.beginDrag(viewport(), e->position().toPoint());
        e->accept();
        return;
    }
    // 片F5/F6a:Split 对比活动时,分界抓手近旁左键起拖(远离仍落到基类平移);
    // Fade 无画布拖动(不透明度经悬浮条滑杆调)。
    if (compareActive() && e->button() == Qt::LeftButton) {
        const int grab = qMax(12, qRound(fontMetrics().height() * 1.0));
        if (m_compare.handleMousePress(e->position().toPoint(), viewport()->rect(), grab, viewport())) {
            viewport()->update();
            emit compareChanged();
            e->accept();
            return;
        }
    }
    QGraphicsView::mousePressEvent(e);
}

// F35(二审中4):双击第二按下走此;漏拦会给基类漏半截触发键序列。触发键
// doubleClick 到达即按 press 同语义起手势(右键下常被菜单 exec 挡住到不了,
// 「双击拖拽」只承诺中键,三审中2——此处只保所有权完整)。
void ImageView::mouseDoubleClickEvent(QMouseEvent* e) {
    if (m_gestureEnabled && e->button() == m_gestureTrigger
        && !m_gestureActive) {
        m_gestureInitiator = e->button();
        gestureBeginAt(e->position().toPoint());
        e->accept();
        return;
    }
    if (m_gestureActive && e->button() == m_gestureInitiator) {
        e->accept();   // 同上:活动中重复到达不漏基类(片4/5 复核低)
        return;
    }
    // B8-05:长图双击回到适应宽度。
    if (e->button() == Qt::LeftButton && !m_crop.isActive() && !m_pickerMode && isLongImage()
        && m_mode != Mode::FitWidth) {
        fitToWidth();
        e->accept();
        return;
    }
    QGraphicsView::mouseDoubleClickEvent(e);
}

void ImageView::keyPressEvent(QKeyEvent* e) {
    if (m_crop.isActive() && e->key() == Qt::Key_Escape) {
        cancelCropSelection();
        e->accept();
        return;
    }
    // F04 终轮确认:P/G 走画布 keyPress(非快捷键表)——插件命令即便被
    // 用户重绑为 P/G 也不会构成 ambiguous shortcut;焦点在输入控件时
    // 事件根本不到画布,自然让位。
    if (m_magnifierEnabled && m_magnifier && e->modifiers() == Qt::NoModifier) {
        if (e->key() == Qt::Key_P) {
            m_magnifier->setPinned(!m_magnifier->isPinned());
            e->accept();
            return;
        }
        if (e->key() == Qt::Key_G) {
            m_magnifier->setPixelGridEnabled(!m_magnifier->pixelGridEnabled());
            e->accept();
            return;
        }
    }
    QGraphicsView::keyPressEvent(e);
}

void ImageView::mouseMoveEvent(QMouseEvent* e) {
    // F35:手势活动中,move 只在 initiator 按住期间累计(其它按钮并按不干扰)。
    if (m_gestureActive) {
        if (e->buttons() & m_gestureInitiator)
            gestureMoveTo(e->position().toPoint());
        e->accept();
        return;
    }
    if (m_crop.isActive() && m_crop.isDragging()) {
        m_crop.updateDrag(e->position().toPoint(), [this](const QRect& band) {
            return bandToSourceRect(band).size();
        });
        e->accept();
        return;
    }
    // 片F5/F6a:对比拖动进行中——按住移动即改分界(按方向取轴,钳位由 setCompareSplit 负责)。
    if (m_compare.handleMouseMove(e->position().toPoint(), viewport()->rect())) {
        if (compareActive()) viewport()->update();
        emit compareChanged();
        e->accept();
        return;
    }
    // 片G1:放大面板悬停追踪(与取色/平移非互斥,不消费事件)。
    if (m_magnifierEnabled) updateMagnifierAt(e->position().toPoint());
    QColor c; QPoint p;
    m_pendingHover = {-1, -1};
    if (pickHitTest(e->position(), c, p))
        emit colorHovered(c, p, e->position().toPoint());
    else requestPyramidHover(e->position().toPoint(), false);
    QGraphicsView::mouseMoveEvent(e);
}

void ImageView::mouseReleaseEvent(QMouseEvent* e) {
    // F35:仅 initiator 的 release 结束手势;手势中其它按钮 release 走基类
    // (与其 press 成对,设计 T3 按钮身份)。
    if (m_gestureActive && e->button() == m_gestureInitiator) {
        gestureFinish();
        e->accept();
        return;
    }
    if (m_crop.isActive() && m_crop.isDragging() && e->button() == Qt::LeftButton) {
        const QRect band = m_crop.currentBand(e->position().toPoint());
        finishCropMode();
        const QRect srcRect = bandToSourceRect(band);
        if (srcRect.isValid())
            emit cropSelected(srcRect);
        else
            emit cropCanceled();
        e->accept();
        return;
    }
    // 片F5:结束对比分界拖动。
    if (e->button() == Qt::LeftButton && m_compare.handleMouseRelease(viewport())) {
        e->accept();
        return;
    }
    if (e->button() == Qt::LeftButton) {
        m_pendingPick = {-1, -1};
        QColor c; QPoint p;
        if (pickHitTest(e->position(), c, p)) emit colorPicked(c, p);
        else requestPyramidHover(e->position().toPoint(), true);
    }
    QGraphicsView::mouseReleaseEvent(e);
}

QImage ImageView::orientedCopy(const QImage& base) const {
    if (base.isNull()) return {};
    QTransform t;
    if (m_rotation != 0) t.rotate(m_rotation);   // 先旋转
    if (m_flipH)         t.scale(-1.0, 1.0);      // 再翻转
    if (m_flipV)         t.scale(1.0, -1.0);
    return t.isIdentity()
        ? base
        : base.transformed(t, Qt::FastTransformation);   // 正交变换无插值
}

QImage ImageView::orientedImage() const {
    return orientedCopy(m_source);   // 真值接口:源位深保持(打印/放映用)
}

void ImageView::applyOrientation() {
    m_pendingPick = {-1, -1}; m_pendingHover = {-1, -1};
    if (!m_pyramid && m_source.isNull()) { setDisplayImage(QImage()); updateOverlay(); return; }
    // 16d 复核修正:朝向显示走 8-bit 缓存帧(m_displayBase),旋转/翻转
    // 不再对全尺寸 RGBA64 做变换+降 8(Codex 16d 高风险 1:8K 深色帧
    // 每次方向变化的全图开销);真值 orientedImage() 语义不变。
    if (m_pyramid) {
        refreshPyramidGeometry();
        if (canUseRhiCanvas()) installRhiSource();
        else clearRhiSource();
    }
    else setDisplayImage(canUseRhiCanvas() ? m_displayBase : orientedCopy(m_displayBase));

    // 片F5:对比活动时 before 缓存也随朝向重建,保持与 after 对齐。
    if (!m_compare.beforeSource().isNull()) rebuildCompareBefore();

    if (m_mode == Mode::Fit || m_mode == Mode::FitWidth) refit();
    else                     setAbsoluteScale(m_scale);
    updateOverlay();
}

void ImageView::setOrientation(int rotation, bool flipH, bool flipV) {
    m_rotation = (((rotation / 90) % 4) + 4) % 4 * 90;   // 规整到 0/90/180/270
    m_flipH    = flipH;
    m_flipV    = flipV;
    applyOrientation();
}

void ImageView::rotateLeft()     { m_rotation = (m_rotation + 270) % 360; applyOrientation(); }
void ImageView::rotateRight()    { m_rotation = (m_rotation + 90)  % 360; applyOrientation(); }
void ImageView::flipHorizontal() { m_flipH = !m_flipH;                    applyOrientation(); }
void ImageView::flipVertical()   { m_flipV = !m_flipV;                    applyOrientation(); }
void ImageView::resetOrientation() {
    m_rotation = 0; m_flipH = false; m_flipV = false;
    applyOrientation();
}

// ---- 片F5(P24) Before/After 对比滑块 ----

bool ImageView::compareActive() const noexcept {
    return m_compare.isActive(imageSize());
}

void ImageView::setCompareBefore(const QImage& beforeSource) {
    const bool was = compareActive();
    m_compare.setBeforeSource(beforeSource, m_displayProfile, m_displayColorSettings,
                              m_floatPreview,
                              [this](const QImage& base) { return orientedCopy(base); });
    if (m_compare.enabled()) viewport()->update();
    if (compareActive() != was) emit compareChanged();   // 有无 before 会翻转可绘性→通知控制条
}

void ImageView::setCompareEnabled(bool on) {
    if (m_compare.enabled() == on) return;
    m_renderer->setCacheBudget((on ? 48ll : 96ll) * 1024 * 1024);
    m_renderer->setConcurrencyLimit(on ? 2 : 3);
    m_compare.setEnabled(on, viewport(), m_displayProfile, m_displayColorSettings,
                         m_floatPreview,
                         [this](const QImage& base) { return orientedCopy(base); });
    // Compare is drawn in QGraphicsView's foreground. Install the raster
    // representation before hiding the child surface; return to RHI on exit.
    if (m_rhiEnabled && !sourceSize().isEmpty()) applyOrientation();
    viewport()->update();
    emit compareChanged();
}

void ImageView::setCompareSplit(int percent) {
    if (!m_compare.setSplit(percent)) return;
    if (compareActive()) viewport()->update();
    emit compareChanged();
}

void ImageView::setCompareStyle(CompareStyle s) {
    if (!m_compare.setStyle(static_cast<ImageCompareRenderer::Style>(s), viewport())) return;
    if (compareActive()) viewport()->update();
    emit compareChanged();
}

void ImageView::setCompareAxis(CompareAxis a) {
    if (!m_compare.setAxis(static_cast<ImageCompareRenderer::Axis>(a), viewport())) return;
    if (compareActive() && m_compare.style() == ImageCompareRenderer::Style::Split)
        viewport()->update();
    emit compareChanged();
}

void ImageView::setCompareFade(int percent) {
    if (!m_compare.setFade(percent)) return;
    if (compareActive() && m_compare.style() == ImageCompareRenderer::Style::Fade)
        viewport()->update();
    emit compareChanged();
}

void ImageView::rebuildCompareBefore() {
    m_compare.rebuildBefore(m_displayProfile, m_displayColorSettings, m_floatPreview,
                            [this](const QImage& base) { return orientedCopy(base); });
}

void ImageView::setCheckerboardEnabled(bool on) {
    if (m_checkerboard == on) return;
    m_checkerboard = on;
    syncRhiCanvas();
    viewport()->update();
}

ImageView::CheckerStyle ImageView::checkerStyle() const {
    // B3-13:中性灰两色、8px 格(不带蓝调,不随字号变)。
    const bool dark = backgroundBrush().color().lightness() < 128;
    return {dark ? QColor(0x2A, 0x2A, 0x2E) : QColor(0xFF, 0xFF, 0xFF),
            dark ? QColor(0x3A, 0x3A, 0x3E) : QColor(0xCF, 0xCF, 0xD3),
            8};
}

// 片2(设计 外观·画布「透明背景棋盘格」):stage 底之上、图像矩形之内垫
// 棋盘格,仅当前显示帧含 Alpha 时画。格径视口恒定(不随缩放呼吸,PS 惯例);
// 旋转/翻转时按场景矩形映射的多边形裁剪,不外漏到图外。
void ImageView::drawBackground(QPainter* p, const QRectF& rect) {
    QGraphicsView::drawBackground(p, rect);   // stage 底色(backgroundBrush)
    if (!m_checkerboard || !m_itemHasAlpha || !m_item) return;
    const QRectF sceneArea(QPointF(), imageSize());
    if (sceneArea.isEmpty() || !sceneArea.intersects(rect)) return;

    // 瓦片缓存:舞台色(亮暗档)、格径(字号派生,复核修正 低4)或 DPR 任一
    // 变化即重建(applyTheme/FontChange 不需挂钩,按键失配惰性重建)。
    const QColor stage = backgroundBrush().color();
    const qreal dpr = devicePixelRatioF();
    const auto checker = checkerStyle();
    const int s = checker.side;
    if (m_checkerTile.isNull() || m_checkerStageKey != stage
        || m_checkerTileSide != s
        || !qFuzzyCompare(m_checkerTile.devicePixelRatio(), dpr)) {
        QPixmap tile(QSize(s * 2, s * 2) * dpr);
        tile.setDevicePixelRatio(dpr);
        QPainter tp(&tile);
        tp.fillRect(QRect(0, 0, s * 2, s * 2), checker.first);
        tp.fillRect(QRect(s, 0, s, s), checker.second);
        tp.fillRect(QRect(0, s, s, s), checker.second);
        m_checkerTile = tile;
        m_checkerStageKey = stage;
        m_checkerTileSide = s;
    }

    // 视口坐标绘制(恒定格径):painter 当前带视图变换,复位后以视口逻辑坐标
    // 平铺;裁剪用场景矩形映射的多边形(旋转下非轴对齐)。
    p->save();
    const QPolygon vpPoly = mapFromScene(sceneArea);
    p->resetTransform();
    p->setClipRegion(QRegion(vpPoly));
    p->drawTiledPixmap(vpPoly.boundingRect(), m_checkerTile);
    p->restore();
}

void ImageView::drawForeground(QPainter* p, const QRectF& rect) {
    QGraphicsView::drawForeground(p, rect);
    if (m_rhiCandidate && !m_rhiPresented && !m_pyramid && !m_displayBaseDeferred) {
        // Pending initialization has a pre-computed CPU presentation. When the GPU
        // color pipeline deferred m_displayBase conversion (F-B3), do not trigger
        // synchronous full-frame CPU conversion here on the first paint frame.
        p->save();
        p->setTransform(sourceToDisplay(m_source.size()), true);
        p->drawImage(QPointF(), m_displayBase);
        p->restore();
    }
    if (m_pyramid && (!m_rhiCandidate || !m_rhiPresented))
        paintPyramid(p, m_renderer, mapToScene(viewport()->rect()).boundingRect());
    if (!compareActive()) return;
    m_compare.paintForeground(
        p, rect, viewport()->rect(), fontMetrics(), m_theme,
        [this](const QPoint& pt) { return mapToScene(pt); },
        [this](QPainter* painter, PyramidRenderer* renderer, const QRectF& visible) {
            paintPyramid(painter, renderer, visible);
        });
}

void ImageView::stopMovie() {
    // 复核修正(高4):先取走再清成员——stop() 会发状态信号,直连槽若
    // 重入换图,本函数再入时走空指针 no-op,不会双删旧体/误删新体。
    QMovie* m = std::exchange(m_movie, nullptr);
    if (!m) return;
    m_movieAlphaTested.clear();   // 三轮确认修正(低):切静态图/关档不留集合驻留
    m_animCtrl = nullptr;
    m->stop();
    delete m;   // 适配器是其子对象,连带销毁
    emit animationChanged();   // F18 HUD 片1:播放体卸载收敛点
}

void ImageView::stopFrameSequence() {
    FrameSequencePlayer* p = std::exchange(m_player, nullptr);
    if (!p) return;
    m_animCtrl = nullptr;
    p->stop();   // 发 stateChanged;重入路径同上被 exchange 挡住
    delete p;
    emit animationChanged();
}

void ImageView::clearImageForReload() {
    // P13:加载过渡清屏——先捕获前态,清屏后暂存,随后的 setImage/setMovie 消费。
    // 连续两次加载(快速翻页,前一张尚未解码完)时视图已空:沿用未消费的旧暂存,
    // 不得用无效捕获覆盖唯一的锁定来源(Codex 中级项)。
    PriorView prior = capturePriorView();
    if (!prior.valid) prior = m_transientPrior;
    clearImage();   // 内部会清 m_transientPrior
    m_transientPrior = prior;
}

// ---- P13d 每图视图状态记忆(会话级 LRU) ----

void ImageView::setViewMemoryEnabled(bool on) {
    m_viewMemoryEnabled = on;
    if (!on) {   // 关闭即清空:避免残留状态在重新开启后"隔空"生效
        m_viewMemory.clear();
        m_viewMemoryLru.clear();
    }
}

void ImageView::rememberViewState(const QString& key) {
    if (!m_viewMemoryEnabled || key.isEmpty()) return;
    const PriorView prior = capturePriorView();
    if (!prior.valid) return;   // 空视图(加载过渡/失败态)不覆盖已有记录
    ViewMemState s;
    s.view     = prior;
    s.rotation = m_rotation;
    s.flipH    = m_flipH;
    s.flipV    = m_flipV;
    m_viewMemory.insert(key, s);
    m_viewMemoryLru.removeAll(key);
    m_viewMemoryLru.append(key);
    while (m_viewMemoryLru.size() > kViewMemoryCap)
        m_viewMemory.remove(m_viewMemoryLru.takeFirst());
}

void ImageView::applyViewMemState(const ViewMemState& s) {
    // 先朝向后缩放(同会话恢复):非 Fit 模式下 applyOrientation 用当前缩放重排。
    setOrientation(s.rotation, s.flipH, s.flipV);
    switch (s.view.mode) {
    case Mode::Fit:    fitToWindow();         break;
    case Mode::Actual: actualSize();          break;
    case Mode::Free:   setZoom(s.view.scale); break;
    case Mode::FitWidth: if (isLongImage()) fitToWidth(); else fitToWindow(); break;
    }
    const QSizeF sz = imageSize();
    if (sz.width() > 0.0 && sz.height() > 0.0)
        setCenter(QPointF(s.view.centerRatio.x() * sz.width(),
                          s.view.centerRatio.y() * sz.height()));
}

bool ImageView::restoreViewState(const QString& key) {
    if (!m_viewMemoryEnabled) return false;
    const auto it = m_viewMemory.constFind(key);
    if (it == m_viewMemory.constEnd()) return false;
    if (imageSize().isEmpty()) return false;   // 无图不施加
    applyViewMemState(*it);
    m_viewMemoryLru.removeAll(key);   // 触达即刷新访问序
    m_viewMemoryLru.append(key);
    return true;
}

// R1 终审(中):ensure-full 帧替换包夹——**独立于 perImageView 开关**的
// 就地快照/恢复。P13 remember/restore 在开关关闭时 no-op,曾致旋转态下
// 复制/打印输出未旋转图(包夹失效)。
void ImageView::captureReplaceState() {
    const PriorView prior = capturePriorView();
    m_replaceValid = prior.valid;
    if (!prior.valid) return;
    m_replaceState = ViewMemState{prior, m_rotation, m_flipH, m_flipV};
}

void ImageView::restoreReplaceState() {
    if (!m_replaceValid) return;
    m_replaceValid = false;
    if (imageSize().isEmpty()) return;
    applyViewMemState(m_replaceState);
}

void ImageView::clearImage() {
    base::perfInstant("ui.image_view.clear", m_perfContext);
    m_perfPendingPaint = false;
    clearRhiSource();
    clearPyramid();
    m_renderer->setCacheBudget(96ll * 1024 * 1024);
    m_renderer->setConcurrencyLimit(3);
    m_displaySize = QSize(0, 0);
    ++m_animInstallGen;   // 终轮中1:stop* 信号里重入清空时,外层旧装载须让位
    cancelCropSelection();   // 圈选中关图：取消会话
    // 片F5:关文档语义——对比态一并丢弃(换帧/撤销重做走 setImage,不经此,故保持态)。
    // 片F6b Codex 复核中 1:此处静默置 enabled=false,若不发 compareChanged,关文档时
    // 后续 setCompareEnabled(false) 会因同值早返回而不发信号,悬浮控制条残留在欢迎/错误页。
    const bool wasCompareEnabled = m_compare.clearForDocumentReset(viewport());
    m_transientPrior = PriorView{};   // 关文档语义:前态一并丢弃
    stopMovie();
    stopFrameSequence();
    if (m_placeholder) m_placeholder->hide();
    m_source      = QImage();
    m_displayBase = QImage();
    m_overlayThumbDirty = false;
    m_rotation = 0;
    m_flipH    = false;
    m_flipV    = false;
    m_item->setPixmap(QPixmap());
    m_itemHasAlpha = false;   // 片2:无图不垫棋盘格
    m_scene->setSceneRect(QRectF());
    if (m_overlay) m_overlay->setImageData(QImage(), QSize());
    if (m_magnifier) {   // 片G1:无图隐面板(仍保持启用态,开图即回);清源避免驻留旧帧(复核中 3)
        m_magnifier->setSource(QImage());
        m_magnifier->hide();
        if (m_magnifierHintTimer) m_magnifierHintTimer->stop();
        if (m_magnifierHint) m_magnifierHint->hide();   // F04 片3:无图无采样
        updateSampleMarker();
        refreshMagnifierReadout();   // F04 片2:关文档清读数与状态栏镜像
    }
    updateOverlay();
    // 状态全清后再通知:宿主 refreshCompareBar 读到 compareActive()==false 收起控制条。
    if (wasCompareEnabled) emit compareChanged();
}

void ImageView::setPlaceholder(const QString& text) {
    clearImage();
    if (!m_placeholder) return;
    m_placeholder->setText(text);
    m_placeholder->setGeometry(viewport()->rect());
    m_placeholder->show();
    m_placeholder->raise();
}

void ImageView::setOverlayEnabled(bool on) {
    if (m_overlayEnabled == on) return;
    m_overlayEnabled = on;
    updateOverlay();
}

QSize ImageView::imageSize() const noexcept {
    return m_displaySize;
}

qreal ImageView::zoom() const noexcept { return m_scale; }

QPointF ImageView::center() const noexcept {
    return mapToScene(viewport()->rect().center());
}

void ImageView::setCenter(QPointF pt) { centerOn(pt); }

void ImageView::setAbsoluteScale(qreal s) {
    if (!std::isfinite(s)) return;
    s = std::clamp(s, minimumScale(), kMax);
    const auto saved = transformationAnchor();
    setTransformationAnchor(QGraphicsView::AnchorViewCenter);
    QTransform t; t.scale(s, s);
    setTransform(t);
    setTransformationAnchor(saved);
    if (!qFuzzyCompare(s, m_scale)) {
        m_scale = s;
        emit zoomChanged(m_scale);
    }
    updateOverlay();
    refreshMagnifierFocus();   // 片G1:变换改变后按末次悬停重算聚焦点(缩放/换图/恢复视图)
}

void ImageView::zoomBy(qreal factor) { setAbsoluteScale(m_scale * factor); }

void ImageView::refit() {
    if (imageSize().isEmpty()) return;
    if (m_mode == Mode::FitWidth) { refitWidth(false); return; }
    fitInView(QRectF(QPointF(), imageSize()), Qt::KeepAspectRatio);
    const qreal newScale = transform().m11();
    if (!qFuzzyCompare(newScale, m_scale)) {
        m_scale = newScale;
        emit zoomChanged(m_scale);
    }
    updateOverlay();
    refreshMagnifierFocus();   // 片G1:适应窗口(fit)后同上
}

void ImageView::fitToWindow() { m_mode = Mode::Fit;    refit(); }

void ImageView::fitToWidth() { m_mode = Mode::FitWidth; refitWidth(true); }

void ImageView::refitWidth(bool toTop) {
    const QSize img = imageSize();
    if (img.isEmpty()) return;
    const QPointF before = mapToScene(viewport()->rect().center());
    const qreal ratioY = std::clamp(before.y() / img.height(), 0.0, 1.0);
    qreal s = qreal(std::max(1, viewport()->width() - 2)) / img.width();
    if (!m_upscaleSmallFit) s = std::min<qreal>(s, 1.0);   // 窄图不放大(同适应窗口)
    setAbsoluteScale(s);
    const qreal halfVisible = viewport()->height() / (2.0 * m_scale);
    setCenter(QPointF(img.width() / 2.0, toTop ? halfVisible : ratioY * img.height()));
}

bool ImageView::isLongImage() const {
    const QSize s = imageSize();
    return s.width() > 0 && s.height() >= 3 * s.width() && s.height() >= 1600;
}

ImageView::FitKind ImageView::fitKind() const noexcept {
    switch (m_mode) {
    case Mode::Fit:      return FitKind::Window;
    case Mode::FitWidth: return FitKind::Width;
    case Mode::Actual:   return FitKind::Actual;
    case Mode::Free:     break;
    }
    return FitKind::Free;
}

qreal ImageView::verticalPosition() const {
    const QSize img = imageSize();
    if (img.isEmpty()) return 0.0;
    const QRectF visible = mapToScene(viewport()->rect()).boundingRect();
    return std::clamp(visible.top() / img.height(), 0.0, 1.0);
}

QImage ImageView::overlayThumb(const QImage& shown) const {
    if (shown.isNull()) return {};
    const QSize target = isLongImage() ? QSize(56, 620)
                                       : QSize(kOverlayMaxEdge, kOverlayMaxEdge);
    if (shown.width() > target.width() * 4 || shown.height() > target.height() * 4) {
        return shown.scaled(target * 4, Qt::KeepAspectRatio, Qt::FastTransformation)
                    .scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    return shown.scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}
void ImageView::actualSize()  { m_mode = Mode::Actual; setAbsoluteScale(1.0); }
void ImageView::zoomIn()      { m_mode = Mode::Free;   zoomBy(kStep); }
void ImageView::zoomOut()     { m_mode = Mode::Free;   zoomBy(1.0 / kStep); }

void ImageView::setZoom(qreal factor) { m_mode = Mode::Free; setAbsoluteScale(factor); }

void ImageView::wheelEvent(QWheelEvent* e) {
    if (imageSize().isEmpty()) { QGraphicsView::wheelEvent(e); return; }

    // Trackpad two-finger scroll delivers non-null pixelDelta; pan smoothly when scrollable
    // rather than unexpectedly stepping zoom (pinch handles trackpad zoom).
    if (!e->pixelDelta().isNull() && !(e->modifiers() & Qt::ControlModifier)) {
        const bool scrollable = horizontalScrollBar()->maximum() > 0
            || verticalScrollBar()->maximum() > 0 || isLongImage();
        if (scrollable) {
            QGraphicsView::wheelEvent(e);
            updateOverlay();
            refreshMagnifierFocus();
            e->accept();
            return;
        }
        if (m_wheelNavigates) {
            const int dy = e->angleDelta().y();
            if (std::abs(dy) >= 60)
                emit wheelNavigateRequested(dy > 0 ? -1 : +1);
            e->accept();
            return;
        }
        e->accept();
        return;
    }

    const int dy = e->angleDelta().y();
    if (dy == 0) { QGraphicsView::wheelEvent(e); return; }

    // B8-05:长图滚轮上下平移(Ctrl+滚轮仍是缩放)——翻图 / 缩放都会让人读不下去。
    if (isLongImage() && !(e->modifiers() & Qt::ControlModifier)) {
        QGraphicsView::wheelEvent(e);
        e->accept();
        return;
    }
    // 滚轮切换图片模式（Ctrl+滚轮保留缩放，看图器惯例）。
    if (m_wheelNavigates && !(e->modifiers() & Qt::ControlModifier)) {
        emit wheelNavigateRequested(dy > 0 ? -1 : +1);   // 上滚=上一张
        e->accept();
        return;
    }

    qreal factor = dy > 0 ? kStep : 1.0 / kStep;
    const qreal target = std::clamp(m_scale * factor, minimumScale(), kMax);
    factor = target / m_scale;                 // 钳制后的实际增量
    if (qFuzzyCompare(factor, qreal(1.0))) { e->accept(); return; }

    m_mode = Mode::Free;
    scale(factor, factor);                     // 相对缩放 + AnchorUnderMouse => 指针锚定
    m_scale = transform().m11();
    emit zoomChanged(m_scale);
    e->accept();
    updateOverlay();
    // 片1复核中2:小图居中无滚动条时锚定不成立,scrollContentsBy 不触发,
    // 光标下显示像素已变——就地重算聚焦。
    refreshMagnifierFocus();
}

void ImageView::resizeEvent(QResizeEvent* e) {
    QGraphicsView::resizeEvent(e);
    if (m_mode == Mode::Fit || m_mode == Mode::FitWidth) refit();
    if (m_placeholder && m_placeholder->isVisible())
        m_placeholder->setGeometry(viewport()->rect());
    positionOverlay();
    if (m_magnifier && m_magnifier->isVisible()) positionMagnifier();   // 片G1
    if (m_magnifierHint && m_magnifierHintTimer
        && m_magnifierHintTimer->isActive())
        positionMagnifierHint();   // F04 片3(4s 窗内随视口大小恢复/隐藏)
    updateOverlay();
    // 片1复核中2:非 Fit 模式 resize 同样改变视口→场景映射(居中平移),
    // Fit 分支已在 refit 内刷过,重复调用幂等。
    refreshMagnifierFocus();
    if (m_gestureOverlay) m_gestureOverlay->setGeometry(viewport()->rect());
}

// ---- F35 片5:鼠标手势(设计 §2-T3 事件所有权 / T6 派发) ----

void ImageView::setGestureConfig(bool enabled, Qt::MouseButton trigger,
                                 int minSegPx) {
    m_gestureEnabled = enabled;
    m_gestureTrigger =
        (trigger == Qt::MiddleButton) ? Qt::MiddleButton : Qt::RightButton;
    m_gestureMinSeg = minSegPx > 0 ? minSegPx : 40;
    if (!enabled) cancelGesture();   // 关闭即清态(§6-6 挂点之一)
}

void ImageView::setGestureMapLookup(
    std::function<QString(const QString&)> lookup) {
    m_gestureLookup = std::move(lookup);
}

void ImageView::setGestureActionTitleLookup(
    std::function<QString(const QString&)> titles) {
    m_gestureTitles = std::move(titles);
}

void ImageView::setGestureBottomInset(int px) {
    if (m_gestureOverlay) m_gestureOverlay->setBottomInset(px);
    m_gestureBottomInsetCache = px;
}

void ImageView::cancelGesture() {
    if (!m_gestureActive && !m_gestureStarted) return;
    m_gestureActive  = false;
    m_gestureStarted = false;
    m_gestureInitiator = Qt::NoButton;
    if (m_gestureOverlay) m_gestureOverlay->cancelStroke();
    // 取消不派发、不置吃菜单旗(§6-6)。
}

void ImageView::gestureBeginAt(const QPoint& viewportPos) {
    m_gestureActive   = true;
    m_gestureStarted  = false;
    m_gesturePressPos = viewportPos;
    m_gestureRec.begin(viewportPos, m_gestureMinSeg);
    if (!m_gestureOverlay) {
        // 惰性建于 viewport:构造期最早子件会被后建的 playbar 等压在上面
        // (z 契约:bar 恒在 overlay 上);此处首用时建,显式 lower 保序。
        m_gestureOverlay = new GestureOverlay(viewport());
        m_gestureOverlay->setGeometry(viewport()->rect());
        m_gestureOverlay->lower();
        m_gestureOverlay->setBottomInset(m_gestureBottomInsetCache);
        if (m_theme)   // B3-08:惰性创建时补上当前主题的浮层强调色
            m_gestureOverlay->setAccent(
                janus::uikit::chromeColor(janus::uikit::ChromeToken::OverlayAccent, m_theme->mode()),
                janus::uikit::chromeColor(janus::uikit::ChromeToken::OverlayAccentInk, m_theme->mode()));
        m_gestureOverlay->show();
    }
}

void ImageView::gestureMoveTo(const QPoint& viewportPos) {
    if (!m_gestureActive) return;
    if (!m_gestureStarted) {
        // 8px 静态阈值(设计 T3):未达前零视觉零副作用——静态右键点击
        // 的菜单语义不受丝毫影响。
        const QPoint d = viewportPos - m_gesturePressPos;
        if (d.manhattanLength() < 8) return;
        m_gestureStarted = true;
        m_gestureOverlay->beginStroke(m_gesturePressPos);
    }
    m_gestureRec.addPoint(viewportPos);
    const QString seq = m_gestureRec.sequence();
    QString action, title;
    if (!seq.isEmpty() && m_gestureLookup) action = m_gestureLookup(seq);
    if (!action.isEmpty() && m_gestureTitles) title = m_gestureTitles(action);
    m_gestureOverlay->extendStroke(viewportPos, seq,
                                   title.isEmpty() ? action : title,
                                   !action.isEmpty());
}

void ImageView::gestureFinish() {
    const bool started = m_gestureStarted;
    const Qt::MouseButton initiator = m_gestureInitiator;
    m_gestureActive  = false;
    m_gestureStarted = false;
    m_gestureInitiator = Qt::NoButton;
    if (!started) return;   // 静态点击:无轨迹无派发,菜单照常(不置旗)
    // 拖拽已发生:右键触发时本次 ContextMenu 一律吃掉(识别与否)——拖拽
    // 不是「想要菜单」;中键无 ContextMenu 合成,不置旗防误吃后续右键菜单。
    if (initiator == Qt::RightButton) m_eatNextContextMenu = true;
    const QString seq = m_gestureRec.sequence();
    QString action;
    if (!seq.isEmpty() && m_gestureLookup) action = m_gestureLookup(seq);
    if (!action.isEmpty()) {
        QString title = m_gestureTitles ? m_gestureTitles(action) : QString();
        m_gestureOverlay->finishMatched(action,
                                        title.isEmpty() ? action : title);
        emit gestureTriggered(action);   // 快照校验/排队在 MainWindow(T6)
    } else {
        m_gestureOverlay->finishFaded();
    }
}

void ImageView::simulateGestureForTest(const QVector<QPoint>& pts) {
    if (!m_gestureEnabled) return;   // 模拟同样尊重开关(禁用态直通语义)
    if (pts.size() < 2) return;
    m_gestureInitiator = m_gestureTrigger;
    gestureBeginAt(pts.first());
    for (int i = 1; i < pts.size(); ++i) gestureMoveTo(pts.at(i));
    gestureFinish();
}

void ImageView::attachViewportOverlayTracker() {
    QWidget* vp = viewport();
    if (m_trackedViewport == vp) return;
    if (m_trackedViewport && m_viewportWatcher)
        m_trackedViewport->removeEventFilter(m_viewportWatcher);
    m_trackedViewport = vp;
    if (!m_viewportWatcher) {
        m_viewportWatcher = new ViewportOverlayWatcher(
            &m_trackedViewport, &m_viewportOverlays, &m_viewportChildCount, this);
    }
    syncViewportOverlays();
    if (m_trackedViewport)
        m_trackedViewport->installEventFilter(m_viewportWatcher);
}

void ImageView::syncViewportOverlays() {
    m_viewportOverlays.clear();
    if (!m_trackedViewport) {
        m_viewportChildCount = -1;
        return;
    }
    const QObjectList& children = m_trackedViewport->children();
    m_viewportChildCount = children.size();
    m_viewportOverlays.reserve(children.size());
    for (QObject* obj : children) {
        if (obj && obj->isWidgetType())
            m_viewportOverlays.append(static_cast<QWidget*>(obj));
    }
}

void ImageView::scrollContentsBy(int dx, int dy) {
    // 悬浮 UI(工具栏/状态页/HUD/边缘箭头等)是 viewport 子件但非场景内容,
    // QGraphicsView 平移的 viewport()->scroll() 会把它们一并物理搬移(用户
    // 反馈:放大/平移后悬浮工具栏漂移)。记录期望位,基类滚动后按「实际被
    // 搬移与否」恢复——比盲减 (dx,dy) 稳:FullViewportUpdate 等分支只重绘
    // 不搬子件,盲减反而错位。
    QWidget* vp = viewport();
    if (vp != m_trackedViewport)
        attachViewportOverlayTracker();
    else if (vp && vp->children().size() != m_viewportChildCount)
        syncViewportOverlays();

    m_viewportOverlays.removeIf([](const QPointer<QWidget>& w) { return w.isNull(); });
    QVarLengthArray<std::pair<QPointer<QWidget>, QPoint>, 16> anchors;
    anchors.reserve(m_viewportOverlays.size());
    for (const QPointer<QWidget>& w : std::as_const(m_viewportOverlays))
        anchors.append({w, w->pos()});
    QGraphicsView::scrollContentsBy(dx, dy);
    for (const auto& [w, pos] : anchors) {
        if (w && w->pos() != pos) {
            const QRect shifted = w->geometry();
            w->move(pos);
            if (vp && w->isVisible())
                vp->update(shifted.united(w->geometry()).adjusted(-2, -2, 2, 2));
        }
    }
    if (compareActive() || (m_checkerboard && m_itemHasAlpha)) viewport()->update();
    refreshMagnifierFocus();   // 片G1:平移后光标下显示像素变了,按末次悬停重算聚焦点
    updateOverlay();
    emit viewMoved();
}

void ImageView::positionOverlay() {
    if (!m_overlay) return;
    const QRect vp = viewport()->rect();
    const QSize sz = m_overlay->size();
    if (sz.isEmpty()) return;
    if (isLongImage()) {   // B8-05:竖条贴右上
        m_overlay->move(vp.right() - sz.width() - 18 + 1, 24);
        return;
    }
    m_overlay->move(vp.right()  - sz.width()  - kOverlayMargin + 1,
                    vp.bottom() - sz.height() - kOverlayMargin + 1);
}

void ImageView::updateOverlay() {
    syncRhiCanvas();
    if (!m_overlay) return;

    if (!m_overlayEnabled || imageSize().isEmpty()) {
        m_overlay->hide();
        return;
    }

    const QRectF imageRect(QPointF(0.0, 0.0), QSizeF(imageSize()));
    const QRectF visibleScene = mapToScene(viewport()->rect()).boundingRect();

    if (visibleScene.contains(imageRect)) {   // 全图可见 → 隐藏
        m_overlay->hide();
        return;
    }

    if (m_overlayThumbDirty && !m_pyramid) {
        m_overlayThumbDirty = false;
        ensureCpuDisplayBase();
        const QImage base8 = (janus::core::isDeepColor(m_displayBase) || janus::core::isFloatImageFormat(m_displayBase.format()))
            ? m_displayBase.convertToFormat(QImage::Format_ARGB32)
            : m_displayBase;
        QImage thumb;
        if (!base8.isNull()) {
            const QSize target = isLongImage()
                ? ((m_rotation % 180) ? QSize(620, 56) : QSize(56, 620))
                : QSize(kOverlayMaxEdge, kOverlayMaxEdge);
            if (base8.width() > target.width() * 4 || base8.height() > target.height() * 4) {
                thumb = base8.scaled(target * 4, Qt::KeepAspectRatio, Qt::FastTransformation)
                             .scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            } else {
                thumb = base8.scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            }
            thumb = orientedCopy(thumb);
        }
        m_overlay->setImageData(thumb, m_displaySize);
    }

    if (!m_overlay->hasPreview()) {
        m_overlay->hide();
        return;
    }

    const QRectF visibleInImage = visibleScene.intersected(imageRect);
    m_overlay->setVisibleRectInImage(visibleInImage);
    m_overlay->setZoomPercent(zoom() * 100.0);
    const bool strip = isLongImage();
    m_overlay->setStripMode(strip);
    m_overlay->setFooterText(strip ? QStringLiteral("%1%").arg(qRound(verticalPosition() * 100)) : QString());
    if (strip && m_overlay->height() > viewport()->height() - 48) {   // 窗口太矮放不下竖条
        m_overlay->hide();
        return;
    }
    if (m_theme)
        m_overlay->setAccent(janus::uikit::chromeColor(janus::uikit::ChromeToken::OverlayAccent,
                                                      m_theme->mode()));
    positionOverlay();
    // F04 片3/收官轮:画中画面板与鸟瞰**几何相交**即让位,离开即恢复
    // (同设计「面板停左上让位信息 HUD」)。按实际几何而非逻辑角——
    // 小视口下四角坐标会坍缩重合,逻辑角判定与真实位置脱节(低3)。
    if (m_magnifierEnabled && m_magnifier && !m_magnifier->isHidden()
        && m_overlay->geometry().intersects(m_magnifier->geometry())) {
        m_overlay->hide();
        return;
    }
    m_overlay->show();
    m_overlay->raise();
}

}  // namespace janus::ui
