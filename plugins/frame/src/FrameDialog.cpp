#include <QCoreApplication>
#include "FrameDialog.h"

#include "janus/ui/EditToolKit.h"
#include "janus/ui/JanusSlider.h"

#include <QButtonGroup>
#include <QColorDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QLocale>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <cmath>
#include <iterator>

namespace {
// 边框底色属于内容色(B6-01「色」):不随主题。
struct ContentColor { QRgb rgb; const char* name; };
constexpr ContentColor kBedColors[] = {
    {0xFFFFFF, QT_TRID_NOOP("白")}, {0xFAFAF7, QT_TRID_NOOP("米白")},
    {0x1D2330, QT_TRID_NOOP("墨")}, {0x000000, QT_TRID_NOOP("黑")},
    {0xE8483C, QT_TRID_NOOP("红")},
};

QLabel* monoValue(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    QFont f = l->font();
    f.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"),
                   QStringLiteral("Consolas"), QStringLiteral("Microsoft YaHei UI")});
    f.setPixelSize(12);
    l->setFont(f);
    l->setFixedWidth(52);
    l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    return l;
}

janus::ui::JanusSlider* editSlider(int lo, int hi, int value, QWidget* parent) {
    auto* s = new janus::ui::JanusSlider(Qt::Horizontal, parent);
    s->setKnobStyle(janus::ui::JanusSlider::KnobStyle::Outline);
    s->setRange(lo, hi);
    s->setValue(value);
    return s;
}

QHBoxLayout* sliderRow(QSlider* slider, QLabel* value) {
    auto* row = new QHBoxLayout;
    row->addWidget(slider, 1);
    row->addWidget(value);
    return row;
}

// 样式卡缩略:同一块示意渐变,外面套各样式的边。
void paintLookPreview(QPainter& p, const QRectF& r, frame::Look look) {
    QLinearGradient g(r.topLeft(), r.bottomLeft());
    g.setColorAt(0, QColor(0x7E6A80));
    g.setColorAt(1, QColor(0xD9A07E));
    p.setPen(Qt::NoPen);
    switch (look) {
    case frame::Look::None:
        p.fillRect(r, g);
        break;
    case frame::Look::Solid:
        p.fillRect(r, Qt::white);
        p.fillRect(r.adjusted(5, 5, -5, -5), g);
        break;
    case frame::Look::Thin:
        p.fillRect(r, Qt::white);
        p.fillRect(r.adjusted(4, 4, -4, -4), QColor(0x1D2330));
        p.fillRect(r.adjusted(5, 5, -5, -5), g);
        break;
    case frame::Look::Polaroid:
        p.fillRect(r, QColor(0xFAFAF7));
        p.fillRect(r.adjusted(4, 4, -4, -10), g);
        break;
    case frame::Look::Film:
        p.fillRect(r, QColor(0x111111));
        p.fillRect(r.adjusted(5, 5, -5, -5), g);
        break;
    case frame::Look::Shadow: {
        const QRectF inner = r.adjusted(8, 5, -8, -8);
        for (int i = 4; i >= 1; --i) {
            p.setBrush(QColor(0, 0, 0, 22));
            p.drawRoundedRect(inner.translated(0, 2).adjusted(-i, -i + 1, i, i), 3, 3);
        }
        p.fillRect(inner, g);
        break;
    }
    }
}
}  // namespace

FrameDialog::FrameDialog(const QImage& source, const QString& exifCaption,
                         const QString& exifLine2, QWidget* parent)
    : QDialog(parent), m_source(source), m_exifCaption(exifCaption),
      m_exifLine2(exifLine2) {
    setObjectName(QStringLiteral("frameDialog"));
    setWindowTitle(qtTrId("加边框"));
    janus::ui::fitDialogToScreen(this, QSize(1120, 720), QSize(900, 600));

    m_previewBase = source.width() > 600 || source.height() > 460
        ? source.scaled(600, 460, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        : source;

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    root->addLayout(body, 1);

    auto* stage = new QFrame(this);
    stage->setObjectName(QStringLiteral("editStage"));
    auto* stageLay = new QVBoxLayout(stage);
    stageLay->setContentsMargins(24, 56, 24, 24);
    m_preview = new QLabel(stage);
    m_preview->setObjectName(QStringLiteral("frPreview"));
    m_preview->setMinimumSize(240, 180);
    m_preview->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);   // 不让预览图撑大窗口
    m_preview->setAlignment(Qt::AlignCenter);
    stageLay->addWidget(m_preview, 1);
    m_compare = new janus::ui::CompareSegment(
        {QStringLiteral("frViewBefore"), QStringLiteral("frViewCompare"),
         QStringLiteral("frViewAfter")}, stage);
    connect(m_compare, &janus::ui::CompareSegment::currentChanged, this,
            [this](int) { updatePreview(); });
    m_tag = new janus::ui::StageTag(stage);
    body->addWidget(stage, 1);

    auto* panel = new janus::ui::EditPanel(this);
    panel->setFixedWidth(380);
    body->addWidget(panel);

    // ---- 样式六选(设计 B6-08 卡片):无/纯色/细线/拍立得/胶片/浮影 ----
    auto* styleSec = new janus::ui::EditSection(qtTrId("样式"), panel);
    auto* cards = new QGridLayout;
    cards->setSpacing(6);
    struct Lk { const char* text; const char* name; frame::Look look; };
    const Lk lks[] = {
        {QT_TRID_NOOP("无"),     "frLookNone",     frame::Look::None},
        {QT_TRID_NOOP("纯色"),   "frLookSolid",    frame::Look::Solid},
        {QT_TRID_NOOP("细线"),   "frLookThin",     frame::Look::Thin},
        {QT_TRID_NOOP("拍立得"), "frLookPolaroid", frame::Look::Polaroid},
        {QT_TRID_NOOP("胶片"),   "frLookFilm",     frame::Look::Film},
        {QT_TRID_NOOP("浮影"),   "frLookShadow",   frame::Look::Shadow},
    };
    int ci = 0;
    for (const Lk& lk : lks) {
        auto* card = new janus::ui::EditCard(qtTrId(lk.text), styleSec);
        card->setObjectName(QString::fromUtf8(lk.name));
        const frame::Look look = lk.look;
        card->setPreview([look](QPainter& p, const QRectF& r) { paintLookPreview(p, r, look); }, 34);
        card->setMinimumCardHeight(60);
        card->setChecked(look == frame::Look::Solid);
        connect(card, &QPushButton::clicked, this, [this, look]() { selectLook(look); });
        m_lookCards.push_back(card);
        cards->addWidget(card, ci / 3, ci % 3);
        ++ci;
    }
    styleSec->addRow(QString(), cards);
    panel->addSection(styleSec);

    // ---- 参数:底色(内容色)、填充、宽度、圆角、投影 ----
    auto* params = new janus::ui::EditSection(qtTrId("参数"), panel);
    auto* swatchLay = new QHBoxLayout;
    swatchLay->setSpacing(0);
    m_swatches = new QButtonGroup(this);
    m_swatches->setExclusive(true);
    for (int i = 0; i < int(std::size(kBedColors)); ++i) {
        auto* sw = new janus::ui::EditSwatch(QColor(kBedColors[i].rgb), qtTrId(kBedColors[i].name), params);
        sw->setObjectName(QStringLiteral("frSwatch%1").arg(i));
        m_swatches->addButton(sw, i);
        swatchLay->addWidget(sw);
    }
    auto* colorBtn = new QPushButton(QStringLiteral("…"), params);
    colorBtn->setObjectName(QStringLiteral("frColor"));
    colorBtn->setAutoDefault(false);
    colorBtn->setFixedSize(30, 26);
    colorBtn->setToolTip(qtTrId("自定义颜色…"));
    colorBtn->setAccessibleName(qtTrId("自定义颜色"));
    swatchLay->addSpacing(4);
    swatchLay->addWidget(colorBtn);
    swatchLay->addStretch(1);
    m_swatches->button(0)->setChecked(true);
    m_colorRow = params->addRow(qtTrId("底色"), swatchLay);
    connect(m_swatches, &QButtonGroup::idClicked, this, [this](int id) {
        m_color = QColor(kBedColors[id].rgb);
        updatePreview();
    });
    connect(colorBtn, &QPushButton::clicked, this, [this]() {
        const QColor c = QColorDialog::getColor(m_color, this, qtTrId("边框颜色"));
        if (!c.isValid()) return;
        m_color = c;
        m_swatches->setExclusive(false);
        for (QAbstractButton* b : m_swatches->buttons())
            b->setChecked(static_cast<janus::ui::EditSwatch*>(b)->color() == c);
        m_swatches->setExclusive(true);
        updatePreview();
    });

    m_fill = new janus::ui::EditSegment({qtTrId("纯色"), qtTrId("竖向渐变")},
                                        {QStringLiteral("frFillSolid"), QStringLiteral("frFillGradient")},
                                        params);
    params->addRow(qtTrId("填充"), m_fill);
    connect(m_fill, &janus::ui::EditSegment::currentChanged, this, [this]() { updatePreview(); });

    // 宽度百分比(短边 0-18%,步进 0.5;四边像素在下方「四边」里微调)。
    m_widthPct = editSlider(0, 36, 6, params);   // 3%
    m_widthPct->setObjectName(QStringLiteral("frWidthPct"));
    m_widthValue = monoValue(QStringLiteral("3%"), params);
    params->addRow(qtTrId("宽度"), sliderRow(m_widthPct, m_widthValue));
    m_widthPct->setAccessibleName(qtTrId("宽度"));
    connect(m_widthPct, &QSlider::valueChanged, this, [this](int v) {
        m_widthValue->setText(QStringLiteral("%1%").arg(QLocale().toString(v / 2.0, 'g', 3)));
        applyWidthPct();
    });
    m_corner = editSlider(0, 40, 0, params);
    m_corner->setObjectName(QStringLiteral("frCorner"));
    m_cornerValue = monoValue(QStringLiteral("0 px"), params);
    params->addRow(qtTrId("圆角"), sliderRow(m_corner, m_cornerValue));
    m_corner->setAccessibleName(qtTrId("圆角"));
    connect(m_corner, &QSlider::valueChanged, this, [this](int v) {
        m_cornerValue->setText(QStringLiteral("%1 px").arg(v));
        updatePreview();
    });
    m_shadow = editSlider(0, 100, 0, params);
    m_shadow->setObjectName(QStringLiteral("frShadow"));
    m_shadowValue = monoValue(QStringLiteral("0%"), params);
    params->addRow(qtTrId("投影"), sliderRow(m_shadow, m_shadowValue));
    m_shadow->setAccessibleName(qtTrId("投影"));
    connect(m_shadow, &QSlider::valueChanged, this, [this](int v) {
        m_shadowValue->setText(QStringLiteral("%1%").arg(v));
        updatePreview();
    });
    panel->addSection(params);

    // ---- 四边像素微调(折叠,默认收起) ----
    auto* sides = new janus::ui::EditSection(qtTrId("四边"), panel);
    sides->setCollapsible(true);
    sides->setExpanded(false);
    auto* sideGrid = new QGridLayout;
    sideGrid->setHorizontalSpacing(10);
    sideGrid->setVerticalSpacing(8);
    const auto mkSpin = [sides, sideGrid](const QString& label, const QString& name, int row, int col) {
        auto* sp = new QSpinBox(sides);
        sp->setObjectName(name);
        sp->setRange(0, 2000);
        sp->setSuffix(QStringLiteral(" px"));
        sp->setAccessibleName(label);
        auto* l = new QLabel(label, sides);
        l->setProperty("janusRole", QStringLiteral("editRowLabel"));
        l->setBuddy(sp);
        sideGrid->addWidget(l, row, col * 2);
        sideGrid->addWidget(sp, row, col * 2 + 1);
        return sp;
    };
    m_left   = mkSpin(qtTrId("左"), QStringLiteral("frLeft"),   0, 0);
    m_top    = mkSpin(qtTrId("上"), QStringLiteral("frTop"),    0, 1);
    m_right  = mkSpin(qtTrId("右"), QStringLiteral("frRight"),  1, 0);
    m_bottom = mkSpin(qtTrId("下"), QStringLiteral("frBottom"), 1, 1);
    sideGrid->setColumnStretch(1, 1);
    sideGrid->setColumnStretch(3, 1);
    sides->addRow(QString(), sideGrid);
    panel->addSection(sides);

    // ---- EXIF 铭牌 ----
    auto* exif = new janus::ui::EditSection(qtTrId("EXIF 铭牌"), panel);
    m_embedExif = new janus::ui::EditSwitch(QString(), exif);
    m_embedExif->setObjectName(QStringLiteral("frEmbedExif"));
    m_embedExif->setEnabled(!m_exifCaption.isEmpty());
    m_embedExif->setToolTip(m_exifCaption.isEmpty()
        ? qtTrId("这张图片没有可用的拍摄参数")
        : qtTrId("在底边加一行拍摄参数（读自原文件）"));
    exif->addRow(qtTrId("显示"), m_embedExif);
    m_exifSeg = new janus::ui::EditSegment(
        {qtTrId("精简"), qtTrId("详细"), qtTrId("徽标")},
        {QStringLiteral("frExifCompact"), QStringLiteral("frExifDetailed"), QStringLiteral("frExifBadge")},
        exif);
    m_exifLayoutRow = exif->addRow(qtTrId("布局"), m_exifSeg);
    m_exifLayoutRow->hide();
    connect(m_exifSeg, &janus::ui::EditSegment::currentChanged, this, [this](int i) {
        m_exifLayout = frame::ExifLayout(i);
        updatePreview();
    });
    m_readout = new QLabel(exif);
    m_readout->setObjectName(QStringLiteral("frNote"));
    m_readout->setProperty("janusRole", QStringLiteral("rowDesc"));
    m_readout->setWordWrap(true);
    exif->addWidget(m_readout);
    panel->addSection(exif);

    // ---- 统一底栏 ----
    auto* footer = new janus::ui::EditFooter(this);
    footer->setHistoryVisible(false);
    root->addWidget(footer);
    connect(footer->resetButton(), &QPushButton::clicked, this, &FrameDialog::resetAll);
    connect(footer->cancelButton(), &QPushButton::clicked, this, &QDialog::reject);
    connect(footer->applyButton(), &QPushButton::clicked, this, [this] {
        m_saveAsRequested = false;
        accept();
    });
    connect(footer->applySaveAsButton(), &QPushButton::clicked, this, [this] {
        m_saveAsRequested = true;   // accept 后插件在应用成功后发 save-as.requested
        accept();
    });

    for (QSpinBox* sp : {m_left, m_top, m_right, m_bottom})
        connect(sp, &QSpinBox::valueChanged, this, [this]() { updatePreview(); });
    connect(m_embedExif, &QCheckBox::toggled, this, [this](bool on) {
        m_exifLayoutRow->setVisible(on);
        updatePreview();
    });

    applyWidthPct();
}

void FrameDialog::applyWidthPct() {
    if (!m_widthPct) return;
    // 半点=0.5%;像素按源图短边换算,拍立得底边 ×3。
    const int minEdge = qMin(m_source.width(), m_source.height());
    int px = int(minEdge * (m_widthPct->value() / 2.0) / 100.0);
    if (m_widthPct->value() > 0) px = qMax(1, px);   // 极小图不退化为无边
    const QSignalBlocker b1(m_left), b2(m_top), b3(m_right), b4(m_bottom);
    m_left->setValue(px);
    m_top->setValue(px);
    m_right->setValue(px);
    m_bottom->setValue(m_look == frame::Look::Polaroid ? px * 3 : px);
    updatePreview();
}

void FrameDialog::selectLook(frame::Look look) {
    m_look = look;
    for (int k = 0; k < m_lookCards.size(); ++k)
        m_lookCards[k]->setChecked(k == int(look));
    // 样式联动:无/浮影/胶片不用底色;拍立得默认米白厚底(经 applyWidthPct)。
    const bool colorless = look == frame::Look::None || look == frame::Look::Shadow
                           || look == frame::Look::Film;
    m_colorRow->setEnabled(!colorless);
    if (look == frame::Look::Polaroid && m_color == Qt::white) {
        m_color = QColor(kBedColors[1].rgb);
        m_swatches->button(1)->setChecked(true);
    }
    applyWidthPct();
}

void FrameDialog::resetAll() {
    {
        const QSignalBlocker b1(m_widthPct), b2(m_corner), b3(m_shadow), b4(m_embedExif);
        m_widthPct->setValue(6);
        m_corner->setValue(0);
        m_shadow->setValue(0);
        m_embedExif->setChecked(false);
    }
    m_widthValue->setText(QStringLiteral("3%"));
    m_cornerValue->setText(QStringLiteral("0 px"));
    m_shadowValue->setText(QStringLiteral("0%"));
    m_exifLayoutRow->hide();
    m_exifSeg->setCurrent(0);
    m_exifLayout = frame::ExifLayout::Compact;
    m_fill->setCurrent(0);
    m_color = Qt::white;
    m_swatches->button(0)->setChecked(true);
    m_compare->setCurrent(2);
    selectLook(frame::Look::Solid);
}

int FrameDialog::widthStep() const { return m_widthPct ? m_widthPct->value() : 0; }

void FrameDialog::setInitialState(const frame::Spec& s, int widthStep) {
    {
        const QSignalBlocker b1(m_widthPct), b2(m_corner), b3(m_shadow), b4(m_embedExif);
        m_widthPct->setValue(widthStep);
        m_corner->setValue(s.cornerRadius);
        m_shadow->setValue(s.shadowStrength);
        m_embedExif->setChecked(!s.caption.isEmpty() && m_embedExif->isEnabled());
    }
    m_widthValue->setText(QStringLiteral("%1%").arg(QLocale().toString(widthStep / 2.0, 'g', 3)));
    m_cornerValue->setText(QStringLiteral("%1 px").arg(s.cornerRadius));
    m_shadowValue->setText(QStringLiteral("%1%").arg(s.shadowStrength));
    m_exifLayout = s.exifLayout;
    m_exifSeg->setCurrent(int(s.exifLayout));
    m_exifLayoutRow->setVisible(m_embedExif->isChecked());
    m_fill->setCurrent(s.fill == frame::Fill::VerticalGradient ? 1 : 0);
    m_color = s.color;
    m_color2 = s.color2;
    m_swatches->setExclusive(false);
    for (QAbstractButton* b : m_swatches->buttons())
        b->setChecked(static_cast<janus::ui::EditSwatch*>(b)->color() == s.color);
    m_swatches->setExclusive(true);
    // 不走 selectLook:它会按宽度档位重算四边,还会把拍立得的白底换成米白。
    m_look = s.look;
    for (int k = 0; k < m_lookCards.size(); ++k)
        m_lookCards[k]->setChecked(k == int(s.look));
    m_colorRow->setEnabled(s.look != frame::Look::None && s.look != frame::Look::Shadow
                           && s.look != frame::Look::Film);
    {
        const QSignalBlocker b1(m_left), b2(m_top), b3(m_right), b4(m_bottom);
        m_left->setValue(s.left);
        m_top->setValue(s.top);
        m_right->setValue(s.right);
        m_bottom->setValue(s.bottom);
    }
    updatePreview();
}

frame::Spec FrameDialog::spec() const {
    frame::Spec s;
    s.left = m_left->value();
    s.top = m_top->value();
    s.right = m_right->value();
    s.bottom = m_bottom->value();
    s.fill = m_fill->current() == 1 ? frame::Fill::VerticalGradient : frame::Fill::Solid;
    s.color = m_color;
    s.color2 = m_color2;
    s.look = m_look;
    if (m_look == frame::Look::None) s.left = s.top = s.right = s.bottom = 0;
    s.cornerRadius = m_corner ? m_corner->value() : 0;
    s.shadowStrength = m_shadow ? m_shadow->value() : 0;
    s.exifLayout = m_exifLayout;
    if (m_embedExif->isChecked()) {
        s.caption = m_exifCaption;
        // 详细布局第二行(镜头等);随底色自动反色。
        s.captionLine2 = m_exifLine2;
        // 胶片底恒深黑 → 浅字;其余按所选底色明度反色。
        const bool darkBed = m_look == frame::Look::Film
                             || m_color.lightness() < 128;
        s.captionColor = darkBed ? QColor(225, 228, 232) : QColor(60, 60, 60);
    }
    return s;
}

void FrameDialog::updatePreview() {
    if (m_previewBase.isNull() || !m_preview) return;
    const frame::Spec full = spec();
    // 读数:四边像素与输出尺寸(全尺寸)。
    const QSize out(m_source.width() + full.left + full.right,
                    m_source.height() + full.top + full.bottom);
    QString sidesText;
    if (m_look == frame::Look::None)
        sidesText = qtTrId("无边框");
    else if (full.left == full.top && full.top == full.right && full.right == full.bottom)
        sidesText = qtTrId("四边各 %1 px").arg(full.left);
    else if (full.left == full.top && full.top == full.right)
        sidesText = qtTrId("左右上各 %1 px，底边 %2 px").arg(full.left).arg(full.bottom);
    else
        sidesText = qtTrId("左 %1 · 上 %2 · 右 %3 · 下 %4 px")
                        .arg(full.left).arg(full.top).arg(full.right).arg(full.bottom);
    m_readout->setText(qtTrId("%1 · 输出 %2 × %3").arg(sidesText).arg(out.width()).arg(out.height()));
    m_tag->setTag(qtTrId("输出 %1 × %2").arg(out.width()).arg(out.height()));

    // 预览:边宽与圆角按预览缩放比换算,看到的比例与全尺寸一致。
    const double k = m_source.width() > 0 ? double(m_previewBase.width()) / m_source.width() : 1.0;
    frame::Spec s = full;
    const auto sc = [k](int v) { return v > 0 ? qMax(1, int(std::lround(v * k))) : 0; };
    s.left = sc(full.left);
    s.top = sc(full.top);
    s.right = sc(full.right);
    s.bottom = sc(full.bottom);
    s.cornerRadius = sc(full.cornerRadius);
    const int mode = m_compare ? m_compare->current() : 2;
    QImage shown = mode == 0 ? m_previewBase : frame::apply(m_previewBase, s);
    if (mode == 1 && !shown.isNull()) {
        // 对比:左半原图(按边框偏移居中对齐),右半结果。
        shown = shown.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QPainter p(&shown);
        const int half = shown.width() / 2;
        p.save();
        p.setClipRect(QRect(0, 0, half, shown.height()));
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(QRect(0, 0, half, shown.height()), Qt::transparent);
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        p.drawImage(QPoint(s.left, s.top), m_previewBase);
        p.restore();
        p.fillRect(QRect(half - 1, 0, 2, shown.height()), Qt::white);
    }
    if (!shown.isNull()) m_preview->setPixmap(QPixmap::fromImage(shown));
}
