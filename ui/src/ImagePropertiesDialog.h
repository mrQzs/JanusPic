#pragma once

#include "janus/core/ImageMetadata.h"

#include <QDialog>

class QTableWidget;

namespace janus::ui {

// 只读图像属性对话框：两列表格按 基本/相机/镜头/GPS/杂项 分节展示 EXIF
// 元数据（P07），已知 tag 显示中文标签。无 EXIF 时显示一行提示。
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
