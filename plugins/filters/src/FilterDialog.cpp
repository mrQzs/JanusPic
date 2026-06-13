#include "FilterDialog.h"

#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFile>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QListWidget>
#include <QPixmap>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

FilterDialog::FilterDialog(const QImage& source, const QStringList& presets,
                           CubeForPreset cubeForPreset, ApplyFn applyFn, QWidget* parent)
    : QDialog(parent), m_source(source), m_presets(presets),
      m_cubeForPreset(std::move(cubeForPreset)), m_apply(std::move(applyFn)) {
    setObjectName(QStringLiteral("filterDialog"));
    setWindowTitle(QStringLiteral("滤镜库"));
    resize(620, 460);

    m_previewBase = source.width() > 360 || source.height() > 240
        ? source.scaled(360, 240, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        : source;

    auto* layout = new QVBoxLayout(this);
    auto* row = new QHBoxLayout;

    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("filterList"));
    m_list->setIconSize(QSize(64, 48));
    m_list->setMaximumWidth(180);
    row->addWidget(m_list);

    m_preview = new QLabel(this);
    m_preview->setObjectName(QStringLiteral("filterPreview"));
    m_preview->setMinimumSize(360, 240);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setFrameShape(QFrame::StyledPanel);
    row->addWidget(m_preview, /*stretch=*/1);
    layout->addLayout(row);

    auto* sRow = new QHBoxLayout;
    sRow->addWidget(new QLabel(QStringLiteral("强度:"), this));
    m_strength = new QSlider(Qt::Horizontal, this);
    m_strength->setObjectName(QStringLiteral("filterStrength"));
    m_strength->setRange(0, 100);
    m_strength->setValue(100);
    sRow->addWidget(m_strength);
    auto* importBtn = new QPushButton(QStringLiteral("导入 .cube..."), this);
    importBtn->setObjectName(QStringLiteral("filterImport"));
    importBtn->setAutoDefault(false);
    sRow->addWidget(importBtn);
    layout->addLayout(sRow);

    auto* buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    connect(m_list, &QListWidget::currentRowChanged, this, [this](int) {
        auto* item = m_list->currentItem();
        if (item) m_selectedCube = item->data(Qt::UserRole).toString();
        updatePreview();
    });
    connect(m_strength, &QSlider::valueChanged, this, [this]() { updatePreview(); });
    connect(importBtn, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this, QStringLiteral("导入 .cube"), QString(),
            QStringLiteral("Cube LUT (*.cube)"));
        if (path.isEmpty()) return;
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return;
        const QString cube = QString::fromUtf8(f.readAll());
        auto* item = new QListWidgetItem(QFileInfo(path).completeBaseName());
        item->setData(Qt::UserRole, cube);
        m_list->addItem(item);
        m_list->setCurrentItem(item);
    });

    rebuildList();
}

void FilterDialog::rebuildList() {
    // 「原图」项（空 cube）+ 各预设小预览。
    auto* none = new QListWidgetItem(QStringLiteral("原图"));
    none->setData(Qt::UserRole, QString());
    m_list->addItem(none);
    for (const QString& name : m_presets) {
        const QString cube = m_cubeForPreset ? m_cubeForPreset(name) : QString();
        auto* item = new QListWidgetItem(name);
        item->setData(Qt::UserRole, cube);
        // 小预览缩略图作为图标。
        if (m_apply && !m_previewBase.isNull()) {
            const QImage thumb = m_apply(
                m_previewBase.scaled(64, 48, Qt::KeepAspectRatio), cube, 1.0);
            if (!thumb.isNull()) item->setIcon(QIcon(QPixmap::fromImage(thumb)));
        }
        m_list->addItem(item);
    }
    m_list->setCurrentRow(0);
}

double FilterDialog::strength() const { return m_strength->value() / 100.0; }

void FilterDialog::updatePreview() {
    if (m_previewBase.isNull() || !m_preview || !m_apply) return;
    const QImage shown = m_apply(m_previewBase, m_selectedCube, strength());
    if (!shown.isNull()) m_preview->setPixmap(QPixmap::fromImage(shown));
}
