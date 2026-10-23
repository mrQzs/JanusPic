#include <QCoreApplication>
#include "PaletteDialog.h"

#include "janus/core/ThemeTokens.h"
#include "janus/ui/EditToolKit.h"

#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QFontMetrics>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
constexpr int kCounts[3] = {5, 8, 12};
constexpr int kDefaultIndex = 1;   // 8

janus::plugin::ThemeMode modeOf(const QWidget* w) {
    return w->palette().color(QPalette::Window).lightness() < 128
        ? janus::plugin::ThemeMode::Dark : janus::plugin::ThemeMode::Light;
}

QFont monoFont(const QWidget* w, int px, bool bold = false) {
    QFont f = w->font();
    f.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"),
                   QStringLiteral("Consolas"), QStringLiteral("Microsoft YaHei UI")});
    f.setPixelSize(px);
    if (bold) f.setWeight(QFont::DemiBold);
    return f;
}

// 按占比排开的色带(26px 圆角)。
class PaletteStrip final : public QWidget {
public:
    explicit PaletteStrip(QWidget* parent) : QWidget(parent) {
        setFixedHeight(26);
        setAttribute(Qt::WA_OpaquePaintEvent, false);
    }
    void setSwatches(const QVector<palette::Swatch>& s) { m_s = s; update(); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(rect()), 6, 6);
        p.setClipPath(clip);
        double total = 0;
        for (const auto& s : m_s) total += s.proportion;
        if (total <= 0) return;
        double x = 0;
        for (int i = 0; i < m_s.size(); ++i) {
            const double w = width() * m_s[i].proportion / total;
            const QRectF r(x, 0, i + 1 == m_s.size() ? width() - x : w, height());
            p.fillRect(r, m_s[i].color);
            x += w;
        }
    }

private:
    QVector<palette::Swatch> m_s;
};

// 主色清单的一格:色块 + HEX(等宽加粗)+ 「RGB r, g, b · p%」;复制后整格转成功色。
// 仍是 QPushButton(findChildren<QPushButton*>("palSwatch") 照旧),点按即复制。
class SwatchRow final : public QPushButton {
public:
    SwatchRow(const palette::Swatch& s, int swatchPx, QWidget* parent)
        : QPushButton(parent), m_s(s), m_px(swatchPx) {
        setObjectName(QStringLiteral("palSwatch"));
        setCursor(Qt::PointingHandCursor);
        setAutoDefault(false);
        const QString hex = s.color.name(QColor::HexRgb).toUpper();
        setText(hex);
        setToolTip(qtTrId("点击复制 %1").arg(hex));
        setAccessibleName(hex);
        setMinimumHeight(swatchPx + 10);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    void setCopied(bool on) { m_copied = on; update(); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const auto mode = modeOf(this);
        const QRectF box = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        if (m_copied) {
            QColor soft = janus::core::tokenColor(janus::plugin::ThemeToken::Success, mode);
            soft.setAlpha(36);
            p.setBrush(soft);
            p.setPen(QPen(janus::core::tokenColor(janus::plugin::ThemeToken::Success, mode), 1));
            p.drawRoundedRect(box, 7, 7);
        } else if (underMouse() || hasFocus()) {
            p.setBrush(janus::core::tokenColor(janus::plugin::ThemeToken::SurfaceHover, mode));
            p.setPen(hasFocus() ? QPen(palette().color(QPalette::Accent), 1) : Qt::NoPen);
            p.drawRoundedRect(box, 7, 7);
        }
        const QRectF sw(5, (height() - m_px) / 2.0, m_px, m_px);
        p.setPen(QPen(QColor(0, 0, 0, 30), 1));
        p.setBrush(m_s.color);
        p.drawRoundedRect(sw, 5, 5);
        const qreal tx = sw.right() + 8;
        const QFont hexFont = monoFont(this, 12, true);
        const QFont subFont = monoFont(this, 10);
        const QFontMetrics fh(hexFont), fs(subFont);
        const qreal top = (height() - fh.height() - fs.height()) / 2.0;
        p.setFont(hexFont);
        p.setPen(janus::core::tokenColor(janus::plugin::ThemeToken::Text, mode));
        p.drawText(QPointF(tx, top + fh.ascent()), text());
        p.setFont(subFont);
        const QString sub = m_copied ? qtTrId("已复制 ✓")
            : QStringLiteral("RGB %1, %2, %3 · %4%").arg(m_s.color.red()).arg(m_s.color.green())
                  .arg(m_s.color.blue()).arg(qRound(m_s.proportion * 100.0));
        p.setPen(m_copied ? janus::core::tokenColor(janus::plugin::ThemeToken::Success, mode)
                          : janus::core::tokenColor(janus::plugin::ThemeToken::TextFaint, mode));
        p.drawText(QPointF(tx, top + fh.height() + fs.ascent()),
                   fs.elidedText(sub, Qt::ElideRight, int(width() - tx - 4)));
    }

private:
    palette::Swatch m_s;
    int  m_px;
    bool m_copied = false;
};
}  // namespace

PaletteDialog::PaletteDialog(const QImage& source, QWidget* parent, const QString& fileName)
    : QDialog(parent), m_source(source) {
    setObjectName(QStringLiteral("paletteDialog"));
    setWindowTitle(qtTrId("调色板提取"));
    setFixedWidth(440);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* body = new QVBoxLayout;
    body->setContentsMargins(14, 12, 14, 0);
    body->setSpacing(10);
    root->addLayout(body);

    // 顶部:主色数分段 + 文件名。
    auto* top = new QHBoxLayout;
    top->setSpacing(10);
    auto* kLabel = new QLabel(qtTrId("主色数"), this);
    kLabel->setProperty("janusRole", QStringLiteral("editRowLabel"));
    top->addWidget(kLabel);
    m_k = new janus::ui::EditSegment({QStringLiteral("5"), QStringLiteral("8"), QStringLiteral("12")},
                                     {QStringLiteral("palK5"), QStringLiteral("palK8"),
                                      QStringLiteral("palK12")}, this);
    m_k->setObjectName(QStringLiteral("palK"));
    m_k->setAccessibleName(qtTrId("主色数"));
    for (int i = 0; i < m_k->count(); ++i) m_k->button(i)->setFixedWidth(44);
    m_k->setCurrent(kDefaultIndex);
    kLabel->setBuddy(m_k->button(kDefaultIndex));
    top->addWidget(m_k);
    top->addStretch(1);
    if (!fileName.isEmpty()) {
        auto* name = new QLabel(fileName, this);
        name->setObjectName(QStringLiteral("palFile"));
        name->setFont(monoFont(this, 11));
        name->setProperty("janusRole", QStringLiteral("rowDesc"));
        name->setMaximumWidth(220);
        name->setText(QFontMetrics(name->font()).elidedText(fileName, Qt::ElideMiddle, 220));
        name->setToolTip(fileName);
        top->addWidget(name);
    }
    body->addLayout(top);

    m_strip = new PaletteStrip(this);
    m_strip->setObjectName(QStringLiteral("palStrip"));
    m_strip->setAccessibleName(qtTrId("主色占比"));
    body->addWidget(m_strip);

    m_swatchHost = new QWidget(this);
    m_swatchHost->setObjectName(QStringLiteral("palSwatches"));
    m_swatchLayout = new QGridLayout(m_swatchHost);
    m_swatchLayout->setContentsMargins(0, 0, 0, 0);
    m_swatchLayout->setSpacing(6);
    body->addWidget(m_swatchHost);

    // 操作行:导出色卡… · 复制全部(主操作)。规则 6:设计的「点色块复制 HEX」改作色块提示。
    auto* actions = new QHBoxLayout;
    actions->setContentsMargins(0, 2, 0, 12);
    actions->setSpacing(8);
    actions->addStretch(1);
    auto* exportBtn = new QPushButton(qtTrId("导出色卡…"), this);
    exportBtn->setObjectName(QStringLiteral("palExport"));
    exportBtn->setAutoDefault(false);
    auto* copyAllBtn = new QPushButton(qtTrId("复制全部"), this);
    copyAllBtn->setObjectName(QStringLiteral("palCopyAll"));
    copyAllBtn->setProperty("janusPrimary", true);
    copyAllBtn->setToolTip(qtTrId("复制全部 HEX，每行一个"));
    copyAllBtn->setDefault(true);
    actions->addWidget(exportBtn);
    actions->addWidget(copyAllBtn);
    body->addLayout(actions);

    // 状态行:复制 / 导出后回报;平时收起。
    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("palStatus"));
    m_status->setFixedHeight(28);
    m_status->setContentsMargins(14, 0, 14, 0);
    m_status->hide();
    root->addWidget(m_status);

    connect(copyAllBtn, &QPushButton::clicked, this, &PaletteDialog::copyAll);
    connect(exportBtn,  &QPushButton::clicked, this, &PaletteDialog::exportCard);
    connect(m_k, &janus::ui::EditSegment::currentChanged, this, [this](int) { rebuild(); });

    rebuild();
}

QString PaletteDialog::hexOf(const QColor& c) {
    return c.name(QColor::HexRgb).toUpper();
}

void PaletteDialog::showStatus(const QString& text, bool success) {
    const auto mode = modeOf(this);
    const QColor c = success ? janus::core::tokenColor(janus::plugin::ThemeToken::Success, mode)
                             : janus::core::tokenColor(janus::plugin::ThemeToken::TextFaint, mode);
    m_status->setStyleSheet(QStringLiteral("QLabel#palStatus{color:%1;font-size:11px;"
                                           "border-top:1px solid %2;}")
        .arg(c.name(), janus::core::tokenColor(janus::plugin::ThemeToken::Hairline, mode).name()));
    m_status->setText(text);
    m_status->show();
}

void PaletteDialog::rebuild() {
    const int idx = m_k ? qBound(0, m_k->current(), 2) : kDefaultIndex;
    const int k = kCounts[idx];
    m_swatches = palette::extract(m_source, k);
    static_cast<PaletteStrip*>(m_strip)->setSwatches(m_swatches);

    // 清空旧色块。同步 delete(rebuild 由分段触发,非色块信号回调期,即删安全):
    // deleteLater 会让旧色块滞留到事件循环,与新色块并存造成瞬时重复。
    QLayoutItem* item = nullptr;
    while ((item = m_swatchLayout->takeAt(0)) != nullptr) {
        delete item->widget();
        delete item;
    }

    // 12 色排三列小色块,其余两列大色块。
    const int cols = k == 12 ? 3 : 2;
    const int px = k == 12 ? 22 : 30;
    int i = 0;
    for (const palette::Swatch& s : m_swatches) {
        auto* tile = new SwatchRow(s, px, m_swatchHost);
        const QString hex = hexOf(s.color);
        connect(tile, &QPushButton::clicked, this, [this, tile, hex]() {
            QApplication::clipboard()->setText(hex);
            for (auto* other : m_swatchHost->findChildren<QPushButton*>(QStringLiteral("palSwatch")))
                static_cast<SwatchRow*>(other)->setCopied(other == tile);
            showStatus(qtTrId("已复制 %1 到剪贴板").arg(hex), true);
        });
        m_swatchLayout->addWidget(tile, i / cols, i % cols);
        ++i;
    }
    for (int c = 0; c < 3; ++c) m_swatchLayout->setColumnStretch(c, c < cols ? 1 : 0);
    adjustSize();
}

void PaletteDialog::copyAll() {
    QStringList lines;
    lines.reserve(m_swatches.size());
    for (const palette::Swatch& s : m_swatches) lines << hexOf(s.color);
    QApplication::clipboard()->setText(lines.join(QLatin1Char('\n')));
    showStatus(qtTrId("已复制 %1 个颜色到剪贴板").arg(lines.size()), true);
}

void PaletteDialog::exportCard() {
    if (m_swatches.isEmpty()) return;
    const QString path = QFileDialog::getSaveFileName(
        this, qtTrId("导出色卡"),
        QStringLiteral("palette.png"), qtTrId("PNG 图片 (*.png)"));
    if (path.isEmpty()) return;
    const QImage card = palette::renderCard(m_swatches, 800);
    // 失败(空图/不可写路径/权限)给反馈,避免用户以为已导出(Codex 复核低 2)。
    if (card.isNull() || !card.save(path, "PNG")) {
        QMessageBox::warning(this, qtTrId("导出色卡"),
                             qtTrId("保存失败:%1").arg(path));
        return;
    }
    showStatus(qtTrId("已导出色卡"), true);
}
