#include "StateView.h"

#include "janus/core/ICoreContext.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"

#include <QEvent>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace janus::ui {

// 自绘 Janus 双色徽标（左青右品红 + 内圈 surface + 中心双色点）。无 Q_OBJECT → 免 moc。
class LogoBadge : public QWidget {
public:
    explicit LogoBadge(QWidget* p = nullptr) : QWidget(p) { setFixedSize(76, 76); }
    void setColors(const QColor& c, const QColor& m, const QColor& inner) {
        m_c = c; m_m = m; m_in = inner; update();
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        const QRectF r = QRectF(rect()).adjusted(2, 2, -2, -2);
        p.setBrush(m_c); p.drawPie(r, 90 * 16, 180 * 16);
        p.setBrush(m_m); p.drawPie(r, -90 * 16, 180 * 16);
        const qreal pad = r.width() * 0.22;
        p.setBrush(m_in); p.drawEllipse(r.adjusted(pad, pad, -pad, -pad));
        const qreal dpad = r.width() * 0.41;
        const QRectF dot = r.adjusted(dpad, dpad, -dpad, -dpad);
        p.setBrush(m_c); p.drawPie(dot, 90 * 16, 180 * 16);
        p.setBrush(m_m); p.drawPie(dot, -90 * 16, 180 * 16);
    }
private:
    QColor m_c{0x1c, 0xa2, 0xc3}, m_m{0xc0, 0x3a, 0x86}, m_in{Qt::white};
};

StateView::StateView(janus::core::ICoreContext* ctx, QWidget* parent)
    : QWidget(parent), m_ctx(ctx) {
    setObjectName(QStringLiteral("stateView"));
    m_stack = new QStackedWidget(this);
    m_welcome = buildWelcomePage();
    m_loading = buildLoadingPage();
    m_error   = buildErrorPage();
    m_stack->addWidget(m_welcome);
    m_stack->addWidget(m_loading);
    m_stack->addWidget(m_error);

    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->addWidget(m_stack);

    applyTheme();
    hide();
}

QWidget* StateView::buildWelcomePage() {
    auto* page = new QWidget(this);
    auto* col = new QVBoxLayout(page);
    col->setAlignment(Qt::AlignCenter);
    col->setSpacing(8);

    m_logo = new LogoBadge(page);
    col->addWidget(m_logo, 0, Qt::AlignHCenter);

    auto* title = new QLabel(QStringLiteral("未打开图片"), page);
    title->setObjectName(QStringLiteral("stateTitle"));
    title->setAlignment(Qt::AlignCenter);
    col->addWidget(title);

    auto* sub = new QLabel(QStringLiteral("拖入图片到此处，或选择一张打开"), page);
    sub->setObjectName(QStringLiteral("stateSubtitle"));
    sub->setAlignment(Qt::AlignCenter);
    col->addWidget(sub);

    auto* drop = new QFrame(page);
    drop->setObjectName(QStringLiteral("stateDropzone"));
    auto* drow = new QHBoxLayout(drop);
    drow->setContentsMargins(20, 16, 20, 16);
    drow->setSpacing(10);
    auto* openBtn = new QPushButton(QStringLiteral("打开图片…"), drop);
    openBtn->setObjectName(QStringLiteral("stateOpenBtn"));
    openBtn->setDefault(true);   // 复用全局 QSS 的 :default 主色
    auto* openDirBtn = new QPushButton(QStringLiteral("打开文件夹…"), drop);
    openDirBtn->setObjectName(QStringLiteral("stateOpenFolderBtn"));
    drow->addStretch(1);
    drow->addWidget(openBtn);
    drow->addWidget(openDirBtn);
    drow->addStretch(1);
    col->addSpacing(8);
    col->addWidget(drop);
    connect(openBtn, &QPushButton::clicked, this, &StateView::openRequested);
    connect(openDirBtn, &QPushButton::clicked, this, &StateView::openFolderRequested);

    auto* recentWrap = new QWidget(page);
    recentWrap->setObjectName(QStringLiteral("stateRecentWrap"));
    auto* rcol = new QVBoxLayout(recentWrap);
    rcol->setContentsMargins(0, 14, 0, 0);
    rcol->setSpacing(8);
    auto* rl = new QLabel(QStringLiteral("最近"), recentWrap);
    rl->setObjectName(QStringLiteral("stateSubtitle"));
    rl->setAlignment(Qt::AlignCenter);
    rcol->addWidget(rl);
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
    auto* page = new QWidget(this);
    auto* col = new QVBoxLayout(page);
    col->setAlignment(Qt::AlignCenter);
    col->setSpacing(10);

    auto* busy = new QProgressBar(page);
    busy->setObjectName(QStringLiteral("stateBusy"));
    busy->setRange(0, 0);        // 不确定忙碌态（无真实进度，避免伪造百分比）
    busy->setTextVisible(false);
    busy->setFixedWidth(280);
    col->addWidget(busy, 0, Qt::AlignHCenter);

    m_loadName = new QLabel(page);
    m_loadName->setObjectName(QStringLiteral("stateLoadName"));
    m_loadName->setAlignment(Qt::AlignCenter);
    col->addWidget(m_loadName);

    auto* hint = new QLabel(QStringLiteral("解码中…"), page);
    hint->setObjectName(QStringLiteral("stateSubtitle"));
    hint->setAlignment(Qt::AlignCenter);
    col->addWidget(hint);
    return page;
}

QWidget* StateView::buildErrorPage() {
    auto* page = new QWidget(this);
    auto* col = new QVBoxLayout(page);
    col->setAlignment(Qt::AlignCenter);
    col->setSpacing(10);

    auto* title = new QLabel(QStringLiteral("无法打开此图片"), page);
    title->setObjectName(QStringLiteral("stateErrorTitle"));
    title->setAlignment(Qt::AlignCenter);
    col->addWidget(title);

    m_errBox = new QLabel(page);
    m_errBox->setObjectName(QStringLiteral("stateErrBox"));
    m_errBox->setAlignment(Qt::AlignCenter);
    m_errBox->setWordWrap(true);
    col->addWidget(m_errBox, 0, Qt::AlignHCenter);

    auto* btnRow = new QHBoxLayout;
    btnRow->setSpacing(10);
    auto* retry = new QPushButton(QStringLiteral("重试"), page);
    retry->setObjectName(QStringLiteral("stateRetryBtn"));
    retry->setDefault(true);
    auto* other = new QPushButton(QStringLiteral("打开其他图片…"), page);
    other->setObjectName(QStringLiteral("stateOpenOtherBtn"));
    btnRow->addStretch(1);
    btnRow->addWidget(retry);
    btnRow->addWidget(other);
    btnRow->addStretch(1);
    col->addSpacing(6);
    col->addLayout(btnRow);
    connect(retry, &QPushButton::clicked, this, &StateView::retryRequested);
    connect(other, &QPushButton::clicked, this, &StateView::openRequested);
    return page;
}

void StateView::rebuildRecentChips() {
    if (!m_recentRow) return;
    while (QLayoutItem* it = m_recentRow->takeAt(0)) {
        if (QWidget* w = it->widget()) w->deleteLater();
        delete it;
    }
    const int cap = 6;
    int n = 0;
    for (const QString& path : m_recentPaths) {
        if (n >= cap) break;
        auto* chip = new QPushButton(QFileInfo(path).fileName(), m_welcome);
        chip->setObjectName(QStringLiteral("stateRecentChip"));
        chip->setToolTip(path);
        chip->setCursor(Qt::PointingHandCursor);
        connect(chip, &QPushButton::clicked, this, [this, path] { emit recentActivated(path); });
        m_recentRow->addWidget(chip);
        ++n;
    }
    if (QWidget* wrap = m_welcome->findChild<QWidget*>(QStringLiteral("stateRecentWrap")))
        wrap->setVisible(n > 0);
}

void StateView::setRecentFiles(const QStringList& paths) {
    m_recentPaths = paths;
    rebuildRecentChips();
}

void StateView::showWelcome() {
    m_kind = Kind::Welcome;
    m_stack->setCurrentWidget(m_welcome);
    show(); raise();
}
void StateView::showLoading(const QString& fileName) {
    m_kind = Kind::Loading;
    m_loadName->setText(fileName);
    m_stack->setCurrentWidget(m_loading);
    show(); raise();
}
void StateView::showError(const QString& fileName, const QString& message) {
    m_kind = Kind::Error;
    m_errBox->setText(QStringLiteral("%1 — %2").arg(fileName, message));
    m_stack->setCurrentWidget(m_error);
    show(); raise();
}
void StateView::clear() {
    m_kind = Kind::None;
    hide();
}

void StateView::applyTheme() {
    using janus::plugin::IThemeService;
    using janus::plugin::ThemeToken;
    auto* ts = (m_ctx && m_ctx->services())
                   ? m_ctx->services()->get<IThemeService>() : nullptr;
    QColor faint(0x8a, 0x8f, 0x98), hair(0xd8, 0xdb, 0xe0), danger(0xc0, 0x39, 0x2b),
           sunken(0xf1, 0xf2, 0xf4), surface(Qt::white),
           cyan(0x1c, 0xa2, 0xc3), magenta(0xc0, 0x3a, 0x86);
    if (ts) {
        faint   = ts->color(ThemeToken::TextFaint);
        hair    = ts->color(ThemeToken::HairlineStrong);
        danger  = ts->color(ThemeToken::Danger);
        sunken  = ts->color(ThemeToken::SurfaceSunken);
        surface = ts->color(ThemeToken::Surface);
        cyan    = ts->color(ThemeToken::AccentCyan);
        magenta = ts->color(ThemeToken::AccentMagenta);
    }
    if (m_logo) m_logo->setColors(cyan, magenta, surface);
    m_bg = surface;   // 不透明底，遮住 ImageView 深色画布
    update();
    setStyleSheet(QStringLiteral(
        "#stateTitle{font-size:22px;font-weight:600;}"
        "#stateSubtitle{color:%1;font-size:14px;}"
        "#stateDropzone{border:2px dashed %2;border-radius:14px;}"
        "#stateLoadName{font-weight:500;}"
        "#stateErrorTitle{font-size:20px;font-weight:600;color:%4;}"
        "#stateErrBox{font-family:'JetBrains Mono','Consolas','Noto Sans SC','Microsoft YaHei',monospace;color:%1;"
        "background:%3;border:1px solid %2;border-radius:9px;padding:10px 14px;}")
        .arg(faint.name(), hair.name(), sunken.name(), danger.name()));
}

void StateView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), m_bg);   // 透明子页之下的不透明主题底
}

void StateView::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if ((e->type() == QEvent::StyleChange || e->type() == QEvent::PaletteChange)
        && !m_applyingTheme) {
        m_applyingTheme = true;   // 防 setStyleSheet 再触发 StyleChange 递归
        applyTheme();
        m_applyingTheme = false;
    }
}

QString StateView::loadingTextForTest() const { return m_loadName ? m_loadName->text() : QString(); }
QString StateView::errorTextForTest() const   { return m_errBox ? m_errBox->text() : QString(); }
int     StateView::recentChipCountForTest() const {
    // 用布局项数而非 findChildren：takeAt 同步移除，立即反映清空（findChildren
    // 仍会数到 deleteLater 待删的旧 chip）。m_recentRow 只含 chip 按钮，无 spacer。
    return m_recentRow ? m_recentRow->count() : 0;
}

}  // namespace janus::ui
