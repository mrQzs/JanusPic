#include "ConvertDialog.h"

#include "janus/core/ImageMetadata.h"
#include "janus/core/Precision.h"   // 16f:预览基图显式降 8(设计 D4)

#include <QApplication>
#include <QComboBox>
#include <QDebug>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <array>

using convert_engine::DevelopParams;

namespace {

// RGB 三通道直方图（64 bin 加色叠加，恒暗底，仿设计稿 #14171e + screen 混合）。
class ConvertHistogram final : public QWidget {
public:
    explicit ConvertHistogram(QWidget* parent) : QWidget(parent) {
        const int h = fontMetrics().height();
        setMinimumHeight(h * 4);   // 设计 72px @13px 基准 ≈ 5.5 字高，取紧凑下限
        setMaximumHeight(h * 6);
    }
    void setImage(const QImage& img) {
        m_r.fill(0); m_g.fill(0); m_b.fill(0);
        if (!img.isNull()) {
            const QImage s = img.convertToFormat(QImage::Format_ARGB32);
            for (int y = 0; y < s.height(); ++y) {
                const QRgb* row = reinterpret_cast<const QRgb*>(s.constScanLine(y));
                for (int x = 0; x < s.width(); ++x) {
                    ++m_r[qRed(row[x]) >> 2];
                    ++m_g[qGreen(row[x]) >> 2];
                    ++m_b[qBlue(row[x]) >> 2];
                }
            }
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), QColor(0x14, 0x17, 0x1e));
        p.setPen(QColor(255, 255, 255, 20));
        for (int i = 1; i < 4; ++i) {
            const int x = width() * i / 4;
            p.drawLine(x, 0, x, height());
        }
        qint64 peak = 1;
        for (int i = 0; i < 64; ++i)
            peak = std::max({peak, m_r[i], m_g[i], m_b[i]});
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setCompositionMode(QPainter::CompositionMode_Screen);
        const std::array<std::pair<const std::array<qint64, 64>*, QColor>, 3> chans{{
            {&m_r, QColor(0xe8, 0x48, 0x3c, 184)},
            {&m_g, QColor(0x36, 0xb3, 0x7e, 184)},
            {&m_b, QColor(0x3b, 0x82, 0xf6, 184)},
        }};
        for (const auto& [bins, color] : chans) {
            QPainterPath path;
            path.moveTo(0, height());
            for (int i = 0; i < 64; ++i) {
                const double x = double(i) / 63.0 * width();
                const double y = height()
                    - double((*bins)[i]) / double(peak) * (height() - 2);
                path.lineTo(x, y);
            }
            path.lineTo(width(), height());
            path.closeSubpath();
            p.fillPath(path, color);
        }
    }

private:
    std::array<qint64, 64> m_r{}, m_g{}, m_b{};
};

// 段头 label（组标题）。
QLabel* sectionLabel(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    QFont f = l->font();
    f.setBold(true);
    l->setFont(f);
    return l;
}

QString humanSize(qint64 bytes) {
    const double mb = double(bytes) / (1024.0 * 1024.0);
    if (mb >= 100.0) return QString::number(qRound(mb)) + QStringLiteral(" MB");
    if (mb >= 0.1)   return QString::number(mb, 'f', 1) + QStringLiteral(" MB");
    return QString::number(double(bytes) / 1024.0, 'f', 0) + QStringLiteral(" KB");
}

}  // namespace

ConvertDialog::~ConvertDialog() {
    // H5b:DLL 卸载安全(ImageToPdfDialog 纪律)——取消并 join 在飞批量
    // worker。WA_DeleteOnClose 下用户中途关框、以及 ConvertPlugin::shutdown
    // 同步 delete,都走本路径;不 join 则 unloadAll 解映射后在飞闭包即 UAF。
    if (m_batchCancel) m_batchCancel->store(true);
    if (m_batchFuture.isValid()) m_batchFuture.waitForFinished();
    m_batchPool.clear();
    m_batchPool.waitForDone();
}

ConvertDialog::ConvertDialog(const QImage& source, const QString& sourcePath,
                             const QStringList& folderEntries, QWidget* parent)
    : QDialog(parent), m_source(source), m_sourcePath(sourcePath),
      m_folderEntries(folderEntries) {
    setObjectName(QStringLiteral("convertDialog"));
    setWindowTitle(QStringLiteral("格式转换 / RAW 冲洗"));

    const int fh = fontMetrics().height();
    resize(fh * 62, fh * 40);

    // 16f(设计 D4):预览基图显式降 8——防抖预览不进 16-bit 冲洗分支;
    // 「转换」仍以全尺寸高位深原帧冲洗,精度不受预览影响。
    m_previewBase = (m_source.width() > 720 || m_source.height() > 540)
        ? m_source.scaled(720, 540, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        : m_source;
    if (janus::core::isDeepColor(m_previewBase))
        m_previewBase = m_previewBase.convertToFormat(QImage::Format_ARGB32);

    auto* root = new QVBoxLayout(this);
    auto* body = new QHBoxLayout;
    body->addWidget(buildPreviewPane(), /*stretch=*/1);
    body->addWidget(buildParamsPane());
    root->addLayout(body, /*stretch=*/1);
    root->addWidget(buildFooter());

    // 200ms 防抖合并预览刷新（P13 同款），超时时顺带记撤销快照。
    m_debounce = new QTimer(this);
    m_debounce->setSingleShot(true);
    m_debounce->setInterval(200);
    connect(m_debounce, &QTimer::timeout, this, [this]() {
        pushUndoSnapshot();
        updatePreview();
        updateOutputInfo();
    });

    wireChanged();

    // 配方 sidecar 恢复（非破坏工作流：上次冲洗参数随文件走）。
    DevelopParams restored;
    if (convert_engine::loadSidecar(m_sourcePath, &restored))
        setParams(restored);

    m_undoStack.push_back(params());
    m_undoIndex = 0;
    updatePreview();
    updateOutputInfo();
}

QWidget* ConvertDialog::buildPreviewPane() {
    auto* pane = new QWidget(this);
    auto* lay = new QVBoxLayout(pane);
    lay->setContentsMargins(0, 0, 0, 0);

    // 三态对比段选：RAW（原图）/ 对比 / 冲洗后。
    auto* segRow = new QHBoxLayout;
    const bool raw = convert_engine::isRawFile(m_sourcePath);
    const QStringList labels{raw ? QStringLiteral("RAW") : QStringLiteral("原图"),
                             QStringLiteral("对比"), QStringLiteral("冲洗后")};
    const QStringList names{QStringLiteral("convertViewBefore"),
                            QStringLiteral("convertViewCompare"),
                            QStringLiteral("convertViewAfter")};
    for (int i = 0; i < 3; ++i) {
        auto* b = new QPushButton(labels[i], pane);
        b->setObjectName(names[i]);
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
    lay->addLayout(segRow);

    m_preview = new QLabel(pane);
    m_preview->setObjectName(QStringLiteral("convertPreview"));
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setMinimumSize(fontMetrics().height() * 24,
                              fontMetrics().height() * 18);
    m_preview->setFrameShape(QFrame::StyledPanel);
    lay->addWidget(m_preview, /*stretch=*/1);
    return pane;
}

ConvertDialog::SliderRow ConvertDialog::addSliderRow(
    QGridLayout* grid, int row, const QString& label,
    const QString& objectName, int min, int max, int def) {
    SliderRow r;
    auto* name = new QLabel(label, this);
    r.slider = new QSlider(Qt::Horizontal, this);
    r.slider->setObjectName(objectName);
    r.slider->setRange(min, max);
    r.slider->setValue(def);
    r.value = new QLabel(QString::number(def), this);
    r.value->setMinimumWidth(fontMetrics().horizontalAdvance(QStringLiteral("12000")));
    r.value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(r.slider, &QSlider::valueChanged, r.value,
            [lbl = r.value](int v) { lbl->setText(QString::number(v)); });
    grid->addWidget(name, row, 0);
    grid->addWidget(r.slider, row, 1);
    grid->addWidget(r.value, row, 2);
    return r;
}

QWidget* ConvertDialog::buildParamsPane() {
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* panel = new QWidget(scroll);
    auto* lay = new QVBoxLayout(panel);
    const int fh = fontMetrics().height();
    panel->setMinimumWidth(fh * 24);

    // ---- 直方图 · RGB + 溢出灯 ----
    auto* histoHead = new QHBoxLayout;
    histoHead->addWidget(sectionLabel(QStringLiteral("直方图 · RGB"), panel));
    histoHead->addStretch(1);
    auto makeClip = [panel](const QString& name, const QString& text) {
        auto* l = new QLabel(text, panel);
        l->setObjectName(name);
        l->setProperty("clipOn", false);
        l->setToolTip(name.contains(QStringLiteral("Shadow"))
                          ? QStringLiteral("暗部溢出") : QStringLiteral("高光溢出"));
        return l;
    };
    m_clipShadow    = makeClip(QStringLiteral("convertClipShadow"), QStringLiteral("S"));
    m_clipHighlight = makeClip(QStringLiteral("convertClipHighlight"), QStringLiteral("H"));
    histoHead->addWidget(m_clipShadow);
    histoHead->addWidget(m_clipHighlight);
    lay->addLayout(histoHead);
    auto* histo = new ConvertHistogram(panel);
    histo->setObjectName(QStringLiteral("convertHistogram"));
    m_histogram = histo;
    lay->addWidget(m_histogram);

    // ---- 铭牌（格式 · 尺寸 · EXIF 相机/镜头/曝光） ----
    auto* plate = new QLabel(panel);
    plate->setObjectName(QStringLiteral("convertNameplate"));
    plate->setWordWrap(true);
    {
        const QFileInfo fi(m_sourcePath);
        const auto meta = janus::core::readImageMetadata(m_sourcePath);
        QStringList parts;
        parts << fi.suffix().toUpper();
        if (!meta.cameraModel.isEmpty()) parts << meta.cameraModel;
        if (!meta.lens.isEmpty())        parts << meta.lens;
        if (!meta.isoSpeed.isEmpty())    parts << QStringLiteral("ISO ") + meta.isoSpeed;
        if (!meta.exposureTime.isEmpty()) parts << meta.exposureTime;
        if (!meta.fNumber.isEmpty())     parts << meta.fNumber;
        parts << QStringLiteral("%1 × %2").arg(m_source.width()).arg(m_source.height());
        if (fi.exists()) parts << humanSize(fi.size());
        plate->setText(parts.join(QStringLiteral(" · ")));
    }
    lay->addWidget(plate);

    // ---- 相机配置 ----
    lay->addWidget(sectionLabel(QStringLiteral("相机配置"), panel));
    m_profile = new QComboBox(panel);
    m_profile->setObjectName(QStringLiteral("convertProfile"));
    m_profile->addItems({QStringLiteral("Adobe 标准"), QStringLiteral("相机风景"),
                         QStringLiteral("相机人像"), QStringLiteral("相机中性"),
                         QStringLiteral("相机鲜艳"), QStringLiteral("单色")});
    lay->addWidget(m_profile);

    // ---- 白平衡 ----
    lay->addWidget(sectionLabel(QStringLiteral("白平衡"), panel));
    m_wbPreset = new QComboBox(panel);
    m_wbPreset->setObjectName(QStringLiteral("convertWbPreset"));
    m_wbPreset->addItems({QStringLiteral("拍摄设置"), QStringLiteral("自动"),
                          QStringLiteral("日光"), QStringLiteral("阴天"),
                          QStringLiteral("阴影"), QStringLiteral("钨丝灯"),
                          QStringLiteral("荧光灯"), QStringLiteral("自定义")});
    lay->addWidget(m_wbPreset);
    auto* wbGrid = new QGridLayout;
    m_temp = addSliderRow(wbGrid, 0, QStringLiteral("色温"),
                          QStringLiteral("convertTemp"), 2000, 12000, 5200);
    m_temp.slider->setSingleStep(50);
    m_tint = addSliderRow(wbGrid, 1, QStringLiteral("色调"),
                          QStringLiteral("convertTint"), -100, 100, 0);
    lay->addLayout(wbGrid);

    // ---- 影调还原 ----
    lay->addWidget(sectionLabel(QStringLiteral("影调还原"), panel));
    auto* toneGrid = new QGridLayout;
    m_exposure   = addSliderRow(toneGrid, 0, QStringLiteral("曝光"),
                                QStringLiteral("convertExposure"), -100, 100, 0);
    m_contrast   = addSliderRow(toneGrid, 1, QStringLiteral("对比度"),
                                QStringLiteral("convertContrast"), -100, 100, 0);
    m_highlights = addSliderRow(toneGrid, 2, QStringLiteral("高光"),
                                QStringLiteral("convertHighlights"), -100, 100, 0);
    m_shadows    = addSliderRow(toneGrid, 3, QStringLiteral("阴影"),
                                QStringLiteral("convertShadows"), -100, 100, 0);
    m_whites     = addSliderRow(toneGrid, 4, QStringLiteral("白色"),
                                QStringLiteral("convertWhites"), -100, 100, 0);
    m_blacks     = addSliderRow(toneGrid, 5, QStringLiteral("黑色"),
                                QStringLiteral("convertBlacks"), -100, 100, 0);
    lay->addLayout(toneGrid);

    // ---- 偏好 ----
    lay->addWidget(sectionLabel(QStringLiteral("偏好"), panel));
    auto* lookGrid = new QGridLayout;
    m_texture    = addSliderRow(lookGrid, 0, QStringLiteral("纹理"),
                                QStringLiteral("convertTexture"), -100, 100, 0);
    m_clarity    = addSliderRow(lookGrid, 1, QStringLiteral("清晰度"),
                                QStringLiteral("convertClarity"), -100, 100, 0);
    m_dehaze     = addSliderRow(lookGrid, 2, QStringLiteral("去雾"),
                                QStringLiteral("convertDehaze"), -100, 100, 0);
    m_vibrance   = addSliderRow(lookGrid, 3, QStringLiteral("自然饱和度"),
                                QStringLiteral("convertVibrance"), -100, 100, 0);
    m_saturation = addSliderRow(lookGrid, 4, QStringLiteral("饱和度"),
                                QStringLiteral("convertSaturation"), -100, 100, 0);
    lay->addLayout(lookGrid);

    // ---- 细节 ----
    lay->addWidget(sectionLabel(QStringLiteral("细节"), panel));
    auto* detailGrid = new QGridLayout;
    m_sharpen  = addSliderRow(detailGrid, 0, QStringLiteral("锐化"),
                              QStringLiteral("convertSharpen"), 0, 100, 0);
    m_lumaNR   = addSliderRow(detailGrid, 1, QStringLiteral("明度降噪"),
                              QStringLiteral("convertLumaNR"), 0, 100, 0);
    m_chromaNR = addSliderRow(detailGrid, 2, QStringLiteral("彩色降噪"),
                              QStringLiteral("convertChromaNR"), 0, 100, 0);
    lay->addLayout(detailGrid);

    // ---- 转换为 · 输出格式 ----
    lay->addWidget(sectionLabel(QStringLiteral("转换为 · 输出格式"), panel));
    auto* fmtRow = new QHBoxLayout;
    const struct { const char* id; QString title; QString sub; } kFmts[] = {
        {"jpg",  QStringLiteral("JPG"),  QStringLiteral("通用分享")},
        {"heic", QStringLiteral("HEIC"), QStringLiteral("更小 · Apple")},
        {"tiff", QStringLiteral("TIFF"), QStringLiteral("无损 · 印刷")},
        {"dng",  QStringLiteral("DNG"),  QStringLiteral("通用 RAW")},
    };
    for (const auto& f : kFmts) {
        auto* card = new QPushButton(
            f.title + QStringLiteral("\n") + f.sub, panel);
        const QString id = QString::fromLatin1(f.id);
        card->setObjectName(QStringLiteral("convertFmt") + f.title);
        card->setCheckable(true);
        card->setAutoDefault(false);
        const bool writable = convert_engine::formatWritable(id);
        card->setEnabled(writable);
        if (!writable)
            card->setToolTip(id == QLatin1String("dng")
                ? QStringLiteral("暂无 DNG 编码器")
                : QStringLiteral("本机 Qt 无 %1 编码插件").arg(f.title));
        connect(card, &QPushButton::clicked, this,
                [this, id]() { applyFormat(id); });
        m_fmtCards.push_back(card);
        fmtRow->addWidget(card);
    }
    m_fmtCards[0]->setChecked(true);
    lay->addLayout(fmtRow);

    auto* csRow = new QHBoxLayout;
    csRow->addWidget(new QLabel(QStringLiteral("色彩空间"), panel));
    m_colorSpace = new QComboBox(panel);
    m_colorSpace->setObjectName(QStringLiteral("convertColorSpace"));
    m_colorSpace->addItems(convert_engine::colorSpaceNames());
    csRow->addWidget(m_colorSpace, /*stretch=*/1);
    lay->addLayout(csRow);

    auto* bitRow = new QHBoxLayout;
    bitRow->addWidget(new QLabel(QStringLiteral("位深"), panel));
    m_bit8 = new QPushButton(QStringLiteral("8-bit"), panel);
    m_bit8->setObjectName(QStringLiteral("convertBit8"));
    m_bit16 = new QPushButton(QStringLiteral("16-bit"), panel);
    m_bit16->setObjectName(QStringLiteral("convertBit16"));
    for (QPushButton* b : {m_bit8, m_bit16}) {
        b->setCheckable(true);
        b->setAutoDefault(false);
        bitRow->addWidget(b);
    }
    bitRow->addStretch(1);
    connect(m_bit8, &QPushButton::clicked, this, [this]() {
        m_bit = 8; syncBitDepthButtons(); updateOutputInfo();
    });
    connect(m_bit16, &QPushButton::clicked, this, [this]() {
        // 设计稿：不支持的位深提示 "{FMT} 不支持 {n}-bit" 并回弹。
        if (!convert_engine::allowedBitDepths(m_fmt).contains(16)) {
            m_outDesc->setText(QStringLiteral("%1 不支持 16-bit")
                                   .arg(m_fmt.toUpper()));
            syncBitDepthButtons();
            return;
        }
        m_bit = 16; syncBitDepthButtons(); updateOutputInfo();
    });
    lay->addLayout(bitRow);

    m_qualityRow = new QWidget(panel);
    auto* qGrid = new QGridLayout(m_qualityRow);
    qGrid->setContentsMargins(0, 0, 0, 0);
    m_quality = addSliderRow(qGrid, 0, QStringLiteral("质量"),
                             QStringLiteral("convertQuality"), 10, 100, 88);
    lay->addWidget(m_qualityRow);

    m_outSize = new QLabel(panel);
    m_outSize->setObjectName(QStringLiteral("convertOutSize"));
    m_outDesc = new QLabel(panel);
    m_outDesc->setObjectName(QStringLiteral("convertOutDesc"));
    auto* outRow = new QHBoxLayout;
    outRow->addWidget(new QLabel(QStringLiteral("预计输出"), panel));
    outRow->addWidget(m_outSize);
    outRow->addStretch(1);
    lay->addLayout(outRow);
    lay->addWidget(m_outDesc);

    // ---- 冲洗预设 ----
    lay->addWidget(sectionLabel(QStringLiteral("冲洗预设"), panel));
    auto* chips = new QHBoxLayout;
    chips->setSpacing(fh / 3);
    const auto presets = convert_engine::builtinPresets();
    for (int i = 0; i < presets.size(); ++i) {
        auto* chip = new QPushButton(presets[i].name, panel);
        chip->setObjectName(QStringLiteral("convertPresetChip%1").arg(i));
        chip->setAutoDefault(false);
        connect(chip, &QPushButton::clicked, this,
                [this, i]() { applyPresetByIndex(i); });
        chips->addWidget(chip);
    }
    chips->addStretch(1);
    lay->addLayout(chips);
    lay->addStretch(1);

    syncBitDepthButtons();
    scroll->setWidget(panel);
    return scroll;
}

QWidget* ConvertDialog::buildFooter() {
    auto* bar = new QWidget(this);
    auto* lay = new QHBoxLayout(bar);
    lay->setContentsMargins(0, 0, 0, 0);

    auto* undoBtn = new QPushButton(QStringLiteral("撤销"), bar);
    undoBtn->setObjectName(QStringLiteral("convertUndo"));
    auto* redoBtn = new QPushButton(QStringLiteral("重做"), bar);
    redoBtn->setObjectName(QStringLiteral("convertRedo"));
    auto* resetBtn = new QPushButton(QStringLiteral("重置全部"), bar);
    resetBtn->setObjectName(QStringLiteral("convertResetAll"));
    connect(undoBtn, &QPushButton::clicked, this, [this]() { undo(); });
    connect(redoBtn, &QPushButton::clicked, this, [this]() { redo(); });
    connect(resetBtn, &QPushButton::clicked, this, [this]() { resetAll(); });

    auto* hint = new QLabel(
        QStringLiteral("非破坏冲洗 · 原 RAW 不动，冲洗参数存为附带配方"), bar);
    hint->setObjectName(QStringLiteral("convertHint"));

    auto* cancelBtn = new QPushButton(QStringLiteral("取消"), bar);
    cancelBtn->setObjectName(QStringLiteral("convertCancel"));
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    auto* exportBtn = new QPushButton(QStringLiteral("冲洗导出"), bar);
    exportBtn->setObjectName(QStringLiteral("convertExport"));
    exportBtn->setDefault(true);
    connect(exportBtn, &QPushButton::clicked, this,
            [this]() { onExportClicked(); });
    m_exportBtn = exportBtn;   // H5b:批量运行期禁用

    auto* batchBtn = new QPushButton(QStringLiteral("批量冲洗整个文件夹…"), bar);
    batchBtn->setObjectName(QStringLiteral("convertBatch"));
    batchBtn->setAutoDefault(false);
    connect(batchBtn, &QPushButton::clicked, this,
            [this]() { onBatchClicked(); });
    m_batchBtn = batchBtn;     // H5b:运行期变「取消批量」

    for (QPushButton* b : {undoBtn, redoBtn, resetBtn, cancelBtn})
        b->setAutoDefault(false);

    lay->addWidget(undoBtn);
    lay->addWidget(redoBtn);
    lay->addWidget(resetBtn);
    lay->addWidget(hint, /*stretch=*/1);
    lay->addWidget(cancelBtn);
    lay->addWidget(exportBtn);
    lay->addWidget(batchBtn);
    return bar;
}

void ConvertDialog::wireChanged() {
    const auto onChange = [this]() {
        if (!m_restoring) schedulePreview();
    };
    for (const SliderRow* r : {&m_temp, &m_tint, &m_exposure, &m_contrast,
                               &m_highlights, &m_shadows, &m_whites, &m_blacks,
                               &m_texture, &m_clarity, &m_dehaze, &m_vibrance,
                               &m_saturation, &m_sharpen, &m_lumaNR, &m_chromaNR})
        connect(r->slider, &QSlider::valueChanged, this, onChange);
    connect(m_quality.slider, &QSlider::valueChanged, this, [this]() {
        if (!m_restoring) updateOutputInfo();
    });
    connect(m_profile, &QComboBox::currentTextChanged, this,
            [this, onChange](const QString& text) {
        if (m_restoring) return;
        // 设计稿：选"单色"时饱和度/自然饱和度归 -100（raw.js MENUS.profile）。
        if (text == QStringLiteral("单色")) {
            m_saturation.slider->setValue(-100);
            m_vibrance.slider->setValue(-100);
        }
        onChange();
    });
    connect(m_wbPreset, &QComboBox::currentTextChanged, this,
            [this](const QString& text) {
        if (m_restoring) return;
        // 白平衡预设 → [色温 K, 色调]（raw.js MENUS.wb.kv 转录）。
        static const QHash<QString, QPair<int, int>> kWb = {
            {QStringLiteral("拍摄设置"), {5200, 6}},
            {QStringLiteral("自动"),     {5450, 2}},
            {QStringLiteral("日光"),     {5500, 8}},
            {QStringLiteral("阴天"),     {6500, 10}},
            {QStringLiteral("阴影"),     {7500, 12}},
            {QStringLiteral("钨丝灯"),   {2850, -2}},
            {QStringLiteral("荧光灯"),   {3800, 18}},
            {QStringLiteral("自定义"),   {5200, 6}},
        };
        const auto it = kWb.find(text);
        if (it != kWb.end()) {
            m_temp.slider->setValue(it->first);
            m_tint.slider->setValue(it->second);
        }
        schedulePreview();
    });
    connect(m_colorSpace, &QComboBox::currentTextChanged, this,
            [this]() { if (!m_restoring) updateOutputInfo(); });
}

DevelopParams ConvertDialog::params() const {
    DevelopParams p;
    p.temperature = m_temp.slider->value();
    p.tint        = m_tint.slider->value();
    p.exposure    = m_exposure.slider->value();
    p.contrast    = m_contrast.slider->value();
    p.highlights  = m_highlights.slider->value();
    p.shadows     = m_shadows.slider->value();
    p.whites      = m_whites.slider->value();
    p.blacks      = m_blacks.slider->value();
    p.texture     = m_texture.slider->value();
    p.clarity     = m_clarity.slider->value();
    p.dehaze      = m_dehaze.slider->value();
    p.vibrance    = m_vibrance.slider->value();
    p.saturation  = m_saturation.slider->value();
    p.sharpen     = m_sharpen.slider->value();
    p.lumaNR      = m_lumaNR.slider->value();
    p.chromaNR    = m_chromaNR.slider->value();
    p.monochrome  = m_profile->currentText() == QStringLiteral("单色");
    return p;
}

void ConvertDialog::setParams(const DevelopParams& p) {
    m_restoring = true;
    m_temp.slider->setValue(int(p.temperature));
    m_tint.slider->setValue(int(p.tint));
    m_exposure.slider->setValue(int(p.exposure));
    m_contrast.slider->setValue(int(p.contrast));
    m_highlights.slider->setValue(int(p.highlights));
    m_shadows.slider->setValue(int(p.shadows));
    m_whites.slider->setValue(int(p.whites));
    m_blacks.slider->setValue(int(p.blacks));
    m_texture.slider->setValue(int(p.texture));
    m_clarity.slider->setValue(int(p.clarity));
    m_dehaze.slider->setValue(int(p.dehaze));
    m_vibrance.slider->setValue(int(p.vibrance));
    m_saturation.slider->setValue(int(p.saturation));
    m_sharpen.slider->setValue(int(p.sharpen));
    m_lumaNR.slider->setValue(int(p.lumaNR));
    m_chromaNR.slider->setValue(int(p.chromaNR));
    // profile 双向同步：进入/退出单色都要落到控件，否则撤销/重做与预设
    // 无法离开单色态（Codex review 高级项）。
    if (p.monochrome)
        m_profile->setCurrentText(QStringLiteral("单色"));
    else if (m_profile->currentText() == QStringLiteral("单色"))
        m_profile->setCurrentIndex(0);   // Adobe 标准
    m_restoring = false;
    updatePreview();
    updateOutputInfo();
}

QString ConvertDialog::selectedFormat() const { return m_fmt; }
int     ConvertDialog::selectedBitDepth() const { return m_bit; }
QString ConvertDialog::selectedColorSpace() const {
    return m_colorSpace->currentText();
}
int ConvertDialog::quality() const { return m_quality.slider->value(); }

void ConvertDialog::applyFormat(const QString& fmt) {
    m_fmt = fmt;
    const QStringList order{QStringLiteral("jpg"), QStringLiteral("heic"),
                            QStringLiteral("tiff"), QStringLiteral("dng")};
    for (int i = 0; i < m_fmtCards.size(); ++i)
        m_fmtCards[i]->setChecked(order[i] == fmt);
    // 自动校正位深（FMT_BIT）。
    const auto allowed = convert_engine::allowedBitDepths(fmt);
    if (!allowed.contains(m_bit)) m_bit = allowed.last();
    syncBitDepthButtons();
    updateOutputInfo();
}

void ConvertDialog::syncBitDepthButtons() {
    m_bit8->setChecked(m_bit == 8);
    m_bit16->setChecked(m_bit == 16);
}

void ConvertDialog::applyPresetByIndex(int index) {
    const auto presets = convert_engine::builtinPresets();
    if (index < 0 || index >= presets.size()) return;
    DevelopParams p = presets[index].params;
    // 预设不含白平衡：保留当前色温/色调。
    p.temperature = m_temp.slider->value();
    p.tint        = m_tint.slider->value();
    setParams(p);
    pushUndoSnapshot();
}

void ConvertDialog::schedulePreview() { m_debounce->start(); }

void ConvertDialog::updatePreview() {
    m_previewDeveloped = convert_engine::develop(m_previewBase, params());
    QImage shown;
    if (m_viewMode == 0) {
        shown = m_previewBase;
    } else if (m_viewMode == 2) {
        shown = m_previewDeveloped;
    } else {
        // 对比：左半原图 / 右半冲洗后 + 中缝分割线。
        shown = m_previewBase.convertToFormat(QImage::Format_ARGB32);
        QPainter p(&shown);
        const int half = shown.width() / 2;
        p.drawImage(QRect(half, 0, shown.width() - half, shown.height()),
                    m_previewDeveloped,
                    QRect(half, 0, shown.width() - half, shown.height()));
        p.fillRect(half, 0, 1, shown.height(), QColor(255, 255, 255, 180));
    }
    if (!shown.isNull()) {
        m_preview->setPixmap(QPixmap::fromImage(shown).scaled(
            m_preview->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    // 直方图与溢出灯统计冲洗后的预览。
    static_cast<ConvertHistogram*>(m_histogram)->setImage(m_previewDeveloped);
    qint64 lo = 0, hi = 0, n = 0;
    if (!m_previewDeveloped.isNull()) {
        const QImage s = m_previewDeveloped;
        for (int y = 0; y < s.height(); ++y) {
            const QRgb* row = reinterpret_cast<const QRgb*>(s.constScanLine(y));
            for (int x = 0; x < s.width(); ++x) {
                const int mx = std::max({qRed(row[x]), qGreen(row[x]), qBlue(row[x])});
                const int mn = std::min({qRed(row[x]), qGreen(row[x]), qBlue(row[x])});
                if (mx >= 254) ++hi;
                if (mn <= 1)   ++lo;
                ++n;
            }
        }
    }
    const auto setClip = [](QLabel* l, bool on) {
        l->setProperty("clipOn", on);
        // 亮起用状态色（暗部蓝 / 高光红，设计稿 clip-dots），熄灭灰。
        l->setStyleSheet(on
            ? QStringLiteral("color:%1;font-weight:bold;")
                  .arg(l->objectName().contains(QStringLiteral("Shadow"))
                           ? QStringLiteral("#3b6fe0") : QStringLiteral("#e8483c"))
            : QStringLiteral("color:#808080;"));
    };
    setClip(m_clipShadow,    n > 0 && double(lo) / double(n) > 0.005);
    setClip(m_clipHighlight, n > 0 && double(hi) / double(n) > 0.005);
}

void ConvertDialog::updateOutputInfo() {
    const qint64 fullPixels = qint64(m_source.width()) * qint64(m_source.height());
    const QImage basis = m_previewDeveloped.isNull()
        ? m_previewBase : m_previewDeveloped;
    const qint64 bytes = convert_engine::estimateBytes(
        basis, fullPixels, m_fmt, m_bit, quality());
    m_outSize->setText(bytes > 0 ? QStringLiteral("~") + humanSize(bytes)
                                 : QStringLiteral("—"));
    // 摘要行："ARW · 48.2 MB → JPG · sRGB · 8-bit"
    const QFileInfo fi(m_sourcePath);
    QString from = fi.suffix().toUpper();
    if (fi.exists())
        from += QStringLiteral(" · ") + humanSize(fi.size());
    m_outDesc->setText(QStringLiteral("%1 → %2 · %3 · %4-bit")
                           .arg(from, m_fmt.toUpper(), selectedColorSpace())
                           .arg(m_bit));
    const bool lossy = m_fmt == QLatin1String("jpg")
                    || m_fmt == QLatin1String("heic");
    m_qualityRow->setVisible(lossy);
}

void ConvertDialog::pushUndoSnapshot() {
    const DevelopParams cur = params();
    // 参数全部来自整数滑杆/开关，可精确比较去重。
    auto same = [](const DevelopParams& a, const DevelopParams& b) {
        return a.temperature == b.temperature && a.tint == b.tint
            && a.exposure == b.exposure && a.contrast == b.contrast
            && a.highlights == b.highlights && a.shadows == b.shadows
            && a.whites == b.whites && a.blacks == b.blacks
            && a.texture == b.texture && a.clarity == b.clarity
            && a.dehaze == b.dehaze && a.vibrance == b.vibrance
            && a.saturation == b.saturation && a.sharpen == b.sharpen
            && a.lumaNR == b.lumaNR && a.chromaNR == b.chromaNR
            && a.monochrome == b.monochrome;
    };
    if (m_undoIndex >= 0 && m_undoIndex < m_undoStack.size()) {
        if (same(m_undoStack[m_undoIndex], cur)) return;
        m_undoStack.resize(m_undoIndex + 1);   // 截断 redo 尾
    }
    m_undoStack.push_back(cur);
    m_undoIndex = int(m_undoStack.size()) - 1;
}

void ConvertDialog::undo() {
    if (m_undoIndex <= 0) return;
    --m_undoIndex;
    setParams(m_undoStack[m_undoIndex]);
}

void ConvertDialog::redo() {
    if (m_undoIndex + 1 >= m_undoStack.size()) return;
    ++m_undoIndex;
    setParams(m_undoStack[m_undoIndex]);
}

void ConvertDialog::resetAll() {
    // 先在门内复位两个 combo（白平衡槽会把"拍摄设置"写成 {5200,6}，
    // 破坏中性复位——Codex review 高级项），再落中性参数。
    m_restoring = true;
    m_profile->setCurrentIndex(0);
    m_wbPreset->setCurrentIndex(0);
    m_restoring = false;
    setParams(DevelopParams{});
    pushUndoSnapshot();
}

bool ConvertDialog::exportTo(const QString& targetPath) {
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const QImage developed = convert_engine::develop(m_source, params());
    const bool ok = convert_engine::encodeTo(targetPath, developed, m_fmt,
                                             m_bit, quality(),
                                             selectedColorSpace());
    if (ok) convert_engine::saveSidecar(m_sourcePath, params());   // 非破坏配方
    QGuiApplication::restoreOverrideCursor();
    return ok;
}

// H5b 批量执行体:纯数据入参,GUI/worker 两路共用。逐文件
// load→develop→encode,cancel 在 item 间与阶段间轮询(取消返回已完成
// 计数,不算失败);load 失败回退语义(path==sourcePath 用打开时的基底)
// 与 H5a 像素闸拒绝(loadRawFullSize 返空)原样保留。
ConvertDialog::BatchOutcome ConvertDialog::runBatch(
    const QStringList& entries, const QString& outDir,
    const QString& sourcePath, const QImage& sourceFallback,
    const convert_engine::DevelopParams& params, const QString& fmt, int bit,
    int quality, const QString& colorSpace,
    const std::shared_ptr<std::atomic<bool>>& cancel,
    const std::function<void(int, int, const QString&)>& progress) {
    BatchOutcome out;
    const auto cancelled = [&]() {
        if (cancel && cancel->load()) {
            out.cancelled = true;   // worker 自证取消(复核修正)
            return true;
        }
        return false;
    };
    const QDir dir(outDir);
    QStringList raws;
    for (const QString& path : entries)
        if (convert_engine::isRawFile(path)) raws << path;   // 设计:批量冲洗 RAW
    const int total = int(raws.size());
    int done = 0;
    for (const QString& path : raws) {
        if (cancelled()) break;
        ++done;
        if (progress) progress(done, total, QFileInfo(path).fileName());
        QImage src = convert_engine::loadRawFullSize(path);
        // 取消优先于计数:取消期间的加载失败不算 fail(复核修正)。
        if (cancelled()) break;
        if (src.isNull() && path == sourcePath) {
            // 当前打开文件解码失败改用开框基底(UX 保底)。哨兵警告:
            // 该回退与真解码在产物上不可区分,诊断/门控测试靠此计数。
            qWarning().noquote()
                << QStringLiteral("convert.batch.fallback:") << path;
            src = sourceFallback;
        }
        if (src.isNull()) { ++out.fail; continue; }
        const QImage developed = convert_engine::develop(src, params);
        if (cancelled()) break;
        const QString target = dir.absoluteFilePath(
            QFileInfo(path).completeBaseName() + QLatin1Char('.') + fmt);
        if (convert_engine::encodeTo(target, developed, fmt, bit, quality,
                                     colorSpace)) {
            convert_engine::saveSidecar(path, params);
            ++out.ok;
        } else {
            ++out.fail;
        }
    }
    return out;
}

QPair<int, int> ConvertDialog::batchExportToDir(const QString& outDir) {
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const BatchOutcome r = runBatch(m_folderEntries, outDir, m_sourcePath,
                                    m_source, params(), m_fmt, m_bit,
                                    quality(), selectedColorSpace(),
                                    /*cancel=*/nullptr, /*progress=*/nullptr);
    QGuiApplication::restoreOverrideCursor();
    return {r.ok, r.fail};
}

void ConvertDialog::startBatchExport(const QString& outDir) {
    if (m_batchRunning) return;   // 单飞
    m_batchRunning = true;
    m_batchCancel = std::make_shared<std::atomic<bool>>(false);
    if (m_exportBtn) m_exportBtn->setEnabled(false);
    if (m_batchBtn) m_batchBtn->setText(QStringLiteral("取消批量"));
    m_outDesc->setText(QStringLiteral("批量冲洗准备中…"));
    // 参数读控件,只能在 GUI 线程取:快照后按值下发(DevelopParams 纯数据,
    // QImage 隐式共享按值捕获安全)。
    const QStringList entries = m_folderEntries;
    const convert_engine::DevelopParams p = params();
    const QString fmt = m_fmt;
    const int bit = m_bit;
    const int q = quality();
    const QString cs = selectedColorSpace();
    const QString srcPath = m_sourcePath;
    const QImage fallback = m_source;
    auto cancel = m_batchCancel;
    // 进度回 GUI:queued 到主线程,**宿主=对话框自身**(复核修正:挂 qApp
    // 会让事件脱离对话框清理范围)。析构先 join worker 才进 ~QObject——
    // worker 发帖期间 this 恒存活,残留队列事件随 ~QObject 一并移除。
    ConvertDialog* ctxObj = this;
    const auto progress = [ctxObj](int done, int total, const QString& name) {
        QMetaObject::invokeMethod(
            ctxObj,
            [ctxObj, done, total, name]() {
                ctxObj->m_outDesc->setText(
                    QStringLiteral("批量冲洗 %1 / %2 · %3")
                        .arg(done).arg(total).arg(name));
                emit ctxObj->batchProgress(done, total, name);
            },
            Qt::QueuedConnection);
    };
    m_batchFuture = QtConcurrent::run(&m_batchPool, [=]() {
        return runBatch(entries, outDir, srcPath, fallback, p, fmt, bit, q, cs,
                        cancel, progress);
    });
    auto* watcher = new QFutureWatcher<BatchOutcome>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher]() {
        const BatchOutcome r = watcher->result();
        m_batchRunning = false;
        if (m_exportBtn) m_exportBtn->setEnabled(true);
        if (m_batchBtn) {
            m_batchBtn->setText(QStringLiteral("批量冲洗整个文件夹…"));
            m_batchBtn->setEnabled(true);
        }
        m_outDesc->setText(
            r.cancelled
                ? QStringLiteral("批量冲洗已取消 · 已完成 %1 · 失败 %2")
                      .arg(r.ok).arg(r.fail)
                : QStringLiteral("批量冲洗完成 · %1 成功 · %2 失败")
                      .arg(r.ok).arg(r.fail));
        // 复核修正:先 deleteLater 再发信号,且 emit 为最后一步——直连
        // 订阅者可在信号内同步删对话框(连带子 watcher),此后不得再触碰
        // this/watcher。
        watcher->deleteLater();
        emit batchFinished(r.ok, r.fail, r.cancelled);
    });
    watcher->setFuture(m_batchFuture);
}

void ConvertDialog::onExportClicked() {
    const QFileInfo fi(m_sourcePath);
    const QString suggested = fi.dir().absoluteFilePath(
        fi.completeBaseName() + QLatin1Char('.') + m_fmt);
    const QString filter = QStringLiteral("%1 (*.%2)")
        .arg(m_fmt.toUpper(), m_fmt);
    const QString target = QFileDialog::getSaveFileName(
        this, QStringLiteral("冲洗导出"), suggested, filter);
    if (target.isEmpty()) return;
    if (exportTo(target)) accept();
}

void ConvertDialog::onBatchClicked() {
    // H5b:运行期按钮语义=取消(worker 在阶段边界收敛,钮先禁防重复点)。
    if (m_batchRunning) {
        if (m_batchCancel) m_batchCancel->store(true);
        if (m_batchBtn) {
            m_batchBtn->setText(QStringLiteral("正在取消…"));
            m_batchBtn->setEnabled(false);
        }
        return;
    }
    const QString dir = QFileDialog::getExistingDirectory(
        this, QStringLiteral("批量冲洗整个文件夹 · 选择输出目录"),
        QFileInfo(m_sourcePath).absolutePath());
    if (dir.isEmpty()) return;
    startBatchExport(dir);
}
