#include <QCoreApplication>
#include "ResizeDialog.h"

#include "janus/ui/EditToolKit.h"
#include "janus/ui/IconRepository.h"
#include "janus/ui/JanusSlider.h"
#include <QBuffer>
#include <QCheckBox>
#include <QColorSpace>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QImageWriter>
#include <QLabel>
#include <QLocale>
#include <QGuiApplication>
#include <QMessageBox>
#include <QPainter>
#include <QStyle>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QPixmap>
#include <QPushButton>
#include <QHBoxLayout>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <cmath>

namespace {
// B6-02 宽高锁:30px 图标钮,勾选 = 锁定纵横比。仍是 QCheckBox(isChecked / toggled 照旧)。
class AspectLock final : public QCheckBox {
public:
    explicit AspectLock(QWidget* parent) : QCheckBox(parent) {
        setFixedSize(30, 30);
        setCursor(Qt::PointingHandCursor);
        setToolTip(qtTrId("锁定宽高比"));
        setAccessibleName(qtTrId("锁定宽高比"));
    }

protected:
    bool hitButton(const QPoint& pos) const override { return rect().contains(pos); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QPalette pal = palette();
        const QColor ring = pal.color(QPalette::Accent);
        const QRectF box = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        if (isChecked()) {
            QColor soft = ring;
            soft.setAlpha(36);
            p.setBrush(soft);
            p.setPen(QPen(ring, 1.0));
        } else {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(pal.color(QPalette::Mid), 1.0));
        }
        p.drawRoundedRect(box, 6, 6);
        const QColor ink = isChecked() ? pal.color(QPalette::Link) : pal.color(QPalette::WindowText);
        p.drawPixmap(8, 8, janus::ui::IconRepository::pixmap(
            isChecked() ? QStringLiteral("lock") : QStringLiteral("unlock"), ink, 14));
        if (hasFocus()) {
            p.setPen(QPen(ring, 1.5));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(box.adjusted(1.5, 1.5, -1.5, -1.5), 5, 5);
        }
    }
};

QFont monoFont(const QWidget* w, int px) {
    QFont f = w->font();
    f.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"),
                   QStringLiteral("Consolas"), QStringLiteral("Microsoft YaHei UI")});
    f.setPixelSize(px);
    return f;
}

// 建议文件名平台安全化:替换 Windows 非法字符/控制符,裁尾空格与点,
// 规避保留设备名;空回退「导出」(Codex 片11b 低级项)。
QString sanitizeBaseName(QString base) {
    static const QRegularExpression kIllegal(
        QStringLiteral("[<>:\"/\\\\|?*\\x00-\\x1f]"));
    base.replace(kIllegal, QStringLiteral("_"));
    while (base.endsWith(QLatin1Char(' ')) || base.endsWith(QLatin1Char('.')))
        base.chop(1);
    static const QRegularExpression kReserved(
        QStringLiteral("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])$"),
        QRegularExpression::CaseInsensitiveOption);
    if (kReserved.match(base).hasMatch()) base.prepend(QLatin1Char('_'));
    return base.isEmpty() ? qtTrId("导出") : base;
}
}  // namespace

ResizeDialog::ResizeDialog(const QImage& source, const QString& sourcePath,
                           QWidget* parent, resize_export::Worker* worker)
    : QDialog(parent), m_source(source), m_sourcePath(sourcePath), m_exportWorker(worker) {
    setObjectName(QStringLiteral("resizeDialog"));
    setWindowTitle(qtTrId("调整尺寸"));
    m_sourceBytes = QFileInfo(sourcePath).size();
    // 片11a:估算编码源(≤256px 小图,每次估算毫秒级)。
    m_estimateBase = (source.width() > 256 || source.height() > 256)
        ? source.scaled(256, 256, Qt::KeepAspectRatio,
                        Qt::SmoothTransformation)
        : source;
    // 估算防抖:滑杆/尺寸联动高频变化合并,WebP/AVIF 编码不卡拖动。
    m_estimateTimer = new QTimer(this);
    m_estimateTimer->setSingleShot(true);
    m_estimateTimer->setInterval(200);
    connect(m_estimateTimer, &QTimer::timeout, this,
            [this]() { updateEstimateNow(); });
    m_exactTimer = new QTimer(this);
    m_exactTimer->setObjectName(QStringLiteral("resizeExactTimer"));
    m_exactTimer->setSingleShot(true);
    m_exactTimer->setInterval(450);
    connect(m_exactTimer, &QTimer::timeout, this, &ResizeDialog::prepareExactExport);

    const QSize srcSize = source.size();
    m_ratio = srcSize.height() > 0
        ? double(srcSize.width()) / double(srcSize.height()) : 1.0;

    // ── B6-02 · T1 工具对话框:左预览(对比胶囊 + 读数胶囊),右分节参数,统一底栏 ──
    janus::ui::fitDialogToScreen(this, QSize(1120, 720), QSize(900, 600));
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
    m_preview->setObjectName(QStringLiteral("resizePreview"));
    m_preview->setMinimumSize(220, 160);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    stageLay->addWidget(m_preview, 1);
    m_compare = new janus::ui::CompareSegment(
        {QStringLiteral("rsViewBefore"), QStringLiteral("rsViewCompare"),
         QStringLiteral("rsViewAfter")}, stage);
    connect(m_compare, &janus::ui::CompareSegment::currentChanged, this,
            [this](int) { renderPreview(); });
    m_tag = new janus::ui::StageTag(stage);
    body->addWidget(stage, 1);

    auto* panel = new janus::ui::EditPanel(this);
    panel->setFixedWidth(380);
    body->addWidget(panel);

    // ---- 预设 ----
    auto* presetSec = new janus::ui::EditSection(qtTrId("预设"), panel);
    auto* chipsHost = new QWidget(presetSec);
    auto* chipsFlow = new janus::ui::EditFlowLayout(chipsHost);
    struct Preset { QString text; int w; int h; };   // w<0=按比例
    const Preset kPresets[] = {
        // 设计 resize.js 逐字转录(1080p 为 1620×1080)。
        {qtTrId("原始"), -100, 0}, {QStringLiteral("50%"), -50, 0},
        {QStringLiteral("25%"), -25, 0}, {QStringLiteral("4K"), 3840, 2560},
        {QStringLiteral("1080p"), 1620, 1080},
        {qtTrId("微信"), 1280, 853}, {qtTrId("微博"), 2048, 1365},
        {qtTrId("头像"), 800, 800},
    };
    int pi = 0;
    for (const Preset& pr : kPresets) {
        QPushButton* chip = janus::ui::makeEditChip(pr.text, chipsHost);
        chip->setObjectName(QStringLiteral("resizePreset%1").arg(pi++));
        const int w = pr.w, h = pr.h;
        connect(chip, &QPushButton::clicked, this, [this, w, h, chip]() {
            applyPresetSize(w, h);
            for (QPushButton* c : m_presetChips) c->setChecked(c == chip);
        });
        chipsFlow->addWidget(chip);
        m_presetChips.push_back(chip);
    }
    m_presetChips.first()->setChecked(true);
    presetSec->addWidget(chipsHost);
    panel->addSection(presetSec);

    // ---- 尺寸(读数 = 原图尺寸;单位分段在像素两行与百分比一行之间切换) ----
    auto* sizeSec = new janus::ui::EditSection(qtTrId("尺寸"), panel);
    sizeSec->setNote(qtTrId("原图 %1 × %2").arg(srcSize.width()).arg(srcSize.height()));
    m_pxRows = new QWidget(sizeSec);
    auto* pxLay = new QVBoxLayout(m_pxRows);
    pxLay->setContentsMargins(0, 0, 0, 0);
    pxLay->setSpacing(8);
    const auto pxRow = [this](const QString& label, QWidget* field, QWidget* trailing) {
        auto* row = new QHBoxLayout;
        row->setSpacing(10);
        auto* l = new QLabel(label, m_pxRows);
        l->setProperty("janusRole", QStringLiteral("editRowLabel"));
        l->setFixedWidth(64);
        l->setBuddy(field);
        field->setAccessibleName(label);
        row->addWidget(l);
        row->addWidget(field, 1);
        if (trailing) row->addWidget(trailing);
        else row->addSpacing(30);
        return row;
    };
    m_width = new QSpinBox(m_pxRows);
    m_width->setObjectName(QStringLiteral("resizeWidth"));
    m_width->setRange(1, 65536);
    m_width->setValue(srcSize.width());
    m_width->setSuffix(QStringLiteral(" px"));
    m_lock = new AspectLock(m_pxRows);
    m_lock->setObjectName(QStringLiteral("resizeLockAspect"));
    m_lock->setChecked(true);
    pxLay->addLayout(pxRow(qtTrId("宽"), m_width, m_lock));
    m_height = new QSpinBox(m_pxRows);
    m_height->setObjectName(QStringLiteral("resizeHeight"));
    m_height->setRange(1, 65536);
    m_height->setValue(srcSize.height());
    m_height->setSuffix(QStringLiteral(" px"));
    pxLay->addLayout(pxRow(qtTrId("高"), m_height, nullptr));
    sizeSec->addWidget(m_pxRows);

    // ---- 缩放比例滑杆 5-200%(设计 P12;联动宽高,锁比语义) ----
    auto* scalePct = new janus::ui::JanusSlider(Qt::Horizontal, sizeSec);
    scalePct->setKnobStyle(janus::ui::JanusSlider::KnobStyle::Outline);
    m_scalePct = scalePct;
    m_scalePct->setObjectName(QStringLiteral("resizeScalePct"));
    m_scalePct->setRange(5, 200);
    m_scalePct->setValue(100);
    m_pctValue = new QLabel(QStringLiteral("100%"), sizeSec);
    m_pctValue->setFont(monoFont(this, 12));
    m_pctValue->setFixedWidth(46);
    m_pctValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    auto* pctLay = new QHBoxLayout;
    pctLay->addWidget(m_scalePct, 1);
    pctLay->addWidget(m_pctValue);
    m_pctRow = sizeSec->addRow(qtTrId("比例"), pctLay);
    m_scalePct->setAccessibleName(qtTrId("比例"));
    m_pctRow->hide();
    connect(m_scalePct, &QSlider::valueChanged, this, [this](int v) {
        m_pctValue->setText(QStringLiteral("%1%").arg(v));
        if (m_syncing) return;
        for (QPushButton* c : m_presetChips) c->setChecked(false);
        m_syncing = true;
        const QSize src = m_source.size();
        m_width->setValue(qMax(1, int(std::lround(src.width() * v / 100.0))));
        m_height->setValue(qMax(1, int(std::lround(src.height() * v / 100.0))));
        m_syncing = false;
        updatePreview();
    });

    m_unit = new janus::ui::EditSegment({qtTrId("像素"), qtTrId("百分比")},
                                        {QStringLiteral("rsUnitPx"), QStringLiteral("rsUnitPct")},
                                        sizeSec);
    m_unit->setAccessibleName(qtTrId("单位"));
    sizeSec->addRow(qtTrId("单位"), m_unit);
    connect(m_unit, &janus::ui::EditSegment::currentChanged, this, [this](int i) {
        m_pxRows->setVisible(i == 0);
        m_pctRow->setVisible(i == 1);
    });

    m_algo = new QComboBox(sizeSec);
    m_algo->setObjectName(QStringLiteral("resizeAlgorithm"));
    m_algo->addItem(qtTrId("最近邻"),
                    int(resize_engine::Algorithm::Nearest));
    m_algo->addItem(qtTrId("双线性"),
                    int(resize_engine::Algorithm::Bilinear));
    m_algo->addItem(qtTrId("双三次"),
                    int(resize_engine::Algorithm::Bicubic));
    m_algo->addItem(qtTrId("Lanczos（清晰，推荐）"),
                    int(resize_engine::Algorithm::Lanczos));
    m_algo->setCurrentIndex(3);   // 默认 Lanczos（质量优先）
    sizeSec->addRow(qtTrId("算法"), m_algo);

    m_dpi = new QSpinBox(sizeSec);
    m_dpi->setObjectName(QStringLiteral("resizeDpi"));
    m_dpi->setRange(0, 12000);
    m_dpi->setSpecialValueText(qtTrId("不修改"));
    m_dpi->setValue(0);
    sizeSec->addRow(QStringLiteral("DPI"), m_dpi);
    panel->addSection(sizeSec);

    // ── 片11a:输出格式(格式卡 + 质量 + 导出选项)──
    auto* fmtSec = new janus::ui::EditSection(qtTrId("输出格式"), panel);
    auto* fmtGrid = new QHBoxLayout;
    fmtGrid->setSpacing(6);
    const struct { const char* label; const char* fmt; const char* sub; } kFmts[] = {
        {"JPG", "jpg", QT_TRID_NOOP("体积小，无透明")},
        {"PNG", "png", QT_TRID_NOOP("无损，体积大")},
        {"WebP", "webp", QT_TRID_NOOP("兼顾体积与质量")},
        {"AVIF", "avif", QT_TRID_NOOP("体积最小")},
    };
    const auto writable = QImageWriter::supportedImageFormats();
    for (const auto& f : kFmts) {
        auto* card = new janus::ui::EditCard(QString::fromLatin1(f.label), fmtSec);
        card->setObjectName(QStringLiteral("rsFmt") + QString::fromLatin1(f.fmt));
        card->setMinimumCardHeight(52);
        const QString fmt = QString::fromLatin1(f.fmt);
        // Qt 编码器缺席(如无 AVIF 插件)禁用卡,诚实降级。
        const bool canWrite = writable.contains(fmt.toLatin1());
        card->setSubtitle(canWrite ? qtTrId(f.sub) : qtTrId("本构建不可导出"), !canWrite);
        if (!canWrite) card->setEnabled(false);
        card->setChecked(fmt == m_fmt);
        connect(card, &QPushButton::clicked, this, [this, fmt]() {
            m_fmt = fmt;
            for (QPushButton* c : m_fmtCards)
                c->setChecked(c->objectName()
                              == QStringLiteral("rsFmt") + fmt);
            if (m_quality)   // png 无损:质量滑杆禁用
                m_quality->setEnabled(fmt != QStringLiteral("png"));
            updateEstimate();
        });
        m_fmtCards.push_back(card);
        fmtGrid->addWidget(card, 1);
    }
    fmtSec->addRow(QString(), fmtGrid);

    auto* qLay = new QHBoxLayout;
    auto* quality = new janus::ui::JanusSlider(Qt::Horizontal, fmtSec);
    quality->setKnobStyle(janus::ui::JanusSlider::KnobStyle::Outline);
    m_quality = quality;
    m_quality->setObjectName(QStringLiteral("rsQuality"));
    m_quality->setRange(1, 100);
    m_quality->setValue(92);
    m_qualityValue = new QLabel(QStringLiteral("92"), fmtSec);
    m_qualityValue->setFont(monoFont(this, 12));
    m_qualityValue->setFixedWidth(46);
    m_qualityValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(m_quality, &QSlider::valueChanged, this, [this](int v) {
        m_qualityValue->setText(QString::number(v));
        updateEstimate();
    });
    qLay->addWidget(m_quality, 1);
    qLay->addWidget(m_qualityValue);
    fmtSec->addRow(qtTrId("质量"), qLay);

    // ── 片11b:导出选项 ──
    m_srgb = new janus::ui::EditSwitch(qtTrId("嵌入 sRGB"), fmtSec);
    m_srgb->setObjectName(QStringLiteral("rsSrgb"));
    m_srgb->setChecked(true);
    fmtSec->addRow(qtTrId("色彩"), m_srgb);
    m_suffix = new janus::ui::EditSwitch(qtTrId("追加尺寸后缀"), fmtSec);
    m_suffix->setObjectName(QStringLiteral("rsSuffix"));
    m_suffix->setAccessibleName(qtTrId("文件名追加尺寸后缀"));
    m_suffix->setChecked(true);
    fmtSec->addRow(qtTrId("文件名"), m_suffix);
    panel->addSection(fmtSec);

    // ---- 体积:粗略估算 → 实际体积(编码完成)/ 不可导出 ----
    auto* sizeInfo = new janus::ui::EditSection(qtTrId("体积"), panel);
    m_sizeNote = new QFrame(sizeInfo);
    m_sizeNote->setObjectName(QStringLiteral("rsSizeNote"));
    m_sizeNote->setProperty("janusMsg", QStringLiteral("info"));
    auto* noteLay = new QVBoxLayout(m_sizeNote);
    noteLay->setContentsMargins(10, 8, 10, 8);
    noteLay->setSpacing(4);
    m_estimate = new QLabel(m_sizeNote);
    m_estimate->setObjectName(QStringLiteral("rsEstimate"));
    m_estimate->setWordWrap(true);
    m_exactSize = new QLabel(m_sizeNote);
    m_exactSize->setObjectName(QStringLiteral("rsExactSize"));
    m_exactSize->setWordWrap(true);
    noteLay->addWidget(m_estimate);
    noteLay->addWidget(m_exactSize);
    sizeInfo->addWidget(m_sizeNote);

    auto* exportRow = new QHBoxLayout;
    m_batchBtn = new QPushButton(qtTrId("批量处理…"), sizeInfo);
    m_batchBtn->setObjectName(QStringLiteral("rsBatch"));
    m_batchBtn->setAutoDefault(false);
    m_batchBtn->hide();   // setBatchLauncher 注入后显示
    connect(m_batchBtn, &QPushButton::clicked, this, [this]() {
        if (m_batchLauncher) m_batchLauncher();
    });
    m_exportNote = new QLabel(sizeInfo);
    m_exportNote->setObjectName(QStringLiteral("rsExportNote"));
    m_exportNote->setWordWrap(true);
    exportRow->addWidget(m_exportNote, 1);
    exportRow->addWidget(m_batchBtn);
    sizeInfo->addRow(QString(), exportRow);
    panel->addSection(sizeInfo);

    // ---- 统一底栏:「应用并另存为…」= 保存已按当前参数编码好的文件,成功后再应用 ----
    auto* footer = new janus::ui::EditFooter(this);
    footer->setHistoryVisible(false);
    root->addWidget(footer);
    connect(footer->resetButton(), &QPushButton::clicked, this, &ResizeDialog::resetAll);
    connect(footer->cancelButton(), &QPushButton::clicked, this, &QDialog::reject);
    connect(footer->applyButton(), &QPushButton::clicked, this, &QDialog::accept);
    QPushButton* exportBtn = footer->applySaveAsButton();
    m_exportBtn = exportBtn;
    exportBtn->setObjectName(QStringLiteral("rsExport"));
    // 规则 6:「导出不携带 EXIF/GPS 元数据」从面板挪进按钮提示。
    m_saveAsTip = qtTrId("按当前格式与质量另存为新文件，然后应用到画布；导出不携带 EXIF/GPS 元数据");
    exportBtn->setToolTip(m_saveAsTip);
    connect(exportBtn, &QPushButton::clicked, this, [this, exportBtn]() {
        if (!m_artifact || m_artifactRevision != m_exportRevision) return;
        const quint64 revision = m_exportRevision;
        exportBtn->setEnabled(false);
        const auto btnGuard = qScopeGuard(
            [this, exportBtn] {
                exportBtn->setEnabled(m_artifact && m_artifactRevision == m_exportRevision);
            });
        // 建议名:源名(_宽x高)。无源路径回退「导出」。
        const QSize t = targetSize();
        const QString base = m_sourcePath.isEmpty()
            ? qtTrId("导出")
            : sanitizeBaseName(QFileInfo(m_sourcePath).completeBaseName());
        const QString stem = m_suffix && m_suffix->isChecked()
            ? QStringLiteral("%1_%2x%3").arg(base).arg(t.width()).arg(t.height())
            : base;
        const QString dir = m_sourcePath.isEmpty()
            ? QString() : QFileInfo(m_sourcePath).absolutePath();
        const QString suggested =
            (dir.isEmpty() ? stem : dir + QLatin1Char('/') + stem)
            + QLatin1Char('.') + m_fmt;
        const QString target = QFileDialog::getSaveFileName(
            this, qtTrId("应用并另存为"), suggested,
            QStringLiteral("%1 (*.%2)").arg(m_fmt.toUpper(), m_fmt));
        if (target.isEmpty()) return;
        // QFileDialog runs a nested event loop. Parameter changes must never
        // save the artifact from before the dialog opened.
        if (revision != m_exportRevision || !m_artifact) {
            m_exportNote->setText(qtTrId("参数已变化，请等待新结果后再导出。"));
            return;
        }
        if (!savePreparedExport(target)) {
            QMessageBox::warning(this, qtTrId("导出失败"),
                                 m_exportNote->text());
            return;
        }
        accept();
    });

    connect(m_width, &QSpinBox::valueChanged, this, [this]() {
        syncFromWidth();
        updatePreview();
    });
    connect(m_height, &QSpinBox::valueChanged, this, [this]() {
        syncFromHeight();
        updatePreview();
    });
    connect(m_algo, &QComboBox::currentIndexChanged, this,
            [this](int) { updatePreview(); });
    connect(m_dpi, &QSpinBox::valueChanged, this,
            [this]() { updateEstimate(); });
    connect(m_srgb, &QCheckBox::toggled, this,
            [this]() { updateEstimate(); });

    updatePreview();
}

ResizeDialog::~ResizeDialog() {
    if (m_exportCancel) m_exportCancel->store(true, std::memory_order_relaxed);
}

void ResizeDialog::done(int result) {
    m_closed = true;
    m_estimateTimer->stop();
    m_exactTimer->stop();
    if (m_exportCancel) m_exportCancel->store(true, std::memory_order_relaxed);
    m_artifact.reset();
    QDialog::done(result);
}

QSize ResizeDialog::targetSize() const {
    return QSize(m_width->value(), m_height->value());
}

resize_engine::Algorithm ResizeDialog::algorithm() const {
    return resize_engine::Algorithm(m_algo->currentData().toInt());
}

int ResizeDialog::dpi() const { return m_dpi->value(); }

void ResizeDialog::setInitialState(QSize target, resize_engine::Algorithm algorithm, int dpi) {
    if (!target.isEmpty()) {
        // 上次的宽高比与原图一致才锁比例;否则先解锁,免得改宽时把高拉回原比例。
        m_lock->setChecked(std::abs(double(target.width()) / target.height() - m_ratio) < 0.01);
        m_syncing = true;
        m_width->setValue(target.width());
        m_height->setValue(target.height());
        m_syncing = false;
        syncScaleSlider();
    }
    if (const int index = m_algo->findData(int(algorithm)); index >= 0) m_algo->setCurrentIndex(index);
    m_dpi->setValue(qMax(0, dpi));
    updatePreview();
}

void ResizeDialog::applyPresetSize(int w, int h) {
    m_syncing = true;
    const QSize src = m_source.size();
    if (w < 0) {
        // 百分比预设(原始/50%/25%)。
        const int pct = -w;
        m_width->setValue(qMax(1, int(std::lround(src.width() * pct / 100.0))));
        m_height->setValue(qMax(1, int(std::lround(src.height() * pct / 100.0))));
        if (m_scalePct) m_scalePct->setValue(qBound(5, pct, 200));
    } else {
        // 具名尺寸:锁比时按长边适配目标框,免拉伸变形;
        // 头像等方形预设自动解锁比例(设计语义)。
        if (w == h && m_lock->isChecked()) m_lock->setChecked(false);
        if (m_lock->isChecked()) {
            const double k = qMin(double(w) / src.width(), double(h) / src.height());
            m_width->setValue(qMax(1, int(std::lround(src.width() * k))));
            m_height->setValue(qMax(1, int(std::lround(src.height() * k))));
        } else {
            m_width->setValue(w);
            m_height->setValue(h);
        }
        if (m_scalePct)
            m_scalePct->setValue(qBound(
                5, int(std::lround(100.0 * m_width->value() / qMax(1, src.width()))),
                200));
    }
    m_syncing = false;
    updatePreview();
}

void ResizeDialog::syncFromWidth() {
    if (m_syncing) return;
    for (QPushButton* c : m_presetChips) c->setChecked(false);
    m_syncing = true;
    if (m_lock->isChecked())
        m_height->setValue(qMax(1, qRound(m_width->value() / m_ratio)));
    syncScaleSlider();
    m_syncing = false;
}

// 手改宽高回写比例滑杆(resize.js 同语义;m_syncing 已由调用方持有)。
void ResizeDialog::syncScaleSlider() {
    if (!m_scalePct || m_source.width() <= 0) return;
    m_scalePct->setValue(qBound(
        5, int(std::lround(100.0 * m_width->value() / m_source.width())), 200));
}

void ResizeDialog::syncFromHeight() {
    if (m_syncing) return;
    for (QPushButton* c : m_presetChips) c->setChecked(false);
    m_syncing = true;
    if (m_lock->isChecked())
        m_width->setValue(qMax(1, qRound(m_height->value() * m_ratio)));
    syncScaleSlider();
    m_syncing = false;
}

void ResizeDialog::updatePreview() {
    renderPreview();
    updateEstimate();   // 片11a:目标尺寸变化联动体积估算
}

void ResizeDialog::resizeEvent(QResizeEvent* event) {
    QDialog::resizeEvent(event);
    // 窗口拖大拖小只重画预览,合并成一次。
    if (!m_previewPending) {
        m_previewPending = true;
        QTimer::singleShot(0, this, [this] {
            m_previewPending = false;
            renderPreview();
        });
    }
}

void ResizeDialog::renderPreview() {
    if (m_source.isNull()) return;
    // 算法预览：对降到预览框的小图按所选算法实际执行一次缩放。预览源按 2 倍
    // 预览框缓存一份,拖动宽高时不再每次从全尺寸原图重采样(性能)。
    const qreal dpr = devicePixelRatioF();
    QSize box = m_preview->size().boundedTo(QSize(900, 680));
    if (box.width() < 40 || box.height() < 40) box = QSize(640, 480);
    const QSize physBox = (QSizeF(box) * dpr).toSize();
    if (m_previewBase.isNull() || m_previewBaseBox != physBox) {
        const QSize baseSize = m_source.size().scaled(physBox * 2, Qt::KeepAspectRatio);
        m_previewBase = baseSize.width() < m_source.width()
            ? m_source.scaled(baseSize, Qt::KeepAspectRatio, Qt::SmoothTransformation)
            : m_source;
        m_previewBaseBox = physBox;
    }
    const QSize target = targetSize();
    const QSize fit = target.scaled(physBox, Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
    // 目标比预览框还小时按目标实际像素算,再放大显示(看得出变糊)。
    const QSize shown = qint64(target.width()) * target.height() < qint64(fit.width()) * fit.height()
        ? target : fit;
    const int mode = m_compare ? m_compare->current() : 2;
    QImage after = mode == 0 ? QImage()
        : resize_engine::resize(m_previewBase, shown, algorithm());
    if (!after.isNull() && after.size() != fit)
        after = after.scaled(fit, Qt::IgnoreAspectRatio, Qt::FastTransformation);
    const QImage before = mode == 2 ? QImage()
        : m_previewBase.scaled(fit, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QImage shot = mode == 0 ? before : after;
    if (mode == 1 && !before.isNull() && !after.isNull()) {
        // 对比:左原图右结果,中缝 2px 白线。
        shot = after.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QPainter p(&shot);
        const int half = shot.width() / 2;
        p.drawImage(QRect(0, 0, half, shot.height()), before, QRect(0, 0, half, before.height()));
        p.fillRect(QRect(half - 1, 0, 2, shot.height()), Qt::white);
    }
    if (!shot.isNull()) {
        shot.setDevicePixelRatio(dpr);
        m_preview->setPixmap(QPixmap::fromImage(shot));
    }
    if (m_tag) {
        const int pct = m_source.width() > 0
            ? int(std::lround(100.0 * target.width() / m_source.width())) : 100;
        m_tag->setTag(QStringLiteral("%1 × %2 · %3%").arg(target.width()).arg(target.height()).arg(pct));
    }
}

void ResizeDialog::resetAll() {
    m_syncing = true;
    m_lock->setChecked(true);
    m_width->setValue(m_source.width());
    m_height->setValue(m_source.height());
    m_scalePct->setValue(100);
    m_algo->setCurrentIndex(3);
    m_dpi->setValue(0);
    m_quality->setValue(92);
    m_srgb->setChecked(true);
    m_suffix->setChecked(true);
    m_syncing = false;
    for (QPushButton* c : m_presetChips) c->setChecked(c == m_presetChips.first());
    m_unit->setCurrent(0);
    m_pxRows->show();
    m_pctRow->hide();
    m_compare->setCurrent(2);
    if (!m_fmtCards.isEmpty()) m_fmtCards.first()->click();   // JPG,同时刷新估算
    updatePreview();
}

void ResizeDialog::setSizeTone(const char* tone) {
    if (!m_sizeNote) return;
    m_sizeNote->setProperty("janusMsg", QLatin1String(tone));
    m_sizeNote->style()->unpolish(m_sizeNote);
    m_sizeNote->style()->polish(m_sizeNote);
}


int ResizeDialog::exportQuality() const {
    return m_quality ? m_quality->value() : 92;
}

void ResizeDialog::setBatchLauncher(std::function<void()> launcher) {
    m_batchLauncher = std::move(launcher);
    if (m_batchBtn) m_batchBtn->setVisible(bool(m_batchLauncher));
}

// Explicit synchronous fallback for API/test callers. The interactive button
// only saves an already prepared artifact and never encodes on the GUI thread.
bool ResizeDialog::exportTo(const QString& targetPath) {
    if (m_source.isNull() || targetPath.isEmpty()) return false;
    if (!m_artifact || m_artifactRevision != m_exportRevision) {
        m_estimateTimer->stop();
        m_exactTimer->stop();
        if (m_exportCancel) m_exportCancel->store(true, std::memory_order_relaxed);
        auto result = m_exportWorker ? m_exportWorker->buildNow(exportParameters())
                                    : resize_export::encode(exportParameters());
        acceptExportResult(m_exportRevision, std::move(result));
    }
    return savePreparedExport(targetPath);
}

resize_export::Parameters ResizeDialog::exportParameters() const {
    return {m_source, targetSize(), algorithm(), m_fmt, exportQuality(), dpi(),
            m_srgb && m_srgb->isChecked()};
}

bool ResizeDialog::savePreparedExport(const QString& targetPath) {
    if (!m_artifact || m_artifactRevision != m_exportRevision || m_closed) return false;
    const QFileInfo source(m_sourcePath), target(targetPath);
    const QString sourceName = source.exists() ? source.canonicalFilePath() : source.absoluteFilePath();
    const QString targetName = target.exists() ? target.canonicalFilePath() : target.absoluteFilePath();
#ifdef Q_OS_WIN
    const bool sameFile = sourceName.compare(targetName, Qt::CaseInsensitive) == 0;
#else
    const bool sameFile = sourceName == targetName;
#endif
    if (!m_sourcePath.isEmpty() && sameFile) {
        m_exportNote->setText(qtTrId("请选择其他文件名，原图不会被覆盖。"));
        return false;
    }
    QString error;
    if (!m_artifact->saveTo(targetPath, &error)) {
        m_exportNote->setText(qtTrId("导出失败:%1").arg(error));
        return false;
    }
    if (m_exportNote)
        m_exportNote->setText(qtTrId("已导出:%1")
                                  .arg(QFileInfo(targetPath).fileName()));
    return true;
}

void ResizeDialog::invalidateExport() {
    ++m_exportRevision;
    if (m_exportCancel) m_exportCancel->store(true, std::memory_order_relaxed);
    m_artifact.reset();
    setProperty("exportArtifactBytes", qint64(0));
    setProperty("exportArtifactRevision", qulonglong(0));
    setProperty("exportRevision", qulonglong(m_exportRevision));
    if (m_exportBtn) {
        m_exportBtn->setEnabled(false);
        m_exportBtn->setToolTip(qtTrId("等待实际导出文件准备完成。"));
    }
    setSizeTone("info");
    if (m_exportNote) m_exportNote->clear();
    if (m_exactSize) m_exactSize->setText(qtTrId("实际体积：等待参数稳定…"));
    if (m_exactTimer && !m_closed) m_exactTimer->start();
}

void ResizeDialog::prepareExactExport() {
    if (m_closed || !m_exportWorker) return;
    const auto parameters = exportParameters();
    const auto error = resize_export::validate(parameters);
    if (!error.isEmpty()) {
        acceptExportResult(m_exportRevision, {{}, error});
        return;
    }
    m_exactSize->setText(qtTrId("实际体积：正在生成导出文件…"));
    m_exportCancel = std::make_shared<std::atomic_bool>(false);
    const auto revision = m_exportRevision;
    m_exportWorker->request(parameters, m_exportCancel, this,
        [this, revision](resize_export::Result result) {
            acceptExportResult(revision, std::move(result));
        });
}

void ResizeDialog::acceptExportResult(quint64 revision, resize_export::Result result) {
    if (m_closed || revision != m_exportRevision) return;
    if (!result.artifact) {
        m_exactSize->setText(qtTrId("无法生成导出文件：%1").arg(result.error));
        m_exportBtn->setEnabled(false);
        m_exportBtn->setToolTip(result.error);
        setSizeTone("warning");
        return;
    }
    m_artifact = std::move(result.artifact);
    m_artifactRevision = revision;
    const qint64 bytes = m_artifact->byteSize();
    QString text = qtTrId("实际体积：%1（%2 字节）")
        .arg(QLocale().formattedDataSize(bytes, 1), QLocale().toString(bytes));
    if (m_sourceBytes > 0) {
        const double percent = 100.0 * (double(bytes) / double(m_sourceBytes) - 1.0);
        const QString change = (percent >= 0 ? QStringLiteral("+") : QString())
            + QLocale().toString(percent, 'f', 1);
        text += qtTrId("，较原文件 %1%").arg(change);
    }
    m_exactSize->setText(text);
    m_exactSize->setToolTip(qtTrId("已按当前参数完成编码；保存直接写入这些字节，不会再次编码。"));
    m_exportBtn->setEnabled(true);
    m_exportBtn->setToolTip(m_saveAsTip);
    setSizeTone("success");
    setProperty("exportArtifactBytes", bytes);
    setProperty("exportArtifactRevision", qulonglong(revision));
}

// 片11a:体积估算——估算小图按当前格式/质量真实编码到内存,按目标
// 像素数比例外推(Convert P22 estimateBytes 同思路,独立实现避免
// 跨插件链接)。png 忽略质量;编码失败显示「—」。注:像素比线性外推
// 对 PNG 等内容相关压缩偏差可达数倍,文案以「粗略」示弱(Codex 低级项)。
void ResizeDialog::updateEstimate() {
    invalidateExport();
    if (m_estimateTimer) m_estimateTimer->start();   // 200ms 防抖(中级项)
}

void ResizeDialog::updateEstimateNow() {
    if (!m_estimate) return;
    if (m_estimateBase.isNull()) {
        m_estimate->setText(qtTrId("粗略估算:—"));
        return;
    }
    QByteArray buf;
    QBuffer io(&buf);
    io.open(QIODevice::WriteOnly);
    const bool lossless = m_fmt == QStringLiteral("png");
    const QImage encodeSrc = resize_export::flattenForFormat(m_estimateBase, m_fmt);
    const bool ok = encodeSrc.save(&io, m_fmt.toLatin1().constData(),
                                   lossless ? -1 : exportQuality());
    if (!ok || buf.isEmpty()) {
        m_estimate->setText(qtTrId("粗略估算:—"));
        return;
    }
    const QSize t = targetSize();
    const double ratio =
        double(qint64(t.width()) * t.height())
        / double(qint64(m_estimateBase.width()) * m_estimateBase.height());
    const qint64 bytes = qint64(double(buf.size()) * qMax(ratio, 0.0));
    m_estimate->setText(qtTrId("粗略估算:约 %1")
                            .arg(QLocale().formattedDataSize(bytes, 1)));
    m_estimate->setToolTip(qtTrId(
        "按小图编码体积线性外推;PNG/WebP 等内容相关压缩实际体积可能偏差较大"));
}
