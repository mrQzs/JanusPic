#include "WatermarkDialog.h"

#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPixmap>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

WatermarkDialog::WatermarkDialog(const QImage& source, QWidget* parent)
    : QDialog(parent), m_source(source) {
    setObjectName(QStringLiteral("watermarkDialog"));
    setWindowTitle(QStringLiteral("添加水印"));

    m_previewBase = source.width() > 360 || source.height() > 240
        ? source.scaled(360, 240, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        : source;

    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;

    m_text = new QLineEdit(this);
    m_text->setObjectName(QStringLiteral("wmText"));
    m_text->setText(QStringLiteral("JanusPic"));
    form->addRow(QStringLiteral("文字:"), m_text);

    m_size = new QSpinBox(this);
    m_size->setObjectName(QStringLiteral("wmSize"));
    m_size->setRange(6, 400);
    m_size->setValue(24);
    form->addRow(QStringLiteral("字号:"), m_size);

    auto* colorBtn = new QPushButton(QStringLiteral("文字颜色..."), this);
    colorBtn->setObjectName(QStringLiteral("wmColor"));
    form->addRow(QString(), colorBtn);

    m_stroke = new QSpinBox(this);
    m_stroke->setObjectName(QStringLiteral("wmStroke"));
    m_stroke->setRange(0, 20);
    form->addRow(QStringLiteral("描边宽度:"), m_stroke);

    m_shadow = new QCheckBox(QStringLiteral("阴影"), this);
    m_shadow->setObjectName(QStringLiteral("wmShadow"));
    form->addRow(QString(), m_shadow);

    m_opacity = new QSlider(Qt::Horizontal, this);
    m_opacity->setObjectName(QStringLiteral("wmOpacity"));
    m_opacity->setRange(0, 100);
    m_opacity->setValue(80);
    form->addRow(QStringLiteral("不透明度:"), m_opacity);

    m_anchor = new QComboBox(this);
    m_anchor->setObjectName(QStringLiteral("wmAnchor"));
    const char* kAnchors[] = {"左上", "上中", "右上", "左中", "居中",
                              "右中", "左下", "下中", "右下"};
    for (int i = 0; i < 9; ++i) m_anchor->addItem(QString::fromUtf8(kAnchors[i]), i);
    m_anchor->setCurrentIndex(int(watermark::Anchor::BottomRight));
    form->addRow(QStringLiteral("位置:"), m_anchor);

    m_tile = new QCheckBox(QStringLiteral("平铺覆盖整图"), this);
    m_tile->setObjectName(QStringLiteral("wmTile"));
    form->addRow(QString(), m_tile);

    layout->addLayout(form);

    m_preview = new QLabel(this);
    m_preview->setObjectName(QStringLiteral("wmPreview"));
    m_preview->setMinimumSize(240, 160);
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
        const QColor c = QColorDialog::getColor(m_color, this, QStringLiteral("文字颜色"));
        if (c.isValid()) { m_color = c; updatePreview(); }
    });
    connect(m_text, &QLineEdit::textChanged, this, [this]() { updatePreview(); });
    connect(m_size, &QSpinBox::valueChanged, this, [this]() { updatePreview(); });
    connect(m_stroke, &QSpinBox::valueChanged, this, [this]() { updatePreview(); });
    connect(m_shadow, &QCheckBox::toggled, this, [this]() { updatePreview(); });
    connect(m_opacity, &QSlider::valueChanged, this, [this]() { updatePreview(); });
    connect(m_anchor, &QComboBox::currentIndexChanged, this, [this]() { updatePreview(); });
    connect(m_tile, &QCheckBox::toggled, this, [this]() { updatePreview(); });

    updatePreview();
}

watermark::TextStyle WatermarkDialog::textStyle() const {
    watermark::TextStyle s;
    s.text = m_text->text();
    // 基于应用字体（显式携带 family），避免空 family 在某些字体环境下渲染失败。
    QFont f = QApplication::font();
    f.setPointSize(m_size->value());
    s.font = f;
    s.color = m_color;
    s.strokeWidth = m_stroke->value();
    s.shadow = m_shadow->isChecked();
    return s;
}

watermark::Placement WatermarkDialog::placement() const {
    watermark::Placement p;
    p.anchor = watermark::Anchor(m_anchor->currentData().toInt());
    p.opacity = m_opacity->value() / 100.0;
    p.tile = m_tile->isChecked();
    return p;
}

void WatermarkDialog::updatePreview() {
    if (m_previewBase.isNull() || !m_preview) return;
    // 预览基图按目标尺寸缩放后字号也需等比，简化处理直接在缩略图上套用。
    const QImage shown = watermark::applyTextWatermark(m_previewBase, textStyle(), placement());
    if (!shown.isNull()) m_preview->setPixmap(QPixmap::fromImage(shown));
}
