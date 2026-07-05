#include "WatermarkDialog.h"

#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontComboBox>

#include <cmath>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QMouseEvent>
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

    m_font = new QFontComboBox(this);
    m_font->setObjectName(QStringLiteral("wmFont"));
    form->addRow(QStringLiteral("字体:"), m_font);

    auto* colorBtn = new QPushButton(QStringLiteral("文字颜色..."), this);
    colorBtn->setObjectName(QStringLiteral("wmColor"));
    // 设计 4 色板 + 自定义颜色钮同行。
    auto* colorRow = new QHBoxLayout;
    const QColor kSwatches[4] = {QColor(0xff, 0xff, 0xff), QColor(0x11, 0x11, 0x11),
                                 QColor(0xe0, 0x45, 0x7b), QColor(0x19, 0xb3, 0xc4)};
    for (int i = 0; i < 4; ++i) {
        auto* sw = new QPushButton(this);
        sw->setObjectName(QStringLiteral("wmSwatch%1").arg(i));
        sw->setFixedSize(22, 22);
        sw->setAutoDefault(false);
        sw->setStyleSheet(QStringLiteral(
            "QPushButton{background:%1;border-radius:11px;border:1px solid #777;}")
                              .arg(kSwatches[i].name()));
        const QColor col = kSwatches[i];
        connect(sw, &QPushButton::clicked, this, [this, col]() {
            m_color = col;
            updatePreview();
        });
        colorRow->addWidget(sw);
    }
    colorRow->addWidget(colorBtn);
    colorRow->addStretch(1);
    form->addRow(QStringLiteral("颜色:"), colorRow);

    // 效果四选一(设计 chips:无/阴影/描边/底板;联动下方微调控件)。
    auto* fxRow = new QHBoxLayout;
    const char* kFx[] = {"无", "阴影", "描边", "底板"};
    for (int i = 0; i < 4; ++i) {
        auto* fx = new QPushButton(QString::fromUtf8(kFx[i]), this);
        fx->setObjectName(QStringLiteral("wmFx%1").arg(i));
        fx->setCheckable(true);
        fx->setChecked(i == 0);
        fx->setAutoDefault(false);
        connect(fx, &QPushButton::clicked, this, [this, i]() { selectEffect(i); });
        m_fx.push_back(fx);
        fxRow->addWidget(fx);
    }
    fxRow->addStretch(1);
    form->addRow(QStringLiteral("效果:"), fxRow);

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
    m_tile->setObjectName(QStringLiteral("wmTile"));
    form->addRow(QString(), m_tile);

    m_rotation = new QSlider(Qt::Horizontal, this);
    m_rotation->setObjectName(QStringLiteral("wmRotation"));
    m_rotation->setRange(-90, 90);
    m_rotation->setValue(0);
    form->addRow(QStringLiteral("旋转:"), m_rotation);

    m_margin = new QSlider(Qt::Horizontal, this);
    m_margin->setObjectName(QStringLiteral("wmMargin"));
    m_margin->setRange(0, 48);
    m_margin->setValue(0);
    form->addRow(QStringLiteral("边距:"), m_margin);

    // Logo / 图片水印(引擎 applyImageWatermark 已就绪,此处补 UI)。
    auto* logoRow = new QHBoxLayout;
    auto* logoBtn = new QPushButton(QStringLiteral("导入 Logo..."), this);
    logoBtn->setObjectName(QStringLiteral("wmLogoImport"));
    logoBtn->setAutoDefault(false);
    auto* logoClear = new QPushButton(QStringLiteral("清除"), this);
    logoClear->setObjectName(QStringLiteral("wmLogoClear"));
    logoClear->setAutoDefault(false);
    m_logoLabel = new QLabel(QStringLiteral("未选择(使用文字水印)"), this);
    m_logoLabel->setObjectName(QStringLiteral("wmLogoPath"));
    logoRow->addWidget(logoBtn);
    logoRow->addWidget(logoClear);
    logoRow->addWidget(m_logoLabel, 1);
    form->addRow(QStringLiteral("Logo:"), logoRow);
    connect(logoBtn, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this, QStringLiteral("导入 Logo"), QString(),
            QStringLiteral("图片 (*.png *.jpg *.jpeg *.webp *.bmp)"));
        if (path.isEmpty()) return;
        QImage img(path);
        if (img.isNull()) return;
        m_logo = img;
        m_logoLabel->setText(QFileInfo(path).fileName());
        updatePreview();
    });
    connect(logoClear, &QPushButton::clicked, this, [this]() {
        m_logo = QImage();
        m_logoLabel->setText(QStringLiteral("未选择(使用文字水印)"));
        updatePreview();
    });

    layout->addLayout(form);

    m_preview = new QLabel(this);
    m_preview->setObjectName(QStringLiteral("wmPreview"));
    m_preview->setMinimumSize(240, 160);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setFrameShape(QFrame::StyledPanel);
    // 片6:预览上拖拽微调水印位置(offset);抓手光标提示可拖。
    m_preview->setCursor(Qt::OpenHandCursor);
    m_preview->installEventFilter(this);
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
    connect(m_stroke, &QSpinBox::valueChanged, this, [this]() {
        // 手动微调 → 效果 chips 进入"自定义"态(全不选,消除状态错觉)。
        for (QPushButton* fx : m_fx) fx->setChecked(false);
        updatePreview();
    });
    connect(m_shadow, &QCheckBox::toggled, this, [this]() {
        for (QPushButton* fx : m_fx) fx->setChecked(false);
        updatePreview();
    });
    connect(m_opacity, &QSlider::valueChanged, this, [this]() { updatePreview(); });
    connect(m_anchor, &QComboBox::currentIndexChanged, this, [this]() {
        m_offset = QPoint();   // 片6:换锚点=重新定位,拖拽偏移复位
        updatePreview();
    });
    connect(m_tile, &QCheckBox::toggled, this, [this](bool on) {
        if (m_margin) m_margin->setEnabled(!on);   // 平铺无锚点边距语义
        m_offset = QPoint();   // 片6修正:offset 在 tile(相位)/非 tile(锚点)
                               // 语义不同,切换即复位防跳位(Codex 中级项)
        updatePreview();
    });
    connect(m_font, &QFontComboBox::currentFontChanged, this,
            [this]() { updatePreview(); });
    connect(m_rotation, &QSlider::valueChanged, this, [this]() { updatePreview(); });
    connect(m_margin, &QSlider::valueChanged, this, [this]() { updatePreview(); });

    updatePreview();
}

void WatermarkDialog::selectEffect(int index) {
    for (int k = 0; k < m_fx.size(); ++k) m_fx[k]->setChecked(k == index);
    // 联动微调控件:效果 chips 是快捷入口,细项仍可单独调。
    const QSignalBlocker bs(m_shadow), bk(m_stroke);
    m_backplate = (index == 3);
    m_shadow->setChecked(index == 1);
    if (index == 2 && m_stroke->value() == 0) m_stroke->setValue(2);
    if (index != 2) m_stroke->setValue(0);
    updatePreview();
}

watermark::TextStyle WatermarkDialog::textStyle() const {
    watermark::TextStyle s;
    s.text = m_text->text();
    // 基于应用字体（显式携带 family），避免空 family 在某些字体环境下渲染失败。
    QFont f = m_font ? m_font->currentFont() : QApplication::font();
    f.setPointSize(m_size->value());
    s.font = f;
    s.color = m_color;
    s.strokeWidth = m_stroke->value();
    s.shadow = m_shadow->isChecked();
    s.backplate = m_backplate;
    return s;
}

watermark::Placement WatermarkDialog::placement() const {
    watermark::Placement p;
    p.anchor = watermark::Anchor(m_anchor->currentData().toInt());
    p.opacity = m_opacity->value() / 100.0;
    p.tile = m_tile->isChecked();
    p.rotationDeg = m_rotation ? m_rotation->value() : 0;
    p.margin = m_margin ? m_margin->value() : 0;
    p.offset = m_offset;   // 片6:画布拖拽微调(源图像素)
    return p;
}

double WatermarkDialog::previewScale() const {
    return (m_source.width() > 0 && m_previewBase.width() > 0)
               ? double(m_previewBase.width()) / double(m_source.width())
               : 1.0;
}

bool WatermarkDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched != m_preview) return QDialog::eventFilter(watched, event);
    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() != Qt::LeftButton) break;
        // 仅 pixmap 实际区域(QLabel 居中留白不算画布,Codex 中级项)。
        const QPixmap pm = m_preview->pixmap();
        if (!pm.isNull()) {
            const QSize ps = pm.deviceIndependentSize().toSize();
            const QRect pmRect(QPoint((m_preview->width() - ps.width()) / 2,
                                      (m_preview->height() - ps.height()) / 2),
                               ps);
            if (!pmRect.contains(me->pos())) break;
        }
        m_dragging = true;
        m_dragLast = me->pos();
        m_preview->setCursor(Qt::ClosedHandCursor);
        return true;
    }
    case QEvent::MouseMove: {
        if (!m_dragging) break;
        auto* me = static_cast<QMouseEvent*>(event);
        const QPoint delta = me->pos() - m_dragLast;
        m_dragLast = me->pos();
        // 预览像素 → 源图像素(scale≤1 时放大);极端比例钳制防暴增
        // (Codex 中级项)。跟手累计,实时重渲。
        const double scale = qMax(previewScale(), 1e-6);
        m_offset += QPoint(int(std::lround(delta.x() / scale)),
                           int(std::lround(delta.y() / scale)));
        updatePreview();
        return true;
    }
    case QEvent::MouseButtonRelease: {
        if (!m_dragging) break;
        m_dragging = false;
        m_preview->setCursor(Qt::OpenHandCursor);
        return true;
    }
    default:
        break;
    }
    return QDialog::eventFilter(watched, event);
}

void WatermarkDialog::updatePreview() {
    if (m_previewBase.isNull() || !m_preview) return;
    // 预览基图按目标尺寸缩放后字号也需等比，简化处理直接在缩略图上套用。
    // 有 Logo 时走图片水印(Logo 缩到预览比例)。
    QImage shown;
    if (!m_logo.isNull()) {
        // 所见即所得:Logo 按预览缩略比例等比缩小(与 accept 全尺寸一致),
        // margin/offset 同步缩放(Codex review 高级项)。
        const double scale = m_source.width() > 0
            ? double(m_previewBase.width()) / double(m_source.width()) : 1.0;
        QImage mark = m_logo;
        if (scale < 1.0 && mark.width() > 1)
            mark = mark.scaledToWidth(
                qMax(1, int(std::lround(mark.width() * scale))),
                Qt::SmoothTransformation);
        watermark::Placement pl = placement();
        pl.offset = QPoint(int(std::lround(pl.offset.x() * scale)),
                           int(std::lround(pl.offset.y() * scale)));
        pl.margin = int(std::lround(pl.margin * scale));
        shown = watermark::applyImageWatermark(m_previewBase, mark, pl);
    } else {
        // 片6:offset 语义为源图像素,预览按比例缩放保证拖拽跟手
        // (margin/字号维持既有"简化处理"不缩)。
        watermark::Placement pl = placement();
        const double scale = previewScale();
        pl.offset = QPoint(int(std::lround(pl.offset.x() * scale)),
                           int(std::lround(pl.offset.y() * scale)));
        shown = watermark::applyTextWatermark(m_previewBase, textStyle(), pl);
    }
    if (!shown.isNull()) m_preview->setPixmap(QPixmap::fromImage(shown));
}
