#include "ResizeDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QHBoxLayout>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include <cmath>

ResizeDialog::ResizeDialog(const QImage& source, QWidget* parent)
    : QDialog(parent), m_source(source) {
    setObjectName(QStringLiteral("resizeDialog"));
    setWindowTitle(QStringLiteral("缩放尺寸"));

    const QSize srcSize = source.size();
    m_ratio = srcSize.height() > 0
        ? double(srcSize.width()) / double(srcSize.height()) : 1.0;

    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;

    // ---- 尺寸预设 chips(设计 P12) ----
    auto* chipsRow = new QHBoxLayout;
    struct Preset { const char* text; int w; int h; };   // w<0=按比例
    const Preset kPresets[] = {
        // 设计 resize.js 逐字转录(1080p 为 1620×1080)。
        {"原始", -100, 0}, {"50%", -50, 0}, {"25%", -25, 0},
        {"4K", 3840, 2560}, {"1080p", 1620, 1080},
        {"微信", 1280, 853}, {"微博", 2048, 1365}, {"头像", 800, 800},
    };
    int pi = 0;
    for (const Preset& pr : kPresets) {
        auto* chip = new QPushButton(QString::fromUtf8(pr.text), this);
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
    form->addRow(QStringLiteral("宽度:"), m_width);

    m_height = new QSpinBox(this);
    m_height->setObjectName(QStringLiteral("resizeHeight"));
    m_height->setRange(1, 65536);
    m_height->setValue(srcSize.height());
    m_height->setSuffix(QStringLiteral(" px"));
    form->addRow(QStringLiteral("高度:"), m_height);

    m_lock = new QCheckBox(QStringLiteral("锁定纵横比"), this);
    m_lock->setObjectName(QStringLiteral("resizeLockAspect"));
    m_lock->setChecked(true);
    form->addRow(QString(), m_lock);

    m_algo = new QComboBox(this);
    m_algo->setObjectName(QStringLiteral("resizeAlgorithm"));
    m_algo->addItem(QStringLiteral("最近邻"),
                    int(resize_engine::Algorithm::Nearest));
    m_algo->addItem(QStringLiteral("双线性"),
                    int(resize_engine::Algorithm::Bilinear));
    m_algo->addItem(QStringLiteral("双三次"),
                    int(resize_engine::Algorithm::Bicubic));
    m_algo->addItem(QStringLiteral("Lanczos"),
                    int(resize_engine::Algorithm::Lanczos));
    m_algo->setCurrentIndex(3);   // 默认 Lanczos（质量优先）
    form->addRow(QStringLiteral("算法:"), m_algo);

    // ---- 缩放比例滑杆 5-200%(设计 P12;联动宽高,锁比语义) ----
    m_scalePct = new QSlider(Qt::Horizontal, this);
    m_scalePct->setObjectName(QStringLiteral("resizeScalePct"));
    m_scalePct->setRange(5, 200);
    m_scalePct->setValue(100);
    form->addRow(QStringLiteral("比例 %:"), m_scalePct);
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
    m_dpi->setSpecialValueText(QStringLiteral("不修改"));
    m_dpi->setValue(0);
    form->addRow(QStringLiteral("目标 DPI:"), m_dpi);

    layout->addLayout(form);

    m_preview = new QLabel(this);
    m_preview->setObjectName(QStringLiteral("resizePreview"));
    m_preview->setMinimumSize(220, 160);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setFrameShape(QFrame::StyledPanel);
    layout->addWidget(m_preview);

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

    updatePreview();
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
}
