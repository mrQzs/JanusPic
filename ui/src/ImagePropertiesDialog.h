#pragma once

#include "janus/core/ImageMetadata.h"

#include <QDialog>

class QTableWidget;

namespace janus::ui {

// 只读图像属性对话框：以两列表格展示 EXIF 元数据（先列常用字段，再展开全部
// 键值对）。无 EXIF 时显示一行提示。
class ImagePropertiesDialog final : public QDialog {
    Q_OBJECT
public:
    ImagePropertiesDialog(const QString& fileName,
                          const janus::core::ImageMetadata& meta,
                          QWidget* parent = nullptr);

private:
    void populate(const QString& fileName, const janus::core::ImageMetadata& meta);

    QTableWidget* m_table = nullptr;
};

}  // namespace janus::ui
