#include <QCoreApplication>
#include "DualPageWindow.h"
#include "DualPageController.h"
#include "ImageLoadCoordinator.h"
#include "UiPerf.h"
#include "janus/base/ConfigStore.h"
#include <QCloseEvent>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QKeyEvent>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QScopeGuard>
#include <QTimer>
#include <QVariantAnimation>

namespace janus::ui {

namespace {
// ── 配色（设计稿 oklch 已转 sRGB；恒暗沉浸阅读器，对应 tokens.css data-theme=dark）──
constexpr const char* kBg       = "#05070a";   // 舞台边缘
const QColor kBgCenter(0x11, 0x16, 0x1d);      // radial 中心
const QColor kAccent (0x1c, 0xa2, 0xc3);       // --janus-cyan
const QColor kPaper  (0xf2, 0xf0, 0xe8);       // 书页纸色 oklch(0.95 .008 92)
const QColor kPanelBg(0x14, 0x16, 0x1c);       // 无图时页内底
const QColor kSpine  (40, 32, 20);             // 书脊/装订暗色 oklch(0.2 .02 60)
const QColor kFolio  (0x6b, 0x65, 0x5a);       // 页角页码 oklch(0.45 .02 70)
const QColor kTitle  (0xe8, 0xea, 0xee);
const QColor kCounter(0xea, 0xec, 0xef);
const QColor kCounterMuted(0x97, 0x9d, 0xa6);  // span / 120 页
const QColor kHint   (0x8b, 0x90, 0x97);
const QColor kHintHi (0xc9, 0xcd, 0xd2);
const QColor kChevBg (20, 28, 38, 200);
// 片4:封面占位版式(设计 .page.cover)
const QColor kMagenta   (199, 53, 131);        // --janus-magenta oklch(0.60 0.18 352)
const QColor kCoverBlue (45, 68, 112);         // 渐变起 oklch(0.32 0.09 250)
const QColor kCoverPlum (77, 31, 87);          // 渐变止 oklch(0.26 0.13 320)
const QColor kCoverKick (207, 228, 239);       // kicker oklch(0.9 0.04 220)
const QColor kCoverVol  (200, 212, 232);       // 卷号行 oklch(0.86 0.03 250)

constexpr int kGap = 14;                        // 双页书脊缝宽
constexpr int kTopBar = 56;
constexpr int kBotBar = 56;
constexpr int kDecodeBudgetBytes = 512 * 1024 * 1024;
constexpr int kIdleMs = 2200;
constexpr double kNavFrac = 0.22;               // 翻页热区宽度占比
const char* const kKeyDir = "dualPage/direction";
const char* const kKeyCover = "dualPage/coverAlone";

// 首选设计字体，再以中文族兜底——QFont 单 family 不会为中字自动 fallback。
QFont uiFont(int px, QFont::Weight w = QFont::Normal) {
    QFont f;
    f.setFamilies({QStringLiteral("Space Grotesk"), QStringLiteral("Microsoft YaHei")});
    f.setPixelSize(px);
    f.setWeight(w);
    return f;
}
QFont monoFont(int px) {
    QFont f;
    f.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Consolas"),
                   QStringLiteral("Microsoft YaHei")});
    f.setPixelSize(px);
    return f;
}
}  // namespace

DualPageWindow::DualPageWindow(janus::core::IImageSourceRegistry* sources, const QStringList& paths,
                               int startIndex, janus::base::IConfigStore* config, QWidget* parent,
                               int decodedCacheBytes)
    : QWidget(parent, Qt::Window), m_config(config), m_paths(paths) {
    setObjectName(QStringLiteral("dualPageWindow"));
    perf::setContext(this, perf::newContext());
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    resize(1100, 760);
    setStyleSheet(QStringLiteral("#dualPageWindow{background:%1;}").arg(QString::fromUtf8(kBg)));

    // 书名占位：取首图所在目录名（漫画一卷一目录）。
    if (!paths.isEmpty())
        m_title = QFileInfo(paths.first()).dir().dirName();

    ImageLoadCoordinator::Options options;
    options.resolution = ImageLoadCoordinator::Resolution::FullResolution;
    options.cacheBytes = qBound(0, decodedCacheBytes, kDecodeBudgetBytes);
    options.cacheEntries = 0;
    options.readMetadata = false; // 双页没有 EXIF 展示，保留原来的纯图像读取路径。
    options.maxWanted = 6;
    // The quiet period is intentionally retained at 25 ms by default.  A
    // test-only override lets the performance harness measure whether the
    // delay is the source of a turn tail without changing normal behavior.
    if (qEnvironmentVariableIsSet("JANUS_DUAL_PREFETCH_DELAY_MS"))
        options.prefetchDelayMs = qBound(0, qEnvironmentVariableIntValue("JANUS_DUAL_PREFETCH_DELAY_MS"), 1000);
    else
        options.prefetchDelayMs = 25;
    // The first spread is followed by an immediate user turn in the common
    // case.  Admit its next spread as soon as the current pages finish; later
    // requests retain the 25 ms quiet period so closing after a turn does not
    // leave another speculative codec in flight.  The environment override
    // keeps an exact A/B against the previous all-25-ms policy.
    options.initialPrefetchDelayMs = qEnvironmentVariableIsSet("JANUS_DUAL_INITIAL_PREFETCH_DELAY_MS")
        ? qBound(0, qEnvironmentVariableIntValue("JANUS_DUAL_INITIAL_PREFETCH_DELAY_MS"), 1000) : 0;
    options.foregroundPrimary = qgetenv("JANUS_EXPERIMENTAL_FOREGROUND_LANE") == "1";
    options.tracePrefix = "ui.dual_page";
    m_loader = new ImageLoadCoordinator(sources, options, this);
    connect(m_loader, &ImageLoadCoordinator::imageReady, this,
        [this](const QString& path, const QImage& image, const QString&) {
            if (m_closeWhenIdle) return;
            if (path == m_leftPath) m_leftImg = image;
            if (path == m_rightPath) m_rightImg = image;
            reportHeldImages();
            update();
        });
    connect(m_loader, &ImageLoadCoordinator::inventoryChanged, this, [this] {
        if (!perf::observing()) return;
        for (const auto* property : {"perfCacheBytes", "perfCacheCount", "perfInFlight", "perfQueued",
                                    "perfPendingBytes", "perfProcessingBytes"})
            setProperty(property, m_loader->property(property));
    });
    connect(m_loader, &ImageLoadCoordinator::drained, this, [this] {
        if (m_closeWhenIdle) QTimer::singleShot(0, this, &QWidget::close);
    });
    m_ctrl = new DualPageController(this);
    m_ctrl->start(paths.size(), startIndex);

    // 恢复持久化偏好（在 start 之后，避免被 start 覆盖）。
    if (m_config) {
        if (m_config->get(QString::fromUtf8(kKeyDir), QStringLiteral("ltr")).toString() == QStringLiteral("rtl"))
            m_ctrl->setDirection(ReadDir::RTL);
        const bool cover = m_config->get(QString::fromUtf8(kKeyCover), true).toBool();
        m_ctrl->setCoverAlone(cover);
    }

    m_idleTimer = new QTimer(this);
    m_idleTimer->setSingleShot(true);
    m_idleTimer->setInterval(kIdleMs);
    connect(m_idleTimer, &QTimer::timeout, this, [this] {
        m_idle = true;
        setCursor(Qt::BlankCursor);          // idle：沉浸态隐藏光标
        update();
    });

    // 翻页过渡：0→1 缓动，paint 时把 spread 从 scale .985/透明 92% 收回常态。
    m_turnAnim = new QVariantAnimation(this);
    m_turnAnim->setStartValue(0.0);
    m_turnAnim->setEndValue(1.0);
    m_turnAnim->setDuration(180);
    m_turnAnim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_turnAnim, &QVariantAnimation::valueChanged, this,
            [this](const QVariant& v) { m_turnT = v.toDouble(); update(); });

    connect(m_ctrl, &DualPageController::changed, this,
            [this] { refreshSpreadImages(); update(); });
    refreshSpreadImages();   // 首帧解码当前跨页(start/config 恢复期的 changed 早于本连接，须显式补一次)
    poke();
}

DualPageWindow::~DualPageWindow() {
    base::PerfScope drain("ui.dual_page.destroy_drain", perf::context(this));
    m_closeWhenIdle = true;
    m_leftImg = {}; m_rightImg = {};
    reportHeldImages();
    // Destroy the coordinator while members still exist. Direct deletion also
    // joins opaque codecs before the registry/module can be destroyed.
    disconnect(m_loader, nullptr, this, nullptr);
    m_loader->shutdown();
    delete m_loader;
}

QImage DualPageWindow::decodePage(int page) {
    base::PerfScope scope("ui.dual_page.decode_page", perf::context(this));
    if (m_closeWhenIdle || page < 0 || page >= m_paths.size()) return {};
    return m_loader->decodeFullFrame(m_paths.at(page));
}

bool DualPageWindow::cachedForTest(int page) const {
    return page >= 0 && page < m_paths.size() && m_loader->containsFullFrame(m_paths.at(page));
}

void DualPageWindow::reportHeldImages() {
    // These holders may share storage with the cache; never sum them as process memory.
    perf::counter(this, "perfCurrentImageBytes", "ui.dual_page.current_unique_bytes",
                  perf::uniqueImageBytes({&m_leftImg, &m_rightImg}));
}

void DualPageWindow::refreshSpreadImages() {
    if (m_closeWhenIdle) return;
    const Spread sp = m_ctrl->currentSpread();
    const int spreadIndex = m_ctrl->spreadIndex();
    const bool coverAlone = m_ctrl->coverAlone();
    // Reading direction changes screen placement, not logical page order.
    // Re-pairing the cover can move the spread index without navigation, so
    // rebase that index while preserving the last actual travel direction.
    if (m_lastSpreadIndex >= 0 && m_lastCoverAlone == coverAlone
        && spreadIndex != m_lastSpreadIndex)
        m_prefetchStep = spreadIndex > m_lastSpreadIndex ? 1 : -1;
    m_lastSpreadIndex = spreadIndex;
    m_lastCoverAlone = coverAlone;
    perf::setContext(this, perf::newContext());
    base::PerfScope refresh("ui.dual_page.request_spread", perf::context(this));
    const auto generation = ++m_generation;
    if (perf::observing()) {
        setProperty("perfGeneration", QVariant::fromValue(generation));
        setProperty("perfPaintedGeneration", QVariant::fromValue(quint64(0)));
    }
    base::perfCounter("ui.dual_page.generation", generation, perf::context(this));
    const auto pathForPage = [this](int page) {
        return page >= 0 && page < m_paths.size() ? m_paths.at(page) : QString();
    };
    const auto leftPath = pathForPage(sp.left), rightPath = pathForPage(sp.right);
    const auto leftVersion = ImageLoadCoordinator::fileVersion(leftPath);
    const auto rightVersion = ImageLoadCoordinator::fileVersion(rightPath);
    const auto currentImage = [this](const QString& path, ImageLoadCoordinator::FileVersion version) {
        if (path.isEmpty()) return QImage();
        // Current images larger than the cache budget remain usable during
        // direction/cover changes and paint; those actions must not reread them.
        if (path == m_leftPath && version == m_leftVersion && !m_leftImg.isNull()) return m_leftImg;
        if (path == m_rightPath && version == m_rightVersion && !m_rightImg.isNull()) return m_rightImg;
        return m_loader->cachedFullFrame(path);
    };
    const auto leftImage = currentImage(leftPath, leftVersion), rightImage = currentImage(rightPath, rightVersion);
    m_leftPath = leftPath; m_rightPath = rightPath;
    m_leftVersion = leftVersion; m_rightVersion = rightVersion;
    m_leftImg = leftImage; m_rightImg = rightImage;
    reportHeldImages();

    QStringList primary, neighbors;
    if (!leftPath.isEmpty() && m_leftImg.isNull()) primary.append(leftPath);
    if (!rightPath.isEmpty() && m_rightImg.isNull()) primary.append(rightPath);
    const auto addNeighbor = [&](int page) {
        const auto path = pathForPage(page);
        if (!path.isEmpty() && path != leftPath && path != rightPath && !neighbors.contains(path))
            neighbors.append(path);
    };
    const auto addSpread = [&](int index) {
        const auto neighbor = m_ctrl->spreadAt(index);
        addNeighbor(neighbor.left);
        addNeighbor(neighbor.right);
    };
    addSpread(spreadIndex + m_prefetchStep);
    // Keep the reverse spread as a small, opt-in experiment.  Directional
    // prefetch is enough for sequential turning and avoids starting a second
    // speculative pair that can still be draining when the reader closes.
    const bool bidirectionalPrefetch = !qEnvironmentVariableIsSet("JANUS_DUAL_DIRECTIONAL_PREFETCH")
        || qEnvironmentVariableIntValue("JANUS_DUAL_DIRECTIONAL_PREFETCH") != 1;
    if (bidirectionalPrefetch) addSpread(spreadIndex - m_prefetchStep);
    // The coordinator retains matching in-flight prefetches, replaces queued
    // work in current-first order, and cancels only pages no longer wanted.
    m_loader->request(primary, neighbors);
}

QRect DualPageWindow::canvasRect() const {
    return QRect(kGap, kTopBar, width() - 2 * kGap, height() - kTopBar - kBotBar);
}

DualPageWindow::SpreadGeometry DualPageWindow::spreadGeometry() const {
    SpreadGeometry g;
    const QRect canvas = canvasRect();
    if (canvas.width() <= 0 || canvas.height() <= 0) return g;
    constexpr double kAspect = 0.69;                // 设计 .page aspect-ratio(宽/高)
    const Spread sp = m_ctrl->currentSpread();
    if (sp.right < 0) {                             // 单页:0.69 居中,超宽反推
        int h = canvas.height();
        int w = qRound(h * kAspect);
        if (w > canvas.width()) { w = canvas.width(); h = qRound(w / kAspect); }
        QRect cell(0, 0, w, h);
        cell.moveCenter(canvas.center());
        g.left = cell;
        return g;
    }
    // 双页:两页 0.69 + 细书脊缝(设计 .gutter 2px,随页高微放大),整体居中。
    int h = canvas.height();
    int gutter = qMax(2, qRound(h * 0.004));
    int pageW = qRound(h * kAspect);
    if (pageW * 2 + gutter > canvas.width()) {      // 宽是约束边:反推页高
        // 复核修正(Codex 中):缝宽随最终页高走——按缩后高重估再分摊一轮,
        // 否则窄高窗沿用高画布口径,缝粗 3 倍;画布过窄放不下时返回空几何
        // (负尺寸 QRect 曾外漏),paint 对空几何安全跳过。
        pageW = (canvas.width() - gutter) / 2;
        h = qRound(pageW / kAspect);
        gutter = qMax(2, qRound(h * 0.004));
        pageW = (canvas.width() - gutter) / 2;
        h = qRound(pageW / kAspect);
        if (pageW < 1 || h < 1) return g;
    }
    const int x0 = canvas.left() + (canvas.width() - (pageW * 2 + gutter)) / 2;
    const int y0 = canvas.top() + (canvas.height() - h) / 2;
    g.left   = QRect(x0, y0, pageW, h);
    g.gutter = QRect(x0 + pageW, y0, gutter, h);
    g.right  = QRect(x0 + pageW + gutter, y0, pageW, h);
    return g;
}

// ── 几何：热区 / 进度条（纯函数，供交互与单测）─────────────────────────
DualPageWindow::NavZone DualPageWindow::navZoneAt(QPoint pos) const {
    const int band = int(width() * kNavFrac);
    if (pos.x() < band) return NavZone::Left;
    if (pos.x() >= width() - band) return NavZone::Right;
    return NavZone::None;
}

QRect DualPageWindow::scrubTrackRect() const {
    const int w = qMin(760, width() - 80);
    const int x = (width() - w) / 2 + 64;        // 让出左侧 pageno
    return QRect(x, height() - 30, qMax(0, w - 64), 5);
}

bool DualPageWindow::isOnScrub(QPoint pos) const {
    return scrubTrackRect().adjusted(-6, -12, 6, 12).contains(pos);   // 放大命中域
}

int DualPageWindow::pageFromScrubX(int x) const {
    const QRect t = scrubTrackRect();
    const int last = qMax(0, m_ctrl->pageCount() - 1);
    // 复核修正(Codex 中):可见端点是 [left, right=left+width-1],须以 width-1 归一——
    // 否则点最右端比例不足 1.0,页数多于轨道像素时 LTR 到不了末页、RTL 到不了第 0 页。
    const int denom = t.width() - 1;
    if (denom <= 0 || last == 0) return 0;
    double r = double(x - t.left()) / denom;
    r = qBound(0.0, r, 1.0);
    if (m_ctrl->direction() == ReadDir::RTL) r = 1.0 - r;
    return int(r * last + 0.5);
}

// ── 绘制 ─────────────────────────────────────────────────────────────
bool DualPageWindow::drawPage(QPainter& p, const QRect& cell, int page, const QImage& img,
                              bool left, bool right) {
    bool drawn = false;
    // 片3:页圆角(设计 3px)——外缘圆、书脊侧直角;单页四角圆。裁剪整页绘制。
    p.save();
    const qreal r = qMax(2.0, cell.height() * 0.005);
    QPainterPath clip;
    clip.setFillRule(Qt::WindingFill);
    clip.addRoundedRect(QRectF(cell), r, r);
    if (left)  clip.addRect(QRectF(cell.right() + 1 - r, cell.top(), r, cell.height()));
    if (right) clip.addRect(QRectF(cell.left(), cell.top(), r, cell.height()));
    p.setClipPath(clip);
    p.fillRect(cell, kPanelBg);
    if (!img.isNull()) {
        // 纸色衬底（图未铺满处露暖白，贴合书页观感）
        p.fillRect(cell, kPaper);
        QSize fit = img.size();
        fit.scale(cell.size(), Qt::KeepAspectRatio);
        QRect target(QPoint(0, 0), fit);
        target.moveCenter(cell.center());
        p.drawImage(target, img);
        drawn = !target.isEmpty();
    } else if (page == 0) {
        // 片4:封面页解码不出时画品牌版式(设计 .page.cover),内页保持素底。
        drawCoverPlaceholder(p, cell);
    }
    // 书脊侧内阴影：模拟装订处书页弯入（朝书脊方向渐暗）
    if (left || right) {
        const int w = qMin(28, cell.width() / 4);
        QRect band = right ? QRect(cell.left(), cell.top(), w, cell.height())
                           : QRect(cell.right() - w + 1, cell.top(), w, cell.height());
        QLinearGradient g(band.topLeft(), band.topRight());
        QColor dark = kSpine; dark.setAlpha(150);
        QColor clear = kSpine; clear.setAlpha(0);
        g.setColorAt(right ? 0.0 : 1.0, dark);
        g.setColorAt(right ? 1.0 : 0.0, clear);
        p.fillRect(band, g);
    }
    // 页角页码（folio）
    if (page >= 0 && !img.isNull()) {
        p.setFont(monoFont(12));
        p.setPen(kFolio);
        const QString folio = QString::number(page + 1);
        QRect fr = cell.adjusted(14, 0, -14, -10);
        const int align = right ? (Qt::AlignRight | Qt::AlignBottom)
                                : (Qt::AlignLeft | Qt::AlignBottom);
        p.drawText(fr, align, folio);
    }
    p.restore();   // 撤销页圆角裁剪
    return drawn;
}

// 封面占位(设计 .page.cover):对角渐变底 + top 14% cyan→magenta 品牌 band +
// 底部文字块(kicker/书名/卷号页数行,自底向上排,elide 防溢出)。
void DualPageWindow::drawCoverPlaceholder(QPainter& p, const QRect& cell) {
    QLinearGradient bg(cell.topLeft(), cell.bottomRight());   // 设计 150° 对角
    bg.setColorAt(0.0, kCoverBlue);
    bg.setColorAt(1.0, kCoverPlum);
    p.fillRect(cell, bg);
    const QRect band(cell.left(), cell.top() + qRound(cell.height() * 0.14),
                     qRound(cell.width() * 0.64), qMax(2, qRound(cell.height() * 0.004)));
    QLinearGradient bandG(band.topLeft(), band.topRight());
    bandG.setColorAt(0.0, kAccent);
    bandG.setColorAt(1.0, kMagenta);
    p.fillRect(band, bandG);

    const int padX = qRound(cell.width() * 0.09);
    const int padY = qRound(cell.height() * 0.11);
    const QRect box(cell.left() + padX, cell.top(), cell.width() - padX * 2,
                    cell.height() - padY);
    const TitleParts tp = splitVolumeSuffix(m_title);
    const QString name = tp.main.isEmpty() ? m_title : tp.main;
    // 复核修正(Codex 低):书名字号除设计 clamp 外再钳可用高,防固定下限压过小页。
    const int titlePx = qMin(qBound(18, qRound(cell.height() * 0.042), 44),
                             qMax(8, box.height()));     // 设计 clamp(26,4.2vh,44)
    QFont tf = uiFont(titlePx, QFont::Bold);
    QFont kf = uiFont(qMax(9, qRound(titlePx * 0.30)), QFont::DemiBold);
    kf.setLetterSpacing(QFont::PercentageSpacing, 126);   // 设计 .26em 疏排
    kf.setCapitalization(QFont::AllUppercase);
    QFont vf = monoFont(qMax(10, qRound(titlePx * 0.36)));
    const QFontMetrics tfm(tf), kfm(kf), vfm(vf);
    const int gap = qMax(4, qRound(titlePx * 0.28));
    // 复核修正(Codex 低):高度预算不足时逐级降档(先丢 kicker,再丢卷号行),
    // 小封面只留书名,不再三行叠印。
    const bool showVol  = box.height() >= tfm.height() + vfm.height() + gap;
    const bool showKick = box.height() >= tfm.height() + vfm.height() + kfm.height() + gap * 2;

    int y = box.bottom();                                 // 自底向上:卷号 → 书名 → kicker
    if (showVol) {
        const QString volLine = tp.vol.isEmpty()
            ? qtTrId("全 %1 页").arg(m_ctrl->pageCount())
            : qtTrId("%1 · 全 %2 页").arg(tp.vol).arg(m_ctrl->pageCount());
        p.setFont(vf);
        p.setPen(kCoverVol);
        p.drawText(QPoint(box.left(), y - vfm.descent()),
                   vfm.elidedText(volLine, Qt::ElideRight, box.width()));
        y -= vfm.height() + gap;
    }
    if (!name.isEmpty()) {
        p.setFont(tf);
        p.setPen(Qt::white);
        p.drawText(QPoint(box.left(), y - tfm.descent()),
                   tfm.elidedText(name, Qt::ElideRight, box.width()));
        y -= tfm.height() + gap;
    }
    if (showKick) {
        p.setFont(kf);
        p.setPen(kCoverKick);
        p.drawText(QPoint(box.left(), y - kfm.descent()),
                   kfm.elidedText(QStringLiteral("JanusPic Reader"), Qt::ElideRight,
                                  box.width()));
    }
}

void DualPageWindow::paintEvent(QPaintEvent*) {
    base::PerfScope scope("ui.dual_page.paint", perf::context(this));
    int drawnLeft = -1, drawnRight = -1;
    const auto painted = qScopeGuard([&] {
        if (!perf::observing()) return;
        setProperty("perfPaintCount", property("perfPaintCount").toULongLong() + 1);
        setProperty("perfPaintedLeftPage", drawnLeft);
        setProperty("perfPaintedRightPage", drawnRight);
        const auto target = m_ctrl->currentSpread();
        if (drawnLeft >= 0 && drawnLeft == target.left && drawnRight == target.right) {
            const auto generation = property("perfGeneration").toULongLong();
            if (property("perfPaintedGeneration").toULongLong() != generation)
                base::perfInstant("ui.dual_page.first_target_paint", perf::context(this));
            setProperty("perfPaintedGeneration", QVariant::fromValue(generation));
        }
    });
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    // 背景：径向渐变（中心略亮 → 边缘极暗），对应稿子 radial-gradient
    QRadialGradient bg(rect().center() - QPoint(0, height() / 10), width() * 0.75);
    bg.setColorAt(0.0, kBgCenter);
    bg.setColorAt(0.76, QColor(QString::fromUtf8(kBg)));
    p.fillRect(rect(), bg);

    const QRect canvas = canvasRect();
    if (canvas.width() <= 0 || canvas.height() <= 0) return;

    const Spread sp = m_ctrl->currentSpread();
    const bool rtl = m_ctrl->direction() == ReadDir::RTL;

    // 翻页过渡：以画布中心为锚，整体轻微缩放 + 淡入
    p.save();
    const double scale = 0.985 + 0.015 * m_turnT;
    const double op = 0.92 + 0.08 * m_turnT;
    p.setOpacity(op);
    p.translate(canvas.center());
    p.scale(scale, scale);
    p.translate(-canvas.center());

    // 片3:页框几何统一走 spreadGeometry(0.69 开本比 + 细书脊缝,整体居中)。
    // 复核修正:极窄画布几何为空 → 跳过页绘制(背景已铺,chrome 照常)。
    const SpreadGeometry geo = spreadGeometry();
    if (geo.left.isEmpty()) {
        p.restore();
    } else if (sp.right < 0) {                           // 单页居中
        p.fillRect(geo.left.adjusted(-4, 8, 4, 18), QColor(0, 0, 0, 70));   // 页投影
        if (drawPage(p, geo.left, sp.left, m_leftImg, false, false)) drawnLeft = sp.left;
        p.restore();
    } else {                                             // 双页 + 书脊缝
        // 页投影（整跨页一块柔和阴影）
        QRect spread(geo.left.united(geo.right));
        p.fillRect(spread.adjusted(-4, 8, 4, 18), QColor(0, 0, 0, 70));
        // RTL：left 页摆右侧
        if (drawPage(p, rtl ? geo.right : geo.left, sp.left, m_leftImg, !rtl, rtl)) drawnLeft = sp.left;
        if (drawPage(p, rtl ? geo.left : geo.right, sp.right, m_rightImg, rtl, !rtl)) drawnRight = sp.right;
        // 书脊缝渐变（深→浅→深）
        QLinearGradient gg(geo.gutter.topLeft(), geo.gutter.topRight());
        gg.setColorAt(0.0, QColor(kSpine.red(), kSpine.green(), kSpine.blue(), 140));
        gg.setColorAt(0.5, QColor(kSpine.red(), kSpine.green(), kSpine.blue(), 30));
        gg.setColorAt(1.0, QColor(kSpine.red(), kSpine.green(), kSpine.blue(), 140));
        p.fillRect(geo.gutter, gg);
        p.restore();
    }

    if (m_idle) return;                                  // idle 时隐藏全部 chrome
    drawChrome(p);
    drawNavHint(p);
}

void DualPageWindow::drawChrome(QPainter& p) {
    const Spread sp = m_ctrl->currentSpread();
    const bool rtl = m_ctrl->direction() == ReadDir::RTL;

    // 顶/底 scrim 渐变遮罩，提升 chrome 可读性
    QLinearGradient topScrim(0, 0, 0, 128);
    topScrim.setColorAt(0.0, QColor(6, 9, 14, 150));
    topScrim.setColorAt(1.0, QColor(6, 9, 14, 0));
    p.fillRect(QRect(0, 0, width(), 128), topScrim);
    QLinearGradient botScrim(0, height() - 110, 0, height());
    botScrim.setColorAt(0.0, QColor(6, 9, 14, 0));
    botScrim.setColorAt(1.0, QColor(6, 9, 14, 140));
    p.fillRect(QRect(0, height() - 110, width(), 110), botScrim);

    // 顶栏：书名（卷号段 cyan,设计 .r-title b）+ 计数器（页码白、单位 muted）
    p.setFont(uiFont(16, QFont::DemiBold));
    if (!m_title.isEmpty()) {
        const TitleParts tp = splitVolumeSuffix(m_title);
        const QRect tr(kGap + 10, 14, width() / 2, 28);
        const QFontMetrics tfm = p.fontMetrics();
        const int base = tr.y() + (tr.height() + tfm.ascent() - tfm.descent()) / 2;
        p.save();
        p.setClipRect(tr);                        // 超长标题不溢出计数器区
        int x = tr.left();
        p.setPen(kTitle);
        p.drawText(QPoint(x, base), tp.main);
        if (!tp.vol.isEmpty()) {
            x += tfm.horizontalAdvance(tp.main);
            const QString sep = QStringLiteral(" · ");
            p.drawText(QPoint(x, base), sep);
            x += tfm.horizontalAdvance(sep);
            p.setPen(kAccent);                    // 卷号段 janus-cyan 强调
            p.drawText(QPoint(x, base), tp.vol);
        }
        p.restore();
    }
    // 计数器：右对齐，"封面/1–2  / N 页"
    QString head;
    if (sp.right < 0)
        head = (sp.left == 0) ? qtTrId("封面") : QString::number(sp.left + 1);
    else
        head = QStringLiteral("%1–%2").arg(sp.left + 1).arg(sp.right + 1);
    const QString unit = qtTrId(" / %1 页").arg(m_ctrl->pageCount());
    p.setFont(monoFont(14));
    const int unitW = p.fontMetrics().horizontalAdvance(unit);
    const int headW = p.fontMetrics().horizontalAdvance(head);
    const int rightX = width() - kGap - 10;
    QRect unitR(rightX - unitW, 14, unitW, 28);
    QRect headR(rightX - unitW - headW, 14, headW, 28);
    p.setPen(kCounterMuted);
    p.drawText(unitR, Qt::AlignVCenter | Qt::AlignLeft, unit);
    p.setPen(kCounter);
    p.drawText(headR, Qt::AlignVCenter | Qt::AlignLeft, head);

    // 键位提示（底部居中一行）
    p.setFont(uiFont(11));
    p.setPen(kHint);
    p.drawText(QRect(0, height() - 64, width(), 16), Qt::AlignHCenter | Qt::AlignVCenter,
               qtTrId("空格 / 方向键 翻页    ·    C 切封面偏移    ·    D 切方向    ·    Esc 退出"));

    // 底栏：pageno（mono）+ 进度条（方向感知）
    const QRect track = scrubTrackRect();
    p.setFont(monoFont(12));
    p.setPen(kHintHi);
    const int last = (sp.right >= 0 ? sp.right : sp.left) + 1;
    p.drawText(QRect(track.left() - 64, track.center().y() - 10, 60, 20),
               Qt::AlignRight | Qt::AlignVCenter,
               QStringLiteral("%1/%2").arg(last).arg(m_ctrl->pageCount()));
    // 轨道 + 填充
    QPainterPath trackPath;
    const bool hot = isOnScrub(m_mousePos);
    QRect t = hot ? track.adjusted(0, -1, 0, 1) : track;     // hover 加高
    trackPath.addRoundedRect(t, t.height() / 2.0, t.height() / 2.0);
    p.fillPath(trackPath, QColor(255, 255, 255, 38));
    const int fillW = int(t.width() * m_ctrl->progress());
    QRect fill = rtl ? QRect(t.right() - fillW + 1, t.top(), fillW, t.height())
                     : QRect(t.left(), t.top(), fillW, t.height());
    QPainterPath fillPath;
    fillPath.addRoundedRect(fill, t.height() / 2.0, t.height() / 2.0);
    p.fillPath(fillPath, kAccent);
}

void DualPageWindow::drawNavHint(QPainter& p) {
    const NavZone z = navZoneAt(m_mousePos);
    if (z == NavZone::None) return;
    const bool left = (z == NavZone::Left);
    const int band = int(width() * kNavFrac);
    // 热区柔光
    QRect zoneR = left ? QRect(0, kTopBar, band, height() - kTopBar - kBotBar)
                       : QRect(width() - band, kTopBar, band, height() - kTopBar - kBotBar);
    QLinearGradient glow(zoneR.topLeft(), zoneR.topRight());
    QColor c = kAccent; c.setAlpha(36);
    glow.setColorAt(left ? 0.0 : 1.0, c);
    glow.setColorAt(left ? 1.0 : 0.0, QColor(c.red(), c.green(), c.blue(), 0));
    p.fillRect(zoneR, glow);

    // 圆形 chevron 按钮
    const int r = 23;
    QPoint c0 = left ? QPoint(28 + r, height() / 2) : QPoint(width() - 28 - r, height() / 2);
    p.setBrush(kChevBg);
    p.setPen(Qt::NoPen);
    p.drawEllipse(c0, r, r);
    // 箭头方向：左热区=上一跨页(←)，右热区=下一跨页(→)；RTL 整体镜像
    const bool rtl = m_ctrl->direction() == ReadDir::RTL;
    const bool pointLeft = rtl ? !left : left;
    p.setPen(QPen(Qt::white, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    const int a = 6;
    if (pointLeft) {
        p.drawLine(c0 + QPoint(a / 2, -a), c0 + QPoint(-a / 2, 0));
        p.drawLine(c0 + QPoint(-a / 2, 0), c0 + QPoint(a / 2, a));
    } else {
        p.drawLine(c0 + QPoint(-a / 2, -a), c0 + QPoint(a / 2, 0));
        p.drawLine(c0 + QPoint(a / 2, 0), c0 + QPoint(-a / 2, a));
    }
}

// ── 交互 ─────────────────────────────────────────────────────────────
void DualPageWindow::startTurnAnim() {
    if (!m_turnAnim) return;
    m_turnT = 0.0;
    m_turnAnim->stop();
    m_turnAnim->start();
}

void DualPageWindow::turnByReadingKey(bool forward) {
    const int before = m_ctrl->spreadIndex();
    if (forward) m_ctrl->nextSpread(); else m_ctrl->prevSpread();
    if (m_ctrl->spreadIndex() != before) startTurnAnim();
}

void DualPageWindow::keyPressEvent(QKeyEvent* e) {
    const bool rtl = m_ctrl->direction() == ReadDir::RTL;
    // 复核修正(Codex 高):键盘导航同样唤醒并重置 idle——否则纯键盘翻页时 chrome/光标
    // 进入沉浸态后一直隐藏(仅鼠标移动能唤醒),看不到页码/进度。Esc 直接关不需唤醒。
    switch (e->key()) {
        case Qt::Key_Space:
        case Qt::Key_PageDown: poke(); turnByReadingKey(true);  e->accept(); return;
        case Qt::Key_PageUp:   poke(); turnByReadingKey(false); e->accept(); return;
        case Qt::Key_Right:    poke(); turnByReadingKey(!rtl);  e->accept(); return;  // RTL：右键=上一页
        case Qt::Key_Left:     poke(); turnByReadingKey(rtl);   e->accept(); return;
        case Qt::Key_Home:     poke(); m_ctrl->goHome();        e->accept(); return;
        case Qt::Key_End:      poke(); m_ctrl->goEnd();         e->accept(); return;
        case Qt::Key_C:        poke(); m_ctrl->setCoverAlone(!m_ctrl->coverAlone()); e->accept(); return;
        case Qt::Key_D:        poke(); m_ctrl->setDirection(rtl ? ReadDir::LTR : ReadDir::RTL); e->accept(); return;
        case Qt::Key_Escape:   close();                  e->accept(); return;
        default: break;
    }
    QWidget::keyPressEvent(e);
}

void DualPageWindow::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) { QWidget::mousePressEvent(e); return; }
    if (m_idle) { poke(); return; }                      // idle 先唤醒，不误翻

    if (isOnScrub(e->pos())) {                            // 进度条：跳页
        m_scrubbing = true;
        m_ctrl->goToPage(pageFromScrubX(e->pos().x()));
        return;
    }
    // 翻页：左右半屏（方向感知）。视觉右半 = 阅读“下一页”(LTR)/“上一页”(RTL)
    const bool rtl = m_ctrl->direction() == ReadDir::RTL;
    const bool rightHalf = e->pos().x() >= width() / 2;
    turnByReadingKey(rtl ? !rightHalf : rightHalf);
    QWidget::mousePressEvent(e);
}

void DualPageWindow::mouseReleaseEvent(QMouseEvent* e) {
    m_scrubbing = false;
    QWidget::mouseReleaseEvent(e);
}

void DualPageWindow::mouseMoveEvent(QMouseEvent* e) {
    m_mousePos = e->pos();
    if (m_scrubbing) m_ctrl->goToPage(pageFromScrubX(e->pos().x()));
    poke();
    update();                                            // 刷新 hover 热区/进度条
    QWidget::mouseMoveEvent(e);
}

void DualPageWindow::closeEvent(QCloseEvent* e) {
    if (!m_closeWhenIdle) {
        base::perfInstant("ui.dual_page.close_requested", perf::context(this));
        m_closeWhenIdle = true;
        persist();
        m_idleTimer->stop(); m_turnAnim->stop();
        m_leftImg = {}; m_rightImg = {};
        reportHeldImages();
        m_loader->shutdown();
    }
    if (m_loader->busy()) {
        hide();
        e->ignore();
        return;
    }
    QWidget::closeEvent(e);
}

void DualPageWindow::poke() {
    if (m_idle) { m_idle = false; update(); }
    unsetCursor();                                       // 退出 idle：恢复光标
    if (m_idleTimer) m_idleTimer->start();
}

void DualPageWindow::persist() {
    if (!m_config) return;
    m_config->set(QString::fromUtf8(kKeyDir),
                  m_ctrl->direction() == ReadDir::RTL ? QStringLiteral("rtl") : QStringLiteral("ltr"));
    m_config->set(QString::fromUtf8(kKeyCover), m_ctrl->coverAlone());
    m_config->sync();
}

}  // namespace janus::ui
