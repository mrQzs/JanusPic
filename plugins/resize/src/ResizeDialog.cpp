#include "ResizeDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

ResizeDialog::ResizeDialog(const QImage& source, QWidget* parent)
    : QDialog(parent), m_source(source) {
    setObjectName(QStringLiteral("resizeDialog"));
    setWindowTitle(QStringLiteral("缩放尺寸"));

    const QSize srcSize = source.size();
    m_ratio = srcSize.height() > 0
        ? double(srcSize.width()) / double(srcSize.height()) : 1.0;

    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;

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

void ResizeDialog::syncFromWidth() {
    if (m_syncing || !m_lock->isChecked()) return;
    m_syncing = true;
    m_height->setValue(qMax(1, qRound(m_width->value() / m_ratio)));
    m_syncing = false;
}

void ResizeDialog::syncFromHeight() {
    if (m_syncing || !m_lock->isChecked()) return;
    m_syncing = true;
    m_width->setValue(qMax(1, qRound(m_height->value() * m_ratio)));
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
