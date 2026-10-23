#include <QCoreApplication>
#include "ConvertDialog.h"
#include "janus/core/ImageMetadata.h"
#include "janus/core/Precision.h"   // 16f:预览基图显式降 8(设计 D4)
#include "janus/ui/EditToolKit.h"
#include "janus/ui/JanusSlider.h"
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QSlider>
#include <QStyle>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>
#include <array>

using convert_engine::DevelopParams;

namespace {

// RGB 三通道直方图（64 bin 加色叠加，恒暗底，仿设计稿 #14171e + screen 混合）。
class ConvertHistogram final : public QWidget {
public:
    explicit ConvertHistogram(QWidget* parent) : QWidget(parent) {
        setFixedHeight(58);   // 设计 58 px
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
        p.setRenderHint(QPainter::Antialiasing, true);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(rect()), 6, 6);
        p.setClipPath(clip);
        p.fillRect(rect(), QColor(0x1C, 0x1E, 0x24));
        p.setPen(QColor(255, 255, 255, 20));
        for (int i = 1; i < 4; ++i) {
            const int x = width() * i / 4;
            p.drawLine(x, 0, x, height());
        }
        qint64 peak = 1;
        for (int i = 0; i < 64; ++i)
            peak = std::max({peak, m_r[i], m_g[i], m_b[i]});
        p.setCompositionMode(QPainter::CompositionMode_Screen);
        const std::array<std::pair<const std::array<qint64, 64>*, QColor>, 3> chans{{
            {&m_r, QColor(255, 80, 80, 115)},
            {&m_g, QColor(60, 200, 110, 128)},
            {&m_b, QColor(70, 120, 255, 115)},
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

QString humanSize(qint64 bytes) {
    const double mb = double(bytes) / (1024.0 * 1024.0);
    if (mb >= 100.0) return QString::number(qRound(mb)) + QStringLiteral(" MB");
    if (mb >= 0.1)   return QString::number(mb, 'f', 1) + QStringLiteral(" MB");
    return QString::number(double(bytes) / 1024.0, 'f', 0) + QStringLiteral(" KB");
}

QString signedValue(int v) {
    return v > 0 ? QStringLiteral("+%1").arg(v) : v < 0 ? QStringLiteral("−%1").arg(-v) : QStringLiteral("0");
}

QFont monoFont(const QFont& base, int px) {
    QFont f = base;
    f.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"),
                   QStringLiteral("Consolas"), QStringLiteral("Microsoft YaHei UI")});
    f.setPixelSize(px);
    return f;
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
    setWindowTitle(qtTrId("格式转换 / RAW 冲洗"));
    janus::ui::fitDialogToScreen(this, QSize(1280, 820), QSize(1000, 640));
    for (const QString& path : m_folderEntries)
        if (convert_engine::isRawFile(path)) ++m_rawCount;

    // 16f(设计 D4):预览基图显式降 8——防抖预览不进 16-bit 冲洗分支;
    // 「转换」仍以全尺寸高位深原帧冲洗,精度不受预览影响。
    m_previewBase = (m_source.width() > 720 || m_source.height() > 540)
        ? m_source.scaled(720, 540, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        : m_source;
    if (janus::core::isDeepColor(m_previewBase))
        m_previewBase = m_previewBase.convertToFormat(QImage::Format_ARGB32);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    body->addWidget(buildPreviewPane(), /*stretch=*/1);
    body->addWidget(buildParamsPane());
    root->addLayout(body, /*stretch=*/1);
    root->addWidget(buildFooter());
    buildBatchCard();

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
    auto* stage = new QFrame(this);
    stage->setObjectName(QStringLiteral("editStage"));
    auto* lay = new QVBoxLayout(stage);
    lay->setContentsMargins(24, 56, 24, 24);

    m_preview = new QLabel(stage);
    m_preview->setObjectName(QStringLiteral("convertPreview"));
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setMinimumSize(320, 240);
    m_preview->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    lay->addWidget(m_preview, /*stretch=*/1);

    // 三态对比胶囊：RAW（非 RAW 源写「原图」）/ 对比 / 冲洗后。
    const bool raw = convert_engine::isRawFile(m_sourcePath);
    m_views = new janus::ui::CompareSegment({QStringLiteral("convertViewBefore"),
                                             QStringLiteral("convertViewCompare"),
                                             QStringLiteral("convertViewAfter")}, stage);
    m_views->setLabels({raw ? QStringLiteral("RAW") : qtTrId("原图"), qtTrId("对比"), qtTrId("冲洗后")});
    m_views->setCurrent(m_viewMode);
    connect(m_views, &janus::ui::CompareSegment::currentChanged, this, [this](int i) {
        m_viewMode = i;
        updatePreview();
    });
    return stage;
}

ConvertDialog::SliderRow ConvertDialog::addSliderRow(
    janus::ui::EditSection* section, const QString& label,
    const QString& objectName, int min, int max, int def) {
    SliderRow r;
    auto* lay = new QHBoxLayout;
    lay->setContentsMargins(0, 0, 0, 0);
    auto* slider = new janus::ui::JanusSlider(Qt::Horizontal, section);
    slider->setBipolar(min < 0);
    r.slider = slider;
    r.slider->setObjectName(objectName);
    r.slider->setRange(min, max);
    r.slider->setValue(def);
    r.value = new QLabel(min < 0 ? signedValue(def) : QString::number(def), section);
    r.value->setFont(monoFont(font(), 12));
    r.value->setMinimumWidth(58);
    r.value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    const bool bip = min < 0;
    connect(r.slider, &QSlider::valueChanged, r.value,
            [lbl = r.value, bip](int v) { lbl->setText(bip ? signedValue(v) : QString::number(v)); });
    lay->addWidget(r.slider, 1);
    lay->addWidget(r.value);
    section->addRow(label, lay, 60);
    return r;
}

QWidget* ConvertDialog::buildParamsPane() {
    auto* panel = new janus::ui::EditPanel(this);
    panel->setFixedWidth(380);

    // ---- 直方图 · RGB + 溢出灯 + 铭牌 ----
    auto* histoSec = new janus::ui::EditSection(qtTrId("直方图"), panel);
    auto* histo = new ConvertHistogram(histoSec);
    histo->setObjectName(QStringLiteral("convertHistogram"));
    m_histogram = histo;
    histoSec->addWidget(m_histogram);
    auto* clipRow = new QHBoxLayout;
    clipRow->setContentsMargins(0, 0, 0, 0);
    clipRow->setSpacing(8);
    auto makeClip = [histoSec](const QString& name, const QString& text) {
        auto* l = new QLabel(text, histoSec);
        l->setObjectName(name);
        l->setProperty("clipOn", false);
        l->setToolTip(name.contains(QStringLiteral("Shadow"))
                          ? qtTrId("暗部溢出") : qtTrId("高光溢出"));
        return l;
    };
    m_clipShadow    = makeClip(QStringLiteral("convertClipShadow"), qtTrId("暗部"));
    m_clipHighlight = makeClip(QStringLiteral("convertClipHighlight"), qtTrId("高光"));
    auto* plate = new QLabel(histoSec);
    plate->setObjectName(QStringLiteral("convertNameplate"));
    plate->setFont(monoFont(font(), 11));
    plate->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    {
        const QFileInfo fi(m_sourcePath);
        const auto meta = janus::core::readImageMetadata(m_sourcePath);
        QStringList parts;
        parts << fi.suffix().toUpper();
        if (!meta.cameraModel.isEmpty()) parts << meta.cameraModel;
        if (!meta.isoSpeed.isEmpty())    parts << QStringLiteral("ISO ") + meta.isoSpeed;
        if (!meta.exposureTime.isEmpty()) parts << meta.exposureTime;
        if (!meta.fNumber.isEmpty())     parts << meta.fNumber;
        parts << QStringLiteral("%1 × %2").arg(m_source.width()).arg(m_source.height());
        if (fi.exists()) parts << humanSize(fi.size());
        plate->setText(parts.join(QStringLiteral(" · ")));
        plate->setToolTip(meta.lens.isEmpty() ? plate->text() : plate->text() + QLatin1Char('\n') + meta.lens);
    }
    clipRow->addWidget(plate, 1);
    clipRow->addWidget(m_clipShadow);
    clipRow->addWidget(m_clipHighlight);
    histoSec->addRow(QString(), clipRow);
    panel->addSection(histoSec);

    // ---- 相机与白平衡 ----
    auto* wbSec = new janus::ui::EditSection(qtTrId("相机与白平衡"), panel);
    m_profile = new QComboBox(wbSec);
    m_profile->setObjectName(QStringLiteral("convertProfile"));
    m_profile->addItems({qtTrId("Adobe 标准"), qtTrId("相机风景"),
                         qtTrId("相机人像"), qtTrId("相机中性"),
                         qtTrId("相机鲜艳"), qtTrId("单色")});
    wbSec->addRow(qtTrId("相机配置"), m_profile, 60);
    m_wbPreset = new QComboBox(wbSec);
    m_wbPreset->setObjectName(QStringLiteral("convertWbPreset"));
    m_wbPreset->addItems({qtTrId("拍摄设置"), qtTrId("自动"),
                          qtTrId("日光"), qtTrId("阴天"),
                          qtTrId("阴影"), qtTrId("钨丝灯"),
                          qtTrId("荧光灯"), qtTrId("自定义")});
    wbSec->addRow(qtTrId("白平衡"), m_wbPreset, 60);
    m_temp = addSliderRow(wbSec, qtTrId("色温"), QStringLiteral("convertTemp"), 2000, 12000, 5200);
    m_temp.slider->setSingleStep(50);
    m_temp.value->setText(QStringLiteral("5200 K"));
    connect(m_temp.slider, &QSlider::valueChanged, m_temp.value,
            [lbl = m_temp.value](int v) { lbl->setText(QStringLiteral("%1 K").arg(v)); });
    m_tint = addSliderRow(wbSec, qtTrId("色调"), QStringLiteral("convertTint"), -100, 100, 0);
    wbSec->setNote(qtTrId("色温 2000–12000 K"));
    panel->addSection(wbSec);

    // ---- 影调还原 ----
    auto* toneSec = new janus::ui::EditSection(qtTrId("影调还原"), panel);
    m_exposure   = addSliderRow(toneSec, qtTrId("曝光"), QStringLiteral("convertExposure"), -100, 100, 0);
    m_contrast   = addSliderRow(toneSec, qtTrId("对比度"), QStringLiteral("convertContrast"), -100, 100, 0);
    m_highlights = addSliderRow(toneSec, qtTrId("高光"), QStringLiteral("convertHighlights"), -100, 100, 0);
    m_shadows    = addSliderRow(toneSec, qtTrId("阴影"), QStringLiteral("convertShadows"), -100, 100, 0);
    m_whites     = addSliderRow(toneSec, qtTrId("白色"), QStringLiteral("convertWhites"), -100, 100, 0);
    m_blacks     = addSliderRow(toneSec, qtTrId("黑色"), QStringLiteral("convertBlacks"), -100, 100, 0);
    panel->addSection(toneSec);

    // ---- 偏好 ----
    auto* lookSec = new janus::ui::EditSection(qtTrId("偏好"), panel);
    m_texture    = addSliderRow(lookSec, qtTrId("纹理"), QStringLiteral("convertTexture"), -100, 100, 0);
    m_clarity    = addSliderRow(lookSec, qtTrId("清晰度"), QStringLiteral("convertClarity"), -100, 100, 0);
    m_dehaze     = addSliderRow(lookSec, qtTrId("去雾"), QStringLiteral("convertDehaze"), -100, 100, 0);
    m_vibrance   = addSliderRow(lookSec, qtTrId("鲜艳度"), QStringLiteral("convertVibrance"), -100, 100, 0);
    m_saturation = addSliderRow(lookSec, qtTrId("饱和度"), QStringLiteral("convertSaturation"), -100, 100, 0);
    lookSec->setCollapsible(true);
    panel->addSection(lookSec);

    // ---- 细节 ----
    auto* detailSec = new janus::ui::EditSection(qtTrId("细节"), panel);
    m_sharpen  = addSliderRow(detailSec, qtTrId("锐化"), QStringLiteral("convertSharpen"), 0, 100, 0);
    m_lumaNR   = addSliderRow(detailSec, qtTrId("降噪"), QStringLiteral("convertLumaNR"), 0, 100, 0);
    m_chromaNR = addSliderRow(detailSec, qtTrId("彩色降噪"), QStringLiteral("convertChromaNR"), 0, 100, 0);
    detailSec->setCollapsible(true);
    panel->addSection(detailSec);

    // ---- 输出 ----
    auto* outSec = new janus::ui::EditSection(qtTrId("输出"), panel);
    auto* fmtGrid = new QHBoxLayout;
    fmtGrid->setContentsMargins(0, 0, 0, 0);
    fmtGrid->setSpacing(6);
    const struct { const char* id; QString title; QString sub; } kFmts[] = {
        {"jpg",  QStringLiteral("JPG"),  qtTrId("通用分享")},
        {"heic", QStringLiteral("HEIC"), qtTrId("更小")},
        {"tiff", QStringLiteral("TIFF"), qtTrId("无损印刷")},
        {"dng",  QStringLiteral("DNG"),  qtTrId("无编码器")},
    };
    for (const auto& f : kFmts) {
        auto* card = new janus::ui::EditCard(f.title, outSec);
        const QString id = QString::fromLatin1(f.id);
        card->setObjectName(QStringLiteral("convertFmt") + f.title);
        card->setCheckable(true);
        card->setAutoDefault(false);
        const bool writable = convert_engine::formatWritable(id);
        card->setSubtitle(writable ? f.sub : (id == QLatin1String("dng") ? qtTrId("无编码器")
                                                                         : qtTrId("本机不支持")),
                          !writable);
        card->setEnabled(writable);
        if (!writable)
            card->setToolTip(id == QLatin1String("dng")
                ? qtTrId("暂无 DNG 编码器")
                : qtTrId("本机 Qt 无 %1 编码插件").arg(f.title));
        connect(card, &QPushButton::clicked, this,
                [this, id]() { applyFormat(id); });
        m_fmtCards.push_back(card);
        fmtGrid->addWidget(card, 1);
    }
    m_fmtCards[0]->setChecked(true);
    outSec->addRow(QString(), fmtGrid);

    m_colorSpaces = convert_engine::colorSpaceNames();
    QStringList csNames;
    for (int i = 0; i < m_colorSpaces.size(); ++i) csNames << QStringLiteral("convertCs%1").arg(i);
    QStringList csLabels = m_colorSpaces;
    for (QString& l : csLabels) l.replace(QStringLiteral("ProPhoto RGB"), QStringLiteral("ProPhoto"));
    m_colorSpaceSeg = new janus::ui::EditSegment(csLabels, csNames, outSec);
    m_colorSpaceSeg->setObjectName(QStringLiteral("convertColorSpace"));
    outSec->addRow(qtTrId("色彩空间"), m_colorSpaceSeg, 60);

    m_bitSeg = new janus::ui::EditSegment({QStringLiteral("8-bit"), QStringLiteral("16-bit")},
                                          {QStringLiteral("convertBit8"), QStringLiteral("convertBit16")},
                                          outSec);
    m_bitSeg->setObjectName(QStringLiteral("convertBitDepth"));
    m_bit8 = m_bitSeg->button(0);
    m_bit16 = m_bitSeg->button(1);
    outSec->addRow(qtTrId("位深"), m_bitSeg, 60);
    connect(m_bitSeg, &janus::ui::EditSegment::currentChanged, this, [this](int index) {
        const int want = index == 1 ? 16 : 8;
        if (!convert_engine::allowedBitDepths(m_fmt).contains(want)) {   // 停用态下的兜底
            syncBitDepthButtons();
            return;
        }
        m_bit = want;
        syncBitDepthButtons();
        updateOutputInfo();
    });

    m_qualityRow = new QWidget(outSec);
    {
        auto* qLay = new QHBoxLayout(m_qualityRow);
        qLay->setContentsMargins(0, 0, 0, 0);
        auto* qLabel = new QLabel(qtTrId("质量"), m_qualityRow);
        qLabel->setObjectName(QStringLiteral("editRowLabel"));
        qLabel->setProperty("janusRole", QStringLiteral("editRowLabel"));
        qLabel->setFixedWidth(60);
        auto* slider = new janus::ui::JanusSlider(Qt::Horizontal, m_qualityRow);
        slider->setObjectName(QStringLiteral("convertQuality"));
        slider->setRange(10, 100);
        slider->setValue(88);
        auto* value = new QLabel(QStringLiteral("88"), m_qualityRow);
        value->setFont(monoFont(font(), 12));
        value->setMinimumWidth(58);
        value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(slider, &QSlider::valueChanged, value, [value](int v) { value->setText(QString::number(v)); });
        qLay->addWidget(qLabel);
        qLay->addWidget(slider, 1);
        qLay->addWidget(value);
        m_quality = {slider, value};
    }
    outSec->addWidget(m_qualityRow);

    m_outSize = new QLabel(outSec);
    m_outSize->setObjectName(QStringLiteral("convertOutSize"));
    m_outSize->setFont(monoFont(font(), 12));
    outSec->addRow(qtTrId("预计"), m_outSize, 60);
    m_outDesc = new QLabel(outSec);
    m_outDesc->setObjectName(QStringLiteral("convertOutDesc"));
    m_outDesc->setWordWrap(true);
    m_outDesc->setProperty("janusRole", QStringLiteral("editSectionNote"));
    outSec->addWidget(m_outDesc);
    panel->addSection(outSec);

    // ---- 冲洗预设 ----
    auto* presetSec = new janus::ui::EditSection(qtTrId("冲洗预设"), panel);
    auto* chipsHost = new QWidget(presetSec);
    auto* flow = new janus::ui::EditFlowLayout(chipsHost);
    const auto presets = convert_engine::builtinPresets();
    for (int i = 0; i < presets.size(); ++i) {
        QPushButton* chip = janus::ui::makeEditChip(presets[i].name, chipsHost);
        chip->setCheckable(false);
        chip->setObjectName(QStringLiteral("convertPresetChip%1").arg(i));
        connect(chip, &QPushButton::clicked, this,
                [this, i]() { applyPresetByIndex(i); });
        flow->addWidget(chip);
    }
    presetSec->addRow(QString(), chipsHost);
    panel->addSection(presetSec);

    syncBitDepthButtons();
    return panel;
}

QWidget* ConvertDialog::buildFooter() {
    m_footer = new janus::ui::EditFooter(this);
    m_footer->undoButton()->setObjectName(QStringLiteral("convertUndo"));
    m_footer->redoButton()->setObjectName(QStringLiteral("convertRedo"));
    m_footer->resetButton()->setObjectName(QStringLiteral("convertResetAll"));
    m_footer->resetButton()->setText(qtTrId("重置全部"));
    m_footer->cancelButton()->setObjectName(QStringLiteral("convertCancel"));
    connect(m_footer->undoButton(), &QPushButton::clicked, this, [this]() { undo(); });
    connect(m_footer->redoButton(), &QPushButton::clicked, this, [this]() { redo(); });
    connect(m_footer->resetButton(), &QPushButton::clicked, this, [this]() { resetAll(); });
    connect(m_footer->cancelButton(), &QPushButton::clicked, this, &QDialog::reject);

    QLabel* hint = m_footer->statusLabel();
    hint->setObjectName(QStringLiteral("convertHint"));
    hint->setTextFormat(Qt::RichText);
    m_footer->setStatus(QStringLiteral("<b>%1</b> · %2")
                            .arg(qtTrId("非破坏冲洗").toHtmlEscaped(),
                                 qtTrId("原文件不动，冲洗参数存为附带配方").toHtmlEscaped()));

    m_exportBtn = m_footer->applyButton();   // H5b:批量运行期禁用
    m_exportBtn->setObjectName(QStringLiteral("convertExport"));
    m_exportBtn->setText(qtTrId("冲洗导出"));
    connect(m_exportBtn, &QPushButton::clicked, this, [this]() { onExportClicked(); });

    m_batchBtn = m_footer->applySaveAsButton();   // H5b:运行期变「取消批量」
    m_batchBtn->setObjectName(QStringLiteral("convertBatch"));
    m_batchBtn->setText(qtTrId("批量冲洗整个文件夹…"));
    if (m_rawCount == 0) {
        m_batchBtn->setEnabled(false);
        m_batchBtn->setToolTip(qtTrId("这个文件夹里没有 RAW 文件"));
    } else {
        m_batchBtn->setToolTip(qtTrId("用当前参数冲洗文件夹里的 %1 个 RAW").arg(m_rawCount));
    }
    connect(m_batchBtn, &QPushButton::clicked, this, [this]() { onBatchClicked(); });
    return m_footer;
}

void ConvertDialog::buildBatchCard() {
    m_batchScrim = new QWidget(this);
    m_batchScrim->setObjectName(QStringLiteral("convertBatchScrim"));
    m_batchScrim->setAttribute(Qt::WA_StyledBackground);
    m_batchScrim->setStyleSheet(QStringLiteral("#convertBatchScrim{background:rgba(0,0,0,102);}"));
    auto* center = new QVBoxLayout(m_batchScrim);
    center->setAlignment(Qt::AlignCenter);
    auto* card = new QFrame(m_batchScrim);
    card->setObjectName(QStringLiteral("convertBatchCard"));
    card->setProperty("janusModelCard", true);   // 借模型卡的面板外观(表面底 · 发丝边 · 10 圆角)
    card->setFixedWidth(600);
    center->addWidget(card);
    auto* col = new QVBoxLayout(card);
    col->setContentsMargins(20, 18, 20, 18);
    col->setSpacing(12);
    m_batchLead = new QLabel(card);
    QFont lead = font();
    lead.setPixelSize(15);
    lead.setWeight(QFont::DemiBold);
    m_batchLead->setFont(lead);
    m_batchInfo = new QLabel(card);
    m_batchInfo->setTextFormat(Qt::RichText);
    auto* bar = new QProgressBar(card);
    bar->setObjectName(QStringLiteral("convertBatchProgress"));
    bar->setTextVisible(false);
    bar->setFixedHeight(6);
    m_batchBar = bar;
    auto* row = new QHBoxLayout;
    m_batchLeft = new QLabel(card);
    m_batchRight = new QLabel(card);
    for (QLabel* l : {m_batchLeft, m_batchRight}) l->setFont(monoFont(font(), 12));
    row->addWidget(m_batchLeft, 1);
    row->addWidget(m_batchRight);
    m_batchFailures = new QLabel(card);
    m_batchFailures->setObjectName(QStringLiteral("convertBatchFailures"));
    m_batchFailures->setWordWrap(true);
    m_batchFailures->setTextFormat(Qt::RichText);
    m_batchNote = new QLabel(card);
    m_batchNote->setWordWrap(true);
    m_batchNote->setProperty("janusRole", QStringLiteral("editSectionNote"));
    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    m_batchClose = new QPushButton(qtTrId("关闭"), card);
    m_batchClose->setObjectName(QStringLiteral("convertBatchClose"));
    m_batchSecondary = new QPushButton(card);
    m_batchSecondary->setObjectName(QStringLiteral("convertBatchSecondary"));
    m_batchPrimary = new QPushButton(card);
    m_batchPrimary->setObjectName(QStringLiteral("convertBatchPrimary"));
    m_batchPrimary->setProperty("janusPrimary", true);
    for (QPushButton* b : {m_batchClose, m_batchSecondary, m_batchPrimary}) b->setAutoDefault(false);
    buttons->addStretch(1);
    buttons->addWidget(m_batchClose);
    buttons->addWidget(m_batchSecondary);
    buttons->addWidget(m_batchPrimary);
    col->addWidget(m_batchLead);
    col->addWidget(m_batchInfo);
    col->addWidget(m_batchBar);
    col->addLayout(row);
    col->addWidget(m_batchFailures);
    col->addWidget(m_batchNote);
    col->addLayout(buttons);
    connect(m_batchClose, &QPushButton::clicked, m_batchScrim, &QWidget::hide);
    m_batchScrim->hide();
}

void ConvertDialog::resizeEvent(QResizeEvent* event) {
    QDialog::resizeEvent(event);
    if (m_batchScrim) m_batchScrim->setGeometry(rect());
    renderShown();
}

QString ConvertDialog::recipeSummary() const {
    QStringList parts{m_profile->currentText(), QStringLiteral("%1 K").arg(m_temp.slider->value())};
    const struct { const SliderRow* row; QString name; } kNotable[] = {
        {&m_exposure, qtTrId("曝光")},     {&m_contrast, qtTrId("对比度")},
        {&m_highlights, qtTrId("高光")},   {&m_shadows, qtTrId("阴影")},
        {&m_vibrance, qtTrId("鲜艳度")},   {&m_saturation, qtTrId("饱和度")},
        {&m_sharpen, qtTrId("锐化")},      {&m_lumaNR, qtTrId("降噪")},
    };
    int shown = 0;
    for (const auto& n : kNotable) {
        const int v = n.row->slider->value();
        if (v == 0) continue;
        if (++shown > 3) { parts << QStringLiteral("…"); break; }
        parts << n.name + QLatin1Char(' ') + (n.row->slider->minimum() < 0 ? signedValue(v) : QString::number(v));
    }
    return parts.join(QStringLiteral(" · "));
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
        if (text == qtTrId("单色")) {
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
            {qtTrId("拍摄设置"), {5200, 6}},
            {qtTrId("自动"),     {5450, 2}},
            {qtTrId("日光"),     {5500, 8}},
            {qtTrId("阴天"),     {6500, 10}},
            {qtTrId("阴影"),     {7500, 12}},
            {qtTrId("钨丝灯"),   {2850, -2}},
            {qtTrId("荧光灯"),   {3800, 18}},
            {qtTrId("自定义"),   {5200, 6}},
        };
        const auto it = kWb.find(text);
        if (it != kWb.end()) {
            m_temp.slider->setValue(it->first);
            m_tint.slider->setValue(it->second);
        }
        schedulePreview();
    });
    connect(m_colorSpaceSeg, &janus::ui::EditSegment::currentChanged, this,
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
    p.monochrome  = m_profile->currentText() == qtTrId("单色");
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
        m_profile->setCurrentText(qtTrId("单色"));
    else if (m_profile->currentText() == qtTrId("单色"))
        m_profile->setCurrentIndex(0);   // Adobe 标准
    m_restoring = false;
    updatePreview();
    updateOutputInfo();
}

QString ConvertDialog::selectedFormat() const { return m_fmt; }
int     ConvertDialog::selectedBitDepth() const { return m_bit; }
QString ConvertDialog::selectedColorSpace() const {
    return m_colorSpaces.value(m_colorSpaceSeg ? m_colorSpaceSeg->current() : 0, QStringLiteral("sRGB"));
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
    if (!allowed.contains(m_bit)) m_bit = allowed.contains(8) ? 8 : allowed.last();
    syncBitDepthButtons();
    updateOutputInfo();
}

void ConvertDialog::syncBitDepthButtons() {
    // 当前格式不支持的位深直接停用(设计:16-bit 只在 TIFF 可用),不再点了再弹回。
    const auto allowed = convert_engine::allowedBitDepths(m_fmt);
    m_bit16->setEnabled(allowed.contains(16));
    m_bit16->setToolTip(allowed.contains(16) ? QString() : qtTrId("%1 不支持 16-bit").arg(m_fmt.toUpper()));
    m_bit8->setEnabled(allowed.contains(8));
    m_bitSeg->setCurrent(m_bit == 16 ? 1 : 0);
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
    if (m_viewMode == 0) {
        m_shown = m_previewBase;
    } else if (m_viewMode == 2) {
        m_shown = m_previewDeveloped;
    } else {
        // 对比：左半原图 / 右半冲洗后 + 中缝分割线。
        m_shown = m_previewBase.convertToFormat(QImage::Format_ARGB32);
        QPainter p(&m_shown);
        const int half = m_shown.width() / 2;
        p.drawImage(QRect(half, 0, m_shown.width() - half, m_shown.height()),
                    m_previewDeveloped,
                    QRect(half, 0, m_shown.width() - half, m_shown.height()));
        p.fillRect(half, 0, 2, m_shown.height(), QColor(255, 255, 255, 220));
    }
    renderShown();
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

void ConvertDialog::renderShown() {
    if (!m_preview || m_shown.isNull()) return;
    const qreal dpr = m_preview->devicePixelRatioF();
    const QSize target = (QSizeF(m_preview->size()) * dpr).toSize();
    if (target.isEmpty()) return;
    if (m_shownKey == m_shown.cacheKey() && m_shownFor == target) return;   // 尺寸与内容都没变
    m_shownKey = m_shown.cacheKey();
    m_shownFor = target;
    QPixmap pm = QPixmap::fromImage(m_shown.scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    pm.setDevicePixelRatio(dpr);
    m_preview->setPixmap(pm);
}

void ConvertDialog::updateOutputInfo() {
    const qint64 fullPixels = qint64(m_source.width()) * qint64(m_source.height());
    const QImage basis = m_previewDeveloped.isNull()
        ? m_previewBase : m_previewDeveloped;
    const qint64 bytes = convert_engine::estimateBytes(
        basis, fullPixels, m_fmt, m_bit, quality());
    m_outSize->setText(bytes > 0 ? QStringLiteral("~") + humanSize(bytes)
                                 : QStringLiteral("—"));
    // 摘要行："CR3 · 24.1 MB → JPG · sRGB · 8-bit"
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
        const QString name = QFileInfo(path).fileName();
        if (progress) progress(done, total, name);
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
        if (src.isNull()) {
            ++out.fail;
            out.processed << path;
            out.failures << qtTrId("%1 · 无法解码 RAW，原文件没有被改动").arg(name);
            continue;
        }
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
            out.failures << qtTrId("%1 · 写入失败").arg(name);
        }
        out.processed << path;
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
    m_batchProcessed.clear();
    startBatchOn(m_folderEntries, outDir);
}

void ConvertDialog::showBatchCard(const QString& outDir, int total) {
    m_batchOutDir = outDir;
    m_batchLead->setText(qtTrId("批量冲洗 %1 / %2").arg(0).arg(total));
    const QString dirName = QDir::toNativeSeparators(QFileInfo(m_sourcePath).absolutePath());
    m_batchInfo->setText(QStringLiteral(
        "<table cellspacing='0' cellpadding='2'>"
        "<tr><td style='padding-right:12px'>%1</td><td>%2</td></tr>"
        "<tr><td style='padding-right:12px'>%3</td><td>%4</td></tr>"
        "<tr><td style='padding-right:12px'>%5</td><td>%6</td></tr></table>")
        .arg(qtTrId("输入").toHtmlEscaped(),
             qtTrId("%1 · %2 个 RAW").arg(dirName).arg(total).toHtmlEscaped(),
             qtTrId("配方").toHtmlEscaped(), recipeSummary().toHtmlEscaped(),
             qtTrId("输出").toHtmlEscaped(),
             QStringLiteral("%1 · %2 · %3-bit → %4")
                 .arg(m_fmt.toUpper(), selectedColorSpace()).arg(m_bit)
                 .arg(QDir::toNativeSeparators(outDir)).toHtmlEscaped()));
    auto* bar = static_cast<QProgressBar*>(m_batchBar);
    bar->setRange(0, std::max(1, total));
    bar->setValue(0);
    m_batchLeft->setText(qtTrId("准备中…"));
    m_batchRight->setText(QStringLiteral("0%"));
    m_batchFailures->hide();
    m_batchNote->hide();
    m_batchClose->hide();
    m_batchSecondary->hide();
    m_batchPrimary->setText(qtTrId("取消"));
    m_batchPrimary->setProperty("janusPrimary", false);
    m_batchPrimary->style()->unpolish(m_batchPrimary);
    m_batchPrimary->style()->polish(m_batchPrimary);
    m_batchPrimary->setEnabled(true);
    disconnect(m_batchPrimary, nullptr, this, nullptr);
    disconnect(m_batchSecondary, nullptr, this, nullptr);
    connect(m_batchPrimary, &QPushButton::clicked, this, [this] { onBatchClicked(); });
    m_batchScrim->setGeometry(rect());
    m_batchScrim->show();
    m_batchScrim->raise();
}

void ConvertDialog::finishBatchCard(int ok, int fail, bool cancelled, const QStringList& failures) {
    const int total = static_cast<QProgressBar*>(m_batchBar)->maximum();
    const int done = ok + fail;
    const qint64 secs = (QDateTime::currentMSecsSinceEpoch() - m_batchStartedMs + 999) / 1000;
    const QString took = secs >= 60 ? qtTrId("%1 分 %2 秒").arg(secs / 60).arg(secs % 60)
                                    : qtTrId("%1 秒").arg(secs);
    disconnect(m_batchPrimary, nullptr, this, nullptr);
    disconnect(m_batchSecondary, nullptr, this, nullptr);
    m_batchPrimary->setProperty("janusPrimary", true);
    m_batchPrimary->style()->unpolish(m_batchPrimary);
    m_batchPrimary->style()->polish(m_batchPrimary);
    m_batchPrimary->setEnabled(true);
    m_batchClose->show();
    if (!failures.isEmpty()) {
        QStringList rows;
        for (const QString& f : failures.mid(0, 4)) rows << f.toHtmlEscaped();
        if (failures.size() > 4) rows << qtTrId("另有 %1 张失败").arg(failures.size() - 4).toHtmlEscaped();
        m_batchFailures->setText(QStringLiteral("<span style='color:#C0391B'>●</span> ")
                                 + rows.join(QStringLiteral("<br><span style='color:#C0391B'>●</span> ")));
        m_batchFailures->show();
    }
    m_batchReport = QStringLiteral("%1\n%2\n%3")
        .arg(cancelled ? qtTrId("批量冲洗已取消 · %1 成功 · %2 失败").arg(ok).arg(fail)
                       : qtTrId("批量冲洗完成 · %1 成功 · %2 失败").arg(ok).arg(fail),
             qtTrId("输出：%1").arg(QDir::toNativeSeparators(m_batchOutDir)), failures.join(QLatin1Char('\n')));
    if (cancelled) {
        const int left = std::max(0, total - done);
        m_batchLead->setText(qtTrId("已取消 · %1 张已冲洗").arg(ok));
        m_batchLeft->setText(qtTrId("已完成的 %1 张保留在输出文件夹").arg(ok));
        m_batchRight->setText(QStringLiteral("%1 / %2").arg(done).arg(total));
        m_batchNote->setText(qtTrId("剩下的 %1 张没有处理。").arg(left));
        m_batchNote->show();
        m_batchSecondary->hide();
        m_batchPrimary->setText(qtTrId("继续剩下的 %1 张").arg(left));
        m_batchPrimary->setVisible(left > 0);
        connect(m_batchPrimary, &QPushButton::clicked, this, [this] {
            QStringList remaining;
            for (const QString& path : std::as_const(m_folderEntries))
                if (convert_engine::isRawFile(path) && !m_batchProcessed.contains(path)) remaining << path;
            startBatchOn(remaining, m_batchOutDir);
        });
    } else {
        m_batchLead->setText(qtTrId("完成 · %1 成功 · %2 失败").arg(ok).arg(fail));
        m_batchLeft->setText(qtTrId("用时 %1").arg(took));
        m_batchRight->setText(QStringLiteral("%1 / %2").arg(done).arg(total));
        m_batchNote->setText(qtTrId("成功的 %1 张已写入 %2；原 RAW 都没有改动。")
                                 .arg(ok).arg(QDir::toNativeSeparators(m_batchOutDir)));
        m_batchNote->show();
        m_batchSecondary->setText(qtTrId("复制报告"));
        m_batchSecondary->show();
        connect(m_batchSecondary, &QPushButton::clicked, this, [this] {
            QGuiApplication::clipboard()->setText(m_batchReport);
        });
        m_batchPrimary->setText(qtTrId("打开输出文件夹"));
        m_batchPrimary->show();
        connect(m_batchPrimary, &QPushButton::clicked, this, [this] {
            QDesktopServices::openUrl(QUrl::fromLocalFile(m_batchOutDir));
        });
    }
}

void ConvertDialog::startBatchOn(const QStringList& entries, const QString& outDir) {
    if (m_batchRunning) return;   // 单飞
    m_batchRunning = true;
    m_batchCancel = std::make_shared<std::atomic<bool>>(false);
    if (m_exportBtn) m_exportBtn->setEnabled(false);
    if (m_batchBtn) m_batchBtn->setText(qtTrId("取消批量"));
    m_outDesc->setText(qtTrId("批量冲洗准备中…"));
    int total = 0;
    for (const QString& path : entries)
        if (convert_engine::isRawFile(path)) ++total;
    showBatchCard(outDir, total);
    m_batchStartedMs = QDateTime::currentMSecsSinceEpoch();
    // 参数读控件,只能在 GUI 线程取:快照后按值下发(DevelopParams 纯数据,
    // QImage 隐式共享按值捕获安全)。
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
                    qtTrId("批量冲洗 %1 / %2 · %3")
                        .arg(done).arg(total).arg(name));
                ctxObj->m_batchLead->setText(qtTrId("批量冲洗 %1 / %2").arg(done).arg(total));
                ctxObj->m_batchLeft->setText(qtTrId("正在冲洗 %1").arg(name));
                ctxObj->m_batchRight->setText(QStringLiteral("%1%").arg(total > 0 ? (done - 1) * 100 / total : 0));
                static_cast<QProgressBar*>(ctxObj->m_batchBar)->setValue(done - 1);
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
        m_batchProcessed += r.processed;
        if (m_exportBtn) m_exportBtn->setEnabled(true);
        if (m_batchBtn) {
            m_batchBtn->setText(qtTrId("批量冲洗整个文件夹…"));
            m_batchBtn->setEnabled(true);
        }
        m_outDesc->setText(
            r.cancelled
                ? qtTrId("批量冲洗已取消 · 已完成 %1 · 失败 %2")
                      .arg(r.ok).arg(r.fail)
                : qtTrId("批量冲洗完成 · %1 成功 · %2 失败")
                      .arg(r.ok).arg(r.fail));
        auto* bar = static_cast<QProgressBar*>(m_batchBar);
        bar->setValue(r.cancelled ? bar->value() : bar->maximum());
        finishBatchCard(r.ok, r.fail, r.cancelled, r.failures);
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
        this, qtTrId("冲洗导出"), suggested, filter);
    if (target.isEmpty()) return;
    if (exportTo(target)) accept();
}

void ConvertDialog::onBatchClicked() {
    // H5b:运行期按钮语义=取消(worker 在阶段边界收敛,钮先禁防重复点)。
    if (m_batchRunning) {
        if (m_batchCancel) m_batchCancel->store(true);
        if (m_batchBtn) {
            m_batchBtn->setText(qtTrId("正在取消…"));
            m_batchBtn->setEnabled(false);
        }
        if (m_batchPrimary) {
            m_batchPrimary->setText(qtTrId("正在取消…"));
            m_batchPrimary->setEnabled(false);
        }
        return;
    }
    const QString dir = QFileDialog::getExistingDirectory(
        this, qtTrId("批量冲洗整个文件夹 · 选择输出目录"),
        QFileInfo(m_sourcePath).absolutePath());
    if (dir.isEmpty()) return;
    startBatchExport(dir);
}
