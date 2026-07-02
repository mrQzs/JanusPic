#include "FrameDialog.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QHBoxLayout>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

FrameDialog::FrameDialog(const QImage& source, const QString& exifCaption,
                         const QString& exifLine2, QWidget* parent)
    : QDialog(parent), m_source(source), m_exifCaption(exifCaption),
      m_exifLine2(exifLine2) {
    setObjectName(QStringLiteral("frameDialog"));
    setWindowTitle(QStringLiteral("加边框"));

    m_previewBase = source.width() > 320 || source.height() > 240
        ? source.scaled(320, 240, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        : source;

    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;

    // ---- 样式六选(设计 P18):无/纯色/细线/拍立得/胶片/浮影 ----
    auto* lookRow = new QHBoxLayout;
    struct Lk { const char* text; const char* name; frame::Look look; };
    const Lk lks[] = {
        {"无",     "frLookNone",     frame::Look::None},
        {"纯色",   "frLookSolid",    frame::Look::Solid},
        {"细线",   "frLookThin",     frame::Look::Thin},
        {"拍立得", "frLookPolaroid", frame::Look::Polaroid},
        {"胶片",   "frLookFilm",     frame::Look::Film},
        {"浮影",   "frLookShadow",   frame::Look::Shadow},
    };
    for (const Lk& lk : lks) {
        auto* seg = new QPushButton(QString::fromUtf8(lk.text), this);
        seg->setObjectName(QString::fromUtf8(lk.name));
        seg->setCheckable(true);
        seg->setChecked(lk.look == frame::Look::Solid);
        seg->setAutoDefault(false);
        const frame::Look look = lk.look;
        connect(seg, &QPushButton::clicked, this, [this, look]() {
            selectLook(look);
        });
        m_lookSeg.push_back(seg);
        lookRow->addWidget(seg);
    }
    lookRow->addStretch(1);
    form->addRow(QStringLiteral("样式:"), lookRow);

    // ---- 设计 6 色点 + 自定义 ----
    auto* swRow = new QHBoxLayout;
    const QColor kSw[6] = {QColor(0xff, 0xff, 0xff), QColor(0x00, 0x00, 0x00),
                           QColor(0xf2, 0xed, 0xe4), QColor(0x1a, 0x1d, 0x22),
                           QColor(0xe0, 0x45, 0x7b), QColor(0x19, 0xb3, 0xc4)};
    for (int i = 0; i < 6; ++i) {
        auto* sw = new QPushButton(this);
        sw->setObjectName(QStringLiteral("frSwatch%1").arg(i));
        sw->setFixedSize(22, 22);
        sw->setAutoDefault(false);
        sw->setStyleSheet(QStringLiteral(
            "QPushButton{background:%1;border-radius:11px;border:1px solid #777;}")
                              .arg(kSw[i].name()));
        const QColor col = kSw[i];
        connect(sw, &QPushButton::clicked, this, [this, col]() {
            m_color = col;
            updatePreview();
        });
        m_swatches.push_back(sw);
        swRow->addWidget(sw);
    }
    swRow->addStretch(1);
    form->addRow(QStringLiteral("底色:"), swRow);

    // ---- 宽度百分比(短边 0-18%,步进 0.5;四边 spin 保留为高级微调) ----
    m_widthPct = new QSlider(Qt::Horizontal, this);
    m_widthPct->setObjectName(QStringLiteral("frWidthPct"));
    m_widthPct->setRange(0, 36);
    m_widthPct->setValue(10);   // 5%
    form->addRow(QStringLiteral("宽度 %:"), m_widthPct);
    connect(m_widthPct, &QSlider::valueChanged, this,
            [this]() { applyWidthPct(); });

    m_corner = new QSlider(Qt::Horizontal, this);
    m_corner->setObjectName(QStringLiteral("frCorner"));
    m_corner->setRange(0, 40);
    m_corner->setValue(0);
    form->addRow(QStringLiteral("圆角:"), m_corner);
    connect(m_corner, &QSlider::valueChanged, this, [this]() { updatePreview(); });

    m_shadow = new QSlider(Qt::Horizontal, this);
    m_shadow->setObjectName(QStringLiteral("frShadow"));
    m_shadow->setRange(0, 100);
    m_shadow->setValue(0);
    form->addRow(QStringLiteral("投影:"), m_shadow);
    connect(m_shadow, &QSlider::valueChanged, this, [this]() { updatePreview(); });

    m_preset = new QComboBox(this);
    m_preset->setObjectName(QStringLiteral("frPreset"));
    m_preset->addItems({QStringLiteral("自定义"), QStringLiteral("纯白"),
                        QStringLiteral("纯黑"), QStringLiteral("Polaroid"),
                        QStringLiteral("渐变灰")});
    form->addRow(QStringLiteral("预设:"), m_preset);

    auto mkSpin = [this, form](const QString& label, const QString& name, int val) {
        auto* sp = new QSpinBox(this);
        sp->setObjectName(name);
        sp->setRange(0, 2000);
        sp->setValue(val);
        sp->setSuffix(QStringLiteral(" px"));
        form->addRow(label, sp);
        return sp;
    };
    m_left   = mkSpin(QStringLiteral("左:"),   QStringLiteral("frLeft"),   20);
    m_top    = mkSpin(QStringLiteral("上:"),   QStringLiteral("frTop"),    20);
    m_right  = mkSpin(QStringLiteral("右:"),   QStringLiteral("frRight"),  20);
    m_bottom = mkSpin(QStringLiteral("下:"),   QStringLiteral("frBottom"), 20);

    m_fill = new QComboBox(this);
    m_fill->setObjectName(QStringLiteral("frFill"));
    m_fill->addItem(QStringLiteral("纯色"), int(frame::Fill::Solid));
    m_fill->addItem(QStringLiteral("竖向渐变"), int(frame::Fill::VerticalGradient));
    form->addRow(QStringLiteral("填充:"), m_fill);

    auto* colorBtn = new QPushButton(QStringLiteral("边框颜色..."), this);
    colorBtn->setObjectName(QStringLiteral("frColor"));
    form->addRow(QString(), colorBtn);

    m_embedExif = new QCheckBox(QStringLiteral("底边嵌入 EXIF 摘要"), this);
    m_embedExif->setObjectName(QStringLiteral("frEmbedExif"));
    m_embedExif->setEnabled(!m_exifCaption.isEmpty());
    form->addRow(QString(), m_embedExif);

    // ---- EXIF 卡布局三选:精简/详细/徽标 ----
    auto* exifRow = new QHBoxLayout;
    struct El { const char* text; const char* name; frame::ExifLayout lay; };
    const El els[] = {
        {"精简", "frExifCompact",  frame::ExifLayout::Compact},
        {"详细", "frExifDetailed", frame::ExifLayout::Detailed},
        {"徽标", "frExifBadge",    frame::ExifLayout::Badge},
    };
    for (const El& el : els) {
        auto* seg = new QPushButton(QString::fromUtf8(el.text), this);
        seg->setObjectName(QString::fromUtf8(el.name));
        seg->setCheckable(true);
        seg->setChecked(el.lay == frame::ExifLayout::Compact);
        seg->setAutoDefault(false);
        const frame::ExifLayout lay = el.lay;
        connect(seg, &QPushButton::clicked, this, [this, lay]() {
            m_exifLayout = lay;
            for (int k = 0; k < m_exifSeg.size(); ++k)
                m_exifSeg[k]->setChecked(int(lay) == k);
            updatePreview();
        });
        m_exifSeg.push_back(seg);
        exifRow->addWidget(seg);
    }
    exifRow->addStretch(1);
    form->addRow(QString(), exifRow);

    layout->addLayout(form);

    m_preview = new QLabel(this);
    m_preview->setObjectName(QStringLiteral("frPreview"));
    m_preview->setMinimumSize(240, 180);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setFrameShape(QFrame::StyledPanel);
    layout->addWidget(m_preview);

    auto* note = new QLabel(
        QStringLiteral("边框会增大画布尺寸 · EXIF 读自原文件"), this);
    note->setObjectName(QStringLiteral("frNote"));
    layout->addWidget(note);

    auto* buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    colorBtn->setAutoDefault(false);
    colorBtn->setDefault(false);
    connect(colorBtn, &QPushButton::clicked, this, [this]() {
        const QColor c = QColorDialog::getColor(m_color, this, QStringLiteral("边框颜色"));
        if (c.isValid()) { m_color = c; updatePreview(); }
    });
    for (QSpinBox* sp : {m_left, m_top, m_right, m_bottom})
        connect(sp, &QSpinBox::valueChanged, this, [this]() { updatePreview(); });
    connect(m_fill, &QComboBox::currentIndexChanged, this, [this]() { updatePreview(); });
    connect(m_embedExif, &QCheckBox::toggled, this, [this]() { updatePreview(); });
    connect(m_preset, &QComboBox::currentIndexChanged, this,
            [this](int idx) { applyPreset(idx); });

    updatePreview();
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
    for (int k = 0; k < m_lookSeg.size(); ++k)
        m_lookSeg[k]->setChecked(k == int(look));
    // 样式联动:无/浮影/胶片隐藏颜色段;拍立得厚底经 applyWidthPct。
    const bool colorless = look == frame::Look::None || look == frame::Look::Shadow
                           || look == frame::Look::Film;
    for (QPushButton* sw : m_swatches) sw->setEnabled(!colorless);
    applyWidthPct();
}

void FrameDialog::applyPreset(int idx) {
    // 0=自定义（不改）。
    switch (idx) {
    case 1:  // 纯白
        m_left->setValue(24); m_top->setValue(24); m_right->setValue(24); m_bottom->setValue(24);
        m_fill->setCurrentIndex(0); m_color = Qt::white; break;
    case 2:  // 纯黑
        m_left->setValue(24); m_top->setValue(24); m_right->setValue(24); m_bottom->setValue(24);
        m_fill->setCurrentIndex(0); m_color = Qt::black; break;
    case 3:  // Polaroid：窄边 + 厚底白
        m_left->setValue(18); m_top->setValue(18); m_right->setValue(18); m_bottom->setValue(64);
        m_fill->setCurrentIndex(0); m_color = Qt::white; break;
    case 4:  // 渐变灰
        m_left->setValue(28); m_top->setValue(28); m_right->setValue(28); m_bottom->setValue(28);
        m_fill->setCurrentIndex(1); m_color = QColor(90, 90, 90); m_color2 = QColor(220, 220, 220); break;
    default:
        break;
    }
    updatePreview();
}

frame::Spec FrameDialog::spec() const {
    frame::Spec s;
    s.left = m_left->value();
    s.top = m_top->value();
    s.right = m_right->value();
    s.bottom = m_bottom->value();
    s.fill = frame::Fill(m_fill->currentData().toInt());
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
    const QImage shown = frame::apply(m_previewBase, spec());
    if (!shown.isNull()) m_preview->setPixmap(QPixmap::fromImage(shown));
}
