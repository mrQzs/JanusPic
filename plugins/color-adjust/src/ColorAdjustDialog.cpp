#include <QCoreApplication>
#include "ColorAdjustDialog.h"
#include "CurveEditor.h"
#include "HistogramWidget.h"
#include "janus/core/Precision.h"   // 16e:预览基图显式降 8(设计 D4)
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/EditToolKit.h"
#include "janus/uikit/JanusSlider.h"
#include <QButtonGroup>
#include <QEvent>
#include <QFloat16>
#include <QMouseEvent>
#include <QComboBox>
#include <QHash>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QShortcut>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>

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

// 读数:带符号整数(负号用 U+2212,与设计一致),0 不带符号。
QString signedText(int v) {
    if (v > 0) return QStringLiteral("+%1").arg(v);
    if (v < 0) return QStringLiteral("−%1").arg(-v);
    return QStringLiteral("0");
}

bool trivialCurve(const color_adjust::CurvePoints& pts) {
    return pts.isEmpty()
        || (pts.size() == 2 && pts.first() == QPointF(0, 0) && pts.last() == QPointF(1, 1));
}

}  // namespace

ColorAdjustDialog::ColorAdjustDialog(const QImage& source,
                                     PresetSaver saver, PresetLoader lister,
                                     PresetReader reader, QWidget* parent,
                                     janus::uikit::IGpuGradingPreviewService* gpuService)
    : QDialog(parent), m_source(source),
      m_save(std::move(saver)), m_list(std::move(lister)), m_read(std::move(reader)) {
    setObjectName(QStringLiteral("colorAdjustDialog"));
    setWindowTitle(qtTrId("调色"));
    janus::uikit::fitDialogToScreen(this, QSize(1280, 820), QSize(1000, 640));

    // 预览缩略基图：实时预览只在缩略图上跑管线（规格的缩略路径）。
    // 16e(设计 D4):预览显式降 8——高位深源若直通会让 apply 走 16-bit
    // 分支(65536 级 LUT 每次重建),防抖预览无谓变慢;「应用」时仍以全尺寸
    // 高位深原帧走 16-bit 管线,精度不受预览影响。B6-03 工作台画布更大,
    // 缩略上限放到 720×480,像素数约为原 360×240 的 4 倍。清晰度 / 锐化 / 降噪用的
    // 盒式模糊是滑动窗口(耗时只随像素数线性增长,与半径无关);尚未单独计时。
    m_previewBase = source.width() > 1920 || source.height() > 1280
        ? source.scaled(1920, 1280, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        : source;
    if (janus::core::isDeepColor(m_previewBase))
        m_previewBase = m_previewBase.convertToFormat(QImage::Format_ARGB32);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    root->addLayout(body, 1);

    // ── 画布:预览居中,左上对比胶囊(溢出 / 对比时挂说明胶囊) ──
    auto* stage = new QFrame(this);
    stage->setObjectName(QStringLiteral("editStage"));
    auto* stageLay = new QVBoxLayout(stage);
    stageLay->setContentsMargins(24, 56, 24, 24);
    m_preview = new QLabel(stage);
    m_preview->setObjectName(QStringLiteral("caPreview"));
    m_preview->setMinimumSize(240, 160);
    m_preview->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);   // 不让预览图撑大窗口
    m_preview->setAlignment(Qt::AlignCenter);
    stageLay->addWidget(m_preview, 1);
    m_preview->installEventFilter(this);   // 白平衡吸管取样 + GPU 预览几何同步
    if (gpuService && gpuService->isGpuGradingAvailable() && !source.isNull()) {
        m_gpuPreview = gpuService->createPreviewCanvas(m_preview);
        if (m_gpuPreview) {
            const QImage gpuBase = (source.width() > 2560 || source.height() > 1600)
                ? source.scaled(2560, 1600, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                : source;
            m_gpuSourceSize = gpuBase.size();
            m_gpuPreview->setSourceImage(gpuBase);
            m_gpuPreview->widget()->hide();
        }
    }
    m_compare = new janus::uikit::CompareSegment(
        {QStringLiteral("caViewBefore"), QStringLiteral("caViewCompare"),
         QStringLiteral("caViewAfter")}, stage);
    connect(m_compare, &janus::uikit::CompareSegment::currentChanged, this, [this](int i) {
        m_viewMode = i;
        pushLiveGpuPreview();
        updatePreview();
    });
    body->addWidget(stage, 1);

    m_panel = new janus::uikit::EditPanel(this);
    m_panel->setFixedWidth(360);
    m_panel->setHeader(qtTrId("调色"));
    body->addWidget(m_panel);
    const auto section = [this](const QString& title, bool open) {
        auto* s = new janus::uikit::EditSection(title, m_panel);
        s->setCollapsible(true);
        s->setExpanded(open);
        m_panel->addSection(s);
        return s;
    };
    const Format fmtSigned = [](int v) { return signedText(v); };
    const Format fmtFromHundred = [](int v) { return signedText(v - 100); };
    const Format fmtPlain = [](int v) { return QString::number(v); };

    // ---- 预设:内置 chips + 我的预设(下拉 + 应用)+ 存为预设 ----
    auto* presetSec = section(qtTrId("预设"), true);
    auto* chipsHost = new QWidget(presetSec);
    auto* chipsFlow = new janus::uikit::EditFlowLayout(chipsHost);
    const auto builtins = color_adjust::builtinPresets();
    for (int i = 0; i < builtins.size(); ++i) {
        QPushButton* chip = janus::uikit::makeEditChip(builtins[i].name, chipsHost);
        chip->setObjectName(QStringLiteral("caPresetChip%1").arg(i));
        chip->setCheckable(false);
        connect(chip, &QPushButton::clicked, this, [this, i]() {
            setParams(color_adjust::builtinPresets()[i].params);
        });
        chipsFlow->addWidget(chip);
    }
    QPushButton* savePresetBtn = janus::uikit::makeEditChip(qtTrId("+ 存为预设…"), chipsHost);
    savePresetBtn->setObjectName(QStringLiteral("caSavePreset"));
    savePresetBtn->setCheckable(false);
    chipsFlow->addWidget(savePresetBtn);
    presetSec->addWidget(chipsHost);
    auto* mineLay = new QHBoxLayout;
    mineLay->setSpacing(6);
    m_presets = new QComboBox(presetSec);
    m_presets->setObjectName(QStringLiteral("caPresets"));
    auto* applyPresetBtn = new QPushButton(qtTrId("应用"), presetSec);
    applyPresetBtn->setObjectName(QStringLiteral("caApplyPreset"));
    applyPresetBtn->setAutoDefault(false);
    applyPresetBtn->setToolTip(qtTrId("应用预设"));
    mineLay->addWidget(m_presets, 1);
    mineLay->addWidget(applyPresetBtn);
    presetSec->addRow(qtTrId("我的"), mineLay);
    m_presets->setAccessibleName(qtTrId("我的预设"));

    // ---- 直方图 + 溢出提示(J) ----
    auto* histSec = section(qtTrId("直方图"), true);
    m_histogram = new HistogramWidget(histSec);
    m_histogram->setObjectName(QStringLiteral("caHistogram"));
    m_histogram->setFixedHeight(86);
    m_histogram->setMinimumWidth(200);
    histSec->addWidget(m_histogram);
    m_clipToggle = new janus::uikit::EditSwitch(QStringLiteral("J"), histSec);
    m_clipToggle->setObjectName(QStringLiteral("caClipToggle"));
    m_clipToggle->setToolTip(qtTrId("在画面上标出溢出区域：红 = 高光，蓝 = 暗部 (J)"));
    histSec->addRow(qtTrId("溢出提示"), m_clipToggle, 72);
    connect(m_clipToggle, &QCheckBox::toggled, this, [this](bool on) {
        m_clipToggle->setText(on ? qtTrId("红 = 高光 · 蓝 = 暗部") : QStringLiteral("J"));
        updatePreview();
    });
    auto* clipKey = new QShortcut(QKeySequence(Qt::Key_J), this);
    connect(clipKey, &QShortcut::activated, m_clipToggle, &QCheckBox::toggle);
    m_clipReadout = new QLabel(qtTrId("无溢出"), histSec);
    m_clipReadout->setObjectName(QStringLiteral("caClipReadout"));
    m_clipReadout->setProperty("janusRole", QStringLiteral("rowDesc"));
    histSec->addWidget(m_clipReadout);

    // ---- 白平衡:色温 / 色调 + 预设 + 吸管 ----
    m_wbSec = section(qtTrId("白平衡"), true);
    m_temperature = addSlider(m_wbSec, qtTrId("色温"), QStringLiteral("caTemperature"), -100, 100, 0, fmtSigned);
    m_tint        = addSlider(m_wbSec, qtTrId("色调"), QStringLiteral("caTint"),        -100, 100, 0, fmtSigned);
    auto* wbLay = new QHBoxLayout;
    wbLay->setSpacing(6);
    m_wbPresetBox = new QComboBox(m_wbSec);
    m_wbPresetBox->setObjectName(QStringLiteral("caWbPreset"));
    m_wbPresetBox->setAccessibleName(qtTrId("白平衡预设"));
    m_wbPresetBox->addItem(qtTrId("自定义"));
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
    m_wbPick = new QPushButton(qtTrId("吸管"), m_wbSec);
    m_wbPick->setObjectName(QStringLiteral("caWbPick"));
    m_wbPick->setCheckable(true);
    m_wbPick->setToolTip(qtTrId("点击预览中的中性灰区域取样"));
    m_wbPick->setAutoDefault(false);
    connect(m_wbPick, &QPushButton::toggled, this, [this](bool on) {
        m_pickArmed = on;
        m_preview->setCursor(on ? Qt::CrossCursor : Qt::ArrowCursor);
    });
    wbLay->addWidget(m_wbPresetBox, 1);
    wbLay->addWidget(m_wbPick);
    m_wbSec->addRow(qtTrId("预设"), wbLay);

    // ---- 基本 ----
    m_basicSec = section(qtTrId("基本"), true);
    m_brightness = addSlider(m_basicSec, qtTrId("亮度"),   QStringLiteral("caBrightness"), -100, 100, 0, fmtSigned);
    m_contrast   = addSlider(m_basicSec, qtTrId("对比度"), QStringLiteral("caContrast"),     50, 200, 100, fmtFromHundred, false);
    m_gamma      = addSlider(m_basicSec, QStringLiteral("Gamma"), QStringLiteral("caGamma"), 10, 500, 100,
                             [](int v) { return QString::number(v / 100.0, 'f', 2); }, false);
    m_highlights = addSlider(m_basicSec, qtTrId("高光"),   QStringLiteral("caHighlights"), -100, 100, 0, fmtSigned);
    m_shadows    = addSlider(m_basicSec, qtTrId("阴影"),   QStringLiteral("caShadows"),    -100, 100, 0, fmtSigned);
    m_whites     = addSlider(m_basicSec, qtTrId("白色"),   QStringLiteral("caWhites"),     -100, 100, 0, fmtSigned);
    m_blacks     = addSlider(m_basicSec, qtTrId("黑色"),   QStringLiteral("caBlacks"),     -100, 100, 0, fmtSigned);

    // ---- 色彩 / 细节(默认折叠,标题右侧写已调的项) ----
    m_colorSec = section(qtTrId("色彩"), false);
    m_vibrance   = addSlider(m_colorSec, qtTrId("自然饱和度"), QStringLiteral("caVibrance"), -100, 100, 0, fmtSigned);
    m_saturation = addSlider(m_colorSec, qtTrId("饱和度"), QStringLiteral("caSaturation"), 0, 300, 100, fmtFromHundred, false);
    m_detailSec = section(qtTrId("细节"), false);
    m_clarity = addSlider(m_detailSec, qtTrId("清晰度"), QStringLiteral("caClarity"), -100, 100, 0, fmtSigned);
    m_sharpen = addSlider(m_detailSec, qtTrId("锐化"),   QStringLiteral("caSharpen"),    0, 100, 0, fmtPlain, false);
    m_denoise = addSlider(m_detailSec, qtTrId("降噪"),   QStringLiteral("caDenoise"),    0, 100, 0, fmtPlain, false);

    // ---- 色调曲线:通道分段 + 编辑器 ----
    m_curveSec = section(qtTrId("色调曲线"), false);
    const struct { QString text; QColor color; } kChannels[] = {
        {QStringLiteral("RGB"), QColor(0xe8, 0xea, 0xee)},
        {QStringLiteral("R"),   QColor(0xe8, 0x48, 0x3c)},
        {QStringLiteral("G"),   QColor(0x36, 0xb3, 0x7e)},
        {QStringLiteral("B"),   QColor(0x3b, 0x82, 0xf6)},
    };
    auto* chanSeg = new janus::uikit::EditSegment(
        {kChannels[0].text, kChannels[1].text, kChannels[2].text, kChannels[3].text},
        {QStringLiteral("caCurveChan0"), QStringLiteral("caCurveChan1"),
         QStringLiteral("caCurveChan2"), QStringLiteral("caCurveChan3")}, m_curveSec);
    for (int i = 0; i < 4; ++i) m_curveSeg.push_back(chanSeg->button(i));
    auto* curveReset = new QPushButton(qtTrId("重置曲线"), m_curveSec);
    curveReset->setObjectName(QStringLiteral("caCurveReset"));
    curveReset->setAutoDefault(false);
    auto* chanLay = new QHBoxLayout;
    chanLay->setSpacing(6);
    chanLay->addWidget(chanSeg, 1);
    chanLay->addWidget(curveReset);
    m_curveSec->addRow(qtTrId("通道"), chanLay, 40);
    m_curve = new color_adjust::CurveEditor(m_curveSec);
    m_curve->setObjectName(QStringLiteral("caCurve"));
    m_curveSec->addWidget(m_curve);
    for (auto& c : m_curves) c = {QPointF(0, 0), QPointF(1, 1)};
    std::array<QColor, 4> chanColors{};
    for (int i = 0; i < 4; ++i) chanColors[size_t(i)] = kChannels[i].color;
    connect(chanSeg, &janus::uikit::EditSegment::currentChanged, this, [this, chanColors](int i) {
        m_curveChannel = i;
        m_curve->setCurveColor(chanColors[size_t(i)]);
        m_curve->setPoints(m_curves[size_t(i)]);
    });
    connect(m_curve, &color_adjust::CurveEditor::curveChanged, this,
            [this](const color_adjust::CurvePoints& pts) {
        m_curves[size_t(m_curveChannel)] = pts;
        schedulePreview();
    });
    connect(curveReset, &QPushButton::clicked, this, [this]() { m_curve->reset(); });

    // ---- HSL:8 色域 + 色相 / 饱和 / 明度 ----
    m_hslSec = section(QStringLiteral("HSL"), false);
    const struct { QRgb rgb; const char* name; } kHsl[8] = {
        {0xe8483c, QT_TRID_NOOP("红")}, {0xf2a93b, QT_TRID_NOOP("橙")},
        {0xf2c34a, QT_TRID_NOOP("黄")}, {0x36b37e, QT_TRID_NOOP("绿")},
        {0x2ea8d8, QT_TRID_NOOP("青")}, {0x3b82f6, QT_TRID_NOOP("蓝")},
        {0x8b5cf6, QT_TRID_NOOP("紫")}, {0xd6499b, QT_TRID_NOOP("洋红")}};
    auto* hslLay = new QHBoxLayout;
    hslLay->setSpacing(0);
    auto* hslGroup = new QButtonGroup(this);
    hslGroup->setExclusive(true);
    for (int i = 0; i < 8; ++i) {
        auto* chip = new janus::uikit::EditSwatch(QColor(kHsl[i].rgb), qtTrId(kHsl[i].name), m_hslSec);
        chip->setObjectName(QStringLiteral("caHsl%1").arg(i));
        hslGroup->addButton(chip, i);
        m_hslChips.push_back(chip);
        hslLay->addWidget(chip);
    }
    hslLay->addStretch(1);
    m_hslChips.first()->setChecked(true);
    m_hslSec->addRow(qtTrId("颜色"), hslLay);
    m_hslHue = addSlider(m_hslSec, qtTrId("色相"), QStringLiteral("caHslHue"), -100, 100, 0, fmtSigned);
    m_hslSat = addSlider(m_hslSec, qtTrId("饱和"), QStringLiteral("caHslSat"), -100, 100, 0, fmtSigned);
    m_hslLum = addSlider(m_hslSec, qtTrId("明度"), QStringLiteral("caHslLum"), -100, 100, 0, fmtSigned);
    connect(hslGroup, &QButtonGroup::idClicked, this, [this](int i) {
        m_hslIndex = i;
        const QSignalBlocker bh(m_hslHue), bs(m_hslSat), bl(m_hslLum);
        m_hslHue->setValue(m_hslState[size_t(i)].hue);
        m_hslSat->setValue(m_hslState[size_t(i)].saturation);
        m_hslLum->setValue(m_hslState[size_t(i)].lightness);
        for (const Readout& r : m_readouts)
            if (r.slider == m_hslHue || r.slider == m_hslSat || r.slider == m_hslLum)
                r.label->setText(r.format(r.slider->value()));
    });
    const auto syncHsl = [this]() {
        auto& st = m_hslState[size_t(m_hslIndex)];
        st.hue = m_hslHue->value();
        st.saturation = m_hslSat->value();
        st.lightness = m_hslLum->value();
    };
    connect(m_hslHue, &QSlider::valueChanged, this, syncHsl);
    connect(m_hslSat, &QSlider::valueChanged, this, syncHsl);
    connect(m_hslLum, &QSlider::valueChanged, this, syncHsl);

    // ---- 统一底栏:参数级撤销 / 重做(快照在防抖超时统一记录)、重置 ----
    auto* footer = new janus::uikit::EditFooter(this);
    root->addWidget(footer);
    QPushButton* undoBtn = footer->undoButton();
    undoBtn->setObjectName(QStringLiteral("caUndo"));
    QPushButton* redoBtn = footer->redoButton();
    redoBtn->setObjectName(QStringLiteral("caRedo"));
    QPushButton* resetBtn = footer->resetButton();
    resetBtn->setObjectName(QStringLiteral("caReset"));
    QPushButton* applySaveAs = footer->applySaveAsButton();
    applySaveAs->setObjectName(QStringLiteral("caApplySaveAs"));
    connect(undoBtn, &QPushButton::clicked, this, [this] { undo(); });
    connect(redoBtn, &QPushButton::clicked, this, [this] { redo(); });
    auto* undoKey = new QShortcut(QKeySequence::Undo, this);
    connect(undoKey, &QShortcut::activated, this, [this] { undo(); });
    auto* redoKey = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Y")), this);
    connect(redoKey, &QShortcut::activated, this, [this] { redo(); });
    connect(footer->cancelButton(), &QPushButton::clicked, this, &QDialog::reject);
    connect(footer->applyButton(), &QPushButton::clicked, this, [this] {
        m_saveAsRequested = false;
        accept();
    });
    // B3 apply-more:应用后由插件发 save-as.requested 进入另存为流程。
    connect(applySaveAs, &QPushButton::clicked, this, [this] {
        m_saveAsRequested = true;
        accept();
    });

    // 滑杆交互不能让 Enter 被 autoDefault 按钮抢走（收藏夹面板同款教训）。
    for (QPushButton* btn : {applyPresetBtn, savePresetBtn, curveReset, m_wbPick}) {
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
            this, qtTrId("存为预设"), qtTrId("预设名称:"),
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

QSlider* ColorAdjustDialog::addSlider(janus::uikit::EditSection* section, const QString& label,
                                      const QString& objectName,
                                      int min, int max, int value,
                                      Format format, bool bipolar) {
    auto* slider = new janus::uikit::JanusSlider(Qt::Horizontal, section);
    slider->setKnobStyle(janus::uikit::JanusSlider::KnobStyle::Outline);
    slider->setBipolar(bipolar);
    slider->setObjectName(objectName);
    slider->setRange(min, max);
    slider->setValue(value);
    auto* readout = new QLabel(format(value), section);
    readout->setFont(janus::plugin::monoFont(readout->font(), 12));
    readout->setFixedWidth(46);
    readout->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    auto* row = new QHBoxLayout;
    row->addWidget(slider, 1);
    row->addWidget(readout);
    section->addRow(label, row, 64);
    slider->setAccessibleName(label);
    m_readouts.push_back({slider, readout, format});
    connect(slider, &QSlider::valueChanged, this, [this, readout, format](int v) {
        readout->setText(format(v));
        schedulePreview();
    });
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
    // 信号被挡住了,滑杆读数在这里统一刷新。
    for (const Readout& r : m_readouts) r.label->setText(r.format(r.slider->value()));
    schedulePreview();
}

bool ColorAdjustDialog::eventFilter(QObject* watched, QEvent* event) {
    // 白平衡吸管:点击预览取样 → 反推色温/色调补偿。取样恒读
    // m_previewBase 原始像素——三态视图(原图/对比/结果)显示内容不同,
    // 白平衡语义是"指认原图中的中性灰",不随视图态漂移(Codex 片10a 中级项)。
    if (watched == m_preview && event->type() == QEvent::Resize) {
        syncGpuPreviewGeometry();
    }
    if (watched == m_preview && m_pickArmed
        && event->type() == QEvent::MouseButtonPress) {
        auto* me = static_cast<QMouseEvent*>(event);
        const QImage& img = m_previewBase;
        if (!img.isNull()) {
            // 按当前实际缩放后的显示区域等比反向映射点击点到 m_previewBase 像素坐标。
            const QPixmap pm = m_preview->pixmap();
            const QSizeF disp = pm.isNull() ? QSizeF(img.size()) : pm.deviceIndependentSize();
            const double offX = (m_preview->width()  - disp.width())  / 2.0;
            const double offY = (m_preview->height() - disp.height()) / 2.0;
            const double rx = (me->position().x() - offX) / std::max(1.0, disp.width());
            const double ry = (me->position().y() - offY) / std::max(1.0, disp.height());
            if (rx >= 0.0 && ry >= 0.0 && rx < 1.0 && ry < 1.0) {
                const int px = std::clamp(int(rx * img.width()),  0, img.width() - 1);
                const int py = std::clamp(int(ry * img.height()), 0, img.height() - 1);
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
    pushLiveGpuPreview();
    if (m_debounce) m_debounce->start();   // 重复触发自动续期 = 200ms CPU 统计/撤销快照结算
}

void ColorAdjustDialog::syncGpuPreviewGeometry() {
    if (!m_gpuPreview || !m_preview || m_gpuSourceSize.isEmpty()) return;
    const QSize box = m_preview->size();
    if (box.isEmpty()) return;
    const QSize fitted = m_gpuSourceSize.scaled(box.boundedTo(m_previewBase.isNull() ? box : box),
                                                Qt::KeepAspectRatio);
    const QSize targetSize = (m_gpuSourceSize.width() <= box.width() && m_gpuSourceSize.height() <= box.height())
        ? m_gpuSourceSize
        : fitted;
    const QRect targetRect((box.width() - targetSize.width()) / 2,
                           (box.height() - targetSize.height()) / 2,
                           targetSize.width(), targetSize.height());
    if (m_gpuPreview->widget()->geometry() != targetRect)
        m_gpuPreview->widget()->setGeometry(targetRect);
}

void ColorAdjustDialog::pushLiveGpuPreview() {
    if (!m_gpuPreview || !m_gpuPreview->isHardwareReady() || !m_preview) return;
    const color_adjust::Params p = params();
    const bool hasSpatial = (p.clarity != 0 || p.sharpen != 0 || p.denoise != 0);
    const bool hasHsl = std::any_of(p.hsl.begin(), p.hsl.end(),
                                    [](const color_adjust::HslShift& s) { return !s.isZero(); });
    if (hasSpatial || hasHsl) {
        m_gpuPreview->widget()->hide();
        return;
    }
    janus::uikit::GpuLiveGradingParams gp;
    gp.enabled        = true;
    gp.viewMode       = m_viewMode;
    gp.splitRatio     = 0.5f;
    gp.clipOverlay    = m_clipToggle && m_clipToggle->isChecked();
    gp.rGain          = float(1.0 + p.temperature / 200.0);
    gp.gGain          = float(1.0 + p.tint / 200.0);
    gp.bGain          = float(1.0 - p.temperature / 200.0);
    gp.brightnessBias = float(p.brightness / 100.0);
    gp.highlights     = float(p.highlights / 100.0);
    gp.shadows        = float(p.shadows / 100.0);
    gp.whites         = float(p.whites / 100.0);
    gp.blacks         = float(p.blacks / 100.0);
    gp.contrast       = float(p.contrast);
    gp.saturation     = float(p.saturation);
    gp.vibrance       = float(p.vibrance / 100.0);
    gp.invGamma       = float(1.0 / std::max(0.05, p.gamma));

    const bool hasCurve = !p.curveRgb.isEmpty() || !p.curveR.isEmpty()
                       || !p.curveG.isEmpty() || !p.curveB.isEmpty();
    gp.curveEnabled = hasCurve;
    if (hasCurve) {
        uchar mainLut[256], rLut[256], gLut[256], bLut[256];
        color_adjust::sampleCurve(p.curveRgb, mainLut);
        color_adjust::sampleCurve(p.curveR,   rLut);
        color_adjust::sampleCurve(p.curveG,   gLut);
        color_adjust::sampleCurve(p.curveB,   bLut);
        gp.curveRgba16f.resize(256 * 4 * qsizetype(sizeof(qfloat16)));
        auto* dst = reinterpret_cast<qfloat16*>(gp.curveRgba16f.data());
        for (int i = 0; i < 256; ++i) {
            const uchar m = mainLut[i];
            dst[i * 4 + 0] = qfloat16(float(rLut[m]) / 255.0f);
            dst[i * 4 + 1] = qfloat16(float(gLut[m]) / 255.0f);
            dst[i * 4 + 2] = qfloat16(float(bLut[m]) / 255.0f);
            dst[i * 4 + 3] = qfloat16(1.0f);
        }
    }
    syncGpuPreviewGeometry();
    m_gpuPreview->setGradingParams(gp);
    if (!m_gpuPreview->widget()->isVisible())
        m_gpuPreview->widget()->show();
}

void ColorAdjustDialog::updatePreview() {
    if (m_previewBase.isNull() || !m_preview) return;
    QImage after = color_adjust::apply(m_previewBase, params());
    const QImage& stat = after.isNull() ? m_previewBase : after;
    // 溢出读数:高光(>=254)/暗部(<=1) 像素占比超 0.5% 视为溢出。恒统计调色结果
    // (与直方图同源),不随三态视图切换。开了「溢出提示」时顺手在结果上画斜纹。
    const bool overlay = m_clipToggle && m_clipToggle->isChecked() && !after.isNull();
    if (overlay) after = after.convertToFormat(QImage::Format_ARGB32);
    qint64 hi = 0, lo = 0, n = 0;
    for (int y = 0; y < stat.height(); ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(stat.constScanLine(y));
        QRgb* out = overlay ? reinterpret_cast<QRgb*>(after.scanLine(y)) : nullptr;
        for (int x = 0; x < stat.width(); ++x) {
            const QRgb px = row[x];
            const int mx = qMax(qRed(px), qMax(qGreen(px), qBlue(px)));
            const int mn = qMin(qRed(px), qMin(qGreen(px), qBlue(px)));
            const bool clipH = mx >= 254, clipL = mn <= 1;
            if (clipH) ++hi;
            if (clipL) ++lo;
            ++n;
            if (out && (clipH || clipL) && ((x + y) / 3) % 2 == 0)
                out[x] = clipH ? qRgb(255, 40, 40) : qRgb(40, 110, 255);
        }
    }
    m_clipHigh = n > 0 ? 100.0 * double(hi) / double(n) : 0.0;
    m_clipLow = n > 0 ? 100.0 * double(lo) / double(n) : 0.0;
    const bool clipHi = m_clipHigh > 0.5, clipLo = m_clipLow > 0.5;
    if (m_clipReadout) {
        if (!clipHi && !clipLo)
            m_clipReadout->setText(qtTrId("无溢出"));
        else if (clipHi && clipLo)
            m_clipReadout->setText(qtTrId("高光/暗部溢出"));
        else if (clipHi)
            m_clipReadout->setText(qtTrId("高光溢出"));
        else
            m_clipReadout->setText(qtTrId("暗部溢出"));
    }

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
        p.fillRect(half - 1, 0, 2, shown.height(), Qt::white);
    }
    if (!shown.isNull()) {
        janus::uikit::presentFittedPreview(m_preview, shown, m_source.size());
        // 直方图恒统计调色结果(对比/原图态下仍反映当前参数)。
        if (m_histogram) m_histogram->setImage(stat);
    }
    pushLiveGpuPreview();
    if (m_compare) {
        if (m_viewMode == 1)
            m_compare->setNote(qtTrId("左原图 · 右结果"));
        else if (overlay && (clipHi || clipLo))
            m_compare->setNote(clipHi
                ? qtTrId("高光 %1% 溢出 · 已在画面上标出").arg(QLocale().toString(m_clipHigh, 'f', 1))
                : qtTrId("暗部 %1% 溢出 · 已在画面上标出").arg(QLocale().toString(m_clipLow, 'f', 1)));
        else
            m_compare->setNote(QString());
    }
    updateSummaries();
}

void ColorAdjustDialog::updateSummaries() {
    if (!m_panel) return;
    const color_adjust::Params p = params();
    struct Item { janus::uikit::EditSection* sec; QString name; int delta; };
    const Item items[] = {
        {m_wbSec, qtTrId("色温"), p.temperature},
        {m_wbSec, qtTrId("色调"), p.tint},
        {m_basicSec, qtTrId("亮度"), p.brightness},
        {m_basicSec, qtTrId("对比度"), int(std::lround(p.contrast * 100)) - 100},
        {m_basicSec, QStringLiteral("Gamma"), int(std::lround(p.gamma * 100)) - 100},
        {m_basicSec, qtTrId("高光"), p.highlights},
        {m_basicSec, qtTrId("阴影"), p.shadows},
        {m_basicSec, qtTrId("白色"), p.whites},
        {m_basicSec, qtTrId("黑色"), p.blacks},
        {m_colorSec, qtTrId("自然饱和度"), p.vibrance},
        {m_colorSec, qtTrId("饱和度"), int(std::lround(p.saturation * 100)) - 100},
        {m_detailSec, qtTrId("清晰度"), p.clarity},
        {m_detailSec, qtTrId("锐化"), p.sharpen},
        {m_detailSec, qtTrId("降噪"), p.denoise},
    };
    int changed = 0;
    QHash<janus::uikit::EditSection*, QStringList> notes;
    QHash<janus::uikit::EditSection*, int> counts;
    for (const Item& it : items) {
        if (it.delta == 0) continue;
        ++changed;
        ++counts[it.sec];
        notes[it.sec].append(it.name + QLatin1Char(' ') + signedText(it.delta));
    }
    int curves = 0;
    for (const auto& c : m_curves) curves += trivialCurve(c) ? 0 : 1;
    int hsl = 0;
    for (const auto& h : m_hslState) hsl += (h.hue || h.saturation || h.lightness) ? 1 : 0;
    changed += curves + hsl;
    m_panel->setSub(changed > 0 ? qtTrId("已调 %1 项").arg(changed) : QString());
    // 节标题右侧:只调了一两项时写出来,多了写项数。
    for (janus::uikit::EditSection* sec : {m_wbSec, m_basicSec, m_colorSec, m_detailSec}) {
        const QStringList& list = notes.value(sec);
        sec->setNote(list.size() <= 2 ? list.join(QStringLiteral(" · "))
                                      : qtTrId("%1 项已调").arg(counts.value(sec)));
    }
    m_curveSec->setNote(curves > 0 ? qtTrId("%1 通道已调").arg(curves) : QString());
    m_hslSec->setNote(hsl > 0 ? qtTrId("%1 色已调").arg(hsl) : QString());
}

void ColorAdjustDialog::reloadPresets() {
    if (!m_presets) return;
    const QString remembered = m_presets->currentText();
    m_presets->clear();
    if (m_list) m_presets->addItems(m_list());
    const int idx = m_presets->findText(remembered);
    if (idx >= 0) m_presets->setCurrentIndex(idx);
}
