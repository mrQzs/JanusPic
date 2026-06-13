#include "FrameDialog.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

FrameDialog::FrameDialog(const QImage& source, const QString& exifCaption, QWidget* parent)
    : QDialog(parent), m_source(source), m_exifCaption(exifCaption) {
    setObjectName(QStringLiteral("frameDialog"));
    setWindowTitle(QStringLiteral("加边框"));

    m_previewBase = source.width() > 320 || source.height() > 240
        ? source.scaled(320, 240, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        : source;

    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;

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

    layout->addLayout(form);

    m_preview = new QLabel(this);
    m_preview->setObjectName(QStringLiteral("frPreview"));
    m_preview->setMinimumSize(240, 180);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setFrameShape(QFrame::StyledPanel);
    layout->addWidget(m_preview);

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
    if (m_embedExif->isChecked()) s.caption = m_exifCaption;
    return s;
}

void FrameDialog::updatePreview() {
    if (m_previewBase.isNull() || !m_preview) return;
    const QImage shown = frame::apply(m_previewBase, spec());
    if (!shown.isNull()) m_preview->setPixmap(QPixmap::fromImage(shown));
}
