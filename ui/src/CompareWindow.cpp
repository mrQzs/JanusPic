#include <QCoreApplication>
#include "CompareWindow.h"
#include "ImageLoadCoordinator.h"
#include "UiPerf.h"
#include <QScopeGuard>
#include "CompareController.h"
#include "SimilaritySort.h"
#include "CompareStripDelegate.h"
#include "CullActions.h"
#include "ThumbnailModel.h"
#include "janus/core/IImageSource.h"
#include <QButtonGroup>
#include <QCloseEvent>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeyEvent>
#include <QtConcurrent/QtConcurrentMap>
#include <QLabel>
#include <QListView>
#include <QMessageBox>
#include <QSlider>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>
#include <QTimer>
#include <QExposeEvent>
#include <QPlatformSurfaceEvent>
#include <QWindow>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace janus::ui {

namespace {
constexpr const char* kBg = "#0b0d12";
constexpr const char* kPaneBg = "#05070a";
constexpr const char* kAccent = "#1ca2c3";
constexpr int kGap = 10;
}

CompareWindow::CompareWindow(janus::core::IImageSourceRegistry* sources,
                             const QStringList& paths, int startIndex,
                             janus::base::IConfigStore* config, QWidget* parent)
    : QWidget(parent, Qt::Window), m_sources(sources) {
    perf::setContext(this, base::perfNewContext());
    if (base::perfEnabled()
        && qgetenv("JANUS_PERF_COMPARE_PAINT_DIAGNOSTICS") == "1")
        m_paintDiagnosticSession = base::perfSessionId();
    setObjectName(QStringLiteral("compareWindow"));
    setFocusPolicy(Qt::StrongFocus);
    resize(1100, 720);
    setStyleSheet(QStringLiteral(
        "#compareWindow{background:%1;}"
        "#cmpTop{background:rgba(18,20,26,170);border-radius:10px;}"
        "#cmpTop QPushButton{color:#e8eaee;background:transparent;border:0;border-radius:7px;padding:6px 12px;font-size:14px;}"
        "#cmpTop QPushButton:hover{background:rgba(255,255,255,28);}"
        "#cmpTop QPushButton:checked{color:%2;}"
        "#cmpZoom{color:#f3f5f7;font-family:'JetBrains Mono','Consolas','Microsoft YaHei',monospace;font-size:14px;min-width:48px;}"
        "#compareStrip{background:rgba(10,12,16,200);border:0;}")
        .arg(QString::fromUtf8(kBg), QString::fromUtf8(kAccent)));

    m_ctrl = new CompareController(this);
    ImageLoadCoordinator::Options loadOptions;
    loadOptions.resolution = ImageLoadCoordinator::Resolution::FullResolution;
    loadOptions.cacheBytes = 512 * 1024 * 1024;
    loadOptions.maxWanted = 4;
    loadOptions.maxAttempts = 3;
    loadOptions.tracePrefix = "ui.compare";
    m_loader = new ImageLoadCoordinator(sources, loadOptions, this);
    connect(m_loader, &ImageLoadCoordinator::imageReady, this,
        [this](const QString& path, const QImage& image, const QString& exif) {
            if (m_closing || !m_requestedPaths.contains(path)) return;
            m_visibleImages.insert(path, image);
            m_exifCache.insert(path, exif);
            if (paintDiagnosticsActive()) ++m_diagnosticImageRevision;
            reportHeldImages(); requestCompareUpdate("ui.compare.diag.update.image_ready");
        });
    connect(m_loader, &ImageLoadCoordinator::inventoryChanged, this, [this] {
        if (!perf::observing()) return;
        for (const auto* property : {"perfCacheBytes", "perfCacheCount", "perfInFlight", "perfQueued",
                                     "perfPendingBytes", "perfProcessingBytes"})
            setProperty(property, m_loader->property(property));
    });
    connect(m_loader, &ImageLoadCoordinator::drained, this, &CompareWindow::finishCloseWhenDrained);
    m_cull = std::make_unique<CullStore>(config);

    // 顶栏：2/4 联段选 + 缩放
    m_topBar = new QWidget(this);
    m_topBar->setObjectName(QStringLiteral("cmpTop"));
    auto* th = new QHBoxLayout(m_topBar);
    th->setContentsMargins(14, 8, 14, 8);
    auto* twoBtn  = new QPushButton(qtTrId("2 联"), m_topBar);
    auto* fourBtn = new QPushButton(qtTrId("4 联"), m_topBar);
    twoBtn->setObjectName(QStringLiteral("cmpTwoBtn"));
    fourBtn->setObjectName(QStringLiteral("cmpFourBtn"));
    twoBtn->setCheckable(true); fourBtn->setCheckable(true); twoBtn->setChecked(true);
    auto* modeGroup = new QButtonGroup(this);   // 互斥：点击不取消当前模式
    modeGroup->setExclusive(true);
    modeGroup->addButton(twoBtn);
    modeGroup->addButton(fourBtn);
    auto* sliderBtn = new QPushButton(QStringLiteral("A·B"), m_topBar);
    sliderBtn->setObjectName(QStringLiteral("cmpSliderBtn"));
    sliderBtn->setCheckable(true);
    modeGroup->addButton(sliderBtn);
    auto* minus = new QPushButton(QStringLiteral("−"), m_topBar);
    m_zoomSlider = new QSlider(Qt::Horizontal, m_topBar);
    m_zoomSlider->setObjectName(QStringLiteral("cmpZoomSlider"));
    m_zoomSlider->setRange(100, 400);   // 设计同步缩放滑杆 100-400%
    m_zoomSlider->setFixedWidth(120);
    m_zoomLabel = new QLabel(m_topBar);
    m_zoomLabel->setObjectName(QStringLiteral("cmpZoom"));
    m_zoomLabel->setAlignment(Qt::AlignCenter);
    auto* plus = new QPushButton(QStringLiteral("+"), m_topBar);
    auto* closeBtn = new QPushButton(QStringLiteral("✕"), m_topBar);
    // C2 排序:相似——dHash 后台哈希 + 贪心聚拢连拍,重排胶片条。
    auto* sortSimBtn = new QPushButton(qtTrId("相似排序"), m_topBar);
    sortSimBtn->setObjectName(QStringLiteral("cmpSortSim"));
    th->addWidget(twoBtn); th->addWidget(fourBtn); th->addWidget(sliderBtn);
    th->addWidget(sortSimBtn);
    th->addSpacing(12);
    m_headLabel = new QLabel(m_topBar);
    m_headLabel->setObjectName(QStringLiteral("cmpHead"));
    th->addWidget(m_headLabel);
    th->addStretch(1);
    th->addWidget(minus); th->addWidget(m_zoomSlider);
    th->addWidget(m_zoomLabel); th->addWidget(plus);
    th->addSpacing(10); th->addWidget(closeBtn);

    // 胶片条（复用主窗缩略图模型）
    m_stripModel = new ThumbnailModel(m_sources, this);
    connect(m_stripModel, &ThumbnailModel::drained, this, &CompareWindow::finishCloseWhenDrained);
    m_stripModel->setPaths(paths);
    m_strip = new QListView(this);
    m_strip->setObjectName(QStringLiteral("compareStrip"));
    m_strip->setModel(m_stripModel);
    m_strip->setViewMode(QListView::IconMode);
    m_strip->setFlow(QListView::LeftToRight);
    m_strip->setWrapping(false);
    m_strip->setMovement(QListView::Static);
    m_strip->setFixedHeight(112);
    m_strip->setIconSize(QSize(96, 96));
    m_strip->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_strip->setItemDelegate(new CompareStripDelegate(m_ctrl, m_cull.get(), m_stripModel, this));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(kGap, kGap, kGap, kGap);
    auto* trow = new QHBoxLayout;
    trow->addWidget(m_topBar); trow->addStretch(1);
    root->addLayout(trow);
    connect(m_zoomSlider, &QSlider::valueChanged, this,
            [this](int v) { m_ctrl->setZoom(v); });
    connect(m_ctrl, &CompareController::changed, this, [this] {
        if (m_zoomSlider && m_zoomSlider->value() != m_ctrl->zoom()) {
            const QSignalBlocker b(m_zoomSlider);
            m_zoomSlider->setValue(m_ctrl->zoom());
        }
    });

    buildCullBar();
    root->addWidget(m_cullBar);
    root->addStretch(1);          // 画布区（paintEvent 绘制）
    root->addWidget(m_strip);

    connect(twoBtn,  &QPushButton::clicked, this, [this] { m_ctrl->setMode(CompareMode::Two); });
    connect(fourBtn, &QPushButton::clicked, this, [this] { m_ctrl->setMode(CompareMode::Four); });
    connect(sliderBtn, &QPushButton::clicked, this, [this] { m_ctrl->setMode(CompareMode::Slider); });
    connect(minus, &QPushButton::clicked, this, [this] { m_ctrl->setZoom(m_ctrl->zoom() - 25); });
    connect(plus,  &QPushButton::clicked, this, [this] { m_ctrl->setZoom(m_ctrl->zoom() + 25); });
    connect(closeBtn, &QPushButton::clicked, this, [this] { close(); });
    connect(sortSimBtn, &QPushButton::clicked, this, [this, sortSimBtn] {
        if (m_hashWatcher) return;   // 一次一批,防重入
        const QStringList paths = candidatePaths();
        if (paths.size() < 2) return;
        sortSimBtn->setEnabled(false);
        sortSimBtn->setText(qtTrId("排序中…"));
        m_hashWatcher = new QFutureWatcher<quint64>(this);
        connect(m_hashWatcher, &QFutureWatcher<quint64>::finished, this,
                [this, sortSimBtn] {
            if (m_closing) {
                m_hashWatcher->deleteLater(); m_hashWatcher = nullptr;
                finishCloseWhenDrained(); return;
            }
            const QList<quint64> results = m_hashWatcher->future().results();
            m_hashWatcher->deleteLater();
            m_hashWatcher = nullptr;
            sortSimBtn->setEnabled(true);
            sortSimBtn->setText(qtTrId("相似排序"));
            const QVector<quint64> hashes(results.cbegin(), results.cend());
            // 锚定活动窗格正显示的候选:排序后用户正看的那张居首。
            const int anchor = m_ctrl->candidateAt(m_ctrl->activePane());
            const QVector<int> order =
                greedyOrderBySimilarity(hashes, anchor < 0 ? 0 : anchor);
            m_ctrl->reorderCandidates(order);
            // Frames are keyed by path/file identity, never candidate position.
            // 胶片条按 controller 新序重建(candidatePaths() 走 stripModel,
            // 此刻仍是旧序,不可用)。
            m_stripModel->setPaths(m_ctrl->candidates());
            refreshCull();
            requestCompareUpdate("ui.compare.diag.update.sort_complete");
        });
        // 32×32 限宽解码后 dHash:解码为主开销,后台池并行;失败图哈希 0
        // (聚到序尾/首邻,可接受)。
        m_hashWatcher->setFuture(QtConcurrent::mapped(paths, [](const QString& p) {
            QImageReader reader(p);
            reader.setAutoTransform(true);
            QSize sz = reader.size();
            if (sz.isValid()) {
                sz.scale(32, 32, Qt::KeepAspectRatio);
                reader.setScaledSize(sz);
            }
            return dHash64(reader.read());
        }));
    });
    connect(m_strip, &QListView::clicked, this, [this](const QModelIndex& idx) {
        if (idx.isValid()) m_ctrl->loadIntoActivePane(idx.row());
    });
    connect(m_ctrl, &CompareController::changed, this, [this, twoBtn, fourBtn, sliderBtn] {
        twoBtn->setChecked(m_ctrl->mode() == CompareMode::Two);       // 键鼠统一：三按钮跟随 controller
        fourBtn->setChecked(m_ctrl->mode() == CompareMode::Four);
        sliderBtn->setChecked(m_ctrl->mode() == CompareMode::Slider);
        updateZoomLabel();
        requestVisibleImages();
        refreshCull();
        requestCompareUpdate("ui.compare.diag.update.controller");
    });

    m_ctrl->start(paths, startIndex);
    updateZoomLabel();
    refreshCull();
}

QImage CompareWindow::decodeCandidate(int candidateIndex) const {
    return m_visibleImages.value(m_ctrl->candidates().value(candidateIndex));
}

bool CompareWindow::loadingForTest() const { return m_loader->busy(); }

bool CompareWindow::paintDiagnosticsActive() const {
    return m_paintDiagnosticSession != 0
        && m_paintDiagnosticSession == base::perfSessionId();
}

void CompareWindow::requestCompareUpdate(const char* diagnosticReason) {
    if (paintDiagnosticsActive()) {
        ++m_diagnosticUpdateSerial;
        recordPaintDiagnostic(diagnosticReason, qint64(m_diagnosticUpdateSerial));
    }
    // Keep the original deferred update behavior, including Qt's coalescing.
    QWidget::update();
}

void CompareWindow::recordPaintDiagnostic(const char* eventName, qint64 value,
                                         const QRegion* region) {
    if (!paintDiagnosticsActive()) return;
    const auto context = perf::context(this);
    const auto* handle = windowHandle(); // Observation must never call winId().
    const auto canvas = canvasRect();
    const auto geometry = this->geometry();
    // state_flags bits: QWidget visible/updatesEnabled/mapped/active/closing,
    // then QWindow exists/visible/exposed, native HWND exists, and visibleRegion empty.
    const qint64 flags = qint64(isVisible()) | (qint64(updatesEnabled()) << 1)
        | (qint64(testAttribute(Qt::WA_Mapped)) << 2) | (qint64(isActiveWindow()) << 3)
        | (qint64(m_closing) << 4) | (qint64(handle != nullptr) << 5)
        | (qint64(handle && handle->isVisible()) << 6)
        | (qint64(handle && handle->isExposed()) << 7)
        | (qint64(internalWinId() != 0) << 8) | (qint64(visibleRegion().isEmpty()) << 9);
    const std::array<qint64, 19> state{{flags, qint64(windowState()),
        qint64(m_diagnosticUpdateSerial), qint64(m_diagnosticTargetGeneration),
        qint64(m_diagnosticImageRevision), qint64(m_diagnosticPaintSerial),
        qint64(m_diagnosticLastPaintUpdate), qint64(m_diagnosticLastPaintImage),
        m_visibleImages.size(), m_ctrl ? m_ctrl->paneCount() : 0,
        geometry.x(), geometry.y(), geometry.width(), geometry.height(),
        canvas.x(), canvas.y(), canvas.width(), canvas.height(), qRound64(devicePixelRatioF() * 1000)}};
    static constexpr std::array<const char*, 19> names{{
        "ui.compare.diag.state_flags", "ui.compare.diag.window_state",
        "ui.compare.diag.update_serial", "ui.compare.diag.target_generation",
        "ui.compare.diag.image_revision", "ui.compare.diag.paint_serial",
        "ui.compare.diag.last_paint_update_serial", "ui.compare.diag.last_paint_image_revision",
        "ui.compare.diag.held_count", "ui.compare.diag.pane_count",
        "ui.compare.diag.geometry_x", "ui.compare.diag.geometry_y",
        "ui.compare.diag.geometry_width", "ui.compare.diag.geometry_height",
        "ui.compare.diag.canvas_x", "ui.compare.diag.canvas_y",
        "ui.compare.diag.canvas_width", "ui.compare.diag.canvas_height",
        "ui.compare.diag.device_pixel_ratio_milli"}};
    // Delta counters bound trace volume. Replay per window operationId: omitted
    // fields retain their last value. The following instant closes each snapshot.
    for (size_t i = 0; i < state.size(); ++i) {
        if (!m_diagnosticHasState || state[i] != m_diagnosticLastState[i])
            base::perfCounter(names[i], state[i], context);
    }
    m_diagnosticLastState = state;
    m_diagnosticHasState = true;
    if (region) {
        const auto bounds = region->boundingRect();
        base::perfCounter("ui.compare.diag.region_rect_count", region->rectCount(), context);
        base::perfCounter("ui.compare.diag.region_x", bounds.x(), context);
        base::perfCounter("ui.compare.diag.region_y", bounds.y(), context);
        base::perfCounter("ui.compare.diag.region_width", bounds.width(), context);
        base::perfCounter("ui.compare.diag.region_height", bounds.height(), context);
        base::perfCounter("ui.compare.diag.region_covers_canvas",
                          !canvas.isEmpty() && (QRegion(canvas) - *region).isEmpty(), context);
    }
    base::perfInstant(eventName, context, value);
}

void CompareWindow::attachPaintDiagnosticWindow() {
    if (!paintDiagnosticsActive()) return;
    auto* handle = windowHandle();
    if (!handle || handle == m_paintDiagnosticWindow) return;
    if (m_paintDiagnosticWindow) m_paintDiagnosticWindow->removeEventFilter(this);
    m_paintDiagnosticWindow = handle;
    handle->installEventFilter(this);
    recordPaintDiagnostic("ui.compare.diag.window_attached");
}

bool CompareWindow::event(QEvent* event) {
    if (!paintDiagnosticsActive()) return QWidget::event(event);
    attachPaintDiagnosticWindow();
    const auto type = event->type();
    const bool tracked = type == QEvent::UpdateRequest || type == QEvent::UpdateLater
        || type == QEvent::Show || type == QEvent::Hide || type == QEvent::Resize
        || type == QEvent::Move || type == QEvent::WindowStateChange
        || type == QEvent::WinIdChange || type == QEvent::EnabledChange
        || type == QEvent::Close;
    if (tracked) recordPaintDiagnostic("ui.compare.diag.widget_event_before", type);
    // DeferredDelete (and callbacks dispatched by QObject::event) can destroy
    // this window synchronously. Observing the return must not extend its life
    // or touch any member after the base event handler has deleted it.
    const QPointer<CompareWindow> guard(this);
    const bool handled = QWidget::event(event);
    if (!guard) return handled;
    attachPaintDiagnosticWindow();
    if (tracked) recordPaintDiagnostic("ui.compare.diag.widget_event_after", type);
    return handled;
}

bool CompareWindow::eventFilter(QObject* watched, QEvent* event) {
    if (paintDiagnosticsActive() && watched == m_paintDiagnosticWindow) {
        if (event->type() == QEvent::Expose) {
            // QGuiApplication has updated QWindow::isExposed; QWidgetWindow has
            // not yet applied this expose to WA_Mapped/backing-store sync.
            const auto& region = static_cast<QExposeEvent*>(event)->region();
            recordPaintDiagnostic("ui.compare.diag.expose_before", 0, &region);
        } else if (event->type() == QEvent::PlatformSurface) {
            recordPaintDiagnostic("ui.compare.diag.surface_before",
                static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType());
        }
    }
    return QWidget::eventFilter(watched, event);
}

bool CompareWindow::nativeEvent(const QByteArray& eventType, void* message, qintptr* result) {
#ifdef Q_OS_WIN
    if (paintDiagnosticsActive() && message && eventType == "windows_generic_MSG") {
        const auto* msg = static_cast<const MSG*>(message);
        if (msg->message == WM_PAINT || msg->message == WM_SHOWWINDOW
            || msg->message == WM_SIZE || msg->message == WM_WINDOWPOSCHANGED) {
            const auto context = perf::context(this);
            RECT rect{};
            const bool hasUpdate = GetUpdateRect(msg->hwnd, &rect, FALSE) != FALSE;
            base::perfCounter("ui.compare.diag.native_has_update", hasUpdate, context);
            base::perfCounter("ui.compare.diag.native_visible", IsWindowVisible(msg->hwnd) != FALSE, context);
            base::perfCounter("ui.compare.diag.native_iconic", IsIconic(msg->hwnd) != FALSE, context);
            // Native update rectangles are physical client pixels, unlike the
            // logical QWidget/Expose regions. Keep them in separate fields.
            base::perfCounter("ui.compare.diag.native_update_x", rect.left, context);
            base::perfCounter("ui.compare.diag.native_update_y", rect.top, context);
            base::perfCounter("ui.compare.diag.native_update_width", rect.right - rect.left, context);
            base::perfCounter("ui.compare.diag.native_update_height", rect.bottom - rect.top, context);
            if (msg->message == WM_SHOWWINDOW || msg->message == WM_SIZE)
                base::perfCounter("ui.compare.diag.native_wparam", qint64(msg->wParam), context);
            if (msg->message == WM_SHOWWINDOW)
                base::perfCounter("ui.compare.diag.native_show_reason", qint64(msg->lParam), context);
            if (msg->message == WM_WINDOWPOSCHANGED && msg->lParam)
                base::perfCounter("ui.compare.diag.native_position_flags",
                    reinterpret_cast<const WINDOWPOS*>(msg->lParam)->flags, context);
            recordPaintDiagnostic("ui.compare.diag.native_before", msg->message);
        }
    }
#endif
    // Never consume/validate/invalidate a native message or alter its result.
    return QWidget::nativeEvent(eventType, message, result);
}

void CompareWindow::requestVisibleImages() {
    if (m_closing) return;
    QStringList paths;
    QHash<QString, QPair<qint64, qint64>> versions;
    for (int pane = 0; pane < m_ctrl->paneCount(); ++pane) {
        const auto path = m_ctrl->pathForPane(pane);
        if (!path.isEmpty() && !paths.contains(path)) {
            paths.append(path);
            const QFileInfo info(path);
            versions.insert(path, {info.exists() ? info.size() : -1,
                                   info.lastModified().toMSecsSinceEpoch()});
        }
    }
    // Completed panes need no work for zoom/split changes. A failed selection
    // can be explicitly selected again after its attempt has drained.
    if (paths == m_requestedPaths && versions == m_requestedVersions) {
        bool complete = true;
        for (const auto& path : paths) complete = complete && m_visibleImages.contains(path);
        if (complete || m_loader->busy()) return;
    }
    m_requestedPaths = paths;
    for (auto it = m_visibleImages.begin(); it != m_visibleImages.end();)
        if (!paths.contains(it.key()) || versions.value(it.key()) != m_requestedVersions.value(it.key()))
            it = m_visibleImages.erase(it); else ++it;
    for (auto it = m_exifCache.begin(); it != m_exifCache.end();)
        if (!paths.contains(it.key()) || versions.value(it.key()) != m_requestedVersions.value(it.key()))
            it = m_exifCache.erase(it); else ++it;
    m_requestedVersions = versions;
    if (paintDiagnosticsActive()) {
        ++m_diagnosticTargetGeneration;
        recordPaintDiagnostic("ui.compare.diag.target_request");
    }
    if (perf::observing()) setProperty("perfFirstTargetPainted", false);
    reportHeldImages();
    m_loader->request(paths, {});
}

void CompareWindow::reportHeldImages() {
    if (!perf::observing()) return;
    QSet<const uchar*> seen;
    qint64 bytes = 0;
    for (const auto& image : m_visibleImages) {
        if (image.isNull() || seen.contains(image.constBits())) continue;
        seen.insert(image.constBits()); bytes += image.sizeInBytes();
    }
    // Holder inventory overlaps cache when QImage backing is shared. It must
    // not be summed with cache bytes to infer process allocations.
    perf::counter(this, "perfHeldBytes", "ui.compare.window_held_bytes", bytes);
    perf::counter(this, "perfHeldCount", "ui.compare.window_held_count", m_visibleImages.size());
}

QRect CompareWindow::canvasRect() const {
    const QWidget* topMost = m_cullBar ? m_cullBar : m_topBar;
    const int top = topMost ? topMost->geometry().bottom() + kGap : kGap;
    const int bottom = m_strip ? m_strip->geometry().top() - kGap : height() - kGap;
    return QRect(kGap, top, width() - 2 * kGap, bottom - top);
}

void CompareWindow::updateZoomLabel() {
    if (m_zoomLabel) m_zoomLabel->setText(QStringLiteral("%1%").arg(m_ctrl->zoom()));
}

QString CompareWindow::activePath() const {
    return m_ctrl->pathForPane(m_ctrl->activePane());
}

// 窗格 EXIF 行:快门 · 光圈 · ISO(按路径缓存,无 EXIF 空串)。
QString CompareWindow::exifLineForPane(int pane) {
    return m_exifCache.value(m_ctrl->pathForPane(pane));
}

void CompareWindow::buildCullBar() {
    m_cullBar = new QWidget(this);
    m_cullBar->setObjectName(QStringLiteral("cullBar"));
    auto* h = new QHBoxLayout(m_cullBar);
    h->setContentsMargins(14, 6, 14, 6);
    for (int i = 0; i < 5; ++i) {
        m_stars[i] = new QPushButton(QStringLiteral("★"), m_cullBar);
        m_stars[i]->setObjectName(QStringLiteral("cullStar%1").arg(i + 1));
        m_stars[i]->setCheckable(true);
        m_stars[i]->setFlat(true);
        const int n = i + 1;
        connect(m_stars[i], &QPushButton::clicked, this, [this, n] { applyRating(n); });
        h->addWidget(m_stars[i]);
    }
    h->addSpacing(16);
    m_adoptBtn = new QPushButton(qtTrId("采用"), m_cullBar);
    m_adoptBtn->setObjectName(QStringLiteral("cullAdopt"));
    m_adoptBtn->setCheckable(true);
    m_rejectBtn = new QPushButton(qtTrId("淘汰"), m_cullBar);
    m_rejectBtn->setObjectName(QStringLiteral("cullReject"));
    m_rejectBtn->setCheckable(true);
    m_bestBtn = new QPushButton(qtTrId("最佳"), m_cullBar);
    m_bestBtn->setObjectName(QStringLiteral("cullBest"));
    m_bestBtn->setCheckable(true);
    connect(m_adoptBtn,  &QPushButton::clicked, this, [this] { applyVerdict(Verdict::Adopt); });
    connect(m_rejectBtn, &QPushButton::clicked, this, [this] { applyVerdict(Verdict::Reject); });
    connect(m_bestBtn,   &QPushButton::clicked, this, [this] { applyBest(); });
    h->addWidget(m_adoptBtn); h->addWidget(m_rejectBtn); h->addWidget(m_bestBtn);
    h->addSpacing(16);
    m_doneBtn = new QPushButton(qtTrId("完成选片"), m_cullBar);
    m_doneBtn->setObjectName(QStringLiteral("cullDone"));
    m_exportBtn = new QPushButton(qtTrId("导出采用…"), m_cullBar);
    m_exportBtn->setObjectName(QStringLiteral("cullExport"));
    m_moveRejectBtn = new QPushButton(qtTrId("移走淘汰…"), m_cullBar);
    m_moveRejectBtn->setObjectName(QStringLiteral("cullMoveReject"));
    connect(m_exportBtn, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, qtTrId("选择导出目录"));
        if (dir.isEmpty()) return;
        const int n = exportAdoptedTo(dir);
        QMessageBox::information(this, qtTrId("导出采用"),
            qtTrId("已复制 %1 张采用照片到%2%3")
                .arg(n).arg(QLatin1Char('\n')).arg(dir));
    });
    connect(m_doneBtn, &QPushButton::clicked, this, [this] {
        // 完成选片:汇总采用/淘汰/最佳后关闭(设计底栏主按钮)。
        int adopted = 0, rejected = 0, best = 0;
        const QStringList all = candidatePaths();
        for (const QString& path : all) {
            const CullRecord rec = m_cull->record(path);
            if (rec.verdict == Verdict::Adopt) ++adopted;
            if (rec.verdict == Verdict::Reject) ++rejected;
            if (rec.best) ++best;
        }
        QMessageBox::information(
            this, qtTrId("完成选片"),
            qtTrId("采用 %1 张 · 淘汰 %2 张 · 最佳 %3 张")
                .arg(adopted).arg(rejected).arg(best));
        close();
    });
    connect(m_moveRejectBtn, &QPushButton::clicked, this, [this] {
        int rj = 0;
        for (const QString& p : candidatePaths())
            if (m_cull->record(p).verdict == Verdict::Reject) ++rj;
        if (rj == 0) return;
        const auto choice = QMessageBox::question(this, qtTrId("移走淘汰"),
            qtTrId("将 %1 张淘汰照片移动到各自目录的 _rejected 子文件夹?"
                   "%2(文件不会被删除,可手动移回)")
                .arg(rj).arg(QLatin1Char('\n')));
        if (choice != QMessageBox::Yes) return;
        const int n = moveRejectedToSubfolder();
        refreshCull();
        requestCompareUpdate("ui.compare.diag.update.move_rejected");
        QMessageBox::information(this, qtTrId("移走淘汰"), qtTrId("已移走 %1 张。").arg(n));
    });
    h->addWidget(m_doneBtn);
    h->addWidget(m_exportBtn); h->addWidget(m_moveRejectBtn);
    h->addStretch(1);
    m_cullCounts = new QLabel(m_cullBar);
    m_cullCounts->setObjectName(QStringLiteral("cullCounts"));
    h->addWidget(m_cullCounts);
}

void CompareWindow::applyRating(int n) {
    const QString p = activePath();
    if (p.isEmpty()) return;
    const int cur = m_cull->record(p).rating;
    m_cull->setRating(p, (n == cur) ? 0 : n);   // 再点同级 = 归零
    refreshCull(); requestCompareUpdate("ui.compare.diag.update.rating");
}

void CompareWindow::applyVerdict(Verdict v) {
    const QString p = activePath();
    if (p.isEmpty()) return;
    const Verdict cur = m_cull->record(p).verdict;
    m_cull->setVerdict(p, (cur == v) ? Verdict::None : v);   // 再点同值 = 取消
    refreshCull(); requestCompareUpdate("ui.compare.diag.update.verdict");
}

void CompareWindow::applyBest() {
    const QString p = activePath();
    if (p.isEmpty()) return;
    if (m_cull->record(p).best) m_cull->clearBest();
    else m_cull->setBest(p);
    refreshCull(); requestCompareUpdate("ui.compare.diag.update.best");
}

void CompareWindow::refreshCull() {
    if (m_headLabel) {
        m_headLabel->setText(qtTrId("候选 · %1 张 · 活动槽 %2")
                                 .arg(m_ctrl->candidateCount())
                                 .arg(QChar('A' + m_ctrl->activePane())));
    }
    const CullRecord r = m_cull->record(activePath());
    for (int i = 0; i < 5; ++i)
        if (m_stars[i]) m_stars[i]->setChecked(i < r.rating);
    if (m_adoptBtn)  m_adoptBtn->setChecked(r.verdict == Verdict::Adopt);
    if (m_rejectBtn) m_rejectBtn->setChecked(r.verdict == Verdict::Reject);
    if (m_bestBtn)   m_bestBtn->setChecked(r.best);
    int a = 0, rj = 0;                                      // 仅统计本次候选（非全局历史）
    for (int i = 0; i < m_ctrl->candidateCount(); ++i) {
        const Verdict v = m_cull->record(m_stripModel->pathAt(i)).verdict;
        if (v == Verdict::Adopt) ++a;
        else if (v == Verdict::Reject) ++rj;
    }
    if (m_cullCounts) {
        const int todo = qMax(0, m_ctrl->candidateCount() - a - rj);
        m_cullCounts->setText(qtTrId("采用 %1 · 淘汰 %2 · 待定 %3").arg(a).arg(rj).arg(todo));
    }
    if (m_exportBtn)     m_exportBtn->setEnabled(a > 0);    // 有采用才可导出
    if (m_moveRejectBtn) m_moveRejectBtn->setEnabled(rj > 0);  // 有淘汰才可移走
    // 胶片条徽标随裁决/槽位刷新（refreshCull 是裁决与状态变更的公共路径）。
    if (m_strip) m_strip->viewport()->update();
}

void CompareWindow::paintEvent(QPaintEvent* event) {
    base::PerfScope scope("ui.compare.paint", perf::context(this));
    if (paintDiagnosticsActive()) recordPaintDiagnostic("ui.compare.diag.paint_begin", 0, &event->region());
    int drawnPanes = 0;
    const auto painted = qScopeGuard([this, &drawnPanes] {
        if (paintDiagnosticsActive()) {
            ++m_diagnosticPaintSerial;
            m_diagnosticLastPaintUpdate = m_diagnosticUpdateSerial;
            m_diagnosticLastPaintImage = m_diagnosticImageRevision;
            recordPaintDiagnostic("ui.compare.diag.paint_end", drawnPanes);
        }
        if (perf::observing()) {
            const auto count = property("perfPaintCount").toULongLong();
            setProperty("perfPaintCount", count + 1);
            setProperty("perfPaintedPaneCount", drawnPanes);
            if (drawnPanes == m_ctrl->paneCount() && !property("perfFirstTargetPainted").toBool()) {
                setProperty("perfFirstTargetPainted", true);
                base::perfInstant("ui.compare.first_target_paint", perf::context(this));
            }
        }
    });
    QPainter p(this);
    p.fillRect(rect(), QColor(QString::fromUtf8(kBg)));
    const QRect canvas = canvasRect();
    if (canvas.width() <= 0 || canvas.height() <= 0) return;
    if (m_ctrl->mode() == CompareMode::Slider) { drawnPanes = paintSlider(p, canvas); return; }
    const auto rects = computeCompareRects(canvas.size(), m_ctrl->paneCount(), kGap);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const double f = m_ctrl->zoom() / 100.0;
    for (int i = 0; i < rects.size(); ++i) {
        const QRect pane = rects[i].translated(canvas.topLeft());
        p.fillRect(pane, QColor(QString::fromUtf8(kPaneBg)));
        const int cand = m_ctrl->candidateAt(i);
        const QImage img = (cand >= 0) ? decodeCandidate(cand) : QImage();
        if (!img.isNull()) {
            QSize fit = img.size();
            fit.scale(pane.size(), Qt::KeepAspectRatio);
            const QSize scaled(int(fit.width() * f), int(fit.height() * f));
            QRect target(QPoint(0, 0), scaled);
            target.moveCenter(pane.center());
            p.save();
            p.setClipRect(pane);          // 缩放 >100% 时裁掉溢出，避免盖住相邻窗格
            p.drawImage(target, img);
            if (perf::observing() && !target.isEmpty()) ++drawnPanes;
            p.restore();
        }
        // 槽标 A/B/C/D(设计 .slot-tag,左上角小徽)。
        {
            const QRect tag(pane.left() + 8, pane.top() + 6, 20, 18);
            p.fillRect(tag, QColor(16, 19, 26, 200));
            p.setPen(QColor(QString::fromUtf8(kAccent)));
            p.drawText(tag, Qt::AlignCenter, QString(QChar('A' + i)));
        }
        const QString name = QFileInfo(m_ctrl->pathForPane(i)).fileName();
        if (!name.isEmpty()) {
            p.setPen(QColor("#e8eaee"));
            p.drawText(pane.adjusted(34, 8, -10, -10), Qt::AlignTop | Qt::AlignLeft, name);
        }
        // 窗格 EXIF 行(快门 · 光圈 · ISO,底部左;按路径缓存)。
        const QString exifLine = exifLineForPane(i);
        if (!exifLine.isEmpty()) {
            p.setPen(QColor(154, 163, 178));
            p.drawText(pane.adjusted(10, 0, -10, -26),
                       Qt::AlignBottom | Qt::AlignLeft, exifLine);
        }
        // 右下缩放%(设计 .zoom-badge)。
        p.setPen(QColor(154, 163, 178));
        p.drawText(pane.adjusted(10, 0, -10, -8), Qt::AlignBottom | Qt::AlignRight,
                   QStringLiteral("%1%").arg(m_ctrl->zoom()));
        const CullRecord rec = m_cull->record(m_ctrl->pathForPane(i));
        if (rec.verdict == Verdict::Reject)
            p.fillRect(pane, QColor(0, 0, 0, 90));            // 淘汰：压暗
        if (rec.verdict != Verdict::None) {
            const bool adopt = rec.verdict == Verdict::Adopt;
            const QRect badge(pane.right() - 64, pane.top() + 8, 56, 22);
            p.fillRect(badge, adopt ? QColor("#2f9e44") : QColor("#c92a2a"));
            p.setPen(Qt::white);
            p.drawText(badge, Qt::AlignCenter, adopt ? qtTrId("采用") : qtTrId("淘汰"));
        }
        if (rec.best) {
            p.setPen(QColor("#ffd43b"));
            p.drawText(pane.adjusted(10, 30, -10, -10), Qt::AlignTop | Qt::AlignLeft, qtTrId("★ 最佳"));
        }
        if (rec.rating > 0) {
            p.setPen(QColor(0xe0, 0x45, 0x7b));   // 设计品红星
            p.drawText(pane.adjusted(10, 0, -10, -8), Qt::AlignBottom | Qt::AlignLeft,
                       QString(rec.rating, QChar(u'★')));
        }
        if (i == m_ctrl->activePane()) {
            p.setPen(QPen(QColor(QString::fromUtf8(kAccent)), 2));
            p.setBrush(Qt::NoBrush);
            p.drawRect(pane.adjusted(1, 1, -1, -1));
        }
    }
}

void CompareWindow::mousePressEvent(QMouseEvent* e) {
    if (m_ctrl->mode() == CompareMode::Slider) {
        m_draggingSplit = true;
        m_ctrl->setSplit(splitPercentForX(canvasRect(), e->pos().x()));
        QWidget::mousePressEvent(e);
        return;
    }
    const QRect canvas = canvasRect();
    const auto rects = computeCompareRects(canvas.size(), m_ctrl->paneCount(), kGap);
    for (int i = 0; i < rects.size(); ++i) {
        if (rects[i].translated(canvas.topLeft()).contains(e->pos())) {
            m_ctrl->setActivePane(i);
            break;
        }
    }
    QWidget::mousePressEvent(e);
}

void CompareWindow::keyPressEvent(QKeyEvent* e) {
    switch (e->key()) {
        case Qt::Key_1: m_ctrl->setMode(CompareMode::Two);  e->accept(); return;
        case Qt::Key_2: m_ctrl->setMode(CompareMode::Four); e->accept(); return;
        case Qt::Key_3: m_ctrl->setMode(CompareMode::Slider); e->accept(); return;
        case Qt::Key_Left:
        case Qt::Key_Right: m_ctrl->cycleActivePane();      e->accept(); return;
        case Qt::Key_Escape: close();                       e->accept(); return;
        default: break;
    }
    QWidget::keyPressEvent(e);
}

int CompareWindow::paintSlider(QPainter& p, const QRect& canvas) {
    int drawnPanes = 0;
    p.fillRect(canvas, QColor(QString::fromUtf8(kPaneBg)));
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const double f = m_ctrl->zoom() / 100.0;
    auto drawImg = [&](int candIdx, const QRect& clip) {
        const QImage img = (candIdx >= 0) ? decodeCandidate(candIdx) : QImage();
        if (img.isNull()) return;
        QSize fit = img.size();
        fit.scale(canvas.size(), Qt::KeepAspectRatio);
        const QSize scaled(int(fit.width() * f), int(fit.height() * f));
        QRect target(QPoint(0, 0), scaled);
        target.moveCenter(canvas.center());
        p.save();
        p.setClipRect(clip);
        p.drawImage(target, img);
        if (!target.isEmpty()) ++drawnPanes;
        p.restore();
    };
    const int splitX = splitXForCanvas(canvas, m_ctrl->split());
    drawImg(m_ctrl->candidateAt(0), canvas);                                          // A 全幅
    drawImg(m_ctrl->candidateAt(1),
            QRect(splitX, canvas.top(), canvas.right() - splitX + 1, canvas.height()));  // B 右半
    p.setPen(QPen(QColor(QString::fromUtf8(kAccent)), 2));
    p.drawLine(splitX, canvas.top(), splitX, canvas.bottom());
    p.setPen(QColor("#e8eaee"));
    p.drawText(canvas.adjusted(10, 8, -10, -10), Qt::AlignTop | Qt::AlignLeft,
               QStringLiteral("A · %1").arg(QFileInfo(m_ctrl->pathForPane(0)).fileName()));
    p.drawText(canvas.adjusted(10, 8, -10, -10), Qt::AlignTop | Qt::AlignRight,
               QStringLiteral("B · %1").arg(QFileInfo(m_ctrl->pathForPane(1)).fileName()));
    return drawnPanes;
}

void CompareWindow::mouseMoveEvent(QMouseEvent* e) {
    if (m_draggingSplit && m_ctrl->mode() == CompareMode::Slider)
        m_ctrl->setSplit(splitPercentForX(canvasRect(), e->pos().x()));
    QWidget::mouseMoveEvent(e);
}

void CompareWindow::mouseReleaseEvent(QMouseEvent* e) {
    m_draggingSplit = false;
    QWidget::mouseReleaseEvent(e);
}

CompareWindow::~CompareWindow() {
    // 关窗时在飞哈希批取消并等待:mapped 任务只做限宽解码,颗粒小,
    // 等待有界;不等待则任务继续空转占池(Codex 审核低级项)。
    if (m_hashWatcher) {
        m_hashWatcher->cancel();
        m_hashWatcher->waitForFinished();
    }
    // Direct deletion is supported; normal close reaches this only after drain.
    delete m_loader;
    delete m_stripModel;
}

void CompareWindow::closeEvent(QCloseEvent* event) {
    if (!m_closing) {
        m_closing = true;
        base::perfInstant("ui.compare.close_requested", perf::context(this));
        m_visibleImages.clear(); m_exifCache.clear(); m_requestedPaths.clear(); m_requestedVersions.clear();
        reportHeldImages();
        if (m_hashWatcher) m_hashWatcher->cancel();
        m_loader->shutdown();
        m_stripModel->shutdown();
    }
    if (m_loader->busy() || m_stripModel->busy() || m_hashWatcher) {
        hide(); event->ignore(); return;
    }
    m_drained = true;
    if (perf::observing()) setProperty("perfDrained", true);
    base::perfInstant("ui.compare.window_drained", perf::context(this));
    QWidget::closeEvent(event);
}

void CompareWindow::finishCloseWhenDrained() {
    if (!m_closing || m_loader->busy() || m_stripModel->busy() || m_hashWatcher) return;
    // Do not reenter closeEvent from synchronous shutdown/drained emissions.
    QTimer::singleShot(0, this, &QWidget::close);
}

// ── 批量操作 ─────────────────────────────────────────────────────────────
QStringList CompareWindow::candidatePaths() const {
    QStringList out;
    const int n = m_ctrl->candidateCount();
    out.reserve(n);
    for (int i = 0; i < n; ++i) out << m_stripModel->pathAt(i);
    return out;
}

int CompareWindow::exportAdoptedTo(const QString& destDir) {
    if (destDir.isEmpty()) return 0;
    const auto exists = [](const QString& p) { return QFileInfo::exists(p); };
    return executeBatch(planExportAdopted(candidatePaths(), *m_cull, destDir, exists)).ok;
}

int CompareWindow::moveRejectedToSubfolder() {
    const auto exists = [](const QString& p) { return QFileInfo::exists(p); };
    return executeBatch(
        planMoveRejected(candidatePaths(), *m_cull, QStringLiteral("_rejected"), exists)).ok;
}

}  // namespace janus::ui
