#include <QCoreApplication>
#include "StateView.h"

#include <QStorageInfo>

#include "BrandLogo.h"
#include "janus/base/ByteSizeFormat.h"
#include "janus/base/ConfigStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IImageSource.h"
#include "janus/core/ImageAttributes.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IconRepository.h"
#include "ThumbnailLoader.h"
#include "UiPerf.h"
#include <QElapsedTimer>
#include <QEvent>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QPointer>
#include <QScrollArea>
#include <QSet>
#include <QStackedWidget>
#include <QStyle>
#include <QThreadPool>
#include <QTimerEvent>
#include <QVBoxLayout>
#include <cmath>

namespace janus::ui {
using namespace janus::uikit;

namespace {
// 把居中内容页包进透明滚动壳:窗口够高时内容照旧居中,窗口过矮时改为滚动而非
// 裁切(F21 手测:encrypted.rar 错误页在矮窗下按钮/错误盒被切)。widgetResizable
// 让内容随视口拉伸,内容最小高超过视口才出竖向滚动条;背景透明以露出 StateView
// paintEvent 的不透明主题底。
QWidget* wrapScroll(QWidget* content) {
    auto* sa = new QScrollArea;
    sa->setObjectName(QStringLiteral("stateScroll"));
    sa->setFrameShape(QFrame::NoFrame);
    sa->setWidgetResizable(true);
    sa->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sa->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    sa->viewport()->setAutoFillBackground(false);
    sa->setStyleSheet(QStringLiteral(
        "#stateScroll,#stateScroll>QWidget{background:transparent;}"));
    sa->setWidget(content);
    return sa;
}

// 终审修正(高/中1):StateView 的阻塞式文件系统探测(recent 可达性
// 预检、加载统计 stat)独立小池——并发 2 不占全局池;有意泄漏:
// QThreadPool 析构 waitForDone 会被挂死的网络盘探测卡住,进程退出
// 不得等待(同 FolderTreePanel::storageProbePool 先例)。
QThreadPool& stateProbePool() {
    static QThreadPool* pool = [] {
        auto* p = new QThreadPool;
        p->setMaxThreadCount(2);
        return p;
    }();
    return *pool;
}

// 确认轮中2:加载统计 stat 独立于预检池——两条挂死的 UNC 探测不再
// 连带饿死统计行回填(故障域解耦;同样有意泄漏)。并发 2 容一条挂死
// 仍可服务;两条同时挂死则统计行降级为「正在解码…」无大小(探测不可
// 取消的本质极限,记录在案;不影响功能正确性)。
QThreadPool& stateStatPool() {
    static QThreadPool* pool = [] {
        auto* p = new QThreadPool;
        p->setMaxThreadCount(2);
        return p;
    }();
    return *pool;
}

// 片5(设计 .formats):格式药丸清单——按注册表实际支持的扩展名归组
// (RAW 族并一枚,设计顺序),不再硬编码假可用;registry 缺席/为空时
// 回退设计清单(纯展示兜底)。扩展名口径:小写无点(registry 契约)。
QStringList formatChipLabels(janus::core::IImageSourceRegistry* reg) {
    struct Grp { const char* label; QStringList exts; };
    static const QList<Grp> kGroups{
        {"JPG",  {QStringLiteral("jpg"), QStringLiteral("jpeg")}},
        {"PNG",  {QStringLiteral("png"), QStringLiteral("apng")}},
        {"WebP", {QStringLiteral("webp")}},
        {"GIF",  {QStringLiteral("gif")}},
        {"TIFF", {QStringLiteral("tif"), QStringLiteral("tiff")}},
        {"BMP",  {QStringLiteral("bmp")}},
        {"HEIC", {QStringLiteral("heic"), QStringLiteral("heif")}},
        {"AVIF", {QStringLiteral("avif")}},
        {"JXL",  {QStringLiteral("jxl")}},
        // 终审低1:补齐内建实际支持的组(SVG/JXR/DDS),保住「实际支持」
        // 语义不漏报。
        {"SVG",  {QStringLiteral("svg"), QStringLiteral("svgz")}},
        {"JXR",  {QStringLiteral("jxr"), QStringLiteral("wdp"),
                  QStringLiteral("hdp")}},
        {"DDS",  {QStringLiteral("dds")}},
        {"RAW",  janus::core::rawExtensions()},
    };
    // registry 缺席(纯展示场景)才回退设计清单;注册表在而交集空时如实
    // 显示空——终审低1:空交集回退全清单是假能力。
    QStringList out;
    if (!reg) {
        for (const auto& g : kGroups) out << QLatin1String(g.label);
        return out;
    }
    QSet<QString> have;
    const QStringList supported = reg->supportedExtensions();
    for (const QString& e : supported) have.insert(e.toLower());
    for (const auto& g : kGroups)
        for (const QString& e : g.exts)
            if (have.contains(e)) { out << QLatin1String(g.label); break; }
    return out;
}

// 片3(设计 .rchip .th):26×18 圆角(3px)缩略块——cover 裁中填满 +
// hairline 内描边;按 DPR 出物理像素图防糊。
QPixmap chipThumb(const QImage& img, qreal dpr, const QColor& outline) {
    const QSize phys(qRound(26 * dpr), qRound(18 * dpr));
    QPixmap pm(phys);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(0, 0, 26, 18), 3, 3);
    p.setClipPath(clip);
    const QImage cover = img.scaled(phys, Qt::KeepAspectRatioByExpanding,
                                    Qt::SmoothTransformation);
    QImage cropped = cover.copy((cover.width() - phys.width()) / 2,
                                (cover.height() - phys.height()) / 2,
                                phys.width(), phys.height());
    cropped.setDevicePixelRatio(dpr);
    p.drawImage(QPointF(0, 0), cropped);
    p.setClipping(false);
    p.setPen(QPen(outline, 1));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(QRectF(0.5, 0.5, 25, 17), 3, 3);
    p.end();
    return pm;
}
}  // namespace

// 片1(设计 .load-preview):280×187 渐变占位块——装饰性硬编码色(同网格
// 徽标先例),圆角 9 + 主题 hairline 描边。设计的 blur(6px) 省略:平滑渐变
// 模糊前后视觉几乎一致,而控件级 blur 需 QGraphicsEffect,与 render()/快照
// 管线交互不稳(记录在案偏差)。
class LoadPreview : public QWidget {
public:
    explicit LoadPreview(QWidget* p = nullptr) : QWidget(p) {
        setObjectName(QStringLiteral("stateLoadPreview"));
    }
    void setOutline(const QColor& c) { m_outline = c; update(); }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        QLinearGradient g(r.topLeft(), r.bottomRight());   // ≈设计 118°
        g.setColorAt(0.0, QColor(0x4f, 0xb4, 0xce));
        g.setColorAt(0.55, QColor(0xa9, 0xc3, 0xcb));
        g.setColorAt(1.0, QColor(0xd7, 0x7e, 0xa6));
        p.setPen(QPen(m_outline, 1));
        p.setBrush(g);
        p.drawRoundedRect(r, 9, 9);
    }
private:
    QColor m_outline{0xd8, 0xdb, 0xe0};
};

// 片1(设计 .spinner):52px conic 环——90° accent 弧、环厚 8px、0.9s/圈。
// 仅可见时驱动(show 启定时器 hide 即停,不后台空转);无 Q_OBJECT,走
// timerEvent 免 moc。
class LoadSpinner : public QWidget {
public:
    explicit LoadSpinner(QWidget* p = nullptr) : QWidget(p) { setFixedSize(52, 52); }
    void setColor(const QColor& c) { m_color = c; update(); }
    qreal angleForTest() const { return m_angle; }
protected:
    void showEvent(QShowEvent* e) override {
        QWidget::showEvent(e);
        if (!m_timer) { m_clock.start(); m_timer = startTimer(33); }
    }
    void hideEvent(QHideEvent* e) override {
        QWidget::hideEvent(e);
        if (m_timer) { killTimer(m_timer); m_timer = 0; }
    }
    void timerEvent(QTimerEvent* e) override {
        if (e->timerId() != m_timer) { QWidget::timerEvent(e); return; }
        // 复核低2:按真实流逝时间取角度(360°/0.9s)——GUI 忙碌合并
        // timer 事件时周期不漂移,始终 0.9s/圈。
        m_angle = std::fmod(m_clock.elapsed() * (360.0 / 900.0), 360.0);
        update();
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(m_color, 8, Qt::SolidLine, Qt::FlatCap));
        // Qt 弧角单位 1/16°、逆时针为正;取负角=设计的顺时针旋转。
        p.drawArc(QRectF(4, 4, 44, 44), int(-m_angle * 16), -90 * 16);
    }
private:
    QColor m_color{0x00, 0x95, 0xb7};
    qreal  m_angle = 0;
    int    m_timer = 0;
    QElapsedTimer m_clock;   // 复核低2:真实时间驱动
};

// 片2(设计 .state-ic):92px 圆徽标——surface 底 hairline 边 + 40px
// IconRepository 描边图标(路线图点名:emoji/文字 → SVG 图标复用);可选
// 右下 26px 圆角标(内含 14px 小图标,设计 emptyf 的 folder+search)。
class StateBadge : public QWidget {
public:
    explicit StateBadge(QWidget* p = nullptr) : QWidget(p) { setFixedSize(92, 92); }
    void configure(const QString& icon, const QColor& iconColor,
                   const QColor& border, const QColor& fill) {
        m_icon = icon; m_iconColor = iconColor; m_border = border; m_fill = fill;
        update();
    }
    void setCornerBadge(const QString& icon, const QColor& iconColor,
                        const QColor& border) {
        m_badgeIcon = icon; m_badgeIconColor = iconColor; m_badgeBorder = border;
        update();
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(m_border, 1));
        p.setBrush(m_fill);
        p.drawEllipse(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));
        if (!m_icon.isEmpty())
            p.drawPixmap(QRect((width() - 40) / 2, (height() - 40) / 2, 40, 40),
                         IconRepository::pixmap(m_icon, m_iconColor, 40,
                                                devicePixelRatioF()));
        if (!m_badgeIcon.isEmpty()) {
            // 设计 badge right/bottom -2px 外溢;固定尺寸件内收到界内,
            // 与主圆边缘交叠的观感一致。
            const QRectF b(width() - 26.5, height() - 26.5, 26, 26);
            p.setPen(QPen(m_badgeBorder, 1));
            p.setBrush(m_fill);
            p.drawEllipse(b);
            p.drawPixmap(QRect(int(b.x()) + 6, int(b.y()) + 6, 14, 14),
                         IconRepository::pixmap(m_badgeIcon, m_badgeIconColor,
                                                14, devicePixelRatioF()));
        }
    }
private:
    QString m_icon, m_badgeIcon;
    QColor  m_iconColor{0x89, 0x8d, 0x91}, m_badgeIconColor{0x89, 0x8d, 0x91};
    QColor  m_border{0xdc, 0xde, 0xe0}, m_badgeBorder{0xdc, 0xde, 0xe0};
    QColor  m_fill{Qt::white};
};

StateView::StateView(janus::core::ICoreContext* ctx, QWidget* parent)
    : QWidget(parent), m_ctx(ctx) {
    setObjectName(QStringLiteral("stateView"));
    m_stack = new QStackedWidget(this);
    // 轻量骨架页保持可查(如 MainWindowStatusBarTest 预取 #stateErrBox、Linux CSD 装
    // #stateScroll 边缘过滤)；高开销的 16 MiB 品牌 Logo 解码(BrandLogo::paintEvent)、
    // ThumbnailLoader 线程池(ensureRecentThumbs)与 13 枚 SVG 图标重染 + 4.5 KB QSS
    // 抛光(ensureThemeApplied)全部推迟到首次真正展示状态页时执行。
    m_welcome = wrapScroll(buildWelcomePage());
    m_loading = wrapScroll(buildLoadingPage());
    m_error   = wrapScroll(buildErrorPage());
    m_emptyFolder = wrapScroll(buildEmptyFolderPage());
    m_message = wrapScroll(buildMessagePage());
    m_stack->addWidget(m_welcome);
    m_stack->addWidget(m_loading);
    m_stack->addWidget(m_error);
    m_stack->addWidget(m_emptyFolder);
    m_stack->addWidget(m_message);

    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->addWidget(m_stack);

    applyTheme();
    hide();
}

void StateView::ensureRecentThumbs() {
    if (m_recentThumbs || !m_ctx || !m_ctx->imageSources()) return;
    // 片3:最近 chips 独立缩略解码器(≤6 张小图,失败静默保持文字药丸)。
    m_recentThumbs = new ThumbnailLoader(m_ctx->imageSources(), this);
    // Distinguish welcome-chip workers from the filmstrip's shared loader
    // events without changing the loader or plugin interfaces.
    perf::setContext(m_recentThumbs, perf::newContext());
    base::perfInstant("ui.state_view.recent_loader", perf::context(m_recentThumbs));
    connect(m_recentThumbs, &ThumbnailLoader::ready, this,
            [this](const QString& path, const QImage& img) {
                if (!m_recentRow || img.isNull() || !m_recentProbeActive
                    || !recentThumbnailsVisible()) return;
                for (int i = 0; i < m_recentRow->count(); ++i) {
                    auto* chip = qobject_cast<QPushButton*>(
                        m_recentRow->itemAt(i)->widget());
                    if (!chip
                        || chip->property("statePath").toString() != path)
                        continue;
                    chip->setIcon(QIcon(chipThumb(
                        img, devicePixelRatioF(), m_chipOutline)));
                    return;
                }
            });
}

void StateView::ensureThemeApplied() {
    if (m_themeApplied) return;
    m_themeApplied = true;
    m_applyingTheme = true;
    applyTheme();
    m_applyingTheme = false;
}

StateView::~StateView() {
    // QObject's child destruction does not dispatch Hide back to this class.
    // Mark queued probes obsolete while this token and loader are still alive;
    // never join the independent pool or wait for an opaque filesystem stat.
    cancelRecentThumbnailDemand();
}

QWidget* StateView::buildWelcomePage() {
    auto* page = new QWidget(this);
    auto* col = new QVBoxLayout(page);
    col->setAlignment(Qt::AlignCenter);
    col->setSpacing(8);

    // 欢迎页品牌标志:金属版 Logo(设计 Main 空窗口 120×120;≥64px 用金属版)。
    m_logo = new BrandLogo(BrandLogo::Variant::Metal, 120, page);
    m_logo->setObjectName(QStringLiteral("stateLogo"));
    col->addWidget(m_logo, 0, Qt::AlignHCenter);

    auto* title = new QLabel(qtTrId("打开图片，开始浏览"), page);
    title->setObjectName(QStringLiteral("stateTitle"));
    title->setAlignment(Qt::AlignCenter);
    col->addWidget(title);

    auto* sub = new QLabel(qtTrId("极简看图内核 · 秒开、流畅、不崩。能力按需浮现。"), page);
    sub->setObjectName(QStringLiteral("stateSubtitle"));
    sub->setAlignment(Qt::AlignCenter);
    col->addWidget(sub);

    auto* modePrompt = new QFrame(page);
    modePrompt->setObjectName(QStringLiteral("stateDailyModePrompt"));
    m_dailyModePrompt = modePrompt;
    modePrompt->setFixedWidth(460);
    auto* modeCol = new QVBoxLayout(modePrompt);
    modeCol->setContentsMargins(18, 14, 18, 14);
    modeCol->setSpacing(6);
    auto* modeTitle = new QLabel(qtTrId("选择使用模式"), modePrompt);
    modeTitle->setObjectName(QStringLiteral("stateDailyModeTitle"));
    modeTitle->setAlignment(Qt::AlignCenter);
    modeCol->addWidget(modeTitle);
    auto* modeDescription = new QLabel(
        qtTrId("先从日常看图开始：打开、浏览和按需编辑。"), modePrompt);
    modeDescription->setObjectName(QStringLiteral("stateDailyModeDescription"));
    modeDescription->setAlignment(Qt::AlignCenter);
    modeDescription->setWordWrap(true);
    modeCol->addWidget(modeDescription);
    auto* modeButtons = new QHBoxLayout;
    modeButtons->setSpacing(8);
    m_dailyModeStart = new QPushButton(qtTrId("开始使用日常看图"), modePrompt);
    m_dailyModeStart->setObjectName(QStringLiteral("stateDailyModeStart"));
    m_dailyModeStart->setDefault(true);
    m_dailyModeSkip = new QPushButton(qtTrId("暂时跳过"), modePrompt);
    m_dailyModeSkip->setObjectName(QStringLiteral("stateDailyModeSkip"));
    modeButtons->addStretch(1);
    modeButtons->addWidget(m_dailyModeStart);
    modeButtons->addWidget(m_dailyModeSkip);
    modeButtons->addStretch(1);
    modeCol->addLayout(modeButtons);
    // 定宽卡片必须带对齐标志:列宽取最宽子项(最近 chips 行),无标志会贴列左缘。
    col->addWidget(modePrompt, 0, Qt::AlignHCenter);
    connect(m_dailyModeStart, &QPushButton::clicked, this, [this] {
        setDailyModePromptVisible(false);
        emit dailyModeSelected();
    });
    connect(m_dailyModeSkip, &QPushButton::clicked, this, [this] {
        setDailyModePromptVisible(false);
        emit usageModeSkipped();
    });

    auto* drop = new QFrame(page);
    drop->setObjectName(QStringLiteral("stateDropzone"));
    m_dropzone = drop;
    drop->setFixedWidth(460);   // 设计 .dropzone 460px(窗口最小宽之上)
    auto* dcol = new QVBoxLayout(drop);
    dcol->setContentsMargins(24, 22, 24, 22);
    dcol->setSpacing(12);
    // 片4(设计):44px inbox 图标(dragOver 时转 accent,applyTheme 染)。
    m_dropIcon = new QLabel(drop);
    m_dropIcon->setObjectName(QStringLiteral("stateDropIcon"));
    m_dropIcon->setAlignment(Qt::AlignCenter);
    dcol->addWidget(m_dropIcon);
    auto* dropHint = new QLabel(
        qtTrId("把图片或文件夹拖到这里，或点击<b>选择</b>"), drop);
    dropHint->setObjectName(QStringLiteral("stateSubtitle"));
    dropHint->setTextFormat(Qt::RichText);
    dropHint->setAlignment(Qt::AlignCenter);
    dcol->addWidget(dropHint);
    auto* drow = new QHBoxLayout;
    drow->setSpacing(10);
    dcol->addLayout(drow);
    auto* openBtn = new QPushButton(qtTrId("打开文件…"), drop);
    openBtn->setObjectName(QStringLiteral("stateOpenBtn"));
    openBtn->setDefault(true);   // 复用全局 QSS 的 :default 主色
    auto* openDirBtn = new QPushButton(qtTrId("打开文件夹…"), drop);
    openDirBtn->setObjectName(QStringLiteral("stateOpenFolderBtn"));
    drow->addStretch(1);
    drow->addWidget(openBtn);
    drow->addWidget(openDirBtn);
    drow->addStretch(1);
    col->addSpacing(8);
    col->addWidget(drop, 0, Qt::AlignHCenter);
    connect(openBtn, &QPushButton::clicked, this, &StateView::openRequested);
    connect(openDirBtn, &QPushButton::clicked, this, &StateView::openFolderRequested);

    auto* recentWrap = new QWidget(page);
    recentWrap->setObjectName(QStringLiteral("stateRecentWrap"));
    auto* rcol = new QVBoxLayout(recentWrap);
    rcol->setContentsMargins(0, 14, 0, 0);
    rcol->setSpacing(8);
    // 片3(设计 .rl):标题行=15px clock 图标 + 11px faint 文字。
    auto* rlRow = new QWidget(recentWrap);
    auto* rlLay = new QHBoxLayout(rlRow);
    rlLay->setContentsMargins(0, 0, 0, 0);
    rlLay->setSpacing(6);
    rlLay->setAlignment(Qt::AlignCenter);
    m_recentClock = new QLabel(rlRow);
    m_recentClock->setObjectName(QStringLiteral("stateRecentClock"));
    auto* rl = new QLabel(qtTrId("最近打开"), rlRow);
    rl->setObjectName(QStringLiteral("stateRecentTitle"));
    rlLay->addWidget(m_recentClock);
    rlLay->addWidget(rl);
    rcol->addWidget(rlRow);
    auto* rowHost = new QWidget(recentWrap);
    m_recentRow = new QHBoxLayout(rowHost);
    m_recentRow->setContentsMargins(0, 0, 0, 0);
    m_recentRow->setSpacing(8);
    m_recentRow->setAlignment(Qt::AlignCenter);
    rcol->addWidget(rowHost);
    col->addWidget(recentWrap);
    recentWrap->setVisible(false);   // 无最近时隐藏（rebuildRecentChips 控制）
    return page;
}

QWidget* StateView::buildLoadingPage() {
    // 片1(设计 .load-card):预览块+居中 conic 环 → 文件名 → 统计行 →
    // 进度条 → ghost 取消,间距按设计 20/6/16/22。
    auto* page = new QWidget(this);
    auto* col = new QVBoxLayout(page);
    col->setAlignment(Qt::AlignCenter);
    col->setSpacing(0);

    auto* wrap = new QWidget(page);
    wrap->setObjectName(QStringLiteral("stateLoadWrap"));
    wrap->setFixedSize(280, 187);   // 设计 280px 宽 · 3:2
    m_loadPreview = new LoadPreview(wrap);
    m_loadPreview->setGeometry(0, 0, 280, 187);
    m_spinner = new LoadSpinner(wrap);
    m_spinner->setObjectName(QStringLiteral("stateSpinner"));
    m_spinner->move((280 - 52) / 2, (187 - 52) / 2);
    col->addWidget(wrap, 0, Qt::AlignHCenter);

    col->addSpacing(20);
    m_loadName = new QLabel(page);
    m_loadName->setObjectName(QStringLiteral("stateLoadName"));
    m_loadName->setAlignment(Qt::AlignCenter);
    col->addWidget(m_loadName);

    col->addSpacing(6);
    m_loadStat = new QLabel(qtTrId("正在解码…"), page);
    m_loadStat->setObjectName(QStringLiteral("stateLoadStat"));
    m_loadStat->setAlignment(Qt::AlignCenter);
    col->addWidget(m_loadStat);

    col->addSpacing(16);
    auto* busy = new QProgressBar(page);
    busy->setObjectName(QStringLiteral("stateBusy"));
    busy->setRange(0, 0);        // 不确定忙碌态（无真实进度，避免伪造百分比）
    busy->setTextVisible(false);
    busy->setFixedSize(280, 5);  // 设计 .progress 280×5 pill
    col->addWidget(busy, 0, Qt::AlignHCenter);

    auto* cancel = new QPushButton(qtTrId("取消"), page);
    cancel->setObjectName(QStringLiteral("stateCancelBtn"));
    cancel->setCursor(Qt::PointingHandCursor);
    connect(cancel, &QPushButton::clicked, this, &StateView::cancelRequested);
    col->addSpacing(22);
    col->addWidget(cancel, 0, Qt::AlignHCenter);
    return page;
}

QWidget* StateView::buildErrorPage() {
    auto* page = new QWidget(this);
    auto* col = new QVBoxLayout(page);
    col->setAlignment(Qt::AlignCenter);
    col->setSpacing(10);

    // 片2:圆形 state-ic 徽标(image-off,danger 染色,applyTheme 配色)。
    m_errBadge = new StateBadge(page);
    m_errBadge->setObjectName(QStringLiteral("stateErrorBadge"));
    col->addWidget(m_errBadge, 0, Qt::AlignHCenter);
    col->addSpacing(12);   // 与 spacing 10 合成设计 margin-bottom 22

    auto* title = new QLabel(qtTrId("无法显示这张图片"), page);
    title->setObjectName(QStringLiteral("stateErrorTitle"));
    title->setAlignment(Qt::AlignCenter);
    col->addWidget(title);

    auto* desc = new QLabel(
        qtTrId("文件可能已损坏，或当前格式尚无对应解码插件。"), page);
    desc->setObjectName(QStringLiteral("stateSubtitle"));
    desc->setAlignment(Qt::AlignCenter);
    col->addWidget(desc);

    // B3-11:等宽路径胶囊(有路径时显示)。
    m_errPath = new QLabel(page);
    m_errPath->setObjectName(QStringLiteral("stateErrPath"));
    m_errPath->setTextFormat(Qt::PlainText);
    m_errPath->hide();
    col->addWidget(m_errPath, 0, Qt::AlignHCenter);

    m_errBox = new QLabel(page);
    m_errBox->setObjectName(QStringLiteral("stateErrBox"));
    m_errBox->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_errBox->setWordWrap(true);
    // 片5 快照定案:内距走 contentsMargins(QSS padding 不入 QLabel 高度
    // 口径);几何在 showError 里按文案显式计算——box 布局对「对齐项」按
    // sizeHint 分高、不回调 heightForWidth,隐式链折行必裁切(快照实证)。
    m_errBox->setContentsMargins(18, 12, 18, 12);
    col->addWidget(m_errBox, 0, Qt::AlignHCenter);

    auto* btnRow = new QHBoxLayout;
    btnRow->setSpacing(10);
    // B3-11:主按钮是「跳到下一张」(看不了就往下看),重试与其他程序是次要。
    auto* retry = new QPushButton(qtTrId("重试"), page);
    retry->setObjectName(QStringLiteral("stateRetryBtn"));
    retry->setProperty("stateRole", QStringLiteral("secondary"));
    auto* openWith = new QPushButton(qtTrId("用其他程序打开…"), page);
    openWith->setObjectName(QStringLiteral("stateOpenWithBtn"));
    auto* skip = new QPushButton(qtTrId("跳到下一张"), page);
    skip->setObjectName(QStringLiteral("stateSkipBtn"));
    skip->setProperty("stateRole", QStringLiteral("primary"));
    skip->setDefault(true);
    btnRow->addStretch(1);
    btnRow->addWidget(retry);
    btnRow->addWidget(openWith);
    btnRow->addWidget(skip);
    btnRow->addStretch(1);
    col->addSpacing(6);
    col->addLayout(btnRow);
    connect(retry, &QPushButton::clicked, this, &StateView::retryRequested);
    connect(openWith, &QPushButton::clicked, this, &StateView::openWithRequested);
    connect(skip, &QPushButton::clicked, this, &StateView::skipRequested);
    return page;
}

QWidget* StateView::buildEmptyFolderPage() {
    // 空文件夹整页态（设计 emptyf）：标题 + 路径 + 支持格式 chips + 动作。
    auto* page = new QWidget(this);
    auto* col = new QVBoxLayout(page);
    col->setAlignment(Qt::AlignCenter);
    col->setSpacing(10);

    // 片2:folder 徽标 + 右下 search 角标(设计 emptyf 的 state-ic)。
    m_emptyBadge = new StateBadge(page);
    m_emptyBadge->setObjectName(QStringLiteral("stateEmptyBadge"));
    m_emptyBadge->setCornerBadge(QStringLiteral("search"),
                                 QColor(0x89, 0x8d, 0x91),
                                 QColor(0xdc, 0xde, 0xe0));
    col->addWidget(m_emptyBadge, 0, Qt::AlignHCenter);
    col->addSpacing(12);

    auto* title = new QLabel(qtTrId("这个文件夹里没有图片"), page);
    title->setObjectName(QStringLiteral("stateTitle"));
    title->setAlignment(Qt::AlignCenter);
    col->addWidget(title);

    // 片5(设计):副行说明。
    auto* sub = new QLabel(
        qtTrId("未找到 JanusPic 可显示的图片文件。"), page);
    sub->setObjectName(QStringLiteral("stateSubtitle"));
    sub->setAlignment(Qt::AlignCenter);
    col->addWidget(sub);

    m_emptyPath = new QLabel(page);
    m_emptyPath->setObjectName(QStringLiteral("stateEmptyPath"));
    m_emptyPath->setTextFormat(Qt::PlainText);   // 路径纯文本,通用防御
    m_emptyPath->setAlignment(Qt::AlignCenter);
    col->addWidget(m_emptyPath);

    // 支持格式 chips——片5:改按注册表实际支持归组(不再硬编码假可用;
    // registry 缺席回退设计清单)。确认轮中3:补组后最多 13 枚,单行在
    // 窄窗(横滚关闭)会裁切——按每行 7 枚折行(行宽 ≈330px,矮于窄窗
    // 护栏;设计 .formats 本就 wrap)。
    auto* chipsHost = new QWidget(page);
    auto* chips = new QGridLayout(chipsHost);
    chips->setContentsMargins(0, 4, 0, 0);
    chips->setHorizontalSpacing(6);
    chips->setVerticalSpacing(6);
    const QStringList exts =
        formatChipLabels(m_ctx ? m_ctx->imageSources() : nullptr);
    constexpr int kPerRow = 7;
    for (int i = 0; i < exts.size(); ++i) {
        auto* chip = new QLabel(exts.at(i), chipsHost);
        chip->setObjectName(QStringLiteral("stateFormatChip"));
        chips->addWidget(chip, i / kPerRow, i % kPerRow, Qt::AlignCenter);
    }
    col->addWidget(chipsHost, 0, Qt::AlignHCenter);

    auto* btnRow = new QHBoxLayout;
    btnRow->setSpacing(10);
    auto* otherDir = new QPushButton(qtTrId("打开其他文件夹…"), page);
    otherDir->setObjectName(QStringLiteral("stateOtherFolderBtn"));
    otherDir->setProperty("stateRole", QStringLiteral("secondary"));
    auto* openFile = new QPushButton(qtTrId("打开文件…"), page);
    openFile->setObjectName(QStringLiteral("stateEmptyOpenBtn"));
    openFile->setProperty("stateRole", QStringLiteral("primary"));   // B3-11:主按钮
    openFile->setDefault(true);
    btnRow->addStretch(1);
    btnRow->addWidget(otherDir);
    btnRow->addWidget(openFile);
    btnRow->addStretch(1);
    col->addSpacing(6);
    col->addLayout(btnRow);
    connect(otherDir, &QPushButton::clicked, this, &StateView::openFolderRequested);
    connect(openFile, &QPushButton::clicked, this, &StateView::openRequested);
    return page;
}

// B3-11 不受支持 / 找不到 / 压缩包:徽标 + 标题 + 说明 + 路径胶囊 + 一行按钮(每次显示时重建)。
QWidget* StateView::buildMessagePage() {
    auto* page = new QWidget(this);
    auto* col = new QVBoxLayout(page);
    col->setAlignment(Qt::AlignCenter);
    col->setSpacing(10);
    m_msgBadge = new StateBadge(page);
    m_msgBadge->setObjectName(QStringLiteral("stateMessageBadge"));
    col->addWidget(m_msgBadge, 0, Qt::AlignHCenter);
    col->addSpacing(12);
    m_msgTitle = new QLabel(page);
    m_msgTitle->setObjectName(QStringLiteral("stateTitle"));
    m_msgTitle->setAlignment(Qt::AlignCenter);
    col->addWidget(m_msgTitle);
    m_msgBody = new QLabel(page);
    m_msgBody->setObjectName(QStringLiteral("stateSubtitle"));
    m_msgBody->setAlignment(Qt::AlignCenter);
    m_msgBody->setWordWrap(true);
    m_msgBody->setMaximumWidth(560);
    col->addWidget(m_msgBody, 0, Qt::AlignHCenter);
    m_msgPath = new QLabel(page);
    m_msgPath->setObjectName(QStringLiteral("stateErrPath"));
    m_msgPath->setTextFormat(Qt::PlainText);
    col->addWidget(m_msgPath, 0, Qt::AlignHCenter);
    m_msgButtons = new QHBoxLayout;
    m_msgButtons->setSpacing(10);
    col->addSpacing(6);
    col->addLayout(m_msgButtons);
    return page;
}

void StateView::showMessagePage(Kind kind, const QString& icon, bool warning, const QString& title,
                                const QString& body, const QString& path,
                                const QList<MessageButton>& buttons, bool danger) {
    m_kind = kind;
    updateRecentThumbnailDemand();
    m_msgIcon = icon;
    m_msgWarning = warning;
    m_msgDanger = danger;
    m_msgTitle->setText(title);
    m_msgBody->setText(body);
    m_msgBody->setVisible(!body.isEmpty());
    relayoutMessageBody();
    m_msgPath->setText(path);
    m_msgPath->setVisible(!path.isEmpty());
    while (QLayoutItem* it = m_msgButtons->takeAt(0)) {
        if (QWidget* w = it->widget()) w->deleteLater();
        delete it;
    }
    m_msgButtons->addStretch(1);
    for (const MessageButton& b : buttons) {
        auto* button = new QPushButton(b.text, m_message);
        button->setObjectName(b.objectName);
        button->setProperty("stateRole", b.primary ? QStringLiteral("primary")
                                                   : QStringLiteral("secondary"));
        button->setDefault(b.primary);
        connect(button, &QPushButton::clicked, this, b.act);
        m_msgButtons->addWidget(button);
    }
    m_msgButtons->addStretch(1);
    m_themeApplied = true;
    m_applyingTheme = true;
    applyTheme();   // 徽标语气色 + 新按钮样式
    m_applyingTheme = false;
    m_stack->setCurrentWidget(m_message);
    show(); raise();
}

namespace {
QString sizeText(const QString& path) {
    janus::base::BinarySizeFormatOptions opts;
    opts.mbDecimals = 1;
    opts.minUnitKb = true;
    opts.clampMinOneKb = true;
    opts.emptyOnNonPositive = true;
    opts.capAtMegabytes = true;
    return janus::base::formatBinaryDataSize(QFileInfo(path).size(), opts);
}
}  // namespace

void StateView::showUnsupported(const QString& fullPath) {
    const QFileInfo fi(fullPath);
    const QString size = sizeText(fullPath);
    showMessagePage(Kind::Unsupported, QStringLiteral("file-off"), true,
                    qtTrId("这个构建打不开 %1 文件").arg(fi.suffix().toUpper()),
                    QString(),
                    QDir::toNativeSeparators(fullPath) + (size.isEmpty() ? QString()
                                                          : QStringLiteral(" · ") + size),
                    {{qtTrId("用其他程序打开…"), QStringLiteral("stateMsgOpenWith"), false,
                      [this] { emit openWithRequested(); }},
                     {qtTrId("跳到下一张"), QStringLiteral("stateMsgSkip"), true,
                      [this] { emit skipRequested(); }}});
}

void StateView::showMissing(const QString& fullPath) {
    showMessagePage(Kind::Missing, QStringLiteral("file-off"), true, qtTrId("找不到这个文件"),
                    qtTrId("上次会话打开的图片已被移动、重命名或删除。"),
                    QDir::toNativeSeparators(fullPath),
                    {{qtTrId("打开所在文件夹"), QStringLiteral("stateMsgOpenFolder"), false,
                      [this, fullPath] { emit openContainingFolderRequested(fullPath); }},
                     {qtTrId("从最近列表移除"), QStringLiteral("stateMsgForget"), false,
                      [this, fullPath] { emit removeRecentRequested(fullPath); }},
                     {qtTrId("打开文件…"), QStringLiteral("stateMsgOpenFile"), true,
                      [this] { emit openRequested(); }}});
}

void StateView::showArchiveError(const QString& fullPath, ArchiveProblem problem,
                                 const ArchiveDetail& detail) {
    // 设计稿里的「JanusPic 不会尝试破解密码」「这不是文件损坏」与磁盘页的「打开存储设置」
    // (没有能改临时目录的设置页)不写;文件数只说「其他文件」,抽取器不分文件类型。
    const QString size = sizeText(fullPath);
    const QString path = QDir::toNativeSeparators(fullPath)
        + (size.isEmpty() ? QString() : QStringLiteral(" · ") + size);
    const MessageButton openWith{qtTrId("用其他程序打开…"), QStringLiteral("stateMsgOpenWith"), false,
                                 [this] { emit openWithRequested(); }};
    const MessageButton reveal{qtTrId("在资源管理器中显示"), QStringLiteral("stateMsgReveal"), false,
                               [this] { emit revealRequested(); }};
    const auto skip = [this](bool primary) {
        return MessageButton{qtTrId("跳到下一个"), QStringLiteral("stateMsgSkip"), primary,
                             [this] { emit skipRequested(); }};
    };
    const auto retry = [this](const QString& text, bool primary) {
        return MessageButton{text, QStringLiteral("stateMsgRetry"), primary, [this] { emit retryRequested(); }};
    };
    switch (problem) {
    case ArchiveProblem::Encrypted:
        showMessagePage(Kind::Archive, QStringLiteral("lock"), true, qtTrId("压缩包需要密码"), QString(), path,
                        {openWith, skip(true)});
        return;
    case ArchiveProblem::Corrupt:
        showMessagePage(Kind::Archive, QStringLiteral("file-off"), false, qtTrId("压缩包损坏或不完整"),
                        detail.brokenAt > 0
                            ? qtTrId("读到第 %1 个条目时数据中断。可能没有下载完整。").arg(detail.brokenAt)
                            : qtTrId("可能没有下载完整。"),
                        path, {retry(qtTrId("重新读取"), false), skip(true)},
                        /*danger=*/true);
        return;
    case ArchiveProblem::NoImages:
        showMessagePage(Kind::Archive, QStringLiteral("archive"), false, qtTrId("压缩包里没有可显示的图片"),
                        detail.otherFiles > 0 && detail.folders > 0
                            ? qtTrId("只找到 %1 个其他文件和 %2 个文件夹。").arg(detail.otherFiles).arg(detail.folders)
                        : detail.otherFiles > 0 ? qtTrId("只找到 %1 个其他文件。").arg(detail.otherFiles)
                        : detail.folders > 0 ? qtTrId("只找到 %1 个文件夹。").arg(detail.folders)
                                             : QString(),
                        path, {reveal, skip(true)});
        return;
    case ArchiveProblem::DiskFull: {
        // 抽取落在系统临时目录:报它所在磁盘的真实剩余。
        const QStorageInfo storage(QDir::tempPath());
        QString drive = QDir::toNativeSeparators(storage.rootPath());
        while (drive.size() > 2 && (drive.endsWith(QLatin1Char('\\')) || drive.endsWith(QLatin1Char('/'))))
            drive.chop(1);
        const qint64 freeBytes = storage.isValid() ? storage.bytesAvailable() : -1;
        const QString body = freeBytes >= 0
            ? qtTrId("临时目录所在的 %1 只剩 %2 MB。没有写入任何文件。")
                  .arg(drive).arg(freeBytes / (1024 * 1024))
            : qtTrId("没有写入任何文件。");
        showMessagePage(Kind::Archive, QStringLiteral("download"), true, qtTrId("磁盘空间不足，无法解压"), body,
                        path, {skip(false), retry(qtTrId("重试"), true)});
        return;
    }
    case ArchiveProblem::TooLarge:
        showMessagePage(Kind::Archive, QStringLiteral("archive"), true, qtTrId("压缩包超出可读取的上限"),
                        qtTrId("条目太多或解压后太大，为安全起见没有继续读取。"), path, {openWith, skip(true)});
        return;
    case ArchiveProblem::CantOpen:
        break;
    }
    showMessagePage(Kind::Archive, QStringLiteral("lock"), false, qtTrId("无法打开这个压缩包"),
                    qtTrId("文件可能正被其他程序占用，或者没有读取权限。"), path,
                    {reveal, retry(qtTrId("重试"), true)});
}

void StateView::rebuildRecentChips() {
    if (!m_recentRow || !m_themeApplied) return;
    m_recentChipsDirty = false;
    cancelRecentThumbnailDemand();
    while (QLayoutItem* it = m_recentRow->takeAt(0)) {
        if (QWidget* w = it->widget()) {
            // deleteLater() keeps rebuild re-entrancy safe, but it would leave
            // the old chip's QIcon backing alive until the next event turn.
            // Drop that GUI-side image reference synchronously; the bounded
            // six-chip row is then not briefly doubled while new chips are
            // assembled or while a directory switch is closing the page.
            if (auto* chip = qobject_cast<QPushButton*>(w)) chip->setIcon({});
            w->deleteLater();
        }
        delete it;
    }
    const int cap = 6;
    int n = 0;
    for (const QString& path : m_recentPaths) {
        if (n >= cap) break;
        auto* chip = new QPushButton(m_welcome);
        chip->setObjectName(QStringLiteral("stateRecentChip"));
        // 终审中2:长文件名 elide+上限宽,六个长名不再撑宽页面(tooltip
        // 已有全路径)。
        const QFontMetrics cfm = chip->fontMetrics();
        chip->setText(cfm.elidedText(QFileInfo(path).fileName(),
                                     Qt::ElideMiddle, 180));
        chip->setMaximumWidth(260);
        chip->setToolTip(path);
        chip->setCursor(Qt::PointingHandCursor);
        // 片3:26×18 缩略块位(loader ready 按 statePath 回填)。
        chip->setProperty("statePath", path);
        chip->setIconSize(QSize(26, 18));
        // 片5 快照目检修复:QSS 定制 padding 下 sizeHint 偏窄致文件名
        // 被截——按字宽+图宽+内距显式给最小宽(elide 后有界)。
        chip->setMinimumWidth(
            qMin(240, cfm.horizontalAdvance(chip->text()) + 26 + 4 + 20 + 8));
        connect(chip, &QPushButton::clicked, this, [this, path] { emit recentActivated(path); });
        m_recentRow->addWidget(chip);
        ++n;
    }
    if (QWidget* wrap = m_welcome->findChild<QWidget*>(QStringLiteral("stateRecentWrap")))
        wrap->setVisible(n > 0);
    updateRecentThumbnailDemand();
}

bool StateView::recentThumbnailsVisible() const {
    return m_kind == Kind::Welcome && isVisible() && m_welcome && m_welcome->isVisible();
}

void StateView::cancelRecentThumbnailDemand() {
    // Invalidate queued filesystem probes as well as queued/running decodes.
    // Completed chip icons remain bounded by the existing six-item row.
    if (m_recentProbeCancel) m_recentProbeCancel->store(true, std::memory_order_release);
    m_recentProbeCancel.reset();
    ++m_probeEpoch;
    m_probedOk.clear();
    if (m_recentThumbs && m_recentProbeActive) m_recentThumbs->clearPending();
    m_recentProbeActive = false;
}

void StateView::updateRecentThumbnailDemand() {
    if (!recentThumbnailsVisible()) {
        if (m_recentProbeActive) cancelRecentThumbnailDemand();
        return;
    }
    if (m_recentProbeActive || !m_recentThumbs || m_recentPaths.isEmpty()) return;
    m_recentProbeActive = true;
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    m_recentProbeCancel = cancel;
    // Hidden icons can be retained, but resuming a new existence check must not
    // show obsolete pixels indefinitely when a file has since disappeared.
    for (int i = 0; m_recentRow && i < m_recentRow->count(); ++i)
        if (auto* chip = qobject_cast<QPushButton*>(m_recentRow->itemAt(i)->widget()))
            chip->setIcon(QIcon());
    // 终审高:缩略请求前先后台预检存在性——死记录(拔盘/断连 UNC)不得
    // 进解码 worker,否则 ThumbnailLoader 析构 waitForDone 卡死关窗。
    // 单调 epoch + 每次可见需求恢复/重建全量重探,**无复用存在性缓存**——
    // 「曾经存在」不是以后重新解码的许可(拔盘后主题重建曾借缓存把死
    // 路径送回解码器);任何重建(含空列表)推进 epoch,旧回投一律丢,
    // ABA 不可能;失败路径下次显示/重建自然重探(移动盘重插即恢复)。逐路
    // 径独立任务(单任务串行会让一条离线 UNC 挡住后面本地文件)。
    // 尚未启动的探测可由 token 取消；已进入 opaque stat 则不可中断，
    // 挂死 UNC 最多占满并发 2 的探测池，
    // 此后 chips 缩略优雅降级为纯文字(不卡 UI/不卡退出;stat 已分池)。
    const quint64 epoch = ++m_probeEpoch;
    m_probedOk.clear();
    QPointer<StateView> guard(this);
    for (const QString& p : m_recentPaths.mid(0, 6)) {
        stateProbePool().start([guard, p, epoch, cancel] {
            // No QWidget/QPointer state is read on this worker. An already
            // executing opaque stat cannot be interrupted, but queued obsolete
            // probes stop before file I/O and its eventual result is discarded.
            if (cancel->load(std::memory_order_acquire)) return;
            const bool exists = QFileInfo::exists(p);
            if (cancel->load(std::memory_order_acquire) || !exists) return;
            QMetaObject::invokeMethod(
                QCoreApplication::instance(),
                [guard, p, epoch, cancel] {
                    if (cancel->load(std::memory_order_acquire)
                        || !guard || epoch != guard->m_probeEpoch
                        || !guard->m_recentThumbs || !guard->m_recentProbeActive
                        || !guard->recentThumbnailsVisible())
                        return;
                    if (guard->m_probedOk.contains(p)) return;   // 防御去重
                    guard->m_probedOk << p;
                    guard->m_recentThumbs->request(p, 64);
                },
                Qt::QueuedConnection);
        });
    }
}

void StateView::setRecentFiles(const QStringList& paths) {
    m_recentPaths = paths;
    m_recentChipsDirty = true;
    if (m_kind == Kind::Welcome && m_themeApplied) rebuildRecentChips();
}

void StateView::showWelcome() {
    ensureRecentThumbs();
    ensureThemeApplied();
    m_kind = Kind::Welcome;
    if (m_recentChipsDirty) rebuildRecentChips();
    bool onboardingDone = true;
    if (m_ctx && m_ctx->config()) {
        const auto* config = m_ctx->config();
        // 显式写过就听它的(设置 › 使用模式「重新显示模式选择页」会写 false);
        // 老配置没有这个键时,选过模式就算完成。
        const QVariant done = config->get(QStringLiteral("ui/usageModeOnboardingDone"));
        onboardingDone = done.isValid() ? done.toBool()
                                        : config->get(QStringLiteral("ui/usageMode")).isValid();
    }
    setDailyModePromptVisible(!onboardingDone);
    m_stack->setCurrentWidget(m_welcome);
    show(); raise();
    updateRecentThumbnailDemand();
}

void StateView::setDailyModePromptVisible(bool visible) {
    if (m_dailyModePrompt) m_dailyModePrompt->setVisible(visible);
}

bool StateView::dailyModePromptVisibleForTest() const {
    return m_dailyModePrompt && m_dailyModePrompt->isVisible();
}

void StateView::showLoading(const QString& fileName, const QString& fullPath) {
    ensureThemeApplied();
    m_kind = Kind::Loading;
    updateRecentThumbnailDemand();
    m_loadName->setText(fileName);
    // 片1 统计行:只展示底层可得的真实信息——文件大小;尺寸/进度须解码后
    // 才可知,不伪造。复核中1:元数据查询下线程池——UNC/断连网络盘的
    // QFileInfo 可能阻塞数秒,不得卡在 150ms 延迟回调所在的 GUI 线程;
    // 世代守卫丢弃换文件后的旧回投。0 字节是已知事实照常显示(复核低1)。
    if (m_loadStat) m_loadStat->setText(qtTrId("正在解码…"));
    const quint64 gen = ++m_statGen;
    if (!fullPath.isEmpty()) {
        QPointer<StateView> guard(this);
        // 终审中1:独立小池——快速切换断连 UNC 时旧查询占线程不再波及
        // 全局池;与 recent 预检分池(确认轮中2:故障域解耦);过期结果
        // 由世代守卫丢弃。
        stateStatPool().start([guard, fullPath, gen] {
            const QFileInfo fi(fullPath);
            const qint64 bytes = fi.exists() ? fi.size() : -1;
            QMetaObject::invokeMethod(
                QCoreApplication::instance(),
                [guard, gen, bytes] {
                    if (!guard || gen != guard->m_statGen || bytes < 0
                        || !guard->m_loadStat)
                        return;
                    guard->m_loadStat->setText(
                        qtTrId("正在解码 · %1")
                            .arg(QLocale().formattedDataSize(bytes)));
                },
                Qt::QueuedConnection);
        });
    }
    m_stack->setCurrentWidget(m_loading);
    show(); raise();
}
void StateView::showError(const QString& fileName, const QString& message,
                          const QString& fullPath) {
    ensureThemeApplied();
    m_kind = Kind::Error;
    updateRecentThumbnailDemand();
    // B3-11:路径胶囊 + 「原因 / 格式 / 大小」明细(无路径时退回「文件名 — 原因」)。
    if (m_errPath) {
        m_errPath->setText(QDir::toNativeSeparators(fullPath));
        m_errPath->setVisible(!fullPath.isEmpty());
    }
    if (fullPath.isEmpty()) {
        m_errBox->setText(QStringLiteral("%1 — %2").arg(fileName, message));
    } else {
        QStringList lines{qtTrId("原因") + QStringLiteral("  ") + message};
        const QString ext = QFileInfo(fullPath).suffix().toUpper();
        if (!ext.isEmpty()) lines << qtTrId("格式") + QStringLiteral("  ") + ext;
        const QString size = sizeText(fullPath);
        if (!size.isEmpty()) lines << qtTrId("大小") + QStringLiteral("  ") + size;
        m_errBox->setText(lines.join(QLatin1Char('\n')));
    }
    relayoutErrorBox();
    m_stack->setCurrentWidget(m_error);
    show(); raise();
}

// 盒子几何显式计算(见 buildErrorPage 注):先 ensurePolished 落 QSS
// 字体,再按限宽 524(=560-双侧 margin)折行边界定固定尺寸,含余量。
// 终审中3:字体/字号缩放变化后由 changeEvent 再次调用重算,不滞留旧几何。
void StateView::relayoutErrorBox() {
    if (!m_errBox || m_errBox->text().isEmpty()) return;
    m_errBox->ensurePolished();
    const QFontMetrics fm = m_errBox->fontMetrics();
    const QRect br = fm.boundingRect(QRect(0, 0, 524, 2000),
                                     Qt::TextWordWrap | Qt::AlignHCenter,
                                     m_errBox->text());
    m_errBox->setFixedSize(qMin(560, br.width() + 44), br.height() + 30);
}

// 同 relayoutErrorBox:box 布局按 sizeHint 给对齐项分高,而 QLabel 折行时的 sizeHint 会试
// 半宽折成两行、却只分到一行的高度,说明文字被上下裁掉(换字体后度量一变就露出来)。
void StateView::relayoutMessageBody() {
    if (!m_msgBody || m_msgBody->text().isEmpty()) return;
    m_msgBody->ensurePolished();
    const QRect br = m_msgBody->fontMetrics().boundingRect(
        QRect(0, 0, 560, 2000), Qt::TextWordWrap | Qt::AlignHCenter, m_msgBody->text());
    m_msgBody->setFixedSize(br.width() + 2, br.height());
}

void StateView::showEmptyFolder(const QString& dirPath) {
    ensureThemeApplied();
    m_kind = Kind::EmptyFolder;
    updateRecentThumbnailDemand();
    if (m_emptyPath) m_emptyPath->setText(dirPath);
    m_stack->setCurrentWidget(m_emptyFolder);
    show(); raise();
}

void StateView::clear() {
    m_kind = Kind::None;
    updateRecentThumbnailDemand();
    hide();
}

void StateView::setDropHover(bool on) {
    if (!m_dropzone) return;
    ensureThemeApplied();
    if (m_dropzone->property("dragOver").toBool() == on) return;
    m_dropzone->setProperty("dragOver", on);
    // 属性选择器变更须重抛光才生效。
    m_dropzone->style()->unpolish(m_dropzone);
    m_dropzone->style()->polish(m_dropzone);
    if (m_dropIcon)
        m_dropIcon->setPixmap(IconRepository::pixmap(
            QStringLiteral("inbox"), on ? m_accent : m_faint, 44,
            devicePixelRatioF()));
}

void StateView::applyTheme() {
    using janus::plugin::IThemeService;
    using janus::plugin::ThemeToken;
    auto* ts = (m_ctx && m_ctx->services())
                   ? m_ctx->services()->get<IThemeService>() : nullptr;
    QColor faint(0x8a, 0x8f, 0x98), hair(0xd8, 0xdb, 0xe0), danger(0xc0, 0x39, 0x2b),
           sunken(0xf1, 0xf2, 0xf4), surface(Qt::white),
           cyan(0x52, 0xe4, 0xfc),
           text(0x2b, 0x2f, 0x36), muted(0x5f, 0x64, 0x69),
           hoverc(0xee, 0xf0, 0xf2), active(0xe4, 0xe8, 0xeb),
           hairSoft(0xdc, 0xde, 0xe0), raised(Qt::white),
           accSoft(0xcf, 0xee, 0xf8), accLine(0x7f, 0xc3, 0xd9);
    if (ts) {
        faint   = ts->color(ThemeToken::TextFaint);
        hair    = ts->color(ThemeToken::HairlineStrong);
        danger  = ts->color(ThemeToken::Danger);
        sunken  = ts->color(ThemeToken::SurfaceSunken);
        surface = ts->color(ThemeToken::Surface);
        cyan    = ts->color(ThemeToken::AccentCyan);   // accent.fill(主按钮/进度块)
        text    = ts->color(ThemeToken::Text);
        muted   = ts->color(ThemeToken::TextMuted);
        hoverc  = ts->color(ThemeToken::SurfaceHover);
        active  = ts->color(ThemeToken::SurfaceActive);
        hairSoft = ts->color(ThemeToken::Hairline);
        raised   = ts->color(ThemeToken::SurfaceRaised);
        accSoft  = ts->color(ThemeToken::AccentCyanSoft);
        accLine  = ts->color(ThemeToken::AccentCyanLine);
    }
    m_bg = surface;   // 不透明底，遮住 ImageView 深色画布
    update();
    if (!m_themeApplied) return;
    // 强调字/图标/加载环用 accent.ink(青填充当图标只有 1.5:1)。
    const QColor ink = ts ? janus::uikit::chromeColor(janus::uikit::ChromeToken::AccentInk,
                                                     ts->mode())
                          : QColor(0x00, 0x72, 0xa8);
    if (m_spinner) m_spinner->setColor(ink);          // 片1:conic 环 accent
    if (m_loadPreview) m_loadPreview->setOutline(hair);
    // 片2:徽标配色——error 边=danger 30% 透明(设计 oklch …/0.3),
    // emptyf 用 faint 图标 + hairline 边。
    if (m_errBadge) {
        QColor errEdge = danger;
        errEdge.setAlphaF(0.3);
        m_errBadge->configure(QStringLiteral("image-off"), danger, errEdge,
                              surface);
    }
    if (m_emptyBadge) {
        m_emptyBadge->configure(QStringLiteral("folder"), faint, hair, surface);
        m_emptyBadge->setCornerBadge(QStringLiteral("search"), faint, hair);
    }
    if (m_msgBadge && !m_msgIcon.isEmpty()) {
        const bool toned = m_msgDanger || m_msgWarning;
        const QColor tone = m_msgDanger ? danger
            : (m_msgWarning && ts ? ts->color(ThemeToken::Warning) : faint);
        QColor edge = tone;
        edge.setAlphaF(0.3);
        m_msgBadge->configure(m_msgIcon, tone, toned ? edge : hair, surface);
    }
    // 片3:标题行 clock 图标随主题重染;缩略块描边色供 ready 回填用。
    if (m_recentClock)
        m_recentClock->setPixmap(IconRepository::pixmap(
            QStringLiteral("clock"), faint, 15, devicePixelRatioF()));
    m_chipOutline = hairSoft;
    // 片4:按钮三态 17px 图标(primary 随反白字,secondary/ghost muted)
    // 与 dropzone inbox 图标;dragOver 染色所需色存成员。
    m_accent = ink;
    m_faint  = faint;
    QColor onAccent(0xf8, 0xfd, 0xfe), accHover(0x00, 0x83, 0xa6),
           accPress(0x00, 0x71, 0x94);
    if (ts) {
        onAccent = ts->color(ThemeToken::TextOnAccent);
        accHover = ts->color(ThemeToken::AccentCyanHover);
        accPress = ts->color(ThemeToken::AccentCyanPress);
    }
    const auto tintBtn = [this](const char* name, const char* icon,
                                const QColor& color) {
        if (auto* b = findChild<QPushButton*>(QLatin1String(name))) {
            b->setIcon(QIcon(IconRepository::pixmap(
                QLatin1String(icon), color, 17, devicePixelRatioF())));
            b->setIconSize(QSize(17, 17));
        }
    };
    tintBtn("stateOpenBtn", "open", onAccent);
    tintBtn("stateOpenFolderBtn", "folder", muted);
    tintBtn("stateDailyModeStart", "open", onAccent);
    tintBtn("stateRetryBtn", "rotate-cw", muted);
    tintBtn("stateOpenWithBtn", "open", muted);
    tintBtn("stateSkipBtn", "next", onAccent);
    tintBtn("stateCancelBtn", "close", muted);
    tintBtn("stateOtherFolderBtn", "folder", muted);
    tintBtn("stateEmptyOpenBtn", "open", onAccent);
    if (m_dropIcon && m_dropzone && !m_dropzone->property("dragOver").toBool())
        m_dropIcon->setPixmap(IconRepository::pixmap(
            QStringLiteral("inbox"), faint, 44, devicePixelRatioF()));
    // 终审中3:本地钉字号按应用字号缩放联动(ui/appearance/fontScale,
    // 85..130;缩放变化经全局 QSS 重建→StyleChange→此处重读重设)。
    int scale = 100;
    if (m_ctx && m_ctx->config())
        scale = qBound(
            85,
            m_ctx->config()
                ->get(QStringLiteral("ui/appearance/fontScale"), 100)
                .toInt(),
            130);
    const auto spx = [scale](int base) {
        return QStringLiteral("%1px").arg(qRound(base * scale / 100.0));
    };
    setStyleSheet(QStringLiteral(
        // 片5 快照目检修复:全局 QSS 会给命中规则的部件铺底——自绘件
        // (spinner/预览)与 dropzone 内标签必须透明,否则渲出白方块/白带。
        "#stateLoadWrap,#stateSpinner,#stateLoadPreview{background:transparent;}"
        "#stateDropzone QLabel{background:transparent;}"
        "#stateRecentClock,#stateRecentTitle{background:transparent;}"
        "#stateTitle{font-size:%17;font-weight:600;}"
        "#stateSubtitle{color:%1;font-size:%20;}"
        "#stateDailyModePrompt{border:1px solid %10;border-radius:12px;"
        "background:%11;}"
        "#stateDailyModePrompt QLabel{background:transparent;}"
        "#stateDailyModeTitle{color:%5;font-size:%20;font-weight:600;}"
        "#stateDailyModeDescription{color:%1;font-size:%21;}"
        "#stateDailyModeStart{background:%7;color:%14;border:1px solid %12;border-radius:6px;"
        "padding:8px 16px;font-size:%20;font-weight:500;}"
        "#stateDailyModeStart:hover{background:%15;}"
        "#stateDailyModeStart:pressed{background:%16;}"
        "#stateDailyModeSkip{background:transparent;border:0;color:%6;"
        "padding:8px 16px;border-radius:6px;font-size:%20;font-weight:500;}"
        "#stateDailyModeSkip:hover{background:%9;color:%5;}"
        "#stateDailyModeSkip:pressed{background:%8;}"
        // 片4(设计 .dropzone):sunken 底;拖入 dragOver 属性态转 accent
        // 虚线+accent-soft 底(暗色半透明 → HexArgb)。
        "#stateDropzone{border:2px dashed %2;border-radius:14px;background:%3;}"
        "#stateDropzone[dragOver=\"true\"]{border:2px dashed %12;background:%13;}"
        "#stateLoadName{font-weight:500;}"
        "#stateErrorTitle{font-size:%18;font-weight:600;color:%5;}"
        // B3-11 路径胶囊:等宽、sunken 底、全圆角。
        "#stateErrPath{color:%6;background:%3;border-radius:10px;padding:3px 10px;"
        "font-family:'JetBrains Mono','SF Mono','Menlo','Consolas',monospace;font-size:%22;}"
        // 片5(设计 .sub/.fmt):路径行 12px mono faint;格式药丸 10px
        // mono、全圆角(B3-11)、sunken 底 faint 字。
        "#stateEmptyPath{color:%1;font-family:'JetBrains Mono','SF Mono','Menlo','Consolas',monospace;font-size:%21;}"
        "#stateFormatChip{color:%1;border:none;border-radius:9px;"
        "padding:3px 8px;font-size:%23;background:%3;"
        "font-family:'JetBrains Mono','SF Mono','Menlo','Consolas',monospace;}"
        // 错误详情(加密/损坏原因)须清晰可读:用主文本色 %5(非极淡 faint),
        // 字号 15px、宽松内边距,防中文回退字体行高裁切(F21 手测:原 faint 色几乎
        // 不可见)。
        // 内距由 contentsMargins 承载(QLabel hfw 不计 QSS padding,写
        // padding 会裁切折行文案,片5 快照目检定案)。
        "#stateErrBox{font-family:'PingFang SC','.AppleSystemUIFont','Helvetica Neue','Microsoft YaHei','Segoe UI',sans-serif;color:%5;"
        "font-size:%19;font-weight:500;"
        "background:%3;border:1px solid %2;border-radius:9px;}"
        // 片1 加载卡:统计行 12px muted;进度条 280×5 pill(槽 active 底,
        // chunk accent);取消钮 ghost 三态(设计 .sbtn.ghost)。
        "#stateLoadStat{color:%6;font-size:%21;}"
        "#stateBusy{background:%8;border:0;border-radius:2px;}"
        "#stateBusy::chunk{background:%7;border-radius:2px;}"
        "#stateCancelBtn{background:transparent;border:0;color:%6;"
        "padding:8px 18px;border-radius:6px;font-size:%20;font-weight:500;}"
        "#stateCancelBtn:hover{background:%9;color:%5;}"
        "#stateCancelBtn:pressed{background:%8;}"
        // 片4(设计 .sbtn 三态):primary=accent 底反白字(hover/press 走
        // accent-hover/press);secondary=strong 边 raised 底;ghost=透明。
        "#stateOpenBtn,QPushButton[stateRole=\"primary\"]{background:%7;"
        "color:%14;border:1px solid %12;border-radius:6px;padding:9px 20px;"
        "font-size:%20;font-weight:500;}"
        "#stateOpenBtn:hover,QPushButton[stateRole=\"primary\"]:hover{background:%15;}"
        "#stateOpenBtn:pressed,QPushButton[stateRole=\"primary\"]:pressed{background:%16;}"
        "#stateOpenFolderBtn,#stateOpenWithBtn,QPushButton[stateRole=\"secondary\"]{"
        "border:1px solid %2;background:%11;color:%5;border-radius:6px;"
        "padding:8px 19px;font-size:%20;font-weight:500;}"
        "#stateOpenFolderBtn:hover,#stateOpenWithBtn:hover,"
        "QPushButton[stateRole=\"secondary\"]:hover{background:%9;}"
        "#stateOpenFolderBtn:pressed,#stateOpenWithBtn:pressed,"
        "QPushButton[stateRole=\"secondary\"]:pressed{background:%8;}"
        // 片3 recent chips:药丸(radius 16=半高)+缩略块左置;hover 整
        // 条染青(accent-soft 暗色为半透明 → HexArgb)。标题行 11px faint。
        "#stateRecentTitle{color:%1;font-size:%22;}"
        "#stateRecentChip{border:1px solid %10;background:%11;color:%5;"
        "border-radius:16px;padding:6px 12px 6px 8px;font-size:%21;}"
        "#stateRecentChip:hover{border:1px solid %12;background:%13;color:%5;}")
        // QString::arg 按「剩下的最小编号」依次填:模板里已没有 %4,这里就不能再传
        // 第四个参数,否则 %5 之后整体错一位(标题字号会变成颜色值)。
        .arg(faint.name(), hair.name(), sunken.name(), text.name(),
             muted.name(), cyan.name(), active.name(), hoverc.name())
        .arg(hairSoft.name(), raised.name(),
             accLine.name(QColor::HexArgb), accSoft.name(QColor::HexArgb),
             onAccent.name(), accHover.name(), accPress.name())
        .arg(spx(22), spx(20), spx(15), spx(14), spx(12), spx(11), spx(10)));
}

void StateView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), m_bg);   // 透明子页之下的不透明主题底
}

void StateView::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    // 终审中3:字体变化(应用级字号缩放经全局 QSS 重建触发 StyleChange,
    // 显式 setFont 走 FontChange)也须重应用并重算错误盒几何。
    if ((e->type() == QEvent::StyleChange || e->type() == QEvent::PaletteChange
         || e->type() == QEvent::FontChange
         || e->type() == QEvent::ApplicationFontChange)
        && !m_applyingTheme) {
        m_applyingTheme = true;   // 防 setStyleSheet 再触发 StyleChange 递归
        applyTheme();
        if (m_themeApplied) {
            relayoutErrorBox();
            relayoutMessageBody();
            if (m_kind == Kind::Welcome) rebuildRecentChips();
            else m_recentChipsDirty = true;
        }
        m_applyingTheme = false;
    }
}

bool StateView::event(QEvent* e) {
    // 终审低2:DevicePixelRatioChange 在 Qt6 于 event() 内部消化、不转发
    // changeEvent——跨缩放屏后按新 DPR 重出按钮图标与缩略。确认轮低1:
    // 先走基类让内部 DPI 缓存更新,再重出栅格(仓内 BrandBadge 等同序)。
    const bool handled = QWidget::event(e);
    // Ancestor hide/show also reaches this widget. Resume only the visible
    // Welcome page, including a parent window being hidden and later restored.
    if (e->type() == QEvent::Hide) {
        if (m_recentProbeActive) cancelRecentThumbnailDemand();
    } else if (e->type() == QEvent::Show) {
        updateRecentThumbnailDemand();
    }
    if (e->type() == QEvent::DevicePixelRatioChange && !m_applyingTheme && m_themeApplied) {
        m_applyingTheme = true;
        applyTheme();
        if (m_kind == Kind::Welcome) rebuildRecentChips();
        else m_recentChipsDirty = true;
        m_applyingTheme = false;
    }
    return handled;
}

void StateView::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    // 终审中2:dropzone 宽=min(设计 460, 视口宽-余量)——横滚关闭的
    // 滚动壳下固定 460 会在窄窗被裁切、按钮不可达。确认轮低2:下限不
    // 强制 200(超窄窗仍会裁),按可用宽一路收缩,实际下限由内容撑。
    if (m_dropzone)
        m_dropzone->setFixedWidth(qBound(0, width() - 48, 460));
}

QString StateView::loadingTextForTest() const { return m_loadName ? m_loadName->text() : QString(); }
qreal   StateView::loadingSpinnerAngleForTest() const {
    return m_spinner ? m_spinner->angleForTest() : 0.0;
}
QString StateView::errorTextForTest() const   { return m_errBox ? m_errBox->text() : QString(); }
int     StateView::recentChipCountForTest() const {
    // 用布局项数而非 findChildren：takeAt 同步移除，立即反映清空（findChildren
    // 仍会数到 deleteLater 待删的旧 chip）。m_recentRow 只含 chip 按钮，无 spacer。
    return m_recentRow ? m_recentRow->count() : 0;
}

}  // namespace janus::ui
