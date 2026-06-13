#pragma once

#include "WatermarkEngine.h"

#include <QDialog>
#include <QImage>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QSlider;
class QSpinBox;

// P16 水印对话框：文字水印（内容/字号/颜色/不透明度/描边/阴影）、
// 九宫格定位、平铺，实时预览。accept 后由调用方取 textStyle()/placement() 应用。
class WatermarkDialog final : public QDialog {
    Q_OBJECT
public:
    explicit WatermarkDialog(const QImage& source, QWidget* parent = nullptr);

    watermark::TextStyle textStyle() const;
    watermark::Placement placement() const;

private:
    void updatePreview();

    QImage     m_source;
    QImage     m_previewBase;
    QLineEdit* m_text     = nullptr;
    QSpinBox*  m_size     = nullptr;
    QSlider*   m_opacity  = nullptr;
    QComboBox* m_anchor   = nullptr;
    QCheckBox* m_tile     = nullptr;
    QCheckBox* m_shadow   = nullptr;
    QSpinBox*  m_stroke   = nullptr;
    QColor     m_color    = Qt::white;
    QLabel*    m_preview  = nullptr;
};
