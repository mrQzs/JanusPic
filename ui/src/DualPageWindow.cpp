#include <QCoreApplication>
#include "DualPageWindow.h"
#include "DualPageController.h"
#include "ImageLoadCoordinator.h"
#include "UiPerf.h"
#include "janus/base/ConfigStore.h"
#include "janus/core/ThemeTokens.h"
#include <QCloseEvent>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadialGradient>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTimer>
#include <QVBoxLayout>
#include <QSignalBlocker>
#include <QSlider>
#include <QVariantAnimation>
#include <QWheelEvent>

#include <algorithm>
#include <limits>

namespace janus::ui {

namespace {
using janus::plugin::ThemeMode;

// ── 配色(B8-01..03 设计稿):舞台随主题,书页 / 拖动条等阅读器自有色固定 ──
const QColor kInk(0xF2, 0xF2, 0xF4);           // 浮层上的主字
const QColor kInkMuted(0xA9, 0xAC, 0xB5);      // 次字(总页数 / 首末页)
const QColor kInkFaint(0x8B, 0x8E, 0x98);      // 键位行 / 标题分隔点
const QColor kPill(18, 20, 23, 209);           // 浮层胶囊底 rgba(18,20,23,.82)
const QColor kMat(0xE9, 0xE5, 0xDC);           // 跨页衬纸
const QColor kPaper(0xF4, 0xF2, 0xEE);         // 书页纸色
const QColor kLoadingBg(0xE9, 0xE7, 0xE3);     // 页面解码中
const QColor kFolio(0x62, 0x68, 0x76);         // 页脚页码
const QColor kTextOnPaper(0x12, 0x17, 0x22);
const QColor kText2OnPaper(0x4B, 0x51, 0x61);
const QColor kDanger(0xC0, 0x39, 0x1B);
const QColor kGold(0xB0, 0x88, 0x48);          // 封面 kicker 两侧细线

constexpr int kGap = 14;                        // 画布左右留白
constexpr int kTopBar = 56;
constexpr int kBotBar = 56;
constexpr int kMatPad = 8;                      // 衬纸比页面多出的一圈
constexpr int kDecodeBudgetBytes = 512 * 1024 * 1024;
constexpr int kIdleMs = 2200;
constexpr int kLoadingDelayMs = 180;            // 解码快于此不显示加载态,免翻页闪一下
constexpr int kWakeTipMs = 1600;
constexpr double kNavFrac = 0.22;               // 翻页热区宽度占比
constexpr int kLastReadCap = 64;                // 「上次读到」最多记多少本
const char* const kKeyDir = "dualPage/direction";
const char* const kKeyCover = "dualPage/coverAlone";
const char* const kKeySingle = "dualPage/singlePage";
const char* const kKeyHint = "dualPage/immersiveHintShown";
const char* const kKeyLastRead = "dualPage/lastRead";
const char* const kKeyContinuous = "dualPage/continuous";
const char* const kKeyGap = "dualPage/continuousGap";
constexpr int kFailedStrip = 56;                // 连续模式里无法显示的页只占一条
constexpr qreal kDefaultAspect = 1.42;          // 还没有任何页解出来时按常见漫画开本估页高

// 首选设计字体，再以中文族兜底——QFont 单 family 不会为中字自动 fallback。
QFont uiFont(int px, QFont::Weight w = QFont::Normal) {
    QFont f;
    f.setFamilies({QStringLiteral("Space Grotesk"), QStringLiteral("Microsoft YaHei")});
    f.setPixelSize(qMax(1, px));
    f.setWeight(w);
    return f;
}
QFont monoFont(int px, QFont::Weight w = QFont::Normal) {
    QFont f;
    f.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Consolas"),
                   QStringLiteral("Microsoft YaHei")});
    f.setPixelSize(qMax(1, px));
    f.setWeight(w);
    return f;
}

QString rgba(const QColor& c) {
    return QStringLiteral("rgba(%1,%2,%3,%4)").arg(c.red()).arg(c.green()).arg(c.blue())
        .arg(c.alphaF(), 0, 'f', 2);
}

// 24 网格的 SVG 路径(仅 M/H/h/V/v/L/l/z 子集),按 side 缩放后描线。
QPainterPath gridPath(const QList<QPointF>& points, const QList<bool>& moveTo, qreal side) {
    QPainterPath path;
    const qreal k = side / 24.0;
    for (int i = 0; i < points.size(); ++i) {
        const QPointF pt = points[i] * k;
        if (moveTo[i]) path.moveTo(pt); else path.lineTo(pt);
    }
    return path;
}

QPainterPath chevronPath(bool pointRight, qreal side) {
    return pointRight ? gridPath({{9, 5}, {16, 12}, {9, 19}}, {true, false, false}, side)
                      : gridPath({{15, 5}, {8, 12}, {15, 19}}, {true, false, false}, side);
}

QPainterPath arrowPath(bool pointLeft, qreal side) {
    return pointLeft
        ? gridPath({{20, 12}, {4, 12}, {10, 6}, {4, 12}, {10, 18}}, {true, false, true, false, false}, side)
        : gridPath({{4, 12}, {20, 12}, {14, 6}, {20, 12}, {14, 18}}, {true, false, true, false, false}, side);
}

QPixmap strokeIcon(const QPainterPath& path, int side, const QColor& color, qreal width, qreal dpr) {
    QPixmap pm(QSize(side, side) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(path);
    return pm;
}

QString bytesText(qint64 bytes) {
    if (bytes <= 0) return {};
    if (bytes < 1024 * 1024) return QStringLiteral("%1 KB").arg(std::max<qint64>(1, bytes / 1024));
    return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
}

QString lastReadKeyFor(const QString& archivePath) {
    const QString norm = QDir::fromNativeSeparators(QFileInfo(archivePath).absoluteFilePath()).toCaseFolded();
    return QString::fromLatin1(
        QCryptographicHash::hash(norm.toUtf8(), QCryptographicHash::Sha1).toHex().left(16));
}

QJsonObject readLastReadMap(janus::base::IConfigStore* config) {
    if (!config) return {};
    const QByteArray raw = config->get(QString::fromUtf8(kKeyLastRead), QString()).toString().toUtf8();
    return raw.isEmpty() ? QJsonObject() : QJsonDocument::fromJson(raw).object();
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
    m_logoSource = QPixmap(QStringLiteral(":/janus/brand/logo-metal.png"));

    // 书名占位：取首图所在目录名（漫画一卷一目录）；压缩包由 setBookSource 改用包名。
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
    // The first-request override is kept opt-in until an exclusive-machine
    // run proves a stable end-to-end gain without moving codec work into
    // immediate-close drain. The environment override keeps an exact A/B.
    options.initialPrefetchDelayMs = qEnvironmentVariableIsSet("JANUS_DUAL_INITIAL_PREFETCH_DELAY_MS")
        ? qBound(0, qEnvironmentVariableIntValue("JANUS_DUAL_INITIAL_PREFETCH_DELAY_MS"), 1000) : -1;
    options.foregroundPrimary = qgetenv("JANUS_EXPERIMENTAL_FOREGROUND_LANE") == "1";
    options.tracePrefix = "ui.dual_page";
    m_loader = new ImageLoadCoordinator(sources, options, this);
    connect(m_loader, &ImageLoadCoordinator::imageReady, this,
        [this](const QString& path, const QImage& image, const QString&) {
            if (m_closeWhenIdle) return;
            if (path == m_leftPath) m_leftImg = image;
            if (path == m_rightPath) m_rightImg = image;
            const int page = m_pageOfPath.value(path, -1);
            if (page >= 0 && image.width() > 0) {
                m_aspect[page] = qreal(image.height()) / image.width();
                if (m_continuous) {
                    m_contImages.insert(page, image);
                    m_contScaled.remove(page);
                    m_contLayoutTimer->start();
                }
            }
            m_failed.remove(path);
            reportHeldImages();
            updateLoadingTicker();
            update();
        });
    connect(m_loader, &ImageLoadCoordinator::imageFailed, this, [this](const QString& path) {
        if (m_closeWhenIdle) return;
        m_failed.insert(path);
        if (m_continuous) m_contLayoutTimer->start();
        updateLoadingTicker();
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
    m_aspect.fill(0.0, paths.size());
    for (int i = 0; i < paths.size(); ++i) m_pageOfPath.insert(paths.at(i), i);
    m_contLayoutTimer = new QTimer(this);
    m_contLayoutTimer->setSingleShot(true);
    m_contLayoutTimer->setInterval(0);
    connect(m_contLayoutTimer, &QTimer::timeout, this, [this] { if (m_continuous) layoutContinuous(); });

    // 恢复持久化偏好（在 start 之后，避免被 start 覆盖）。
    if (m_config) {
        if (m_config->get(QString::fromUtf8(kKeyDir), QStringLiteral("ltr")).toString() == QStringLiteral("rtl"))
            m_ctrl->setDirection(ReadDir::RTL);
        const bool cover = m_config->get(QString::fromUtf8(kKeyCover), true).toBool();
        m_ctrl->setCoverAlone(cover);
        m_ctrl->setSinglePage(m_config->get(QString::fromUtf8(kKeySingle), false).toBool());
        m_gap = qBound(8, m_config->get(QString::fromUtf8(kKeyGap), 8).toInt(), 24);
    }

    m_idleTimer = new QTimer(this);
    m_idleTimer->setSingleShot(true);
    m_idleTimer->setInterval(kIdleMs);
    connect(m_idleTimer, &QTimer::timeout, this, [this] {
        // 指针停在顶栏上 / 正在拖进度条:不收起(收起会把正要点的按钮抽走)。
        if (m_scrubbing || (m_topBar && m_topBar->isVisible() && m_topBar->underMouse())) {
            m_idleTimer->start();
            return;
        }
        m_idle = true;
        setCursor(Qt::BlankCursor);          // idle：沉浸态隐藏光标
        syncChrome();
        update();
    });
    m_loadingTicker = new QTimer(this);
    m_loadingTicker->setInterval(33);
    connect(m_loadingTicker, &QTimer::timeout, this, [this] {
        if (m_pendingClock.isValid() && m_pendingClock.elapsed() >= kLoadingDelayMs) update();
    });
    m_wakeTipTimer = new QTimer(this);
    m_wakeTipTimer->setSingleShot(true);
    m_wakeTipTimer->setInterval(kWakeTipMs);
    connect(m_wakeTipTimer, &QTimer::timeout, this, qOverload<>(&QWidget::update));

    // 翻页过渡：0→1 缓动，paint 时把 spread 从 scale .985/透明 92% 收回常态。
    m_turnAnim = new QVariantAnimation(this);
    m_turnAnim->setStartValue(0.0);
    m_turnAnim->setEndValue(1.0);
    m_turnAnim->setDuration(180);
    m_turnAnim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_turnAnim, &QVariantAnimation::valueChanged, this,
            [this](const QVariant& v) { m_turnT = v.toDouble(); update(); });

    buildChrome();
    applyTheme();
    connect(m_ctrl, &DualPageController::changed, this,
            [this] { refreshSpreadImages(); syncChrome(); update(); });
    refreshSpreadImages();   // 首帧解码当前跨页(start/config 恢复期的 changed 早于本连接，须显式补一次)
    if (m_config && m_config->get(QString::fromUtf8(kKeyContinuous), false).toBool()) setContinuousMode(true);
    syncChrome();
    poke();
    showImmersiveHint();
}

DualPageWindow::~DualPageWindow() {
    base::PerfScope drain("ui.dual_page.destroy_drain", perf::context(this));
    m_closeWhenIdle = true;
    m_leftImg = {}; m_rightImg = {};
    m_leftScaled = {}; m_rightScaled = {};
    reportHeldImages();
    // Destroy the coordinator while members still exist. Direct deletion also
    // joins opaque codecs before the registry/module can be destroyed.
    disconnect(m_loader, nullptr, this, nullptr);
    m_loader->shutdown();
    delete m_loader;
}

// ── 顶栏(真控件)──────────────────────────────────────────────────────
void DualPageWindow::buildChrome() {
    m_topBar = new QWidget(this);
    m_topBar->setObjectName(QStringLiteral("readerTopBar"));
    m_topBar->setAccessibleName(qtTrId("阅读控制"));
    m_topBar->setMouseTracking(true);
    m_topBar->installEventFilter(this);
    m_topBar->setGeometry(0, 0, width(), kTopBar);
    // 点在标题 / 页码 / 按钮间隙上不能漏到窗口去翻页。
    m_topBar->setAttribute(Qt::WA_NoMousePropagation);
    auto* row = new QHBoxLayout(m_topBar);
    row->setContentsMargins(18, 0, 18, 0);
    row->setSpacing(10);

    const auto passThrough = [](QWidget* w) {
        w->setAttribute(Qt::WA_TransparentForMouseEvents);
        return w;
    };
    // 按钮里放几段标签(图标 / 字 / 键位),标签不接鼠标,点哪儿都是按钮。
    const auto chip = [this](const QString& name, const QString& accessible, bool flat) {
        auto* b = new QPushButton(m_topBar);
        b->setObjectName(name);
        b->setAccessibleName(accessible);
        b->setProperty(flat ? "readerFlat" : "readerChip", true);
        b->setFocusPolicy(Qt::NoFocus);   // 空格 / 方向键留给翻页
        b->setCursor(Qt::PointingHandCursor);
        b->installEventFilter(this);
        auto* lay = new QHBoxLayout(b);
        lay->setContentsMargins(10, 0, 10, 0);
        lay->setSpacing(6);
        return b;
    };
    const auto keyHint = [&](QWidget* parent, const QString& key, bool boxed) {
        auto* l = new QLabel(key, parent);
        l->setProperty(boxed ? "readerKbd" : "readerKey", true);
        passThrough(l);
        return l;
    };

    m_logo = new QLabel(m_topBar);
    m_logo->setObjectName(QStringLiteral("readerLogo"));
    m_logo->setFixedSize(22, 22);
    passThrough(m_logo);
    m_logo->setVisible(!m_logoSource.isNull());
    row->addWidget(m_logo);

    m_titleLabel = new QLabel(m_topBar);
    m_titleLabel->setObjectName(QStringLiteral("readerTitle"));
    m_titleLabel->setTextFormat(Qt::RichText);
    m_titleLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    passThrough(m_titleLabel);
    row->addWidget(m_titleLabel, 1);

    auto* seg = new QFrame(m_topBar);
    seg->setObjectName(QStringLiteral("readerLayoutSeg"));
    seg->setAccessibleName(qtTrId("阅读方式"));
    auto* segRow = new QHBoxLayout(seg);
    segRow->setContentsMargins(3, 3, 3, 3);
    segRow->setSpacing(2);
    const auto segButton = [&](const QString& name, const QString& text) {
        auto* b = new QPushButton(text, seg);
        b->setObjectName(name);
        b->setProperty("readerSeg", true);
        b->setCheckable(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setCursor(Qt::PointingHandCursor);
        b->installEventFilter(this);
        segRow->addWidget(b);
        return b;
    };
    m_singleBtn = segButton(QStringLiteral("readerSingle"), qtTrId("单页"));
    m_doubleBtn = segButton(QStringLiteral("readerDouble"), qtTrId("双页"));
    m_contBtn = segButton(QStringLiteral("readerContinuous"), qtTrId("连续"));
    connect(m_singleBtn, &QPushButton::clicked, this, [this] {
        setContinuousMode(false);
        m_ctrl->setSinglePage(true);
        syncChrome();
    });
    connect(m_doubleBtn, &QPushButton::clicked, this, [this] {
        setContinuousMode(false);
        m_ctrl->setSinglePage(false);
        syncChrome();
    });
    connect(m_contBtn, &QPushButton::clicked, this, [this] { setContinuousMode(true); });
    row->addWidget(seg);

    // B8-T1 连续模式的页间隙(8–24 px)。
    m_gapBox = new QWidget(m_topBar);
    m_gapBox->setObjectName(QStringLiteral("readerGapBox"));
    auto* gapRow = new QHBoxLayout(m_gapBox);
    gapRow->setContentsMargins(0, 0, 0, 0);
    gapRow->setSpacing(8);
    auto* gapLabel = new QLabel(qtTrId("页间隙"), m_gapBox);
    gapLabel->setProperty("readerHintText", true);
    auto* gapSlider = new QSlider(Qt::Horizontal, m_gapBox);
    gapSlider->setObjectName(QStringLiteral("readerGap"));
    gapSlider->setAccessibleName(qtTrId("页间隙"));
    gapSlider->setRange(8, 24);
    gapSlider->setValue(m_gap);
    gapSlider->setFixedWidth(84);
    gapSlider->setFocusPolicy(Qt::NoFocus);   // 方向键留给滚动
    gapSlider->installEventFilter(this);
    m_gapValue = new QLabel(QStringLiteral("%1 px").arg(m_gap), m_gapBox);
    m_gapValue->setProperty("readerKey", true);
    connect(gapSlider, &QSlider::valueChanged, this, [this](int px) { setPageGap(px); });
    gapRow->addWidget(gapLabel);
    gapRow->addWidget(gapSlider);
    gapRow->addWidget(m_gapValue);
    m_gapBox->hide();
    row->addWidget(m_gapBox);

    m_dirBtn = chip(QStringLiteral("readerDirection"), qtTrId("切换阅读方向"), false);
    m_dirBtn->setToolTip(qtTrId("切换阅读方向 (D)"));
    m_dirIcon = new QLabel(m_dirBtn);
    m_dirIcon->setFixedSize(14, 14);
    passThrough(m_dirIcon);
    m_dirText = new QLabel(m_dirBtn);
    passThrough(m_dirText);
    m_dirBtn->layout()->addWidget(m_dirIcon);
    m_dirBtn->layout()->addWidget(m_dirText);
    m_dirBtn->layout()->addWidget(keyHint(m_dirBtn, QStringLiteral("D"), false));
    connect(m_dirBtn, &QPushButton::clicked, this, [this] {
        m_ctrl->setDirection(m_ctrl->direction() == ReadDir::RTL ? ReadDir::LTR : ReadDir::RTL);
    });
    row->addWidget(m_dirBtn);

    m_coverBtn = chip(QStringLiteral("readerCover"), qtTrId("封面单页"), false);
    m_coverBtn->setCheckable(true);   // 读屏报「已选中 / 未选中」;显示由下面的小方框负责
    m_coverBtn->setToolTip(qtTrId("封面单页 (C)"));
    m_coverBox = new QLabel(m_coverBtn);
    m_coverBox->setFixedSize(14, 14);
    passThrough(m_coverBox);
    auto* coverText = new QLabel(qtTrId("封面单页"), m_coverBtn);
    passThrough(coverText);
    m_coverBtn->layout()->addWidget(m_coverBox);
    m_coverBtn->layout()->addWidget(coverText);
    m_coverBtn->layout()->addWidget(keyHint(m_coverBtn, QStringLiteral("C"), false));
    connect(m_coverBtn, &QPushButton::clicked, this, [this] { m_ctrl->setCoverAlone(!m_ctrl->coverAlone()); });
    row->addWidget(m_coverBtn);

    auto* divider = new QFrame(m_topBar);
    divider->setObjectName(QStringLiteral("readerDivider"));
    divider->setFixedSize(1, 20);
    passThrough(divider);
    row->addWidget(divider);

    m_exitBtn = chip(QStringLiteral("readerExit"), qtTrId("返回看图"), true);
    auto* exitText = new QLabel(qtTrId("返回看图"), m_exitBtn);
    passThrough(exitText);
    m_exitBtn->layout()->setSpacing(8);
    m_exitBtn->layout()->addWidget(exitText);
    m_exitBtn->layout()->addWidget(keyHint(m_exitBtn, QStringLiteral("Esc"), true));
    connect(m_exitBtn, &QPushButton::clicked, this, &QWidget::close);
    row->addWidget(m_exitBtn);

    m_counter = new QLabel(m_topBar);
    m_counter->setObjectName(QStringLiteral("readerCounter"));
    m_counter->setTextFormat(Qt::RichText);
    passThrough(m_counter);
    row->addSpacing(8);
    row->addWidget(m_counter);

    for (QPushButton* b : {m_dirBtn, m_coverBtn, m_exitBtn}) {
        b->setFixedHeight(30);
        b->setMinimumWidth(b->layout()->sizeHint().width());
    }

    // B8-02 沉浸态首次提示(真控件:「知道了」可点、可读屏)。
    m_hintCard = new QFrame(this);
    m_hintCard->setObjectName(QStringLiteral("readerImmersiveHint"));
    m_hintCard->setFixedWidth(460);
    m_hintCard->installEventFilter(this);
    auto* col = new QVBoxLayout(m_hintCard);
    col->setContentsMargins(20, 18, 20, 18);
    col->setSpacing(10);
    auto* hintTitle = new QLabel(qtTrId("沉浸阅读"), m_hintCard);
    hintTitle->setObjectName(QStringLiteral("readerHintTitle"));
    col->addWidget(hintTitle);
    const QList<QPair<QString, QString>> tips = {
        {qtTrId("%1 秒").arg(kIdleMs / 1000.0, 0, 'f', 1), qtTrId("不操作时，控件和光标会自动隐藏")},
        {qtTrId("移动 / 按键"), qtTrId("任何输入都会唤回控件")},
        {qtTrId("第一次点击"), qtTrId("只唤回控件，不会翻页")}};
    for (const auto& tip : tips) {
        auto* line = new QHBoxLayout;
        line->setSpacing(10);
        auto* key = new QLabel(tip.first, m_hintCard);
        key->setProperty("readerKbd", true);
        key->setAlignment(Qt::AlignCenter);
        key->setMinimumWidth(58);
        auto* text = new QLabel(tip.second, m_hintCard);
        text->setProperty("readerHintText", true);
        line->addWidget(key);
        line->addWidget(text, 1);
        col->addLayout(line);
    }
    auto* okRow = new QHBoxLayout;
    okRow->addStretch(1);
    auto* ok = new QPushButton(qtTrId("知道了"), m_hintCard);
    ok->setObjectName(QStringLiteral("readerHintOk"));
    ok->setFocusPolicy(Qt::NoFocus);
    ok->setCursor(Qt::PointingHandCursor);
    connect(ok, &QPushButton::clicked, this, &DualPageWindow::dismissImmersiveHint);
    okRow->addWidget(ok);
    col->addSpacing(4);
    col->addLayout(okRow);
    m_hintCard->hide();
}

void DualPageWindow::setThemeMode(janus::plugin::ThemeMode mode) {
    if (mode == m_mode && m_accent.isValid()) return;
    m_mode = mode;
    applyTheme();
    update();
}

void DualPageWindow::applyTheme() {
    using janus::core::ChromeToken;
    m_accent = janus::core::chromeColor(ChromeToken::OverlayAccent, m_mode);
    m_accentInk = janus::core::chromeColor(ChromeToken::OverlayAccentInk, m_mode);
    m_coverInk = janus::core::chromeColor(ChromeToken::AccentInk, m_mode);
    const bool dark = m_mode == ThemeMode::Dark;
    const QString ink = kInk.name(), muted = kInkMuted.name();
    const QString acc = m_accent.name(), accInk = m_accentInk.name();
    QString qss = QStringLiteral(
        "#dualPageWindow{background:%1;}"
        "QWidget#readerTopBar{background:transparent;}"
        "#readerTopBar QLabel{background:transparent;color:%2;font-size:12px;}"
        "QLabel#readerTitle{font-size:14px;font-weight:600;}"
        "QLabel#readerCounter{font-family:'JetBrains Mono','Consolas';font-size:13px;}"
        "QFrame#readerLayoutSeg{background:rgba(242,242,244,0.10);border:none;border-radius:8px;}"
        "QFrame#readerDivider{background:rgba(242,242,244,0.22);border:none;}"
        "QPushButton[readerSeg=\"true\"]{background:transparent;color:%3;border:none;border-radius:6px;"
        "padding:0 12px;min-height:26px;font-size:12px;}"
        "QPushButton[readerSeg=\"true\"]:hover:!checked{color:%2;}"
        "QPushButton[readerSeg=\"true\"]:checked{background:%4;color:%5;font-weight:600;}"
        "QPushButton[readerChip=\"true\"]{background:rgba(242,242,244,0.10);border:none;border-radius:6px;}"
        "QPushButton[readerChip=\"true\"]:hover{background:rgba(242,242,244,0.18);}"
        "QPushButton[readerChip=\"true\"]:disabled{background:rgba(242,242,244,0.05);}"
        "QPushButton[readerFlat=\"true\"]{background:transparent;border:none;border-radius:6px;}"
        "QPushButton[readerFlat=\"true\"]:hover{background:rgba(242,242,244,0.10);}"
        "QLabel[readerKey=\"true\"]{color:rgba(242,242,244,0.6);font-family:'JetBrains Mono','Consolas';"
        "font-size:10px;}"
        "QLabel[readerKbd=\"true\"]{color:%2;background:transparent;border:1px solid rgba(242,242,244,0.35);"
        "border-radius:4px;padding:1px 5px;font-family:'JetBrains Mono','Consolas';font-size:11px;}"
        "QFrame#readerImmersiveHint{background:rgba(18,20,23,0.9);border:1px solid rgba(242,242,244,0.14);"
        "border-radius:14px;}"
        "#readerImmersiveHint QLabel{background:transparent;color:%2;}"
        "QLabel#readerHintTitle{font-size:15px;font-weight:600;}"
        "QLabel[readerHintText=\"true\"]{color:#D6D7DC;font-size:13px;}"
        "QPushButton#readerHintOk{background:%4;color:%5;border:none;border-radius:6px;min-height:30px;"
        "padding:0 14px;font-weight:600;}")
        .arg(dark ? QStringLiteral("#050506") : QStringLiteral("#131416"), ink, muted, acc, accInk);
    setStyleSheet(qss);
    syncChrome();
    refreshTitle();
}

void DualPageWindow::setBookSource(const QString& archivePath) {
    m_bookPath = archivePath;
    if (!archivePath.isEmpty()) m_title = QFileInfo(archivePath).completeBaseName();
    refreshTitle();
    update();
}

void DualPageWindow::refreshTitle() {
    if (!m_titleLabel) return;
    const TitleParts tp = splitVolumeSuffix(m_title);
    const QFontMetrics fm(uiFont(14, QFont::DemiBold));
    const QString sep = QStringLiteral(" · ");
    const int volW = tp.vol.isEmpty() ? 0 : fm.horizontalAdvance(sep + tp.vol);
    const int room = qMax(0, m_titleLabel->width() - volW);
    const QString main = fm.elidedText(tp.main, Qt::ElideRight, room);
    QString html = QStringLiteral("<span style=\"color:%1\">%2</span>").arg(kInk.name(), main.toHtmlEscaped());
    if (!tp.vol.isEmpty())
        html += QStringLiteral("<span style=\"color:%1\">%2</span><span style=\"color:%3\">%4</span>")
                    .arg(kInkFaint.name(), sep, m_accent.name(), tp.vol.toHtmlEscaped());
    m_titleLabel->setText(html);
    m_titleLabel->setAccessibleName(m_title);
}

void DualPageWindow::syncChrome() {
    if (!m_topBar || !m_ctrl) return;
    const bool single = m_ctrl->singlePage();
    m_singleBtn->setChecked(!m_continuous && single);
    m_doubleBtn->setChecked(!m_continuous && !single);
    m_contBtn->setChecked(m_continuous);
    m_dirBtn->setVisible(!m_continuous);     // 连续模式竖着读:没有左右方向和封面配对
    m_coverBtn->setVisible(!m_continuous);
    m_gapBox->setVisible(m_continuous);
    const bool rtl = m_ctrl->direction() == ReadDir::RTL;
    const qreal dpr = devicePixelRatioF();
    m_dirText->setText(rtl ? qtTrId("右 → 左") : qtTrId("左 → 右"));
    m_dirIcon->setPixmap(strokeIcon(arrowPath(rtl, 14), 14, kInk, 1.8 * 14 / 24.0, dpr));
    // 单页时没有配对,封面偏移不起作用。
    m_coverBtn->setEnabled(!single);
    m_coverBtn->setChecked(m_ctrl->coverAlone());
    {
        QPixmap box(QSize(14, 14) * dpr);
        box.setDevicePixelRatio(dpr);
        box.fill(Qt::transparent);
        QPainter p(&box);
        p.setRenderHint(QPainter::Antialiasing);
        if (m_ctrl->coverAlone()) {
            p.setPen(Qt::NoPen);
            p.setBrush(m_accent.isValid() ? m_accent : kInk);
            p.drawRoundedRect(QRectF(0, 0, 14, 14), 3, 3);
            p.setPen(QPen(m_accentInk, 4 * 9 / 24.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.translate(2.5, 2.5);
            p.drawPath(gridPath({{5, 12.5}, {9.5, 17}, {19, 7}}, {true, false, false}, 9));
        } else {
            p.setPen(QPen(QColor(242, 242, 244, 128), 1.5));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(0.75, 0.75, 12.5, 12.5), 3, 3);
        }
        p.end();
        m_coverBox->setPixmap(box);
    }
    for (QPushButton* b : {m_dirBtn, m_coverBtn})
        b->setMinimumWidth(b->layout()->sizeHint().width());
    if (m_logo && !m_logoSource.isNull() && !qFuzzyCompare(m_logoDpr, dpr)) {   // 翻页不重缩
        QPixmap logo = m_logoSource.scaled(QSize(22, 22) * dpr, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        logo.setDevicePixelRatio(dpr);
        m_logo->setPixmap(logo);
        m_logoDpr = dpr;
    }
    const Spread sp = m_ctrl->currentSpread();
    const QString label = m_continuous ? QString::number(continuousPage() + 1) : spreadLabel(sp);
    m_counter->setText(QStringLiteral("<span style=\"color:%1;font-weight:600\">%2</span>"
                                      "<span style=\"color:%3\">%4</span>")
                           .arg(m_accent.name(), label.toHtmlEscaped(), kInkMuted.name(),
                                qtTrId(" / 共 %1 页").arg(m_ctrl->pageCount()).toHtmlEscaped()));
    m_counter->setAccessibleName(qtTrId("第 %1 页，共 %2 页").arg(label).arg(m_ctrl->pageCount()));
    const bool hinting = m_hintCard && !m_hintCard->isHidden();
    m_topBar->setVisible(!m_idle && !hinting);
}

void DualPageWindow::showImmersiveHint() {
    if (!m_config || !m_hintCard) return;
    if (m_config->get(QString::fromUtf8(kKeyHint), false).toBool()) return;
    m_hintCard->adjustSize();
    m_hintCard->move((width() - m_hintCard->width()) / 2, (height() - m_hintCard->height()) / 2);
    m_hintCard->show();
    m_hintCard->raise();
    syncChrome();
}

void DualPageWindow::dismissImmersiveHint() {
    if (!m_hintCard || m_hintCard->isHidden()) return;
    m_hintCard->hide();
    if (m_config) {
        m_config->set(QString::fromUtf8(kKeyHint), true);
        m_config->sync();
    }
    poke();
    syncChrome();
}

QString DualPageWindow::spreadLabel(const Spread& sp) const {
    if (sp.left < 0) return QStringLiteral("0");
    if (sp.right < 0)
        return (sp.left == 0 && !m_ctrl->singlePage() && m_ctrl->coverAlone())
            ? qtTrId("封面") : QString::number(sp.left + 1);
    return QStringLiteral("%1–%2").arg(sp.left + 1).arg(sp.right + 1);
}

QImage DualPageWindow::decodePage(int page) {
    base::PerfScope scope("ui.dual_page.decode_page", perf::context(this));
    if (m_closeWhenIdle || page < 0 || page >= m_paths.size()) return {};
    return m_loader->decodeFullFrame(m_paths.at(page));
}

bool DualPageWindow::cachedForTest(int page) const {
    return page >= 0 && page < m_paths.size() && m_loader->containsFullFrame(m_paths.at(page));
}

bool DualPageWindow::pageFailedForTest(int page) const {
    return m_failed.contains(pagePath(page));
}

QString DualPageWindow::pagePath(int page) const {
    return page >= 0 && page < m_paths.size() ? m_paths.at(page) : QString();
}

void DualPageWindow::reportHeldImages() {
    // These holders may share storage with the cache; never sum them as process memory.
    perf::counter(this, "perfCurrentImageBytes", "ui.dual_page.current_unique_bytes",
                  perf::uniqueImageBytes({&m_leftImg, &m_rightImg}));
}

void DualPageWindow::refreshSpreadImages() {
    if (m_closeWhenIdle || m_continuous) return;
    const Spread sp = m_ctrl->currentSpread();
    const int spreadIndex = m_ctrl->spreadIndex();
    const bool coverAlone = m_ctrl->coverAlone();
    const bool single = m_ctrl->singlePage();
    // Reading direction changes screen placement, not logical page order.
    // Re-pairing the cover (or single/double) can move the spread index without
    // navigation, so rebase that index while preserving the last travel direction.
    if (m_lastSpreadIndex >= 0 && m_lastCoverAlone == coverAlone && m_lastSingle == single
        && spreadIndex != m_lastSpreadIndex)
        m_prefetchStep = spreadIndex > m_lastSpreadIndex ? 1 : -1;
    m_lastSpreadIndex = spreadIndex;
    m_lastCoverAlone = coverAlone;
    m_lastSingle = single;
    perf::setContext(this, perf::newContext());
    base::PerfScope refresh("ui.dual_page.request_spread", perf::context(this));
    const auto generation = ++m_generation;
    if (perf::observing()) {
        setProperty("perfGeneration", QVariant::fromValue(generation));
        setProperty("perfPaintedGeneration", QVariant::fromValue(quint64(0)));
    }
    base::perfCounter("ui.dual_page.generation", generation, perf::context(this));
    const auto leftPath = pagePath(sp.left), rightPath = pagePath(sp.right);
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
    if (!primary.isEmpty()) m_pendingClock.restart();
    const auto addNeighbor = [&](int page) {
        const auto path = pagePath(page);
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
    updateLoadingTicker();
}

void DualPageWindow::updateLoadingTicker() {
    if (!m_loadingTicker) return;
    const auto waiting = [this](const QString& path, const QImage& img) {
        return !path.isEmpty() && img.isNull() && !m_failed.contains(path);
    };
    const bool pending = !m_closeWhenIdle
        && (waiting(m_leftPath, m_leftImg) || waiting(m_rightPath, m_rightImg));
    if (pending && !m_loadingTicker->isActive()) m_loadingTicker->start();
    else if (!pending) m_loadingTicker->stop();
}

DualPageWindow::PageState DualPageWindow::pageState(int page, const QImage& img) const {
    if (!img.isNull()) return PageState::Ready;
    if (m_failed.contains(pagePath(page))) return PageState::Failed;
    if (m_pendingClock.isValid() && m_pendingClock.elapsed() >= kLoadingDelayMs) return PageState::Loading;
    return PageState::Pending;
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

QRect DualPageWindow::cellOfPage(int page) const {
    const Spread sp = m_ctrl->currentSpread();
    const SpreadGeometry geo = spreadGeometry();
    if (page < 0 || geo.left.isEmpty()) return {};
    if (sp.right < 0) return page == sp.left ? geo.left : QRect();
    const bool rtl = m_ctrl->direction() == ReadDir::RTL;   // RTL：left 页摆右侧
    if (page == sp.left) return rtl ? geo.right : geo.left;
    if (page == sp.right) return rtl ? geo.left : geo.right;
    return {};
}

void DualPageWindow::failedButtonRects(const QRect& cell, QRect* retry, QRect* skip) const {
    const qreal s = cell.height() / 760.0;
    const QFontMetrics fm(uiFont(qRound(13 * s), QFont::DemiBold));
    const int h = qMax(20, qRound(30 * s));
    const int pad = qRound(12 * s);
    const int wRetry = fm.horizontalAdvance(qtTrId("重试")) + pad * 2;
    const int wSkip = fm.horizontalAdvance(qtTrId("跳过此页")) + pad * 2;
    const int gap = qRound(8 * s);
    const int total = wRetry + gap + wSkip;
    const int x = cell.center().x() - total / 2;
    const int y = cell.center().y() + qRound(62 * s);
    if (retry) *retry = QRect(x, y, wRetry, h);
    if (skip) *skip = QRect(x + wRetry + gap, y, wSkip, h);
}

QRect DualPageWindow::pageActionRectForTest(int page, bool retry) const {
    if (!m_failed.contains(pagePath(page))) return {};
    const QRect cell = cellOfPage(page);
    if (cell.isEmpty() || cell.height() < 260) return {};
    QRect r, k;
    failedButtonRects(cell, &r, &k);
    return retry ? r : k;
}

// ── 几何：热区 / 进度条（纯函数，供交互与单测）─────────────────────────
DualPageWindow::NavZone DualPageWindow::navZoneAt(QPoint pos) const {
    const int band = int(width() * kNavFrac);
    if (pos.x() < band) return NavZone::Left;
    if (pos.x() >= width() - band) return NavZone::Right;
    return NavZone::None;
}

QRect DualPageWindow::scrubPillRect() const {
    const int w = qMax(0, qMin(760, width() - 80));
    constexpr int h = 38;
    return QRect((width() - w) / 2, height() - 34 - h, w, h);
}

QRect DualPageWindow::scrubTrackRect() const {
    // 胶囊内:页码 | 首/末页 | 轨道 | 末/首页,左右内距 16、间距 14。
    const QRect pill = scrubPillRect();
    const QFontMetrics pageFm(monoFont(12, QFont::Bold));
    const QFontMetrics endFm(uiFont(11));
    const int count = qMax(1, m_ctrl->pageCount());
    const int pageW = pageFm.horizontalAdvance(QStringLiteral("%1/%1").arg(count));
    const int endW = qMax(endFm.horizontalAdvance(qtTrId("首页")), endFm.horizontalAdvance(qtTrId("末页")));
    const int left = pill.left() + 16 + pageW + 14 + endW + 14;
    const int right = pill.right() - 16 - endW - 14;
    return QRect(left, pill.center().y() - 2, qMax(0, right - left + 1), 4);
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
                              ScaledPage& cache, bool, bool) {
    bool drawn = false;
    p.save();
    p.setClipRect(cell);
    const PageState state = pageState(page, img);
    switch (state) {
    case PageState::Ready: {
        p.fillRect(cell, kPaper);   // 图未铺满处露纸色
        QSize fit = img.size();
        fit.scale(cell.size(), Qt::KeepAspectRatio);
        QRect target(QPoint(0, 0), fit);
        target.moveCenter(cell.center());
        if (!target.isEmpty()) {
            // 按页框缩一次存起来:鼠标移动 / 悬停重绘只贴位图,不再重采样整页原图。
            const qreal dpr = devicePixelRatioF();
            if (cache.key != img.cacheKey() || cache.size != fit || !qFuzzyCompare(cache.dpr, dpr)) {
                const QSize px = (QSizeF(fit) * dpr).toSize();
                cache.pixmap = QPixmap::fromImage(img.size() == px
                    ? img : img.scaled(px, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
                cache.pixmap.setDevicePixelRatio(dpr);
                cache.key = img.cacheKey();
                cache.size = fit;
                cache.dpr = dpr;
            }
            p.drawPixmap(target.topLeft(), cache.pixmap);
            drawn = true;
        }
        if (page >= 0 && cell.height() >= 120) {   // 页脚页码(设计:底边居中)
            p.setFont(monoFont(11));
            p.setPen(kFolio);
            p.drawText(cell.adjusted(0, 0, 0, -8), Qt::AlignHCenter | Qt::AlignBottom,
                       QString::number(page + 1));
        }
        break;
    }
    case PageState::Pending:
    case PageState::Loading:
        // 封面还没解出来:画品牌封面;内页先是素纸,等过 180 ms 才出加载态。
        if (page == 0) drawCoverPlaceholder(p, cell);
        else if (state == PageState::Loading) drawLoadingPage(p, cell, page);
        else p.fillRect(cell, kPaper);
        break;
    case PageState::Failed:
        drawFailedPage(p, cell, page);
        break;
    }
    p.restore();
    return drawn;
}

// B8-03 新品牌封面占位:主题底 + 上下两道本主题金属条 + 真 Logo + kicker + 书名 + 页数。
void DualPageWindow::drawCoverPlaceholder(QPainter& p, const QRect& cell) {
    const bool dark = m_mode == ThemeMode::Dark;
    const qreal s = cell.height() / 760.0;
    QRadialGradient bg(QPointF(cell.center().x(), cell.top() + cell.height() * 0.34),
                       qMax(cell.width(), cell.height()) * 0.7);
    bg.setColorAt(0.0, dark ? QColor(0x23, 0x14, 0x1B) : QColor(Qt::white));
    bg.setColorAt(1.0, dark ? QColor(0x11, 0x11, 0x13) : QColor(0xFA, 0xF8, 0xF4));
    p.fillRect(cell, bg);
    const auto metal = janus::core::metalBarPalette(janus::core::MetalBar::Title, m_mode);
    const int band = qMax(3, qRound(6 * s));
    QLinearGradient bandG(cell.topLeft(), cell.topRight());
    bandG.setStops(metal.bands);
    p.fillRect(QRect(cell.left(), cell.top(), cell.width(), band), bandG);
    p.fillRect(QRect(cell.left(), cell.bottom() - band + 1, cell.width(), band), bandG);

    const QColor text = dark ? kInk : QColor(0x00, 0x10, 0x20);
    const QColor text2 = dark ? kInkMuted : kText2OnPaper;
    const TitleParts tp = splitVolumeSuffix(m_title);
    const QFont kickerFont = [&] {
        QFont f = uiFont(qRound(11 * s));
        f.setLetterSpacing(QFont::AbsoluteSpacing, 3 * s);
        return f;
    }();
    const QFont titleFont = uiFont(qRound(26 * s), QFont::DemiBold);
    const QFont statFont = monoFont(qRound(12 * s));
    const QFontMetrics kfm(kickerFont), tfm(titleFont), sfm(statFont);
    const int logoSide = m_logoSource.isNull() ? 0 : qRound(156 * s);
    const int gap = qRound(18 * s);
    // 页太矮时逐级降档:先丢 kicker,再丢 Logo,只留书名与页数。
    const bool showKicker = s >= 0.45;
    const bool showLogo = logoSide > 0 && s >= 0.3;
    int total = tfm.height() + gap + sfm.height();
    if (showKicker) total += kfm.height() + gap;
    if (showLogo) total += logoSide + gap;
    int y = cell.center().y() - total / 2;
    if (showLogo) {
        const qreal dpr = p.device() ? p.device()->devicePixelRatioF() : 1.0;
        const QSize px = QSize(logoSide, logoSide) * dpr;
        if (m_coverLogo.isNull() || m_coverLogo.size() != px) {
            m_coverLogo = m_logoSource.scaled(px, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            m_coverLogo.setDevicePixelRatio(dpr);
        }
        const QSizeF logical = QSizeF(m_coverLogo.size()) / dpr;
        p.drawPixmap(QPointF(cell.center().x() - logical.width() / 2.0, y), m_coverLogo);
        y += logoSide + gap;
    }
    if (showKicker) {
        const QString kicker = QStringLiteral("A GLASS FOR EYES THAT LOOK");
        const int kw = kfm.horizontalAdvance(kicker);
        const int line = qRound(32 * s), lineGap = qRound(10 * s);
        const int x0 = cell.center().x() - (kw + 2 * (line + lineGap)) / 2;
        const int mid = y + kfm.height() / 2;
        p.fillRect(QRect(x0, mid, line, 1), kGold);
        p.fillRect(QRect(x0 + line + lineGap * 2 + kw, mid, line, 1), kGold);
        p.setFont(kickerFont);
        p.setPen(text2);
        p.drawText(QPoint(x0 + line + lineGap, y + kfm.ascent()), kicker);
        y += kfm.height() + gap;
    }
    {
        const QString main = tp.main.isEmpty() ? m_title : tp.main;
        const QString vol = tp.vol.isEmpty() ? QString() : QStringLiteral(" ") + tp.vol;
        const int room = cell.width() - qRound(48 * s);
        const QString shownMain = tfm.elidedText(main, Qt::ElideRight, qMax(0, room - tfm.horizontalAdvance(vol)));
        const int w = tfm.horizontalAdvance(shownMain) + tfm.horizontalAdvance(vol);
        int x = cell.center().x() - w / 2;
        p.setFont(titleFont);
        p.setPen(text);
        p.drawText(QPoint(x, y + tfm.ascent()), shownMain);
        if (!vol.isEmpty()) {
            x += tfm.horizontalAdvance(shownMain);
            p.setPen(m_coverInk);
            p.drawText(QPoint(x, y + tfm.ascent()), vol);
        }
        y += tfm.height() + gap;
    }
    const QString format = m_bookPath.isEmpty() ? QString() : QFileInfo(m_bookPath).suffix().toUpper();
    const QString stats = format.isEmpty() ? qtTrId("全 %1 页").arg(m_ctrl->pageCount())
                                           : qtTrId("全 %1 页 · %2").arg(m_ctrl->pageCount()).arg(format);
    p.setFont(statFont);
    p.setPen(text2);
    p.drawText(QRect(cell.left(), y, cell.width(), sfm.height()), Qt::AlignHCenter | Qt::AlignTop, stats);
}

void DualPageWindow::drawLoadingPage(QPainter& p, const QRect& cell, int page) {
    p.fillRect(cell, kLoadingBg);
    const qreal s = cell.height() / 760.0;
    const QFont font = uiFont(qRound(13 * s));
    const QFontMetrics fm(font);
    const int barW = qMin(cell.width() - 24, qRound(220 * s));
    const int barH = qMax(2, qRound(4 * s));
    const int gap = qRound(12 * s);
    const int top = cell.center().y() - (barH + gap + fm.height()) / 2;
    const QRect track(cell.center().x() - barW / 2, top, barW, barH);
    QPainterPath trackPath;
    trackPath.addRoundedRect(track, barH / 2.0, barH / 2.0);
    p.fillPath(trackPath, QColor(18, 23, 34, 31));
    // 不定进度:28% 的一段从左扫到右(拿不到真实解码进度,不编百分比)。
    const qreal phase = (m_pendingClock.isValid() ? m_pendingClock.elapsed() % 1200 : 0) / 1200.0;
    const int segW = qRound(barW * 0.28);
    const int x = track.left() + qRound((barW + segW) * phase) - segW;
    p.save();
    p.setClipPath(trackPath);
    QPainterPath seg;
    seg.addRoundedRect(QRect(x, track.top(), segW, barH), barH / 2.0, barH / 2.0);
    p.fillPath(seg, m_mode == ThemeMode::Dark ? QColor(0xB6, 0x06, 0x51) : QColor(0x00, 0x89, 0xC7));
    p.restore();
    const QString path = pagePath(page);
    auto it = m_pageBytes.constFind(path);
    if (it == m_pageBytes.cend()) it = m_pageBytes.insert(path, QFileInfo(path).size());
    const QString size = bytesText(it.value());
    p.setFont(font);
    p.setPen(kText2OnPaper);
    p.drawText(QRect(cell.left(), track.bottom() + gap, cell.width(), fm.height()), Qt::AlignHCenter | Qt::AlignTop,
               size.isEmpty() ? qtTrId("正在解码第 %1 页").arg(page + 1)
                              : qtTrId("正在解码第 %1 页 · %2").arg(page + 1).arg(size));
}

void DualPageWindow::drawFailedPage(QPainter& p, const QRect& cell, int page) {
    p.fillRect(cell, Qt::white);
    const qreal s = cell.height() / 760.0;
    const int icon = qMax(12, qRound(32 * s));
    const QFont titleFont = uiFont(qRound(16 * s), QFont::DemiBold);
    const QFont bodyFont = uiFont(qRound(13 * s));
    const QFontMetrics tfm(titleFont), bfm(bodyFont);
    const int gap = qRound(10 * s);
    int y = cell.center().y() - qRound(78 * s);
    p.save();
    p.translate(cell.center().x() - icon / 2.0, y);
    p.setPen(QPen(kDanger, 1.5 * icon / 24.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(gridPath({{4, 5}, {20, 5}, {20, 19}, {4, 19}, {4, 5}, {9, 10}, {15, 16}, {15, 10}, {9, 16}},
                        {true, false, false, false, false, true, false, true, false}, icon));
    p.restore();
    y += icon + gap;
    p.setFont(titleFont);
    p.setPen(kTextOnPaper);
    p.drawText(QRect(cell.left(), y, cell.width(), tfm.height()), Qt::AlignHCenter | Qt::AlignTop,
               qtTrId("第 %1 页无法显示").arg(page + 1));
    y += tfm.height() + gap;
    if (cell.height() < 260) return;   // 页太小:只留标题,按钮点不准
    QString name = QFileInfo(pagePath(page)).fileName();
    if (!m_bookPath.isEmpty()) {   // 压缩包页是临时文件:去掉落盘用的逻辑序号前缀 NNNNN_
        static const QRegularExpression kIdxPrefix(QStringLiteral("^\\d{5}_"));
        name.remove(kIdxPrefix);
    }
    const QRect bodyRect(cell.left() + qRound(40 * s), y, cell.width() - qRound(80 * s), bfm.height() * 2 + 2);
    p.setFont(bodyFont);
    p.setPen(kText2OnPaper);
    p.drawText(bodyRect, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
               qtTrId("「%1」可能已损坏。其余页面不受影响。").arg(name));
    QRect retry, skip;
    failedButtonRects(cell, &retry, &skip);
    const bool dark = m_mode == ThemeMode::Dark;
    const QFont btnFont = uiFont(qRound(13 * s), QFont::DemiBold);
    p.setFont(btnFont);
    p.setPen(QPen(QColor(0xC9, 0xCA, 0xD0), 1));
    p.setBrush(Qt::white);
    p.drawRoundedRect(QRectF(retry).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
    p.setPen(kTextOnPaper);
    p.drawText(retry, Qt::AlignCenter, qtTrId("重试"));
    const QColor fill = dark ? QColor(0xB6, 0x06, 0x51) : QColor(0x52, 0xE4, 0xFC);
    const QColor edge = dark ? QColor(0xB6, 0x06, 0x51) : QColor(0x00, 0x89, 0xC7);
    p.setPen(QPen(edge, 1));
    p.setBrush(fill);
    p.drawRoundedRect(QRectF(skip).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
    p.setPen(dark ? QColor(Qt::white) : QColor(0x06, 0x22, 0x2B));
    p.drawText(skip, Qt::AlignCenter, qtTrId("跳过此页"));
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

    // 舞台:径向渐变(中心略亮 → 边缘极暗),深浅两套随主题。
    const bool dark = m_mode == ThemeMode::Dark;
    QRadialGradient bg(QPointF(width() / 2.0, height() * 0.45), qMax(width(), height()) * 0.62);
    bg.setColorAt(0.0, dark ? QColor(0x1C, 0x1C, 0x20) : QColor(0x33, 0x35, 0x3B));
    bg.setColorAt(0.7, dark ? QColor(0x0B, 0x0B, 0x0D) : QColor(0x1B, 0x1C, 0x20));
    bg.setColorAt(1.0, dark ? QColor(0x05, 0x05, 0x06) : QColor(0x13, 0x14, 0x16));
    p.fillRect(rect(), bg);

    if (m_continuous) {
        paintContinuous(p);
        if (!m_idle && (!m_hintCard || m_hintCard->isHidden())) {
            QLinearGradient topScrim(0, 0, 0, kTopBar + 16);
            topScrim.setColorAt(0.0, QColor(0, 0, 0, 166));
            topScrim.setColorAt(1.0, QColor(0, 0, 0, 0));
            p.fillRect(QRect(0, 0, width(), kTopBar + 16), topScrim);
        }
        drawImmersiveExtras(p);
        return;
    }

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
    if (!geo.left.isEmpty()) {
        const QRect pages = sp.right < 0 ? geo.left : geo.left.united(geo.right);
        // 衬纸 + 柔和投影(设计 0 18px 50px rgba(0,0,0,.55):几层渐宽的低透明矩形近似,免实时模糊)。
        const QRect mat = pages.adjusted(-kMatPad, -kMatPad, kMatPad, kMatPad);
        p.setPen(Qt::NoPen);
        for (int i = 5; i >= 1; --i) {
            p.setBrush(QColor(0, 0, 0, 16 + (5 - i) * 6));
            p.drawRoundedRect(QRectF(mat.translated(0, 10 + i * 2)).adjusted(-i * 5, -i * 3, i * 5, i * 5),
                              i * 4, i * 4);
        }
        p.fillRect(mat, kMat);
        if (sp.right < 0) {
            if (drawPage(p, geo.left, sp.left, m_leftImg, m_leftScaled, false, false)) drawnLeft = sp.left;
        } else {
            if (drawPage(p, rtl ? geo.right : geo.left, sp.left, m_leftImg, m_leftScaled, !rtl, rtl))
                drawnLeft = sp.left;
            if (drawPage(p, rtl ? geo.left : geo.right, sp.right, m_rightImg, m_rightScaled, rtl, !rtl))
                drawnRight = sp.right;
            // 书脊:中缝两侧 80 px 的装订暗影 + 一道细线。
            const qreal s = geo.left.height() / 760.0;
            const int spineW = qMax(16, qRound(80 * s));
            const QRect spine(geo.gutter.center().x() - spineW / 2, geo.left.top(), spineW, geo.left.height());
            QLinearGradient sg(spine.topLeft(), spine.topRight());
            sg.setColorAt(0.0, QColor(0, 0, 0, 0));
            sg.setColorAt(0.45, QColor(0, 0, 0, 41));
            sg.setColorAt(0.5, QColor(0, 0, 0, 71));
            sg.setColorAt(0.55, QColor(0, 0, 0, 41));
            sg.setColorAt(1.0, QColor(0, 0, 0, 0));
            p.fillRect(spine, sg);
            p.fillRect(geo.gutter, QColor(0, 0, 0, 89));
        }
    }
    p.restore();

    if (!m_idle && (!m_hintCard || m_hintCard->isHidden())) {
        // 顶栏底下的渐变遮罩(控件本身是子部件,画在这层之上)。
        QLinearGradient topScrim(0, 0, 0, kTopBar + 16);
        topScrim.setColorAt(0.0, QColor(0, 0, 0, 166));
        topScrim.setColorAt(1.0, QColor(0, 0, 0, 0));
        p.fillRect(QRect(0, 0, width(), kTopBar + 16), topScrim);
        drawNavHint(p);
        drawScrub(p);
    }
    drawImmersiveExtras(p);
}

void DualPageWindow::drawScrub(QPainter& p) {
    const Spread sp = m_ctrl->currentSpread();
    const bool rtl = m_ctrl->direction() == ReadDir::RTL;
    const QRect pill = scrubPillRect();
    if (pill.width() < 160) return;
    QPainterPath pillPath;
    pillPath.addRoundedRect(QRectF(pill).adjusted(0.5, 0.5, -0.5, -0.5), pill.height() / 2.0, pill.height() / 2.0);
    p.setPen(QPen(QColor(242, 242, 244, 31), 1));
    p.setBrush(kPill);
    p.drawPath(pillPath);

    // 页码:当前跨页末页 / 总页数
    const int count = m_ctrl->pageCount();
    const int last = (sp.right >= 0 ? sp.right : sp.left) + 1;
    const QFont boldMono = monoFont(12, QFont::Bold), mono = monoFont(12);
    const QString now = QString::number(qMax(0, last)), total = QStringLiteral("/%1").arg(count);
    int x = pill.left() + 16;
    const int baseY = pill.center().y() + QFontMetrics(mono).ascent() / 2 - 1;
    p.setFont(boldMono);
    p.setPen(kInk);
    p.drawText(QPoint(x, baseY), now);
    x += QFontMetrics(boldMono).horizontalAdvance(now);
    p.setFont(mono);
    p.setPen(kInkMuted);
    p.drawText(QPoint(x, baseY), total);

    const QRect track = scrubTrackRect();
    const QFont endFont = uiFont(11);
    p.setFont(endFont);
    const QFontMetrics efm(endFont);
    const QString endL = rtl ? qtTrId("末页") : qtTrId("首页");
    const QString endR = rtl ? qtTrId("首页") : qtTrId("末页");
    p.drawText(QRect(track.left() - 14 - efm.horizontalAdvance(endL), pill.top(), efm.horizontalAdvance(endL),
                     pill.height()), Qt::AlignVCenter | Qt::AlignLeft, endL);
    p.drawText(QRect(track.right() + 15, pill.top(), efm.horizontalAdvance(endR) + 2, pill.height()),
               Qt::AlignVCenter | Qt::AlignLeft, endR);

    const bool hot = m_scrubbing || isOnScrub(m_mousePos);
    const QRect t = hot ? track.adjusted(0, -2, 0, 2) : track;    // hover 加高到 8
    QPainterPath trackPath;
    trackPath.addRoundedRect(t, 4, 4);
    p.fillPath(trackPath, QColor(242, 242, 244, 51));
    const int fillW = int(t.width() * m_ctrl->progress());
    const QRect fill = rtl ? QRect(t.right() - fillW + 1, t.top(), fillW, t.height())
                           : QRect(t.left(), t.top(), fillW, t.height());
    QPainterPath fillPath;
    fillPath.addRoundedRect(fill, 4, 4);
    p.fillPath(fillPath, m_accent);
    const QPointF knob(rtl ? t.right() + 1 - fillW : t.left() + fillW, t.center().y() + 0.5);
    p.setPen(QPen(m_accent, 1.5));
    p.setBrush(Qt::white);
    p.drawEllipse(knob, 8, 8);

    if (hot && t.width() > 0) {
        // 悬停读数:落点所在跨页
        const int target = pageFromScrubX(qBound(t.left(), m_mousePos.x(), t.right()));
        const Spread ts = m_ctrl->spreadAt(spreadIndexOfPage(buildSpreads(count, m_ctrl->coverAlone(),
                                                                          m_ctrl->singlePage()), target));
        const QString tip = ts.right >= 0 ? qtTrId("跳到第 %1–%2 页").arg(ts.left + 1).arg(ts.right + 1)
                                          : qtTrId("跳到第 %1 页").arg(qMax(0, ts.left) + 1);
        const QFont tipFont = monoFont(11);
        const QFontMetrics tfm(tipFont);
        const int tw = tfm.horizontalAdvance(tip) + 16, th = tfm.height() + 6;
        const int cx = qBound(pill.left() + tw / 2, m_mousePos.x(), pill.right() - tw / 2);
        const QRect tipRect(cx - tw / 2, t.top() - 10 - th, tw, th);
        p.setPen(Qt::NoPen);
        p.setBrush(kInk);
        p.drawRoundedRect(tipRect, 6, 6);
        p.setFont(tipFont);
        p.setPen(kTextOnPaper);
        p.drawText(tipRect, Qt::AlignCenter, tip);
    }

    // 键位行(底部居中)
    p.setFont(monoFont(11));
    p.setPen(kInkFaint);
    p.drawText(QRect(0, height() - 12 - 16, width(), 16), Qt::AlignHCenter | Qt::AlignVCenter,
               qtTrId("空格 / 方向键 翻页    ·    C 切封面偏移    ·    D 切方向    ·    Esc 退出"));
}

void DualPageWindow::drawNavHint(QPainter& p) {
    if (m_mousePos.y() < kTopBar || isOnScrub(m_mousePos) || scrubPillRect().contains(m_mousePos)) return;
    const NavZone z = navZoneAt(m_mousePos);
    if (z == NavZone::None) return;
    const bool left = (z == NavZone::Left);
    // 视觉右侧 = LTR 的下一页 / RTL 的上一页。
    const bool rtl = m_ctrl->direction() == ReadDir::RTL;
    const bool forward = left ? rtl : !rtl;
    const int target = m_ctrl->spreadIndex() + (forward ? 1 : -1);
    if (target < 0 || target >= m_ctrl->spreadCount()) return;   // 到头了:不提示能翻
    const int band = int(width() * kNavFrac);
    const QRect zoneR = left ? QRect(0, 0, band, height()) : QRect(width() - band, 0, band, height());
    QLinearGradient glow(zoneR.topLeft(), zoneR.topRight());
    QColor c = m_accent;
    c.setAlpha(56);
    glow.setColorAt(left ? 0.0 : 1.0, c);
    c.setAlpha(0);
    glow.setColorAt(left ? 1.0 : 0.0, c);
    p.fillRect(zoneR, glow);

    const int r = 26;
    const QPointF c0 = left ? QPointF(28 + r, height() / 2.0) : QPointF(width() - 28 - r, height() / 2.0);
    QColor ring = m_accent;
    ring.setAlpha(64);
    p.setPen(Qt::NoPen);
    p.setBrush(ring);
    p.drawEllipse(c0, r + 4, r + 4);
    p.setPen(QPen(QColor(242, 242, 244, 51), 1));
    p.setBrush(kPill);
    p.drawEllipse(c0, r, r);
    p.save();
    p.translate(c0 - QPointF(11, 11));
    p.setPen(QPen(kInk, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(chevronPath(!left, 22));
    p.restore();

    const QString label = (forward ? qtTrId("下一页 · %1") : qtTrId("上一页 · %1"))
                              .arg(spreadLabel(m_ctrl->spreadAt(target)));
    const QFont font = uiFont(12);
    const QFontMetrics fm(font);
    const int lw = fm.horizontalAdvance(label) + 16, lh = fm.height() + 6;
    const int lx = left ? 96 : width() - 96 - lw;
    const QRect labelRect(lx, height() / 2 + 50, lw, lh);
    p.setPen(Qt::NoPen);
    p.setBrush(kPill);
    p.drawRoundedRect(labelRect, 6, 6);
    p.setFont(font);
    p.setPen(kInk);
    p.drawText(labelRect, Qt::AlignCenter, label);
}

void DualPageWindow::drawImmersiveExtras(QPainter& p) {
    if (m_idle) {   // 收起后底边留一道把手,提示控件还在
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(242, 242, 244, 46));
        p.drawRoundedRect(QRectF(width() / 2.0 - 28, height() - 14, 56, 4), 2, 2);
    }
    if (m_wakeTipTimer && m_wakeTipTimer->isActive()) {
        const QString tip = qtTrId("已唤回控件 · 这次点击不翻页");
        const QFont font = uiFont(12);
        const QFontMetrics fm(font);
        const int w = fm.horizontalAdvance(tip) + 20, h = fm.height() + 10;
        QRect r(m_wakeTipPos + QPoint(24, 22), QSize(w, h));
        if (r.right() > width() - 8) r.moveRight(m_wakeTipPos.x() - 12);
        if (r.bottom() > height() - 8) r.moveBottom(m_wakeTipPos.y() - 12);
        p.setPen(QPen(QColor(242, 242, 244, 36), 1));
        p.setBrush(QColor(18, 20, 23, 230));
        p.drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
        p.setFont(font);
        p.setPen(kInk);
        p.drawText(r, Qt::AlignCenter, tip);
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

bool DualPageWindow::eventFilter(QObject* watched, QEvent* event) {
    // 顶栏 / 提示卡上的移动与点击也算「有输入」:子部件会吞掉本窗口的 mouseMove。
    switch (event->type()) {
    case QEvent::MouseMove:
    case QEvent::HoverMove:
    case QEvent::Enter:
    case QEvent::MouseButtonPress:
        if (watched != this) poke();
        break;
    default:
        break;
    }
    return QWidget::eventFilter(watched, event);
}

void DualPageWindow::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    if (m_topBar) {
        m_topBar->setGeometry(0, 0, width(), kTopBar);
        if (m_topBar->layout()) m_topBar->layout()->activate();
        refreshTitle();
    }
    if (m_hintCard && !m_hintCard->isHidden())
        m_hintCard->move((width() - m_hintCard->width()) / 2, (height() - m_hintCard->height()) / 2);
    if (m_continuous) layoutContinuous();
}

void DualPageWindow::keyPressEvent(QKeyEvent* e) {
    if (e->key() != Qt::Key_Escape) dismissImmersiveHint();   // 按了键 = 已经会用了
    if (m_continuous && e->key() != Qt::Key_Escape) {
        const qreal screen = height() - kTopBar - kBotBar;
        const int page = continuousPage();
        bool handled = true;
        switch (e->key()) {
        case Qt::Key_Space:
            scrollContinuousBy(e->modifiers() & Qt::ShiftModifier ? -screen * 0.85 : screen * 0.85);
            break;
        case Qt::Key_PageDown: scrollContinuousBy(screen * 0.85); break;
        case Qt::Key_PageUp:   scrollContinuousBy(-screen * 0.85); break;
        case Qt::Key_Down:     scrollContinuousBy(120); break;
        case Qt::Key_Up:       scrollContinuousBy(-120); break;
        case Qt::Key_Right:    scrollToPage(page + 1); break;
        case Qt::Key_Left:     scrollToPage(page - 1); break;
        case Qt::Key_Home:     scrollToPage(0); break;
        case Qt::Key_End:      scrollContinuousBy(m_tops.value(m_tops.size() - 1)); break;
        default: handled = false; break;
        }
        if (handled) {
            poke();
            e->accept();
            return;
        }
    }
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
    if (m_hintCard && !m_hintCard->isHidden()) { dismissImmersiveHint(); return; }
    if (m_idle) {                                         // idle 先唤醒，不误翻
        poke();
        if (!m_wakeTipUsed) {                             // 第一次说明为什么没翻页
            m_wakeTipUsed = true;
            m_wakeTipPos = e->pos();
            m_wakeTipTimer->start();
            update();
        }
        return;
    }

    if (m_continuous) {
        for (int page = 0; page < m_paths.size(); ++page) {
            if (!continuousRetryRect(page).contains(e->pos())) continue;
            m_failed.remove(pagePath(page));
            layoutContinuous();
            return;
        }
        m_dragging = true;                                // 按住拖动 = 平移长条
        m_dragFrom = e->pos();
        m_dragScroll = m_scroll;
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (isOnScrub(e->pos())) {                            // 进度条：跳页
        m_scrubbing = true;
        m_ctrl->goToPage(pageFromScrubX(e->pos().x()));
        return;
    }
    // 「第 N 页无法显示」上的两个按钮
    const Spread sp = m_ctrl->currentSpread();
    for (const int page : {sp.left, sp.right}) {
        const QRect cell = cellOfPage(page);
        if (cell.height() < 260 || !m_failed.contains(pagePath(page))) continue;
        QRect retry, skip;
        failedButtonRects(cell, &retry, &skip);
        if (retry.contains(e->pos())) {
            m_failed.remove(pagePath(page));
            refreshSpreadImages();
            update();
            return;
        }
        if (skip.contains(e->pos())) {
            turnByReadingKey(true);
            return;
        }
    }
    // 翻页：左右半屏（方向感知）。视觉右半 = 阅读“下一页”(LTR)/“上一页”(RTL)
    const bool rtl = m_ctrl->direction() == ReadDir::RTL;
    const bool rightHalf = e->pos().x() >= width() / 2;
    turnByReadingKey(rtl ? !rightHalf : rightHalf);
    QWidget::mousePressEvent(e);
}

void DualPageWindow::mouseReleaseEvent(QMouseEvent* e) {
    m_scrubbing = false;
    if (m_dragging) {
        m_dragging = false;
        unsetCursor();
    }
    QWidget::mouseReleaseEvent(e);
}

void DualPageWindow::mouseMoveEvent(QMouseEvent* e) {
    m_mousePos = e->pos();
    if (m_scrubbing) m_ctrl->goToPage(pageFromScrubX(e->pos().x()));
    if (m_dragging) scrollContinuousBy(m_dragScroll - (e->pos().y() - m_dragFrom.y()) - m_scroll);
    poke();
    update();                                            // 刷新 hover 热区/进度条
    QWidget::mouseMoveEvent(e);
}

void DualPageWindow::leaveEvent(QEvent* e) {
    m_mousePos = QPoint(-1, -1);
    update();
    QWidget::leaveEvent(e);
}

void DualPageWindow::closeEvent(QCloseEvent* e) {
    if (!m_closeWhenIdle) {
        base::perfInstant("ui.dual_page.close_requested", perf::context(this));
        persist();
        rememberLastRead();
        m_closeWhenIdle = true;
        m_idleTimer->stop(); m_turnAnim->stop(); m_loadingTicker->stop();
        m_leftImg = {}; m_rightImg = {};
        m_leftScaled = {}; m_rightScaled = {};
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

// ── B8-T1 连续长条 ──────────────────────────────────────────────────

void DualPageWindow::setContinuousMode(bool on) {
    if (on == m_continuous) return;
    const int page = on ? m_ctrl->currentSpread().left : continuousPage();
    m_continuous = on;
    if (m_config) m_config->set(QString::fromUtf8(kKeyContinuous), on);
    if (on) {
        // 跨页那两张不再单独持有,连续模式按视口自己要页。
        m_leftImg = {}; m_rightImg = {};
        m_leftScaled = {}; m_rightScaled = {};
        m_leftPath.clear(); m_rightPath.clear();
        reportHeldImages();
        m_contLastPage = -1;
        layoutContinuous();
        scrollToPage(qMax(0, page));
    } else {
        m_contImages.clear();
        m_contScaled.clear();
        m_dragging = false;
        m_ctrl->goToPage(qMax(0, page));
        refreshSpreadImages();
    }
    syncChrome();
    update();
}

int DualPageWindow::columnWidth() const {
    // 按窗口高定列宽(1440×900 下约 720,与设计稿一致),窄窗占满可用宽。
    return qMax(1, qMin(width() - 2 * kGap, qMax(480, qRound(height() * 0.8))));
}

void DualPageWindow::layoutContinuous() {
    const int n = int(m_paths.size());
    // 以视口上 1/3 处的页为锚:上面的页换成真实高度、或换了列宽,读着的地方不跳。
    const bool laidOut = m_tops.size() == n + 1;
    const int anchor = laidOut ? continuousPage() : -1;
    const qreal anchorFrac = anchor >= 0 && m_tops[anchor + 1] > m_tops[anchor]
        ? (m_scroll + kTopBar - m_tops[anchor]) / (m_tops[anchor + 1] - m_tops[anchor]) : 0;
    const int w = columnWidth();
    qreal sum = 0;
    int known = 0;
    for (qreal a : std::as_const(m_aspect))
        if (a > 0) { sum += a; ++known; }
    const qreal estimate = known > 0 ? sum / known : kDefaultAspect;
    m_tops.resize(n + 1);
    qreal y = kTopBar;
    for (int i = 0; i < n; ++i) {
        m_tops[i] = y;
        y += m_failed.contains(m_paths.at(i)) ? kFailedStrip : w * (m_aspect[i] > 0 ? m_aspect[i] : estimate);
        y += m_gap;
    }
    m_tops[n] = y;
    if (anchor >= 0) m_scroll = m_tops[anchor] + anchorFrac * (m_tops[anchor + 1] - m_tops[anchor]) - kTopBar;
    scrollContinuousBy(0);
}

int DualPageWindow::continuousPage() const {
    const int n = int(m_paths.size());
    if (m_tops.size() != n + 1 || n == 0) return qMax(0, m_ctrl->currentSpread().left);
    const qreal probe = m_scroll + kTopBar + (height() - kTopBar) / 3.0;
    const auto it = std::upper_bound(m_tops.cbegin(), m_tops.cend() - 1, probe);
    return qBound(0, int(it - m_tops.cbegin()) - 1, n - 1);
}

void DualPageWindow::scrollToPage(int page) {
    const int n = int(m_paths.size());
    if (m_tops.size() != n + 1 || n == 0) return;
    page = qBound(0, page, n - 1);
    scrollContinuousBy(m_tops[page] - kTopBar - m_scroll);
}

void DualPageWindow::scrollContinuousBy(qreal dy) {
    const int n = int(m_paths.size());
    if (m_tops.size() != n + 1) return;
    const qreal maxScroll = qMax<qreal>(0, m_tops[n] + kBotBar - height());
    m_scroll = qBound<qreal>(0, m_scroll + dy, maxScroll);
    requestContinuousPages();
    const int page = continuousPage();
    if (page != m_contLastPage) {   // 控制器跟着当前页走:页码、上次读到、切回单 / 双页都从这里接
        m_contLastPage = page;
        m_ctrl->goToPage(page);
    }
    update();
}

void DualPageWindow::setPageGap(int px) {
    px = qBound(8, px, 24);
    if (px == m_gap) return;
    m_gap = px;
    if (m_gapValue) m_gapValue->setText(QStringLiteral("%1 px").arg(px));
    if (auto* slider = findChild<QSlider*>(QStringLiteral("readerGap")); slider && slider->value() != px) {
        const QSignalBlocker block(slider);
        slider->setValue(px);
    }
    if (m_config) m_config->set(QString::fromUtf8(kKeyGap), px);
    if (m_continuous) layoutContinuous();
}

QRect DualPageWindow::continuousPageRect(int page) const {
    if (page < 0 || page + 1 >= m_tops.size()) return {};
    const int w = columnWidth();
    const qreal top = m_tops[page] - m_scroll;
    const qreal h = m_tops[page + 1] - m_tops[page] - m_gap;
    return QRect(QPoint((width() - w) / 2, qRound(top)), QSize(w, qRound(h)));
}

QRect DualPageWindow::continuousRetryRect(int page) const {
    if (!m_continuous || page < 0 || page >= m_paths.size() || !m_failed.contains(pagePath(page))) return {};
    const QRect strip = continuousPageRect(page);
    return QRect(strip.right() - 16 - 64, strip.center().y() - 14, 64, 28);
}

void DualPageWindow::requestContinuousPages() {
    const int n = int(m_paths.size());
    if (m_closeWhenIdle || m_tops.size() != n + 1 || n == 0) return;
    const qreal top = m_scroll, bottom = m_scroll + height();
    int first = int(std::upper_bound(m_tops.cbegin(), m_tops.cend() - 1, top) - m_tops.cbegin()) - 1;
    first = qBound(0, first, n - 1);
    int last = first;
    while (last + 1 < n && m_tops[last + 1] < bottom) ++last;
    const auto wanted = [this](int page) {
        return page >= 0 && page < m_paths.size() && !m_contImages.contains(page)
            && !m_failed.contains(m_paths.at(page));
    };
    QStringList primary, neighbors;
    for (int i = first; i <= last; ++i)
        if (wanted(i)) primary << m_paths.at(i);
    for (int i : {last + 1, last + 2, first - 1, last + 3})
        if (wanted(i)) neighbors << m_paths.at(i);
    // 离视口远的页放掉(解码缓存里可能还在,回滚时取得快)。
    for (auto it = m_contImages.begin(); it != m_contImages.end();) {
        if (it.key() < first - 3 || it.key() > last + 5) {
            m_contScaled.remove(it.key());
            it = m_contImages.erase(it);
        } else {
            ++it;
        }
    }
    if (!primary.isEmpty() || !neighbors.isEmpty()) m_loader->request(primary, neighbors);
}

void DualPageWindow::paintContinuous(QPainter& p) {
    const int n = int(m_paths.size());
    if (m_tops.size() != n + 1) return;
    const qreal dpr = devicePixelRatioF();
    const int w = columnWidth();
    if (w != m_contScaledWidth || !qFuzzyCompare(dpr, m_contScaledDpr)) {
        m_contScaled.clear();
        m_contScaledWidth = w;
        m_contScaledDpr = dpr;
    }
    for (int i = 0; i < n; ++i) {
        const QRect r = continuousPageRect(i);
        if (r.bottom() < 0) continue;
        if (r.top() > height()) break;
        if (m_failed.contains(m_paths.at(i))) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 122, 92, 31));
            p.drawRoundedRect(r, 6, 6);
            p.setFont(uiFont(13));
            p.setPen(QColor(0xFF, 0x7A, 0x5C));
            p.drawText(r.adjusted(16, 0, -96, 0), Qt::AlignVCenter | Qt::AlignLeft,
                       qtTrId("第 %1 页无法显示，已跳过（%2）").arg(i + 1).arg(QFileInfo(m_paths.at(i)).fileName()));
            const QRect retry = continuousRetryRect(i);
            p.setFont(uiFont(13, QFont::DemiBold));
            p.setPen(m_accent.isValid() ? m_accent : kInk);
            p.drawText(retry, Qt::AlignCenter, qtTrId("重试"));
            continue;
        }
        const QImage image = m_contImages.value(i);
        if (image.isNull()) {   // 还没解出来:素纸 + 页码
            p.fillRect(r, QColor(255, 255, 255, 14));
            p.setFont(monoFont(13));
            p.setPen(kInkMuted);
            p.drawText(r, Qt::AlignCenter, QString::number(i + 1));
            continue;
        }
        QPixmap& scaled = m_contScaled[i];
        if (scaled.isNull()) {
            scaled = QPixmap::fromImage(image.scaled(r.size() * dpr, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
            scaled.setDevicePixelRatio(dpr);
        }
        p.drawPixmap(r.topLeft(), scaled);
    }
    if (m_idle) return;
    // 右缘位置条(设计 B8-T1):细轨 + 当前位置 + 「12 / 42」。
    const qreal maxScroll = qMax<qreal>(1, m_tops[n] + kBotBar - height());
    const QRect track(width() - 10, kTopBar + 12, 3, height() - kTopBar - kBotBar - 24);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(242, 242, 244, 46));
    p.drawRoundedRect(track, 1.5, 1.5);
    const int thumbY = track.top() + qRound((track.height() - 28) * (m_scroll / maxScroll));
    p.setBrush(m_accent.isValid() ? m_accent : kInk);
    p.drawRoundedRect(QRect(track.left(), thumbY, 3, 28), 1.5, 1.5);
    const QString pos = QStringLiteral("%1 / %2").arg(continuousPage() + 1).arg(n);
    p.setFont(monoFont(11));
    const QRect label(track.left() - 12 - p.fontMetrics().horizontalAdvance(pos) - 12, thumbY + 2, 0, 24);
    const QRect pill = label.adjusted(0, 0, p.fontMetrics().horizontalAdvance(pos) + 12, 0);
    p.setBrush(QColor(18, 20, 23, 204));
    p.drawRoundedRect(pill, 12, 12);
    p.setPen(kInk);
    p.drawText(pill, Qt::AlignCenter, pos);
}

void DualPageWindow::wheelEvent(QWheelEvent* e) {
    if (!m_continuous) {
        QWidget::wheelEvent(e);
        return;
    }
    poke();
    scrollContinuousBy(-e->angleDelta().y());
    e->accept();
}

void DualPageWindow::poke() {
    if (m_idle) { m_idle = false; syncChrome(); update(); }
    unsetCursor();                                       // 退出 idle：恢复光标
    if (m_idleTimer) m_idleTimer->start();
}

void DualPageWindow::persist() {
    if (!m_config) return;
    m_config->set(QString::fromUtf8(kKeyDir),
                  m_ctrl->direction() == ReadDir::RTL ? QStringLiteral("rtl") : QStringLiteral("ltr"));
    m_config->set(QString::fromUtf8(kKeyCover), m_ctrl->coverAlone());
    m_config->set(QString::fromUtf8(kKeySingle), m_ctrl->singlePage());
    m_config->sync();
}

// 「上次读到」:按压缩包路径的散列记一张小表(路径不直接当键:/ 会被当分组、\ 进 INI 会被转义)。
void DualPageWindow::rememberLastRead() {
    if (!m_config || m_bookPath.isEmpty()) return;
    QJsonObject map = readLastReadMap(m_config);
    const QString key = lastReadKeyFor(m_bookPath);
    const int page = m_continuous ? continuousPage() : m_ctrl->currentSpread().left;
    if (page > 0) {
        map.insert(key, QJsonObject{{QStringLiteral("p"), page},
                                    {QStringLiteral("t"), QDateTime::currentMSecsSinceEpoch()}});
    } else {
        map.remove(key);   // 停在封面 = 没读,或者读完回到了开头
    }
    while (map.size() > kLastReadCap) {
        QString oldest;
        qint64 oldestT = std::numeric_limits<qint64>::max();
        for (auto it = map.constBegin(); it != map.constEnd(); ++it) {
            const qint64 t = it.value().toObject().value(QStringLiteral("t")).toInteger();
            if (t < oldestT) { oldestT = t; oldest = it.key(); }
        }
        map.remove(oldest);
    }
    m_config->set(QString::fromUtf8(kKeyLastRead),
                  QString::fromUtf8(QJsonDocument(map).toJson(QJsonDocument::Compact)));
    m_config->sync();
}

DualPageWindow::LastRead DualPageWindow::lastRead(janus::base::IConfigStore* config,
                                                  const QString& archivePath) {
    LastRead out;
    if (!config || archivePath.isEmpty()) return out;
    const QJsonObject entry = readLastReadMap(config).value(lastReadKeyFor(archivePath)).toObject();
    if (entry.isEmpty()) return out;
    out.page = entry.value(QStringLiteral("p")).toInt(-1);
    out.when = QDateTime::fromMSecsSinceEpoch(entry.value(QStringLiteral("t")).toInteger());
    return out;
}

}  // namespace janus::ui
