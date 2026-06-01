#include "ImagePropertiesDialog.h"

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QTableWidget>
#include <QVBoxLayout>

namespace janus::ui {

namespace {

void addRow(QTableWidget* table, const QString& label, const QString& value) {
    if (value.isEmpty()) return;
    const int row = table->rowCount();
    table->insertRow(row);
    table->setItem(row, 0, new QTableWidgetItem(label));
    table->setItem(row, 1, new QTableWidgetItem(value));
}

}  // namespace

ImagePropertiesDialog::ImagePropertiesDialog(const QString& fileName,
                                             const janus::core::ImageMetadata& meta,
                                             QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("属性 — %1").arg(fileName));
    resize(420, 480);

    auto* layout = new QVBoxLayout(this);

    m_table = new QTableWidget(this);
    m_table->setColumnCount(2);
    m_table->setHorizontalHeaderLabels({QStringLiteral("属性"), QStringLiteral("值")});
    m_table->verticalHeader()->setVisible(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    layout->addWidget(m_table);

    populate(fileName, meta);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    layout->addWidget(buttons);
}

void ImagePropertiesDialog::populate(const QString& fileName,
                                     const janus::core::ImageMetadata& meta) {
    addRow(m_table, QStringLiteral("文件名"), fileName);

    if (!meta.hasExif && meta.all.isEmpty()) {
        const int row = m_table->rowCount();
        m_table->insertRow(row);
        auto* item = new QTableWidgetItem(QStringLiteral("此图片无 EXIF 信息"));
        m_table->setItem(row, 0, item);
        m_table->setSpan(row, 0, 1, 2);
        return;
    }

    // 常用字段优先展示。
    addRow(m_table, QStringLiteral("相机制造商"), meta.cameraMake);
    addRow(m_table, QStringLiteral("相机型号"),   meta.cameraModel);
    addRow(m_table, QStringLiteral("镜头"),       meta.lens);
    addRow(m_table, QStringLiteral("拍摄时间"),   meta.dateTimeOriginal);
    addRow(m_table, QStringLiteral("曝光时间"),   meta.exposureTime);
    addRow(m_table, QStringLiteral("光圈"),       meta.fNumber);
    addRow(m_table, QStringLiteral("焦距"),       meta.focalLength);
    addRow(m_table, QStringLiteral("ISO"),        meta.isoSpeed);
    if (meta.orientation > 0)
        addRow(m_table, QStringLiteral("方向"), QString::number(meta.orientation));
    addRow(m_table, QStringLiteral("GPS 纬度"),   meta.gpsLatitude);
    addRow(m_table, QStringLiteral("GPS 经度"),   meta.gpsLongitude);

    // 完整键值对（含上面未单列的标签）。
    for (const auto& kv : meta.all)
        addRow(m_table, kv.first, kv.second);
}

}  // namespace janus::ui
