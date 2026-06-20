#pragma once

#include "janus/core/ImageMetadata.h"

#include <QDialog>
#include <QImage>

class QLabel;
class QTableWidget;
class QWidget;

namespace janus::ui {

class HistogramView;

// 只读图像属性对话框：左信息栏（缩略图/文件名/尺寸/RGB 直方图，传图时）+ 右 EXIF 分组表。
// image 缺省为空 → 仅 EXIF 表（向后兼容既有调用）。
class ImagePropertiesDialog final : public QDialog {
    Q_OBJECT
public:
    ImagePropertiesDialog(const QString& fileName,
                          const janus::core::ImageMetadata& meta,
                          const QImage& image = {},
                          QWidget* parent = nullptr);

private:
    void populate(const QString& fileName, const janus::core::ImageMetadata& meta);
    void buildAside(const QString& fileName, const QImage& image);

    QTableWidget*  m_table = nullptr;
    QWidget*       m_aside = nullptr;
    HistogramView* m_histo = nullptr;
};

}  // namespace janus::ui
