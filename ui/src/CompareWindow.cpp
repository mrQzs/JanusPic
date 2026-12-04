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
#include "ConfirmDialog.h"
#include "MetalBar.h"
#include "janus/core/IImageSource.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/IconRepository.h"
#include "janus/ui/UiShellRegistry.h"
#include "UiShellBackend.h"
#include <QButtonGroup>
#include <QShowEvent>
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
#include <QClipboard>
#include <QGuiApplication>
#include <QPainterPath>
#include <QSlider>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QStatusBar>
#include <QVBoxLayout>
#include <QTimer>
#include <QExposeEvent>
#include <QPlatformSurfaceEvent>
#include <QWindow>
#include "UiShellBackend.h"
//
//

namespace janus::ui {
using namespace janus::uikit;

namespace {
// B5-06 舞台几何:胶囊浮在顶部(画格从 56 起),左右 12、画格间距 8。
constexpr int kGap = 8;
constexpr int kStageTop = 56;
constexpr int kStageSide = 12;

QString starText(int rating) {
    QString s;
    for (int i = 0; i < 5; ++i) s += i < rating ? QChar(u'★') : QChar(u'☆');
    return s;
}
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
    resize(1280, 820);
    setWindowTitle(qtTrId("对比选片 — %1 张 · %2").arg(paths.size())
                       .arg(paths.isEmpty() ? QString()
                                            : QFileInfo(paths.first()).absoluteDir().dirName()));
    m_monoFont = janus::plugin::monoFont(font(), 12);
    m_monoSmall = janus::plugin::monoFont(font(), 11);
    m_slotFont = janus::plugin::monoFont(font(), 12, QFont::Bold);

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

    // B5-06 顶部胶囊(浮在舞台上,居中):布局 2 联 / 4 联 / A·B · 相似排序 · 候选与活动槽 · 缩放 · 关闭。
    m_topBar = new QWidget(this);
    m_topBar->setObjectName(QStringLiteral("cmpTop"));
    m_topBar->setAttribute(Qt::WA_StyledBackground, true);
    m_topBar->setAccessibleName(qtTrId("对比选片"));
    auto* th = new QHBoxLayout(m_topBar);
    th->setContentsMargins(6, 5, 6, 5);
    th->setSpacing(6);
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
    m_zoomSlider->setFixedWidth(90);
    m_zoomSlider->setAccessibleName(qtTrId("同步缩放"));
    m_zoomLabel = new QLabel(m_topBar);
    m_zoomLabel->setObjectName(QStringLiteral("cmpZoom"));
    m_zoomLabel->setAlignment(Qt::AlignCenter);
    auto* plus = new QPushButton(QStringLiteral("+"), m_topBar);
    auto* closeBtn = new QPushButton(QStringLiteral("✕"), m_topBar);
    closeBtn->setObjectName(QStringLiteral("cmpClose"));
    closeBtn->setToolTip(qtTrId("关闭 (Esc)"));
    closeBtn->setAccessibleName(qtTrId("关闭"));
    twoBtn->setToolTip(qtTrId("2 联 (1)"));
    fourBtn->setToolTip(qtTrId("4 联 (2)"));
    sliderBtn->setToolTip(qtTrId("A·B 分屏 (3)"));
    minus->setAccessibleName(qtTrId("缩小"));
    plus->setAccessibleName(qtTrId("放大"));
    // C2 排序:相似——dHash 后台哈希 + 贪心聚拢连拍,重排胶片条。
    auto* sortSimBtn = new QPushButton(qtTrId("相似排序"), m_topBar);
    sortSimBtn->setObjectName(QStringLiteral("cmpSortSim"));
    auto* layouts = new QWidget(m_topBar);
    layouts->setObjectName(QStringLiteral("cmpLayouts"));
    layouts->setAttribute(Qt::WA_StyledBackground, true);
    auto* lh = new QHBoxLayout(layouts);
    lh->setContentsMargins(2, 2, 2, 2);
    lh->setSpacing(2);
    lh->addWidget(twoBtn); lh->addWidget(fourBtn); lh->addWidget(sliderBtn);
    th->addWidget(layouts);
    th->addWidget(sortSimBtn);
    m_headLabel = new QLabel(m_topBar);
    m_headLabel->setObjectName(QStringLiteral("cmpHead"));
    th->addWidget(m_headLabel);
    auto* sep = new QFrame(m_topBar);
    sep->setObjectName(QStringLiteral("cmpSep"));
    sep->setFixedSize(1, 18);
    th->addWidget(sep);
    th->addWidget(minus); th->addWidget(m_zoomSlider);
    th->addWidget(m_zoomLabel); th->addWidget(plus);
    th->addWidget(closeBtn);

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
    // B5-06 胶片条 92px:130 × 74 圆角缩略,右端 采用 / 淘汰 / 待定 图例。
    m_strip->setFixedHeight(92);
    m_strip->setIconSize(QSize(130, 74));
    m_strip->setSpacing(5);
    m_strip->setFrameShape(QFrame::NoFrame);
    m_strip->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_strip->setItemDelegate(new CompareStripDelegate(m_ctrl, m_cull.get(), m_stripModel, this));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    connect(m_zoomSlider, &QSlider::valueChanged, this,
            [this](int v) { m_ctrl->setZoom(v); });
    connect(m_ctrl, &CompareController::changed, this, [this] {
        if (m_zoomSlider && m_zoomSlider->value() != m_ctrl->zoom()) {
            const QSignalBlocker b(m_zoomSlider);
            m_zoomSlider->setValue(m_ctrl->zoom());
        }
    });

    buildCullBar();
    root->addStretch(1);          // 舞台(paintEvent 绘制,胶囊浮在上面)
    auto* stripRow = new QWidget(this);
    stripRow->setObjectName(QStringLiteral("cmpStripRow"));
    stripRow->setAttribute(Qt::WA_StyledBackground, true);
    auto* sh = new QHBoxLayout(stripRow);
    sh->setContentsMargins(14, 0, 14, 0);
    sh->setSpacing(14);
    sh->addWidget(m_strip, 1);
    auto* legend = new QLabel(stripRow);
    legend->setObjectName(QStringLiteral("cmpLegend"));
    legend->setTextFormat(Qt::RichText);
    sh->addWidget(legend);
    root->addWidget(stripRow);
    root->addWidget(m_cullBar);
    m_status = new QStatusBar(this);
    m_status->setObjectName(QStringLiteral("cmpStatus"));
    m_status->setSizeGripEnabled(false);
    m_status->setFixedHeight(24);
    m_statusMsg = new QLabel(m_status);
    m_statusMsg->setObjectName(QStringLiteral("cmpStatusMsg"));
    m_status->addWidget(m_statusMsg, 1);
    m_statusZoom = new QLabel(m_status);
    m_statusZoom->setObjectName(QStringLiteral("sbZoom"));
    auto* zoomSeg = new QFrame(m_status);
    zoomSeg->setProperty("janusSbSeg", true);
    auto* zl = new QHBoxLayout(zoomSeg);
    zl->setContentsMargins(0, 0, 0, 0);
    zl->addWidget(m_statusZoom);
    m_status->addPermanentWidget(zoomSeg);
    root->addWidget(m_status);
    applyPalette();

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
    placeCapsule();
}

// 跟随应用主题:舞台 / 画格底、浮层强调色、采用 / 淘汰色;胶囊与芯片是浮层深底,两套主题一样。
void CompareWindow::applyPalette() {
    if (m_applyingTheme) return;
    m_applyingTheme = true;
    const auto resetGuard = qScopeGuard([this] { m_applyingTheme = false; });
    const auto mode = janus::plugin::themeMode();
    const bool dark = mode == janus::plugin::ThemeMode::Dark;
    m_appliedDark = dark ? 1 : 0;
    using janus::uikit::ChromeToken;
    using janus::plugin::ThemeToken;
    m_pal.chrome = janus::uikit::chromeColor(ChromeToken::Chrome, mode);
    m_pal.stage = janus::uikit::tokenColor(ThemeToken::Stage, mode);
    m_pal.pane = dark ? QColor(0x1E, 0x1E, 0x21) : QColor(0xD9, 0xD9, 0xDC);
    m_pal.accent = janus::uikit::chromeColor(ChromeToken::OverlayAccent, mode);
    m_pal.onAccent = janus::uikit::chromeColor(ChromeToken::OverlayAccentInk, mode);
    m_pal.keep = janus::uikit::tokenColor(ThemeToken::Success, mode);
    m_pal.reject = janus::uikit::tokenColor(ThemeToken::Danger, mode);
    m_pal.pending = QColor(0x8B, 0x8E, 0x98);
    m_pal.star = QColor(0xF5, 0xC4, 0x51);
    const QString surface = janus::uikit::tokenColor(ThemeToken::Surface, mode).name();
    const QString hair = janus::uikit::tokenColor(ThemeToken::Hairline, mode).name();
    const QString qss = QStringLiteral(
        "#compareWindow{background:%1;}"
        "#cmpTop{background:rgba(18,20,23,224);border:1px solid rgba(242,242,244,30);border-radius:19px;}"
        "#cmpTop QPushButton{color:#F2F2F4;background:rgba(242,242,244,26);border:0;border-radius:13px;"
        "padding:0 10px;min-height:26px;font-size:12px;}"
        "#cmpTop QPushButton:hover{background:rgba(242,242,244,46);}"
        "#cmpTop QPushButton:disabled{color:#8B8E98;}"
        "#cmpLayouts{background:rgba(242,242,244,26);border-radius:15px;}"
        "#cmpLayouts QPushButton{background:transparent;}"
        "#cmpTop QPushButton:checked{background:%2;color:%3;font-weight:600;}"
        "#cmpTop QLabel{background:transparent;color:#A9ACB5;font-size:12px;}"
        "#cmpTop QFrame#cmpSep{background:rgba(242,242,244,56);}"
        "#cmpZoom{color:#F2F2F4;font-family:'JetBrains Mono','SF Mono','Menlo','Consolas','PingFang SC','Microsoft YaHei',monospace;"
        "font-size:12px;min-width:40px;}"
        "#cmpStripRow,#cullBar{background:%4;border-top:1px solid %5;}"
        "#compareStrip{background:transparent;border:0;}")
        .arg(m_pal.stage.name(), m_pal.accent.name(), m_pal.onAccent.name(), surface, hair);
    if (styleSheet() != qss) setStyleSheet(qss);
    if (auto* legend = findChild<QLabel*>(QStringLiteral("cmpLegend"))) {
        const QString dot = QStringLiteral("<span style=\"color:%1;\">●</span>&nbsp;%2");
        legend->setText(QStringLiteral("<span style=\"color:%1;font-size:11px;\">%2&nbsp;&nbsp;&nbsp;%3&nbsp;&nbsp;&nbsp;%4</span>")
            .arg(janus::uikit::tokenColor(ThemeToken::TextFaint, mode).name(),
                 dot.arg(m_pal.keep.name(), qtTrId("采用")),
                 dot.arg(m_pal.reject.name(), qtTrId("淘汰")),
                 dot.arg(m_pal.pending.name(), qtTrId("待定"))));
    }
    if (auto* delegate = qobject_cast<CompareStripDelegate*>(m_strip ? m_strip->itemDelegate() : nullptr))
        delegate->setColors(m_pal.accent, m_pal.onAccent, m_pal.keep, m_pal.reject, m_pal.pending, m_pal.star);
    if (m_status) {
        const auto metal = janus::uikit::metalBarPalette(janus::uikit::MetalBar::Status, mode);
        if (!m_statusDecor) m_statusDecor = new MetalBarDecor(m_status, MetalEdge::Top, metal);
        else m_statusDecor->setPalette(metal);
    }
    if (m_adoptBtn) {
        const QColor ink = janus::uikit::tokenColor(ThemeToken::Text, mode);
        m_adoptBtn->setIcon(IconRepository::icon(QStringLiteral("check"), m_pal.keep, 14));
        m_rejectBtn->setIcon(IconRepository::icon(QStringLiteral("x-circle"), m_pal.reject, 14));
        m_bestBtn->setIcon(IconRepository::icon(QStringLiteral("favorite"), ink, 14));
        const QString starQss = QStringLiteral(
            "QPushButton{border:0;background:transparent;color:%1;font-size:18px;padding:0 1px;}"
            "QPushButton:checked{color:%2;}").arg(janus::uikit::tokenColor(ThemeToken::HairlineStrong, mode).name(),
                                                   m_pal.star.name());
        for (QPushButton* star : m_stars)
            if (star && star->styleSheet() != starQss) star->setStyleSheet(starQss);
    }
    if (const auto chrome = UiShellRegistry::windowChromeBridge();
        chrome && chrome->usesCustomFramelessChrome() && chrome->usesNativeTrafficLights()) {
        if (const WId wid = internalWinId())
            chrome->applyFramelessChrome(platform::makeNativeWindowHandle(wid), dark);
    }
    update();
}

void CompareWindow::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    if (const auto chrome = UiShellRegistry::windowChromeBridge();
        chrome && chrome->usesCustomFramelessChrome() && chrome->usesNativeTrafficLights()) {
        if (const WId wid = winId()) {
            chrome->applyFramelessChrome(
                platform::makeNativeWindowHandle(wid),
                janus::plugin::themeMode() == janus::plugin::ThemeMode::Dark);
        }
    }
}

void CompareWindow::placeCapsule() {
    if (!m_topBar) return;
    m_topBar->adjustSize();
    const auto chrome = UiShellRegistry::windowChromeBridge();
    const bool nativeTrafficLights = chrome && chrome->usesCustomFramelessChrome()
        && chrome->usesNativeTrafficLights()
        && QGuiApplication::platformName().compare(QLatin1String("cocoa"), Qt::CaseInsensitive) == 0;
    const int minLeft = nativeTrafficLights ? 78 : kStageSide;
    m_topBar->move(std::max(minLeft, (width() - m_topBar->width()) / 2), 10);
    m_topBar->raise();
}

void CompareWindow::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    placeCapsule();
}

void CompareWindow::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    // 设样式表本身也会触发调色板变化:只有明暗真的变了才重套,免得来回递归。
    if ((e->type() == QEvent::PaletteChange
         || e->type() == QEvent::ApplicationPaletteChange
         || e->type() == QEvent::StyleChange)
        && int(janus::plugin::themeMode() == janus::plugin::ThemeMode::Dark) != m_appliedDark)
        applyPalette();
}

// 状态栏:「B · 文件名 — 宽×高 — 采用 · 最佳」+ 右侧缩放。
void CompareWindow::updateStatus() {
    if (!m_statusMsg) return;
    const int pane = m_ctrl->activePane();
    const QString path = m_ctrl->pathForPane(pane);
    QStringList parts;
    parts << QStringLiteral("%1 · %2").arg(QChar('A' + pane)).arg(QFileInfo(path).fileName());
    const QImage img = m_visibleImages.value(path);
    if (!img.isNull()) parts << QStringLiteral("%1×%2").arg(img.width()).arg(img.height());
    const CullRecord rec = m_cull->record(path);
    QStringList verdict;
    if (rec.verdict == Verdict::Adopt) verdict << qtTrId("采用");
    if (rec.verdict == Verdict::Reject) verdict << qtTrId("淘汰");
    if (rec.best) verdict << qtTrId("最佳");
    if (!verdict.isEmpty()) parts << verdict.join(QStringLiteral(" · "));
    m_statusMsg->setText(path.isEmpty() ? QString() : parts.join(QStringLiteral(" — ")));
    if (m_statusZoom) m_statusZoom->setText(qtTrId("缩放 %1%").arg(m_ctrl->zoom()));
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
    platform::NativePaintProbe probe;
    if (paintDiagnosticsActive() && platform::probeNativePaintMessage(eventType, message, probe)
        && probe.valid) {
        const auto context = perf::context(this);
        base::perfCounter("ui.compare.diag.native_has_update", probe.hasUpdate, context);
        base::perfCounter("ui.compare.diag.native_visible", probe.visible, context);
        base::perfCounter("ui.compare.diag.native_iconic", probe.iconic, context);
        base::perfCounter("ui.compare.diag.native_update_x", probe.x, context);
        base::perfCounter("ui.compare.diag.native_update_y", probe.y, context);
        base::perfCounter("ui.compare.diag.native_update_width", probe.width, context);
        base::perfCounter("ui.compare.diag.native_update_height", probe.height, context);
        if (probe.message == 0x0018 /* WM_SHOWWINDOW */ || probe.message == 0x0005 /* WM_SIZE */)
            base::perfCounter("ui.compare.diag.native_wparam", qint64(probe.wparam), context);
        if (probe.message == 0x0018 /* WM_SHOWWINDOW */)
            base::perfCounter("ui.compare.diag.native_show_reason", qint64(probe.showReason), context);
        if (probe.message == 0x0046 /* WM_WINDOWPOSCHANGED */ && probe.positionFlags != 0)
            base::perfCounter("ui.compare.diag.native_position_flags", probe.positionFlags, context);
        recordPaintDiagnostic("ui.compare.diag.native_before", int(probe.message));
        //
        //
        //
        //
        //
        //
        //
        //
        //
    }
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
    const QWidget* stripRow = m_strip ? m_strip->parentWidget() : nullptr;
    const int bottom = stripRow && stripRow != this ? stripRow->geometry().top() - 12
                                                    : height() - 12;
    return QRect(kStageSide, kStageTop, width() - 2 * kStageSide, bottom - kStageTop);
}

void CompareWindow::updateZoomLabel() {
    if (m_zoomLabel) m_zoomLabel->setText(QStringLiteral("%1%").arg(m_ctrl->zoom()));
    updateStatus();
}

QString CompareWindow::activePath() const {
    return m_ctrl->pathForPane(m_ctrl->activePane());
}

// 窗格 EXIF 行:快门 · 光圈 · ISO(按路径缓存,无 EXIF 空串)。
QString CompareWindow::exifLineForPane(int pane) {
    return m_exifCache.value(m_ctrl->pathForPane(pane));
}

void CompareWindow::buildCullBar() {
    // B5-06 选片条 52px:槽 X · 五星 | 采用 / 淘汰 / 最佳 · 计数 · 导出采用… / 移走淘汰… / 完成选片(主)。
    m_cullBar = new QWidget(this);
    m_cullBar->setObjectName(QStringLiteral("cullBar"));
    m_cullBar->setAttribute(Qt::WA_StyledBackground, true);
    m_cullBar->setFixedHeight(52);
    m_cullBar->setAccessibleName(qtTrId("选片"));
    auto* h = new QHBoxLayout(m_cullBar);
    h->setContentsMargins(14, 0, 14, 0);
    h->setSpacing(8);
    m_slotLabel = new QLabel(m_cullBar);
    m_slotLabel->setObjectName(QStringLiteral("cullSlot"));
    m_slotLabel->setProperty("janusRole", QStringLiteral("rowDesc"));
    h->addWidget(m_slotLabel);
    for (int i = 0; i < 5; ++i) {
        m_stars[i] = new QPushButton(QStringLiteral("★"), m_cullBar);
        m_stars[i]->setObjectName(QStringLiteral("cullStar%1").arg(i + 1));
        m_stars[i]->setCheckable(true);
        m_stars[i]->setFlat(true);
        m_stars[i]->setAutoDefault(false);
        m_stars[i]->setCursor(Qt::PointingHandCursor);
        m_stars[i]->setAccessibleName(qtTrId("%1 星").arg(i + 1));
        const int n = i + 1;
        connect(m_stars[i], &QPushButton::clicked, this, [this, n] { applyRating(n); });
        h->addWidget(m_stars[i]);
    }
    auto* sep = new QFrame(m_cullBar);
    sep->setFrameShape(QFrame::VLine);
    sep->setFixedHeight(22);
    h->addWidget(sep);
    m_adoptBtn = new QPushButton(qtTrId("采用"), m_cullBar);
    m_adoptBtn->setObjectName(QStringLiteral("cullAdopt"));
    m_adoptBtn->setCheckable(true);
    m_adoptBtn->setToolTip(qtTrId("采用 (P)"));
    m_rejectBtn = new QPushButton(qtTrId("淘汰"), m_cullBar);
    m_rejectBtn->setObjectName(QStringLiteral("cullReject"));
    m_rejectBtn->setCheckable(true);
    m_rejectBtn->setToolTip(qtTrId("淘汰 (X)"));
    m_bestBtn = new QPushButton(qtTrId("最佳"), m_cullBar);
    m_bestBtn->setObjectName(QStringLiteral("cullBest"));
    m_bestBtn->setCheckable(true);
    m_bestBtn->setToolTip(qtTrId("最佳 (B)"));
    for (QPushButton* b : {m_adoptBtn, m_rejectBtn, m_bestBtn}) b->setAutoDefault(false);
    connect(m_adoptBtn,  &QPushButton::clicked, this, [this] { applyVerdict(Verdict::Adopt); });
    connect(m_rejectBtn, &QPushButton::clicked, this, [this] { applyVerdict(Verdict::Reject); });
    connect(m_bestBtn,   &QPushButton::clicked, this, [this] { applyBest(); });
    h->addWidget(m_adoptBtn); h->addWidget(m_rejectBtn); h->addWidget(m_bestBtn);
    h->addStretch(1);
    m_cullCounts = new QLabel(m_cullBar);
    m_cullCounts->setObjectName(QStringLiteral("cullCounts"));
    m_cullCounts->setFont(janus::plugin::monoFont(m_cullCounts->font(), 12));
    h->addWidget(m_cullCounts);
    m_exportBtn = new QPushButton(qtTrId("导出采用…"), m_cullBar);
    m_exportBtn->setObjectName(QStringLiteral("cullExport"));
    m_moveRejectBtn = new QPushButton(qtTrId("移走淘汰…"), m_cullBar);
    m_moveRejectBtn->setObjectName(QStringLiteral("cullMoveReject"));
    m_doneBtn = new QPushButton(qtTrId("完成选片"), m_cullBar);
    m_doneBtn->setObjectName(QStringLiteral("cullDone"));
    m_doneBtn->setProperty("janusPrimary", true);
    for (QPushButton* b : {m_exportBtn, m_moveRejectBtn, m_doneBtn}) b->setAutoDefault(false);
    connect(m_exportBtn, &QPushButton::clicked, this, &CompareWindow::runExportAdopted);
    connect(m_moveRejectBtn, &QPushButton::clicked, this, &CompareWindow::runMoveRejected);
    connect(m_doneBtn, &QPushButton::clicked, this, &CompareWindow::showSummary);
    h->addWidget(m_exportBtn);
    h->addWidget(m_moveRejectBtn);
    h->addWidget(m_doneBtn);
}

// B5-08 导出采用:选目录 → 确认(去向 / 方式 / 同名)→ 执行;有失败时逐项结果。
void CompareWindow::runExportAdopted() {
    QStringList adopted;
    for (const QString& p : candidatePaths())
        if (m_cull->record(p).verdict == Verdict::Adopt) adopted << p;
    if (adopted.isEmpty()) return;
    const QString dir = QFileDialog::getExistingDirectory(this, qtTrId("选择导出目录"));
    if (dir.isEmpty()) return;
    const auto mode = themeModeOf(this);
    BrandDialog::Frame frame;
    frame.title = qtTrId("导出采用");
    frame.heading = qtTrId("导出 %1 张采用的照片").arg(adopted.size());
    frame.iconId = QStringLiteral("export");
    frame.tone = BrandDialog::Tone::Accent;
    frame.width = 580;
    frame.part = QStringLiteral("cullExport");
    ChoiceDialog confirm(frame,
        {{qtTrId("取消"), BrandDialog::ButtonKind::Secondary, QStringLiteral("cullExportCancel"), 0},
         {qtTrId("导出 %1 张").arg(adopted.size()), BrandDialog::ButtonKind::Primary,
          QStringLiteral("cullExportGo"), 1}},
        mode, this);
    confirm.addField(qtTrId("导出到"), QDir::toNativeSeparators(dir));
    confirm.addField(qtTrId("方式"), qtTrId("复制"));
    confirm.addField(qtTrId("同名时"), qtTrId("自动改名"));
    if (confirm.exec() != 1) return;
    exportAdoptedTo(dir);
    if (m_lastBatch.failed == 0) {
        m_status->showMessage(qtTrId("已导出 %1 张到 %2").arg(m_lastBatch.ok)
                                  .arg(QDir::toNativeSeparators(dir)), 5000);
        return;
    }
    BrandDialog::Frame rf;
    rf.title = qtTrId("导出采用 · 结果");
    rf.heading = qtTrId("导出完成 · %1 张成功 · %2 张失败").arg(m_lastBatch.ok).arg(m_lastBatch.failed);
    rf.iconId = QStringLiteral("alert");
    rf.tone = BrandDialog::Tone::Warning;
    rf.width = 620;
    rf.part = QStringLiteral("cullExportResult");
    ChoiceDialog result(rf,
        {{qtTrId("复制报告"), BrandDialog::ButtonKind::Secondary, QStringLiteral("cullCopyReport"), 2, true},
         {qtTrId("关闭"), BrandDialog::ButtonKind::Primary, QStringLiteral("cullResultClose"), 0}},
        mode, this);
    for (const QString& err : m_lastBatch.errors) result.addField(qtTrId("失败"), err);
    if (result.exec() == 2)
        QGuiApplication::clipboard()->setText(m_lastBatch.errors.join(QLatin1Char('\n')));
}

// B5-08 移走淘汰:确认 → 移到各自目录的 _rejected 子文件夹。
void CompareWindow::runMoveRejected() {
    QStringList rejected;
    for (const QString& p : candidatePaths())
        if (m_cull->record(p).verdict == Verdict::Reject) rejected << p;
    if (rejected.isEmpty()) return;
    BrandDialog::Frame frame;
    frame.title = qtTrId("移走淘汰");
    frame.heading = qtTrId("将 %1 张淘汰照片移动到各自目录的 _rejected 子文件夹？").arg(rejected.size());
    frame.body = qtTrId("文件不会被删除，可手动移回。");
    frame.iconId = QStringLiteral("folder-out");
    frame.tone = BrandDialog::Tone::Accent;
    frame.width = 580;
    frame.part = QStringLiteral("cullMove");
    ChoiceDialog confirm(frame,
        {{qtTrId("取消"), BrandDialog::ButtonKind::Secondary, QStringLiteral("cullMoveCancel"), 0},
         {qtTrId("移走 %1 张").arg(rejected.size()), BrandDialog::ButtonKind::Primary,
          QStringLiteral("cullMoveGo"), 1}},
        themeModeOf(this), this);
    for (const QString& p : rejected) confirm.addField(qtTrId("淘汰"), QFileInfo(p).fileName());
    if (confirm.exec() != 1) return;
    const int n = moveRejectedToSubfolder();
    refreshCull();
    requestCompareUpdate("ui.compare.diag.update.move_rejected");
    m_status->showMessage(m_lastBatch.failed == 0
        ? qtTrId("已移走 %1 张。").arg(n)
        : qtTrId("已移走 %1 张，%2 张失败").arg(n).arg(m_lastBatch.failed), 5000);
}

// B5-08 完成选片:汇总采用 / 淘汰 / 最佳,可以继续选片、直接导出 / 移走,或关闭对比窗。
void CompareWindow::showSummary() {
    int adopted = 0, rejected = 0, best = 0;
    const QStringList all = candidatePaths();
    for (const QString& path : all) {
        const CullRecord rec = m_cull->record(path);
        if (rec.verdict == Verdict::Adopt) ++adopted;
        if (rec.verdict == Verdict::Reject) ++rejected;
        if (rec.best) ++best;
    }
    const int pending = std::max(0, int(all.size()) - adopted - rejected);
    BrandDialog::Frame frame;
    frame.title = qtTrId("完成选片");
    frame.heading = qtTrId("采用 %1 张 · 淘汰 %2 张 · 最佳 %3 张").arg(adopted).arg(rejected).arg(best);
    if (pending > 0) frame.body = qtTrId("还有 %1 张待定。").arg(pending);
    frame.iconId = QStringLiteral("check-circle");
    frame.tone = BrandDialog::Tone::Accent;
    frame.width = 600;
    frame.part = QStringLiteral("cullSummary");
    QList<ChoiceDialog::Choice> choices{
        {qtTrId("继续选片"), BrandDialog::ButtonKind::Secondary, QStringLiteral("cullSummaryContinue"), 0, true}};
    if (adopted > 0)
        choices.append({qtTrId("导出采用…"), BrandDialog::ButtonKind::Secondary,
                        QStringLiteral("cullSummaryExport"), 2});
    if (rejected > 0)
        choices.append({qtTrId("移走淘汰…"), BrandDialog::ButtonKind::Secondary,
                        QStringLiteral("cullSummaryMove"), 3});
    choices.append({qtTrId("关闭对比窗"), BrandDialog::ButtonKind::Primary,
                    QStringLiteral("cullSummaryClose"), 1});
    ChoiceDialog summary(frame, choices, themeModeOf(this), this);
    const int choice = summary.exec();
    if (choice == 1) close();
    else if (choice == 2) runExportAdopted();
    else if (choice == 3) runMoveRejected();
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
    if (m_slotLabel) m_slotLabel->setText(qtTrId("槽 %1").arg(QChar('A' + m_ctrl->activePane())));
    updateStatus();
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
    p.fillRect(rect(), m_pal.stage);
    const QRect canvas = canvasRect();
    if (canvas.width() <= 0 || canvas.height() <= 0) return;
    if (m_ctrl->mode() == CompareMode::Slider) { drawnPanes = paintSlider(p, canvas); return; }
    const auto rects = computeCompareRects(canvas.size(), m_ctrl->paneCount(), kGap);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const double f = m_ctrl->zoom() / 100.0;
    for (int i = 0; i < rects.size(); ++i) {
        const QRect pane = rects[i].translated(canvas.topLeft());
        p.save();
        QPainterPath clip;
        clip.addRoundedRect(QRectF(pane), 6, 6);
        p.setClipPath(clip);
        p.fillRect(pane, m_pal.pane);
        const int cand = m_ctrl->candidateAt(i);
        const QImage img = (cand >= 0) ? decodeCandidate(cand) : QImage();
        if (!img.isNull()) {
            QSize fit = img.size();
            fit.scale(pane.size(), Qt::KeepAspectRatio);
            const QSize scaled(int(fit.width() * f), int(fit.height() * f));
            QRect target(QPoint(0, 0), scaled);
            target.moveCenter(pane.center());
            p.drawImage(target, img);          // 圆角裁切同时挡住放大后的溢出
            if (perf::observing() && !target.isEmpty()) ++drawnPanes;
        } else if (cand >= 0) {
            paintPaneWaiting(p, pane, i);
        }
        if (m_cull->record(m_ctrl->pathForPane(i)).verdict == Verdict::Reject)
            p.fillRect(pane, QColor(0, 0, 0, 128));            // 淘汰:压暗 50%
        p.restore();
        paintPaneChrome(p, pane, i, true);
        if (i == m_ctrl->activePane()) {
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(QPen(m_pal.accent, 2));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(pane).adjusted(1, 1, -1, -1), 6, 6);
            p.setRenderHint(QPainter::Antialiasing, false);
        }
    }
}

// 解码中:画格中央「正在解码 文件名」。
void CompareWindow::paintPaneWaiting(QPainter& p, const QRect& pane, int paneIndex) {
    const QString name = QFileInfo(m_ctrl->pathForPane(paneIndex)).fileName();
    p.setPen(QColor(0xA9, 0xAC, 0xB5));
    p.setFont(m_monoFont);
    p.drawText(pane, Qt::AlignCenter, qtTrId("正在解码 %1").arg(name));
}

void CompareWindow::paintPaneChrome(QPainter& p, const QRect& pane, int i, bool showVerdicts) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const QColor chip(18, 20, 23, 204);
    const QColor ink(0xF2, 0xF2, 0xF4);
    const QFontMetrics mono(m_monoFont);
    // 左上:槽位方块 + 等宽文件名
    const QString name = QFileInfo(m_ctrl->pathForPane(i)).fileName();
    const int nameW = name.isEmpty() ? 0 : mono.horizontalAdvance(name) + 8;
    const QRect tagChip(pane.left() + 10, pane.top() + 10, 3 + 22 + 8 + nameW, 28);
    p.setPen(Qt::NoPen);
    p.setBrush(chip);
    p.drawRoundedRect(tagChip, 7, 7);
    const bool active = i == m_ctrl->activePane();
    const QRect slot(tagChip.left() + 3, tagChip.top() + 3, 22, 22);
    p.setBrush(active ? m_pal.accent : QColor(242, 242, 244, 40));
    p.drawRoundedRect(slot, 5, 5);
    p.setFont(m_slotFont);
    p.setPen(active ? m_pal.onAccent : ink);
    p.drawText(slot, Qt::AlignCenter, QString(QChar('A' + i)));
    if (!name.isEmpty()) {
        p.setFont(m_monoFont);
        p.setPen(ink);
        p.drawText(QRect(slot.right() + 9, tagChip.top(), nameW, tagChip.height()),
                   Qt::AlignVCenter | Qt::AlignLeft, name);
    }
    const CullRecord rec = m_cull->record(m_ctrl->pathForPane(i));
    // 右上:判定胶囊(★ 最佳 / 采用 / 淘汰)
    if (showVerdicts) {
        QList<QPair<QString, QPair<QColor, QColor>>> pills;
        if (rec.best) pills.append({qtTrId("★ 最佳"), {m_pal.star, QColor(0x2A, 0x20, 0x05)}});
        if (rec.verdict == Verdict::Adopt) pills.append({qtTrId("采用"), {m_pal.keep, Qt::white}});
        if (rec.verdict == Verdict::Reject) pills.append({qtTrId("淘汰"), {m_pal.reject, Qt::white}});
        int right = pane.right() - 10;
        QFont pillFont = p.font();
        pillFont.setPixelSize(12);
        pillFont.setWeight(QFont::DemiBold);
        p.setFont(pillFont);
        const QFontMetrics pf(pillFont);
        for (auto it = pills.crbegin(); it != pills.crend(); ++it) {
            const int w = pf.horizontalAdvance(it->first) + 18;
            const QRect r(right - w + 1, pane.top() + 10, w, 24);
            p.setPen(Qt::NoPen);
            p.setBrush(it->second.first);
            p.drawRoundedRect(r, 6, 6);
            p.setPen(it->second.second);
            p.drawText(r, Qt::AlignCenter, it->first);
            right = r.left() - 6;
        }
    }
    // 左下:EXIF + 金色星级
    const QString exif = exifLineForPane(i);
    const QString stars = starText(rec.rating);
    const QFontMetrics small(m_monoSmall);
    const int exifW = exif.isEmpty() ? 0 : small.horizontalAdvance(exif) + 10;
    const int starW = mono.horizontalAdvance(stars);
    const QRect info(pane.left() + 10, pane.bottom() - 10 - 24, 16 + exifW + starW, 24);
    p.setPen(Qt::NoPen);
    p.setBrush(chip);
    p.drawRoundedRect(info, 7, 7);
    if (!exif.isEmpty()) {
        p.setFont(m_monoSmall);
        p.setPen(ink);
        p.drawText(QRect(info.left() + 8, info.top(), exifW, info.height()), Qt::AlignVCenter, exif);
    }
    p.setFont(m_monoFont);
    p.setPen(m_pal.star);
    p.drawText(QRect(info.left() + 8 + exifW, info.top(), starW, info.height()), Qt::AlignVCenter, stars);
    // 右下:缩放
    const QString zoom = QStringLiteral("%1%").arg(m_ctrl->zoom());
    const QRect zr(pane.right() - 10 - small.horizontalAdvance(zoom) - 14, pane.bottom() - 10 - 22,
                   small.horizontalAdvance(zoom) + 14, 22);
    p.setPen(Qt::NoPen);
    p.setBrush(chip);
    p.drawRoundedRect(zr, 6, 6);
    p.setFont(m_monoSmall);
    p.setPen(ink);
    p.drawText(zr, Qt::AlignCenter, zoom);
    p.restore();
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
        // B5-06 判定快捷键:P 采用 · X 淘汰 · B 最佳
        case Qt::Key_P: applyVerdict(Verdict::Adopt);       e->accept(); return;
        case Qt::Key_X: applyVerdict(Verdict::Reject);      e->accept(); return;
        case Qt::Key_B: applyBest();                        e->accept(); return;
        default: break;
    }
    QWidget::keyPressEvent(e);
}

int CompareWindow::paintSlider(QPainter& p, const QRect& canvas) {
    int drawnPanes = 0;
    p.save();
    QPainterPath clip;
    clip.addRoundedRect(QRectF(canvas), 6, 6);
    p.setClipPath(clip);
    p.fillRect(canvas, m_pal.pane);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const double f = m_ctrl->zoom() / 100.0;
    auto drawImg = [&](int candIdx, const QRect& area) {
        const QImage img = (candIdx >= 0) ? decodeCandidate(candIdx) : QImage();
        if (img.isNull()) return;
        QSize fit = img.size();
        fit.scale(canvas.size(), Qt::KeepAspectRatio);
        const QSize scaled(int(fit.width() * f), int(fit.height() * f));
        QRect target(QPoint(0, 0), scaled);
        target.moveCenter(canvas.center());
        p.save();
        p.setClipRect(area, Qt::IntersectClip);
        p.drawImage(target, img);
        if (!target.isEmpty()) ++drawnPanes;
        p.restore();
    };
    const int splitX = splitXForCanvas(canvas, m_ctrl->split());
    drawImg(m_ctrl->candidateAt(0), canvas);                                          // A 全幅
    drawImg(m_ctrl->candidateAt(1),
            QRect(splitX, canvas.top(), canvas.right() - splitX + 1, canvas.height()));  // B 右半
    p.restore();
    // B5-07:2px 白色分割线 + 34px 白色圆把手(强调色描边、左右箭头)。
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(0, 0, 0, 90), 4));
    p.drawLine(splitX, canvas.top(), splitX, canvas.bottom());
    p.setPen(QPen(Qt::white, 2));
    p.drawLine(splitX, canvas.top(), splitX, canvas.bottom());
    const QPointF c(splitX, canvas.center().y());
    p.setPen(QPen(m_pal.accent, 2));
    p.setBrush(Qt::white);
    p.drawEllipse(c, 17, 17);
    p.setPen(QPen(QColor(0x12, 0x17, 0x22), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawLine(QPointF(c.x() - 7, c.y()), QPointF(c.x() + 7, c.y()));
    p.drawLine(QPointF(c.x() - 7, c.y()), QPointF(c.x() - 3, c.y() - 4));
    p.drawLine(QPointF(c.x() - 7, c.y()), QPointF(c.x() - 3, c.y() + 4));
    p.drawLine(QPointF(c.x() + 7, c.y()), QPointF(c.x() + 3, c.y() - 4));
    p.drawLine(QPointF(c.x() + 7, c.y()), QPointF(c.x() + 3, c.y() + 4));
    p.restore();
    // 两侧沿用窗格芯片(槽位 + 文件名);B 的芯片放在右半区。
    paintPaneChrome(p, QRect(canvas.left(), canvas.top(), splitX - canvas.left(), canvas.height()), 0, false);
    paintPaneChrome(p, QRect(splitX + 1, canvas.top(), canvas.right() - splitX, canvas.height()), 1, false);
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
    m_lastBatch = executeBatch(planExportAdopted(candidatePaths(), *m_cull, destDir, exists));
    return m_lastBatch.ok;
}

int CompareWindow::moveRejectedToSubfolder() {
    const auto exists = [](const QString& p) { return QFileInfo::exists(p); };
    m_lastBatch = executeBatch(
        planMoveRejected(candidatePaths(), *m_cull, QStringLiteral("_rejected"), exists));
    return m_lastBatch.ok;
}

}  // namespace janus::ui
