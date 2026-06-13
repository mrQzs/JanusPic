#include "ColorAdjustDialog.h"

#include "HistogramWidget.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

namespace {

// 参数 ↔ JSON（预设持久化格式 version 1）。
QString paramsToJson(const color_adjust::Params& p) {
    QJsonObject o;
    o.insert(QStringLiteral("version"), 1);
    o.insert(QStringLiteral("brightness"), p.brightness);
    o.insert(QStringLiteral("contrast"), p.contrast);
    o.insert(QStringLiteral("gamma"), p.gamma);
    o.insert(QStringLiteral("saturation"), p.saturation);
    o.insert(QStringLiteral("temperature"), p.temperature);
    o.insert(QStringLiteral("tint"), p.tint);
    o.insert(QStringLiteral("shadows"), p.shadows);
    o.insert(QStringLiteral("highlights"), p.highlights);
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

color_adjust::Params paramsFromJson(const QString& json) {
    color_adjust::Params p;
    const QJsonObject o = QJsonDocument::fromJson(json.toUtf8()).object();
    p.brightness  = o.value(QStringLiteral("brightness")).toInt(0);
    p.contrast    = o.value(QStringLiteral("contrast")).toDouble(1.0);
    p.gamma       = o.value(QStringLiteral("gamma")).toDouble(1.0);
    p.saturation  = o.value(QStringLiteral("saturation")).toDouble(1.0);
    p.temperature = o.value(QStringLiteral("temperature")).toInt(0);
    p.tint        = o.value(QStringLiteral("tint")).toInt(0);
    p.shadows     = o.value(QStringLiteral("shadows")).toInt(0);
    p.highlights  = o.value(QStringLiteral("highlights")).toInt(0);
    return p;
}

}  // namespace

ColorAdjustDialog::ColorAdjustDialog(const QImage& source,
                                     PresetSaver saver, PresetLoader lister,
                                     PresetReader reader, QWidget* parent)
    : QDialog(parent), m_source(source),
      m_save(std::move(saver)), m_list(std::move(lister)), m_read(std::move(reader)) {
    setObjectName(QStringLiteral("colorAdjustDialog"));
    setWindowTitle(QStringLiteral("调色"));

    // 预览缩略基图：实时预览只在小图上跑管线（规格的缩略路径）。
    m_previewBase = source.width() > 360 || source.height() > 240
        ? source.scaled(360, 240, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        : source;

    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    m_brightness  = addSlider(form, QStringLiteral("亮度"),   QStringLiteral("caBrightness"), -100, 100, 0);
    m_contrast    = addSlider(form, QStringLiteral("对比度"), QStringLiteral("caContrast"),     50, 200, 100);
    m_gamma       = addSlider(form, QStringLiteral("Gamma"),  QStringLiteral("caGamma"),        10, 500, 100);
    m_saturation  = addSlider(form, QStringLiteral("饱和度"), QStringLiteral("caSaturation"),    0, 300, 100);
    m_temperature = addSlider(form, QStringLiteral("色温"),   QStringLiteral("caTemperature"), -100, 100, 0);
    m_tint        = addSlider(form, QStringLiteral("色调"),   QStringLiteral("caTint"),        -100, 100, 0);
    m_shadows     = addSlider(form, QStringLiteral("阴影"),   QStringLiteral("caShadows"),     -100, 100, 0);
    m_highlights  = addSlider(form, QStringLiteral("高光"),   QStringLiteral("caHighlights"),  -100, 100, 0);
    layout->addLayout(form);

    m_preview = new QLabel(this);
    m_preview->setObjectName(QStringLiteral("caPreview"));
    m_preview->setMinimumSize(240, 160);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setFrameShape(QFrame::StyledPanel);
    layout->addWidget(m_preview);

    m_histogram = new HistogramWidget(this);
    m_histogram->setObjectName(QStringLiteral("caHistogram"));
    layout->addWidget(m_histogram);

    auto* presetRow = new QHBoxLayout;
    m_presets = new QComboBox(this);
    m_presets->setObjectName(QStringLiteral("caPresets"));
    auto* applyPresetBtn = new QPushButton(QStringLiteral("应用预设"), this);
    auto* savePresetBtn  = new QPushButton(QStringLiteral("存为预设..."), this);
    auto* resetBtn       = new QPushButton(QStringLiteral("一键复位"), this);
    applyPresetBtn->setObjectName(QStringLiteral("caApplyPreset"));
    savePresetBtn->setObjectName(QStringLiteral("caSavePreset"));
    resetBtn->setObjectName(QStringLiteral("caReset"));
    presetRow->addWidget(new QLabel(QStringLiteral("预设:"), this));
    presetRow->addWidget(m_presets, /*stretch=*/1);
    presetRow->addWidget(applyPresetBtn);
    presetRow->addWidget(savePresetBtn);
    presetRow->addWidget(resetBtn);
    layout->addLayout(presetRow);

    auto* buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    // 滑杆交互不能让 Enter 被 autoDefault 按钮抢走（收藏夹面板同款教训）。
    for (QPushButton* btn : {applyPresetBtn, savePresetBtn, resetBtn}) {
        btn->setAutoDefault(false);
        btn->setDefault(false);
    }

    // 200ms 防抖：拖拽期间合并预览刷新（规格 §P13）。
    m_debounce = new QTimer(this);
    m_debounce->setSingleShot(true);
    m_debounce->setInterval(200);
    connect(m_debounce, &QTimer::timeout, this, [this]() { updatePreview(); });

    connect(resetBtn, &QPushButton::clicked, this, [this]() { resetAll(); });
    connect(applyPresetBtn, &QPushButton::clicked, this, [this]() {
        if (!m_read || m_presets->currentText().isEmpty()) return;
        const color_adjust::Params p = paramsFromJson(m_read(m_presets->currentText()));
        const QSignalBlocker b1(m_brightness), b2(m_contrast), b3(m_gamma),
            b4(m_saturation), b5(m_temperature), b6(m_tint), b7(m_shadows),
            b8(m_highlights);
        m_brightness->setValue(p.brightness);
        m_contrast->setValue(qRound(p.contrast * 100));
        m_gamma->setValue(qRound(p.gamma * 100));
        m_saturation->setValue(qRound(p.saturation * 100));
        m_temperature->setValue(p.temperature);
        m_tint->setValue(p.tint);
        m_shadows->setValue(p.shadows);
        m_highlights->setValue(p.highlights);
        schedulePreview();
    });
    connect(savePresetBtn, &QPushButton::clicked, this, [this]() {
        if (!m_save) return;
        bool ok = false;
        const QString name = QInputDialog::getText(
            this, QStringLiteral("存为预设"), QStringLiteral("预设名称:"),
            QLineEdit::Normal, QString(), &ok);
        if (!ok || name.trimmed().isEmpty()) return;
        m_save(name.trimmed(), paramsToJson(params()));
        reloadPresets();
    });

    reloadPresets();
    updatePreview();
}

QSlider* ColorAdjustDialog::addSlider(QFormLayout* form, const QString& label,
                                      const QString& objectName,
                                      int min, int max, int value) {
    auto* slider = new QSlider(Qt::Horizontal, this);
    slider->setObjectName(objectName);
    slider->setRange(min, max);
    slider->setValue(value);
    slider->setMinimumWidth(220);
    connect(slider, &QSlider::valueChanged, this, [this]() { schedulePreview(); });
    form->addRow(label + QStringLiteral(":"), slider);
    return slider;
}

color_adjust::Params ColorAdjustDialog::params() const {
    color_adjust::Params p;
    p.brightness  = m_brightness->value();
    p.contrast    = m_contrast->value() / 100.0;
    p.gamma       = m_gamma->value() / 100.0;
    p.saturation  = m_saturation->value() / 100.0;
    p.temperature = m_temperature->value();
    p.tint        = m_tint->value();
    p.shadows     = m_shadows->value();
    p.highlights  = m_highlights->value();
    return p;
}

void ColorAdjustDialog::resetAll() {
    const QSignalBlocker b1(m_brightness), b2(m_contrast), b3(m_gamma),
        b4(m_saturation), b5(m_temperature), b6(m_tint), b7(m_shadows), b8(m_highlights);
    m_brightness->setValue(0);
    m_contrast->setValue(100);
    m_gamma->setValue(100);
    m_saturation->setValue(100);
    m_temperature->setValue(0);
    m_tint->setValue(0);
    m_shadows->setValue(0);
    m_highlights->setValue(0);
    schedulePreview();
}

void ColorAdjustDialog::schedulePreview() {
    if (m_debounce) m_debounce->start();   // 重复触发自动续期 = 防抖
}

void ColorAdjustDialog::updatePreview() {
    if (m_previewBase.isNull() || !m_preview) return;
    const QImage shown = color_adjust::apply(m_previewBase, params());
    if (!shown.isNull()) {
        m_preview->setPixmap(QPixmap::fromImage(shown));
        if (m_histogram) m_histogram->setImage(shown);   // 直方图随调色实时刷新
    }
}

void ColorAdjustDialog::reloadPresets() {
    if (!m_presets) return;
    const QString remembered = m_presets->currentText();
    m_presets->clear();
    if (m_list) m_presets->addItems(m_list());
    const int idx = m_presets->findText(remembered);
    if (idx >= 0) m_presets->setCurrentIndex(idx);
}
