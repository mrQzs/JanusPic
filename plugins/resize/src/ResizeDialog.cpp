#include <QCoreApplication>
#include "ResizeDialog.h"
#include <QBuffer>
#include <QCheckBox>
#include <QColorSpace>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QImageWriter>
#include <QLabel>
#include <QLocale>
#include <QGuiApplication>
#include <QMessageBox>
#include <QPainter>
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
    setWindowTitle(qtTrId("缩放尺寸"));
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

    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;

    // ---- 尺寸预设 chips(设计 P12) ----
    auto* chipsRow = new QHBoxLayout;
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
        auto* chip = new QPushButton(pr.text, this);
        chip->setObjectName(QStringLiteral("resizePreset%1").arg(pi++));
        chip->setAutoDefault(false);
        const int w = pr.w, h = pr.h;
        connect(chip, &QPushButton::clicked, this, [this, w, h]() {
            applyPresetSize(w, h);
        });
        chipsRow->addWidget(chip);
    }
    chipsRow->addStretch(1);
    layout->addLayout(chipsRow);

    m_width = new QSpinBox(this);
    m_width->setObjectName(QStringLiteral("resizeWidth"));
    m_width->setRange(1, 65536);
    m_width->setValue(srcSize.width());
    m_width->setSuffix(QStringLiteral(" px"));
    form->addRow(qtTrId("宽度:"), m_width);

    m_height = new QSpinBox(this);
    m_height->setObjectName(QStringLiteral("resizeHeight"));
    m_height->setRange(1, 65536);
    m_height->setValue(srcSize.height());
    m_height->setSuffix(QStringLiteral(" px"));
    form->addRow(qtTrId("高度:"), m_height);

    m_lock = new QCheckBox(qtTrId("锁定纵横比"), this);
    m_lock->setObjectName(QStringLiteral("resizeLockAspect"));
    m_lock->setChecked(true);
    form->addRow(QString(), m_lock);

    m_algo = new QComboBox(this);
    m_algo->setObjectName(QStringLiteral("resizeAlgorithm"));
    m_algo->addItem(qtTrId("最近邻"),
                    int(resize_engine::Algorithm::Nearest));
    m_algo->addItem(qtTrId("双线性"),
                    int(resize_engine::Algorithm::Bilinear));
    m_algo->addItem(qtTrId("双三次"),
                    int(resize_engine::Algorithm::Bicubic));
    m_algo->addItem(QStringLiteral("Lanczos"),
                    int(resize_engine::Algorithm::Lanczos));
    m_algo->setCurrentIndex(3);   // 默认 Lanczos（质量优先）
    form->addRow(qtTrId("算法:"), m_algo);

    // ---- 缩放比例滑杆 5-200%(设计 P12;联动宽高,锁比语义) ----
    m_scalePct = new QSlider(Qt::Horizontal, this);
    m_scalePct->setObjectName(QStringLiteral("resizeScalePct"));
    m_scalePct->setRange(5, 200);
    m_scalePct->setValue(100);
    form->addRow(qtTrId("比例 %:"), m_scalePct);
    connect(m_scalePct, &QSlider::valueChanged, this, [this](int v) {
        if (m_syncing) return;
        m_syncing = true;
        const QSize src = m_source.size();
        m_width->setValue(qMax(1, int(std::lround(src.width() * v / 100.0))));
        m_height->setValue(qMax(1, int(std::lround(src.height() * v / 100.0))));
        m_syncing = false;
        updatePreview();
    });

    m_dpi = new QSpinBox(this);
    m_dpi->setObjectName(QStringLiteral("resizeDpi"));
    m_dpi->setRange(0, 12000);
    m_dpi->setSpecialValueText(qtTrId("不修改"));
    m_dpi->setValue(0);
    form->addRow(qtTrId("目标 DPI:"), m_dpi);

    layout->addLayout(form);

    m_preview = new QLabel(this);
    m_preview->setObjectName(QStringLiteral("resizePreview"));
    m_preview->setMinimumSize(220, 160);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setFrameShape(QFrame::StyledPanel);
    layout->addWidget(m_preview);

    // ── 片11a:导出组(设计 P12 右栏——格式卡/质量/体积估算)──
    layout->addWidget(new QLabel(qtTrId("导出格式"), this));
    auto* fmtRow = new QHBoxLayout;
    const struct { const char* label; const char* fmt; } kFmts[] = {
        {"JPG", "jpg"}, {"PNG", "png"}, {"WebP", "webp"}, {"AVIF", "avif"},
    };
    const auto writable = QImageWriter::supportedImageFormats();
    for (const auto& f : kFmts) {
        auto* card = new QPushButton(QString::fromLatin1(f.label), this);
        card->setObjectName(QStringLiteral("rsFmt") + QString::fromLatin1(f.fmt));
        card->setCheckable(true);
        card->setAutoDefault(false);
        const QString fmt = QString::fromLatin1(f.fmt);
        // Qt 编码器缺席(如无 AVIF 插件)禁用卡,诚实降级。
        if (!writable.contains(fmt.toLatin1())) card->setEnabled(false);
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
        fmtRow->addWidget(card);
    }
    fmtRow->addStretch(1);
    layout->addLayout(fmtRow);

    auto* qRow = new QHBoxLayout;
    qRow->addWidget(new QLabel(qtTrId("质量:"), this));
    m_quality = new QSlider(Qt::Horizontal, this);
    m_quality->setObjectName(QStringLiteral("rsQuality"));
    m_quality->setRange(1, 100);
    m_quality->setValue(92);
    connect(m_quality, &QSlider::valueChanged, this,
            [this]() { updateEstimate(); });
    qRow->addWidget(m_quality, 1);
    m_estimate = new QLabel(this);
    m_estimate->setObjectName(QStringLiteral("rsEstimate"));
    qRow->addWidget(m_estimate);
    layout->addLayout(qRow);
    m_exactSize = new QLabel(this);
    m_exactSize->setObjectName(QStringLiteral("rsExactSize"));
    m_exactSize->setWordWrap(true);
    layout->addWidget(m_exactSize);

    // ── 片11b:导出选项 + 导出/批量按钮 ──
    auto* optRow = new QHBoxLayout;
    m_srgb = new QCheckBox(qtTrId("嵌入 sRGB"), this);
    m_srgb->setObjectName(QStringLiteral("rsSrgb"));
    m_srgb->setChecked(true);
    m_suffix = new QCheckBox(qtTrId("文件名追加尺寸后缀"), this);
    m_suffix->setObjectName(QStringLiteral("rsSuffix"));
    m_suffix->setChecked(true);
    optRow->addWidget(m_srgb);
    optRow->addWidget(m_suffix);
    optRow->addStretch(1);
    layout->addLayout(optRow);
    // 设计的「移除 EXIF/GPS」在 QImage 编码管线恒成立(不携带元数据),
    // 以事实陈述替代开关,避免可勾不可变的假选项。
    auto* metaNote = new QLabel(
        qtTrId("导出不携带 EXIF/GPS 元数据"), this);
    metaNote->setObjectName(QStringLiteral("rsMetaNote"));
    layout->addWidget(metaNote);

    auto* exportRow = new QHBoxLayout;
    auto* exportBtn = new QPushButton(qtTrId("导出…"), this);
    m_exportBtn = exportBtn;
    exportBtn->setObjectName(QStringLiteral("rsExport"));
    exportBtn->setAutoDefault(false);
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
            this, qtTrId("导出"), suggested,
            QStringLiteral("%1 (*.%2)").arg(m_fmt.toUpper(), m_fmt));
        if (target.isEmpty()) return;
        // QFileDialog runs a nested event loop. Parameter changes must never
        // save the artifact from before the dialog opened.
        if (revision != m_exportRevision || !m_artifact) {
            m_exportNote->setText(qtTrId("参数已变化，请等待新结果后再导出。"));
            return;
        }
        if (!savePreparedExport(target))
            QMessageBox::warning(this, qtTrId("导出失败"),
                                 m_exportNote->text());
    });
    exportRow->addWidget(exportBtn);
    m_batchBtn = new QPushButton(qtTrId("批量处理…"), this);
    m_batchBtn->setObjectName(QStringLiteral("rsBatch"));
    m_batchBtn->setAutoDefault(false);
    m_batchBtn->hide();   // setBatchLauncher 注入后显示
    connect(m_batchBtn, &QPushButton::clicked, this, [this]() {
        if (m_batchLauncher) m_batchLauncher();
    });
    exportRow->addWidget(m_batchBtn);
    m_exportNote = new QLabel(this);
    m_exportNote->setObjectName(QStringLiteral("rsExportNote"));
    exportRow->addWidget(m_exportNote, 1);
    layout->addLayout(exportRow);

    auto* buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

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
    m_syncing = true;
    if (m_lock->isChecked())
        m_width->setValue(qMax(1, qRound(m_height->value() * m_ratio)));
    syncScaleSlider();
    m_syncing = false;
}

void ResizeDialog::updatePreview() {
    if (m_source.isNull()) return;
    // 算法预览：对降到预览框的小图按所选算法实际执行一次缩放。
    const QSize box = m_preview->size().boundedTo(QSize(360, 240));
    const QSize fit = QSize(targetSize())
                          .scaled(box.isEmpty() ? QSize(220, 160) : box,
                                  Qt::KeepAspectRatio);
    const QImage preview = resize_engine::resize(
        m_source, fit.expandedTo(QSize(1, 1)), algorithm());
    if (!preview.isNull())
        m_preview->setPixmap(QPixmap::fromImage(preview));
    updateEstimate();   // 片11a:目标尺寸变化联动体积估算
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
    m_exportBtn->setToolTip(QString());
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
