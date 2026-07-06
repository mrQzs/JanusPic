#include "ColorAdjustDialog.h"

#include "CurveEditor.h"
#include "HistogramWidget.h"

#include "janus/core/Precision.h"   // 16e:预览基图显式降 8(设计 D4)

#include <QEvent>
#include <QMouseEvent>

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPainter>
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
    // P13 扩容字段(曲线/HSL 不入用户预设,应用走 setParams 全字段覆盖归零)。
    o.insert(QStringLiteral("whites"), p.whites);
    o.insert(QStringLiteral("blacks"), p.blacks);
    o.insert(QStringLiteral("clarity"), p.clarity);
    o.insert(QStringLiteral("vibrance"), p.vibrance);
    o.insert(QStringLiteral("sharpen"), p.sharpen);
    o.insert(QStringLiteral("denoise"), p.denoise);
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
    p.whites      = o.value(QStringLiteral("whites")).toInt(0);
    p.blacks      = o.value(QStringLiteral("blacks")).toInt(0);
    p.clarity     = o.value(QStringLiteral("clarity")).toInt(0);
    p.vibrance    = o.value(QStringLiteral("vibrance")).toInt(0);
    p.sharpen     = o.value(QStringLiteral("sharpen")).toInt(0);
    p.denoise     = o.value(QStringLiteral("denoise")).toInt(0);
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
    // 16e(设计 D4):预览显式降 8——高位深源若直通会让 apply 走 16-bit
    // 分支(65536 级 LUT 每次重建),防抖预览无谓变慢;「应用」时仍以全尺寸
    // 高位深原帧走 16-bit 管线,精度不受预览影响。
    m_previewBase = source.width() > 360 || source.height() > 240
        ? source.scaled(360, 240, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        : source;
    if (janus::core::isDeepColor(m_previewBase))
        m_previewBase = m_previewBase.convertToFormat(QImage::Format_ARGB32);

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
    m_whites      = addSlider(form, QStringLiteral("白色"),   QStringLiteral("caWhites"),      -100, 100, 0);
    m_blacks      = addSlider(form, QStringLiteral("黑色"),   QStringLiteral("caBlacks"),      -100, 100, 0);
    m_clarity     = addSlider(form, QStringLiteral("清晰度"), QStringLiteral("caClarity"),     -100, 100, 0);
    m_vibrance    = addSlider(form, QStringLiteral("自然饱和度"), QStringLiteral("caVibrance"), -100, 100, 0);
    m_sharpen     = addSlider(form, QStringLiteral("锐化"),   QStringLiteral("caSharpen"),        0, 100, 0);
    m_denoise     = addSlider(form, QStringLiteral("降噪"),   QStringLiteral("caDenoise"),        0, 100, 0);
    layout->addLayout(form);

    // ---- 白平衡:预设下拉 + 吸管取中性灰(点击预览) ----
    auto* wbRow = new QHBoxLayout;
    wbRow->addWidget(new QLabel(QStringLiteral("白平衡:"), this));
    m_wbPresetBox = new QComboBox(this);
    m_wbPresetBox->setObjectName(QStringLiteral("caWbPreset"));
    m_wbPresetBox->addItem(QStringLiteral("自定义"));
    for (const auto& wp : color_adjust::wbPresets())
        m_wbPresetBox->addItem(wp.name);
    connect(m_wbPresetBox, &QComboBox::currentTextChanged, this,
            [this](const QString& name) {
        for (const auto& wp : color_adjust::wbPresets()) {
            if (wp.name == name) {
                const QSignalBlocker bt(m_temperature), bi(m_tint);
                m_temperature->setValue(wp.temp);
                m_tint->setValue(wp.tint);
                schedulePreview();
                return;
            }
        }
    });
    m_wbPick = new QPushButton(QStringLiteral("吸管"), this);
    m_wbPick->setObjectName(QStringLiteral("caWbPick"));
    m_wbPick->setCheckable(true);
    m_wbPick->setToolTip(QStringLiteral("点击预览中的中性灰区域取样"));
    m_wbPick->setAutoDefault(false);
    connect(m_wbPick, &QPushButton::toggled, this,
            [this](bool on) { m_pickArmed = on; });
    wbRow->addWidget(m_wbPresetBox, 1);
    wbRow->addWidget(m_wbPick);
    layout->addLayout(wbRow);

    // ---- 色调曲线:通道段 + 编辑器 ----
    auto* curveRow = new QHBoxLayout;
    curveRow->addWidget(new QLabel(QStringLiteral("色调曲线:"), this));
    const struct { QString text; QColor color; } kChannels[] = {
        {QStringLiteral("RGB"), QColor(0xe8, 0xea, 0xee)},
        {QStringLiteral("R"),   QColor(0xe8, 0x48, 0x3c)},
        {QStringLiteral("G"),   QColor(0x36, 0xb3, 0x7e)},
        {QStringLiteral("B"),   QColor(0x3b, 0x82, 0xf6)},
    };
    for (int i = 0; i < 4; ++i) {
        auto* seg = new QPushButton(kChannels[i].text, this);
        seg->setObjectName(QStringLiteral("caCurveChan%1").arg(i));
        seg->setCheckable(true);
        seg->setChecked(i == 0);
        seg->setAutoDefault(false);
        const QColor col = kChannels[i].color;
        connect(seg, &QPushButton::clicked, this, [this, i, col]() {
            m_curveChannel = i;
            for (int k = 0; k < m_curveSeg.size(); ++k)
                m_curveSeg[k]->setChecked(k == i);
            m_curve->setCurveColor(col);
            m_curve->setPoints(m_curves[size_t(i)]);
        });
        m_curveSeg.push_back(seg);
        curveRow->addWidget(seg);
    }
    auto* curveReset = new QPushButton(QStringLiteral("重置曲线"), this);
    curveReset->setObjectName(QStringLiteral("caCurveReset"));
    curveReset->setAutoDefault(false);
    curveRow->addStretch(1);
    curveRow->addWidget(curveReset);
    layout->addLayout(curveRow);
    m_curve = new color_adjust::CurveEditor(this);
    m_curve->setObjectName(QStringLiteral("caCurve"));
    for (auto& c : m_curves) c = {QPointF(0, 0), QPointF(1, 1)};
    connect(m_curve, &color_adjust::CurveEditor::curveChanged, this,
            [this](const color_adjust::CurvePoints& pts) {
        m_curves[size_t(m_curveChannel)] = pts;
        schedulePreview();
    });
    connect(curveReset, &QPushButton::clicked, this,
            [this]() { m_curve->reset(); });
    layout->addWidget(m_curve);

    // ---- HSL / 颜色:8 域 chips + 三滑杆 ----
    auto* hslRow = new QHBoxLayout;
    hslRow->addWidget(new QLabel(QStringLiteral("HSL:"), this));
    const QColor kHslColors[8] = {
        QColor(0xe8, 0x48, 0x3c), QColor(0xf2, 0xa9, 0x3b),
        QColor(0xf2, 0xc3, 0x4a), QColor(0x36, 0xb3, 0x7e),
        QColor(0x2e, 0xa8, 0xd8), QColor(0x3b, 0x82, 0xf6),
        QColor(0x8b, 0x5c, 0xf6), QColor(0xd6, 0x49, 0x9b)};
    for (int i = 0; i < 8; ++i) {
        auto* chip = new QPushButton(this);
        chip->setObjectName(QStringLiteral("caHsl%1").arg(i));
        chip->setCheckable(true);
        chip->setChecked(i == 0);
        chip->setFixedSize(22, 22);
        chip->setAutoDefault(false);
        chip->setStyleSheet(QStringLiteral(
            "QPushButton{background:%1;border-radius:11px;border:1px solid #666;}"
            "QPushButton:checked{border:2px solid #d6499b;}")
                                .arg(kHslColors[i].name()));
        connect(chip, &QPushButton::clicked, this, [this, i]() {
            m_hslIndex = i;
            for (int k = 0; k < m_hslChips.size(); ++k)
                m_hslChips[k]->setChecked(k == i);
            const QSignalBlocker bh(m_hslHue), bs(m_hslSat), bl(m_hslLum);
            m_hslHue->setValue(m_hslState[size_t(i)].hue);
            m_hslSat->setValue(m_hslState[size_t(i)].saturation);
            m_hslLum->setValue(m_hslState[size_t(i)].lightness);
        });
        m_hslChips.push_back(chip);
        hslRow->addWidget(chip);
    }
    hslRow->addStretch(1);
    layout->addLayout(hslRow);
    auto* hslForm = new QFormLayout;
    m_hslHue = addSlider(hslForm, QStringLiteral("色相"),
                         QStringLiteral("caHslHue"), -100, 100, 0);
    m_hslSat = addSlider(hslForm, QStringLiteral("饱和"),
                         QStringLiteral("caHslSat"), -100, 100, 0);
    m_hslLum = addSlider(hslForm, QStringLiteral("明度"),
                         QStringLiteral("caHslLum"), -100, 100, 0);
    const auto syncHsl = [this]() {
        auto& st = m_hslState[size_t(m_hslIndex)];
        st.hue = m_hslHue->value();
        st.saturation = m_hslSat->value();
        st.lightness = m_hslLum->value();
    };
    connect(m_hslHue, &QSlider::valueChanged, this, syncHsl);
    connect(m_hslSat, &QSlider::valueChanged, this, syncHsl);
    connect(m_hslLum, &QSlider::valueChanged, this, syncHsl);
    layout->addLayout(hslForm);

    // ---- 内置预设 chips(设计 8 项) ----
    auto* chipsRow = new QHBoxLayout;
    chipsRow->addWidget(new QLabel(QStringLiteral("内置预设:"), this));
    const auto builtins = color_adjust::builtinPresets();
    for (int i = 0; i < builtins.size(); ++i) {
        auto* chip = new QPushButton(builtins[i].name, this);
        chip->setObjectName(QStringLiteral("caPresetChip%1").arg(i));
        chip->setAutoDefault(false);
        connect(chip, &QPushButton::clicked, this, [this, i]() {
            setParams(color_adjust::builtinPresets()[i].params);
        });
        chipsRow->addWidget(chip);
    }
    chipsRow->addStretch(1);
    layout->addLayout(chipsRow);

    // 片10a:三态对比段选(设计 .cmp-seg:原图/对比/结果;对比=左原右调
    // 中缝分割,Convert P22 同款)。
    auto* segRow = new QHBoxLayout;
    const QStringList segLabels{QStringLiteral("原图"), QStringLiteral("对比"),
                                QStringLiteral("结果")};
    const QStringList segNames{QStringLiteral("caViewBefore"),
                               QStringLiteral("caViewCompare"),
                               QStringLiteral("caViewAfter")};
    for (int i = 0; i < 3; ++i) {
        auto* b = new QPushButton(segLabels[i], this);
        b->setObjectName(segNames[i]);
        b->setCheckable(true);
        b->setChecked(i == m_viewMode);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, [this, i]() {
            m_viewMode = i;
            for (int k = 0; k < m_viewSeg.size(); ++k)
                m_viewSeg[k]->setChecked(k == i);
            updatePreview();
        });
        m_viewSeg.push_back(b);
        segRow->addWidget(b);
    }
    segRow->addStretch(1);
    layout->addLayout(segRow);

    m_preview = new QLabel(this);
    m_preview->setObjectName(QStringLiteral("caPreview"));
    m_preview->setMinimumSize(240, 160);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setFrameShape(QFrame::StyledPanel);
    layout->addWidget(m_preview);

    m_histogram = new HistogramWidget(this);
    m_histogram->setObjectName(QStringLiteral("caHistogram"));
    layout->addWidget(m_histogram);
    m_clipReadout = new QLabel(QStringLiteral("无溢出"), this);
    m_clipReadout->setObjectName(QStringLiteral("caClipReadout"));
    layout->addWidget(m_clipReadout);
    m_preview->installEventFilter(this);   // 白平衡吸管取样

    auto* presetRow = new QHBoxLayout;
    // 片10a:参数级撤销/重做(设计底栏;快照在 debounce 超时统一记录)。
    auto* undoBtn = new QPushButton(QStringLiteral("撤销"), this);
    undoBtn->setObjectName(QStringLiteral("caUndo"));
    auto* redoBtn = new QPushButton(QStringLiteral("重做"), this);
    redoBtn->setObjectName(QStringLiteral("caRedo"));
    connect(undoBtn, &QPushButton::clicked, this, [this] { undo(); });
    connect(redoBtn, &QPushButton::clicked, this, [this] { redo(); });
    presetRow->addWidget(undoBtn);
    presetRow->addWidget(redoBtn);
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
    // B3 apply-more:应用后由插件发 save-as.requested 进入另存为流程。
    auto* applySaveAs = buttons->addButton(QStringLiteral("应用并另存为…"),
                                           QDialogButtonBox::ActionRole);
    applySaveAs->setObjectName(QStringLiteral("caApplySaveAs"));
    connect(applySaveAs, &QPushButton::clicked, this, [this] {
        m_saveAsRequested = true;
        accept();
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    // 滑杆交互不能让 Enter 被 autoDefault 按钮抢走（收藏夹面板同款教训）。
    for (QPushButton* btn : {applyPresetBtn, savePresetBtn, resetBtn,
                             undoBtn, redoBtn}) {
        btn->setAutoDefault(false);
        btn->setDefault(false);
    }

    // 200ms 防抖：拖拽期间合并预览刷新（规格 §P13）;超时顺带记撤销
    // 快照(Convert P22 同款,拖动全程只记一次)。
    m_debounce = new QTimer(this);
    m_debounce->setSingleShot(true);
    m_debounce->setInterval(200);
    connect(m_debounce, &QTimer::timeout, this, [this]() {
        pushUndoSnapshot();
        updatePreview();
    });

    connect(resetBtn, &QPushButton::clicked, this, [this]() { resetAll(); });
    connect(applyPresetBtn, &QPushButton::clicked, this, [this]() {
        if (!m_read || m_presets->currentText().isEmpty()) return;
        // setParams 全字段覆盖:新增字段生效,曲线/HSL 一并归位
        // (Codex review 高级项:旧逐控件赋值会保留新增字段旧状态)。
        setParams(paramsFromJson(m_read(m_presets->currentText())));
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
    pushUndoSnapshot();   // 片10a:初始态入栈(可撤回底)
}

// 片10a:参数快照撤销/重做(Convert P22 同范式;JSON 序列化比较去重,
// 曲线/HSL 等复合字段一并覆盖)。
void ColorAdjustDialog::pushUndoSnapshot() {
    const QString cur = paramsToJson(params());
    if (m_undoIndex >= 0 && m_undoIndex < m_undoStack.size()) {
        if (m_undoStack[m_undoIndex] == cur) return;   // 无变化不重复入栈
        m_undoStack.resize(m_undoIndex + 1);           // 截断 redo 尾
    }
    m_undoStack.push_back(cur);
    if (m_undoStack.size() > 100) m_undoStack.removeFirst();   // 上限裁最旧
    m_undoIndex = int(m_undoStack.size()) - 1;
}

void ColorAdjustDialog::undo() {
    if (m_undoIndex <= 0) return;
    --m_undoIndex;
    setParams(paramsFromJson(m_undoStack[m_undoIndex]));
}

void ColorAdjustDialog::redo() {
    if (m_undoIndex + 1 >= m_undoStack.size()) return;
    ++m_undoIndex;
    setParams(paramsFromJson(m_undoStack[m_undoIndex]));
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
    p.whites      = m_whites->value();
    p.blacks      = m_blacks->value();
    p.clarity     = m_clarity->value();
    p.vibrance    = m_vibrance->value();
    p.sharpen     = m_sharpen->value();
    p.denoise     = m_denoise->value();
    // 恒等曲线((0,0)-(1,1))不入参,保持 isIdentity 快速路径。
    const auto nonTrivial = [](const color_adjust::CurvePoints& pts) {
        return !(pts.size() == 2 && pts.first() == QPointF(0, 0)
                 && pts.last() == QPointF(1, 1))
               && !pts.isEmpty();
    };
    if (nonTrivial(m_curves[0])) p.curveRgb = m_curves[0];
    if (nonTrivial(m_curves[1])) p.curveR = m_curves[1];
    if (nonTrivial(m_curves[2])) p.curveG = m_curves[2];
    if (nonTrivial(m_curves[3])) p.curveB = m_curves[3];
    p.hsl = m_hslState;
    return p;
}

void ColorAdjustDialog::setParams(const color_adjust::Params& p) {
    const QSignalBlocker b1(m_brightness), b2(m_contrast), b3(m_gamma),
        b4(m_saturation), b5(m_temperature), b6(m_tint), b7(m_shadows),
        b8(m_highlights), b9(m_whites), b10(m_blacks), b11(m_clarity),
        b12(m_vibrance), b13(m_sharpen), b14(m_denoise);
    m_brightness->setValue(p.brightness);
    m_contrast->setValue(qRound(p.contrast * 100));
    m_gamma->setValue(qRound(p.gamma * 100));
    m_saturation->setValue(qRound(p.saturation * 100));
    m_temperature->setValue(p.temperature);
    m_tint->setValue(p.tint);
    m_shadows->setValue(p.shadows);
    m_highlights->setValue(p.highlights);
    m_whites->setValue(p.whites);
    m_blacks->setValue(p.blacks);
    m_clarity->setValue(p.clarity);
    m_vibrance->setValue(p.vibrance);
    m_sharpen->setValue(p.sharpen);
    m_denoise->setValue(p.denoise);
    m_hslState = p.hsl;
    {
        const QSignalBlocker bh(m_hslHue), bs(m_hslSat), bl(m_hslLum);
        m_hslHue->setValue(m_hslState[size_t(m_hslIndex)].hue);
        m_hslSat->setValue(m_hslState[size_t(m_hslIndex)].saturation);
        m_hslLum->setValue(m_hslState[size_t(m_hslIndex)].lightness);
    }
    m_curves[0] = p.curveRgb.isEmpty()
        ? color_adjust::CurvePoints{QPointF(0, 0), QPointF(1, 1)} : p.curveRgb;
    m_curves[1] = p.curveR.isEmpty()
        ? color_adjust::CurvePoints{QPointF(0, 0), QPointF(1, 1)} : p.curveR;
    m_curves[2] = p.curveG.isEmpty()
        ? color_adjust::CurvePoints{QPointF(0, 0), QPointF(1, 1)} : p.curveG;
    m_curves[3] = p.curveB.isEmpty()
        ? color_adjust::CurvePoints{QPointF(0, 0), QPointF(1, 1)} : p.curveB;
    if (m_curve) m_curve->setPoints(m_curves[size_t(m_curveChannel)]);
    schedulePreview();
}

bool ColorAdjustDialog::eventFilter(QObject* watched, QEvent* event) {
    // 白平衡吸管:点击预览取样 → 反推色温/色调补偿。取样恒读
    // m_previewBase 原始像素——三态视图(原图/对比/结果)显示内容不同,
    // 白平衡语义是"指认原图中的中性灰",不随视图态漂移(Codex 片10a 中级项)。
    if (watched == m_preview && m_pickArmed
        && event->type() == QEvent::MouseButtonPress) {
        auto* me = static_cast<QMouseEvent*>(event);
        const QImage& img = m_previewBase;   // 显示 pixmap 与 base 同尺寸
        if (!img.isNull()) {
            // 预览居中显示:映射点击点到图像坐标。
            const int offX = (m_preview->width() - img.width()) / 2;
            const int offY = (m_preview->height() - img.height()) / 2;
            const int px = int(me->position().x()) - offX;
            const int py = int(me->position().y()) - offY;
            if (px >= 0 && py >= 0 && px < img.width() && py < img.height()) {
                int t = 0, ti = 0;
                color_adjust::neutralizeFromSample(img.pixelColor(px, py), &t, &ti);
                const QSignalBlocker bt(m_temperature), bi(m_tint);
                m_temperature->setValue(t);
                m_tint->setValue(ti);
                m_pickArmed = false;
                m_wbPick->setChecked(false);
                schedulePreview();
            }
        }
        return true;
    }
    return QDialog::eventFilter(watched, event);
}

void ColorAdjustDialog::resetAll() {
    setParams(color_adjust::Params{});   // 全字段中性(含曲线/HSL)
}

void ColorAdjustDialog::schedulePreview() {
    if (m_debounce) m_debounce->start();   // 重复触发自动续期 = 防抖
}

void ColorAdjustDialog::updatePreview() {
    if (m_previewBase.isNull() || !m_preview) return;
    const QImage after = color_adjust::apply(m_previewBase, params());
    // 片10a 三态:0 原图 / 1 对比(左原右调+中缝) / 2 结果(Convert 同款)。
    QImage shown;
    if (m_viewMode == 0) {
        shown = m_previewBase;
    } else if (m_viewMode == 2 || after.isNull()) {
        shown = after.isNull() ? m_previewBase : after;
    } else {
        shown = m_previewBase.convertToFormat(QImage::Format_ARGB32);
        QPainter p(&shown);
        const int half = shown.width() / 2;
        p.drawImage(QRect(half, 0, shown.width() - half, shown.height()),
                    after,
                    QRect(half, 0, shown.width() - half, shown.height()));
        p.fillRect(half, 0, 1, shown.height(), QColor(255, 255, 255, 180));
    }
    if (!shown.isNull()) {
        m_preview->setPixmap(QPixmap::fromImage(shown));
        // 直方图/溢出恒统计调色结果(对比/原图态下仍反映当前参数)。
        if (m_histogram) m_histogram->setImage(after.isNull() ? shown : after);
        if (m_clipReadout) {
            // 溢出读数:高光(>=254)/暗部(<=1) 像素占比超 0.5% 视为溢出。
            // 恒统计调色结果(与直方图同源),不随三态视图切换。
            const QImage& stat = after.isNull() ? shown : after;
            qint64 hi = 0, lo = 0, n = 0;
            for (int y = 0; y < stat.height(); ++y) {
                const QRgb* row = reinterpret_cast<const QRgb*>(stat.constScanLine(y));
                for (int x = 0; x < stat.width(); ++x) {
                    const int mx = qMax(qRed(row[x]), qMax(qGreen(row[x]), qBlue(row[x])));
                    const int mn = qMin(qRed(row[x]), qMin(qGreen(row[x]), qBlue(row[x])));
                    if (mx >= 254) ++hi;
                    if (mn <= 1) ++lo;
                    ++n;
                }
            }
            const bool clipHi = n > 0 && double(hi) / double(n) > 0.005;
            const bool clipLo = n > 0 && double(lo) / double(n) > 0.005;
            if (!clipHi && !clipLo)
                m_clipReadout->setText(QStringLiteral("无溢出"));
            else if (clipHi && clipLo)
                m_clipReadout->setText(QStringLiteral("高光/暗部溢出"));
            else if (clipHi)
                m_clipReadout->setText(QStringLiteral("高光溢出"));
            else
                m_clipReadout->setText(QStringLiteral("暗部溢出"));
        }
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
