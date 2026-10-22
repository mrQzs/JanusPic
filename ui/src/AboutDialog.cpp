#include "AboutDialog.h"

#include "BrandBadge.h"
#include "BrandLogo.h"
#include "MetalBar.h"
#include "janus/core/ThemeTokens.h"
#include "janus/ui/IconRepository.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineF>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRadialGradient>
#include <QTextBrowser>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>

namespace janus::ui {

namespace {

using janus::core::ChromeToken;
using janus::core::MetalBar;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

// 品牌页专用色(设计稿 B1-04),不进界面令牌:金色只属于 Logo 金边与品牌插画。
const QColor kGold(0xB0, 0x88, 0x48);

struct BrandLook {
    QColor         glow;       // 品牌面板径向底:中心
    QColor         ground;     // 品牌面板径向底:70% 处起
    QColor         wordmark;   // 字标色
    QGradientStops strip;      // 面板顶 4px 金属条(本主题品牌色阶)
};

BrandLook brandLook(ThemeMode mode) {
    if (mode == ThemeMode::Dark)
        return {QColor(0x1E, 0x14, 0x18), QColor(0x0A, 0x0A, 0x0B), QColor(0xF2, 0xF2, 0xF4),
                {{0.00, QColor(0xAC, 0x01, 0x48)}, {0.30, QColor(0xD3, 0x12, 0x6A)},
                 {0.55, QColor(0xFC, 0x78, 0xD0)}, {0.75, QColor(0xFC, 0x35, 0x96)},
                 {1.00, QColor(0xBE, 0x04, 0x57)}}};
    return {QColor(0xFF, 0xFF, 0xFF), QColor(0xFA, 0xF8, 0xF4), QColor(0x00, 0x10, 0x20),
            {{0.00, QColor(0x01, 0x68, 0xA8)}, {0.30, QColor(0x02, 0x9D, 0xDA)},
             {0.55, QColor(0x49, 0xE1, 0xFD)}, {0.75, QColor(0x20, 0xC1, 0xF6)},
             {1.00, QColor(0x00, 0x80, 0xBD)}}};
}

// 左侧品牌面板底:径向渐变(圆心 50% / 42%,70% 处到底色)+ 顶部 4px 金属条。
class BrandPanel final : public QWidget {
public:
    BrandPanel(const BrandLook& look, QWidget* parent) : QWidget(parent), m_look(look) {}

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        const QRectF r = rect();
        const QPointF c(r.width() * 0.5, r.height() * 0.42);
        const qreal reach = std::max({QLineF(c, r.topLeft()).length(),
                                      QLineF(c, r.topRight()).length(),
                                      QLineF(c, r.bottomLeft()).length(),
                                      QLineF(c, r.bottomRight()).length()});
        QRadialGradient ground(c, reach);
        ground.setColorAt(0.0, m_look.glow);
        ground.setColorAt(0.7, m_look.ground);
        ground.setColorAt(1.0, m_look.ground);
        p.fillRect(r, ground);
        QLinearGradient strip(0, 0, r.width(), 0);
        strip.setStops(m_look.strip);
        p.fillRect(QRectF(0, 0, r.width(), 4), strip);
    }

private:
    BrandLook m_look;
};

QString css(const QColor& c) { return c.name(QColor::HexRgb); }

}  // namespace

AboutDialog::AboutDialog(const AboutInfo& info, ThemeMode mode, QWidget* parent)
    : QDialog(parent, Qt::Dialog | Qt::FramelessWindowHint), m_mode(mode) {
    setObjectName(QStringLiteral("aboutDialog"));
    setWindowTitle(qtTrId("关于 JanusPic"));
    setModal(true);
    setFixedWidth(820);
    ensurePolished();   // 先取全局 QSS 字号,下面的设计字号按它等比缩放

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(1, 1, 1, 1);   // 外缘 1px hairline(paintEvent)
    root->setSpacing(0);
    root->addWidget(buildTitleBar());
    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    body->addWidget(buildBrandPanel());
    body->addWidget(buildContent(info), 1);
    root->addLayout(body);
}

QWidget* AboutDialog::buildTitleBar() {
    const auto bar = janus::core::metalBarPalette(MetalBar::Title, m_mode);
    m_titleBar = new QWidget(this);
    m_titleBar->setObjectName(QStringLiteral("aboutTitleBar"));
    m_titleBar->setFixedHeight(36);
    m_titleBar->installEventFilter(this);
    m_titleDecor = new MetalBarDecor(m_titleBar, MetalEdge::Bottom, bar);

    auto* row = new QHBoxLayout(m_titleBar);
    row->setContentsMargins(10, 0, 0, 0);
    row->setSpacing(0);
    m_badge = new QLabel(m_titleBar);
    m_badge->setObjectName(QStringLiteral("aboutBadge"));
    m_badge->setFixedSize(22, 22);
    row->addWidget(m_badge);
    row->addSpacing(8);
    auto* title = new QLabel(qtTrId("关于 JanusPic"), m_titleBar);
    title->setObjectName(QStringLiteral("aboutTitle"));
    title->setStyleSheet(QStringLiteral("background: transparent; color: %1; font-weight: 500;")
                             .arg(css(bar.ink)));
    row->addWidget(title);
    row->addStretch(1);

    // 关闭键:46×36 方角(B2-12 窗控),悬停底走全局 QSS janusWinClose,叉色经 Active 位图。
    auto* close = new QToolButton(m_titleBar);
    close->setObjectName(QStringLiteral("aboutCloseBtn"));
    close->setProperty("janusWinBtn", true);
    close->setProperty("janusWinClose", true);
    close->setAutoRaise(true);
    close->setFocusPolicy(Qt::NoFocus);
    close->setFixedSize(46, 36);
    close->setIconSize(QSize(10, 10));
    close->setAccessibleName(qtTrId("关闭"));
    QIcon icon = IconRepository::icon(QStringLiteral("win-close"), bar.ink, 10);
    icon.addPixmap(IconRepository::pixmap(QStringLiteral("win-close"), bar.closeInk, 10),
                   QIcon::Active);
    close->setIcon(icon);
    connect(close, &QToolButton::clicked, this, &QDialog::reject);
    row->addWidget(close);
    refreshBadge();
    return m_titleBar;
}

QWidget* AboutDialog::buildBrandPanel() {
    const BrandLook look = brandLook(m_mode);
    auto* panel = new BrandPanel(look, this);
    panel->setObjectName(QStringLiteral("aboutBrandPanel"));
    panel->setFixedWidth(300);
    panel->setMinimumHeight(470);
    auto* col = new QVBoxLayout(panel);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(18);
    col->addStretch(1);
    auto* logo = new BrandLogo(BrandLogo::Variant::Metal, 208, panel);
    logo->setObjectName(QStringLiteral("aboutLogo"));
    col->addWidget(logo, 0, Qt::AlignHCenter);

    auto* tag = new QWidget(panel);
    tag->setObjectName(QStringLiteral("aboutTag"));
    tag->setStyleSheet(QStringLiteral("#aboutTag { background: transparent; }"));
    auto* tagRow = new QHBoxLayout(tag);
    tagRow->setContentsMargins(0, 0, 0, 0);
    tagRow->setSpacing(10);
    const auto rule = [tag] {
        auto* line = new QFrame(tag);
        line->setFixedSize(28, 1);
        line->setStyleSheet(QStringLiteral("background: %1; border: none;").arg(css(kGold)));
        return line;
    };
    auto* tagText = new QLabel(QStringLiteral("ONE VISION · TWO FACES"), tag);
    tagText->setObjectName(QStringLiteral("aboutTagline"));
    QFont tf = tagText->font();
    tf.setLetterSpacing(QFont::AbsoluteSpacing, 2.5);
    tagText->setFont(tf);
    const int base = QFontInfo(font()).pixelSize();
    tagText->setStyleSheet(QStringLiteral("background: transparent; color: %1; font-size: %2px;")
                               .arg(css(janus::core::tokenColor(ThemeToken::TextMuted, m_mode)))
                               .arg(std::max(9, qRound(base * 10.0 / 13.0))));
    tagRow->addWidget(rule());
    tagRow->addWidget(tagText);
    tagRow->addWidget(rule());
    col->addWidget(tag, 0, Qt::AlignHCenter);
    col->addStretch(1);
    return panel;
}

QWidget* AboutDialog::buildContent(const AboutInfo& info) {
    using janus::core::tokenColor;
    const QColor text  = tokenColor(ThemeToken::Text, m_mode);
    const QColor text2 = tokenColor(ThemeToken::TextMuted, m_mode);
    const QColor text3 = tokenColor(ThemeToken::TextFaint, m_mode);
    const QColor ink   = janus::core::chromeColor(ChromeToken::AccentInk, m_mode);
    const int base = QFontInfo(font()).pixelSize();          // 设计 13px 对应的实际字号
    const auto px = [base](qreal design) { return std::max(8, qRound(base * design / 13.0)); };
    const auto style = [](const QColor& c, int size, int weight = 400) {
        return QStringLiteral("background: transparent; color: %1; font-size: %2px; font-weight: %3;")
            .arg(css(c)).arg(size).arg(weight);
    };

    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("aboutContent"));
    auto* col = new QVBoxLayout(page);
    col->setContentsMargins(40, 36, 40, 28);
    col->setSpacing(18);

    // 字标「JanusPic｜双映」+ 标语。
    auto* head = new QVBoxLayout;
    head->setSpacing(6);
    auto* wordmark = new QLabel(page);
    wordmark->setObjectName(QStringLiteral("aboutWordmark"));
    wordmark->setTextFormat(Qt::RichText);
    const QString subName = BrandBadge::localizedSubName();   // 英文与字标同名时为空
    wordmark->setText(subName.isEmpty()
        ? QStringLiteral("JanusPic")
        : QStringLiteral("JanusPic<span style=\"color:%1; font-weight:300;\">"
                         "&nbsp;｜&nbsp;</span>%2").arg(css(kGold), subName.toHtmlEscaped()));
    QFont wf = wordmark->font();
    wf.setLetterSpacing(QFont::AbsoluteSpacing, 1.0);
    wordmark->setFont(wf);
    wordmark->setStyleSheet(style(brandLook(m_mode).wordmark, px(34), 600));
    head->addWidget(wordmark);
    auto* slogan = new QLabel(qtTrId("予观者以明镜，予匠人以熔炉"), page);
    slogan->setObjectName(QStringLiteral("aboutSlogan"));
    slogan->setStyleSheet(style(text2, px(14)));
    head->addWidget(slogan);
    col->addLayout(head);

    // 诗句(英文原文,品牌文案不翻译):左缘 2px 金线。
    auto* poem = new QLabel(page);
    poem->setObjectName(QStringLiteral("aboutPoem"));
    poem->setTextFormat(Qt::RichText);
    poem->setText(QStringLiteral(
        "<p style=\"line-height:170%;\">Janus, two-visag'd warden of the dawn;<br>"
        "And Pic, the fleeting vision caught and held.<br>"
        "Conjoin'd as one, doth JanusPic awake:<br>"
        "A glass for eyes that look, a forge for hands that make.</p>"));
    poem->setStyleSheet(QStringLiteral("background: transparent; color: %1; font-size: %2px;"
                                       " font-style: italic; border: none;"
                                       " border-left: 2px solid %3; padding: 14px 0px 14px 16px;")
                            .arg(css(text2)).arg(px(13)).arg(css(kGold)));
    col->addWidget(poem);

    // 版本 / 内核 / 插件 / 更新。
    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(6);
    grid->setColumnMinimumWidth(0, 76);
    grid->setColumnStretch(1, 1);
    int r = 0;
    const auto addRow = [&](const QString& key, QLabel* value, const QString& name) {
        auto* label = new QLabel(key, page);
        label->setStyleSheet(style(text3, px(12)));
        value->setObjectName(name);
        grid->addWidget(label, r, 0, Qt::AlignLeft | Qt::AlignVCenter);
        grid->addWidget(value, r, 1, Qt::AlignLeft | Qt::AlignVCenter);
        ++r;
        return label;
    };
    auto* version = new QLabel(QStringLiteral("%1 · %2").arg(info.version, info.platform), page);
    QFont mono = version->font();
    mono.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"),
                      QStringLiteral("Consolas")});
    mono.setStyleHint(QFont::Monospace);
    version->setFont(mono);
    version->setStyleSheet(style(text, px(12)) + QStringLiteral(
        " font-family: \"JetBrains Mono\", \"Cascadia Mono\", \"Consolas\", monospace;"));
    version->setTextInteractionFlags(Qt::TextSelectableByMouse);
    addRow(qtTrId("版本"), version, QStringLiteral("aboutVersion"));
    auto* core = new QLabel(QStringLiteral("%1 · Qt %2")
                                .arg(qtTrId("微内核 + 插件化"), info.qtVersion), page);
    core->setStyleSheet(style(text, px(12)));
    addRow(qtTrId("内核"), core, QStringLiteral("aboutCore"));
    if (info.pluginsScanned >= 0) {
        auto* plugins = new QLabel(qtTrId("已扫描 %1 个，%2 个已启用")
                                       .arg(info.pluginsScanned).arg(info.pluginsEnabled), page);
        plugins->setStyleSheet(style(text, px(12)));
        addRow(qtTrId("插件"), plugins, QStringLiteral("aboutPlugins"));
    }
    auto* update = new QLabel(page);
    update->setTextFormat(Qt::RichText);
    update->setText(QStringLiteral("<a href=\"#update\" style=\"color:%1; font-weight:600;"
                                   " text-decoration:none;\">%2</a>")
                        .arg(css(ink), qtTrId("检查更新…").toHtmlEscaped()));
    update->setStyleSheet(style(text, px(12)));
    update->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    update->setCursor(Qt::PointingHandCursor);
    connect(update, &QLabel::linkActivated, this, [this] { emit checkUpdatesRequested(); });
    addRow(qtTrId("更新"), update, QStringLiteral("aboutUpdate"));
    col->addLayout(grid);
    col->addStretch(1);

    // 许可入口:发行包根目录的 LICENSE / LICENSING.md;开发构建没有则置灰。
    auto* actions = new QHBoxLayout;
    actions->setSpacing(8);
    const QString licensePath = info.licenseDir.isEmpty()
        ? QString() : QDir(info.licenseDir).filePath(QStringLiteral("LICENSE"));
    const QString noticePath = info.licenseDir.isEmpty()
        ? QString() : QDir(info.licenseDir).filePath(QStringLiteral("LICENSING.md"));
    const auto licenseButton = [&](const QString& label, const QString& name,
                                   const QString& path, const QString& title) {
        auto* b = new QPushButton(label, page);
        b->setObjectName(name);
        b->setAutoDefault(false);
        const bool available = !path.isEmpty() && QFileInfo::exists(path);
        b->setEnabled(available);
        if (!available) b->setToolTip(qtTrId("开发构建未附带许可文件"));
        connect(b, &QPushButton::clicked, this, [this, title, path] {
            openTextFile(title, path, QStringLiteral("aboutLicenseViewer"));
        });
        actions->addWidget(b);
    };
    licenseButton(qtTrId("许可协议…"), QStringLiteral("aboutLicense"), licensePath,
                  qtTrId("许可协议"));
    licenseButton(qtTrId("第三方组件与 GPL 说明…"), QStringLiteral("aboutThirdParty"),
                  noticePath, qtTrId("第三方组件与 GPL 说明"));
    actions->addStretch(1);
    auto* close = new QPushButton(qtTrId("关闭"), page);
    close->setObjectName(QStringLiteral("aboutClose"));
    close->setDefault(true);   // 全局 QSS :default = 强调主按钮
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    actions->addWidget(close);
    col->addLayout(actions);

    auto* footer = new QLabel(qtTrId("本地看图不联网；打开网络图片、检查更新与下载模型都由你触发。"), page);
    footer->setObjectName(QStringLiteral("aboutFooter"));
    footer->setStyleSheet(style(text3, px(11)));
    col->addWidget(footer);
    return page;
}

void AboutDialog::openTextFile(const QString& title, const QString& path, const QString& name) {
    // 许可文本在应用内查看:LICENSE 无扩展名、.md 常无系统关联,交给外壳打开不可靠。
    auto* viewer = new QDialog(this);
    viewer->setObjectName(name);
    viewer->setAttribute(Qt::WA_DeleteOnClose);
    viewer->setWindowTitle(title);
    viewer->resize(720, 560);
    auto* lay = new QVBoxLayout(viewer);
    auto* browser = new QTextBrowser(viewer);
    browser->setObjectName(QStringLiteral("aboutLicenseText"));
    browser->setOpenExternalLinks(true);
    if (path.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) {
        // Markdown 按源加载:文内相对链接(licenses/…/NOTICE.md)可在查看器里跳转。
        browser->setSource(QUrl::fromLocalFile(path), QTextDocument::MarkdownResource);
    } else {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly | QIODevice::Text))
            browser->setPlainText(QString::fromUtf8(file.readAll()));
    }
    lay->addWidget(browser);
    auto* row = new QHBoxLayout;
    row->addStretch(1);
    auto* close = new QPushButton(qtTrId("关闭"), viewer);
    close->setDefault(true);
    connect(close, &QPushButton::clicked, viewer, &QDialog::accept);
    row->addWidget(close);
    lay->addLayout(row);
    viewer->open();
}

void AboutDialog::refreshBadge() {
    if (!m_badge) return;
    const auto bar = janus::core::metalBarPalette(MetalBar::Title, m_mode);
    m_badge->setPixmap(BrandBadge::composeBadge(m_badge->width(), devicePixelRatioF(),
                                                bar.badge, bar.badgeRing));
}

void AboutDialog::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), janus::core::tokenColor(ThemeToken::Surface, m_mode));
    p.setPen(janus::core::tokenColor(ThemeToken::Hairline, m_mode));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));
}

void AboutDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    refreshBadge();   // 显示时按所在屏 DPR 重栅格徽标
}

bool AboutDialog::eventFilter(QObject* watched, QEvent* event) {
    // 无边框:按住标题栏空白处拖动窗口(系统移动,吸附 / 多屏行为与原生一致)。
    if (watched == m_titleBar && event->type() == QEvent::MouseButtonPress) {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::LeftButton && windowHandle()) {
            windowHandle()->startSystemMove();
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
}

}  // namespace janus::ui
