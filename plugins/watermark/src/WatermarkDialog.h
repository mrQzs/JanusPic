#pragma once

#include "WatermarkEngine.h"

#include <QDialog>
#include <QImage>

class QCheckBox;
class QComboBox;
class QFontComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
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
    QImage logoImage() const { return m_logo; }   // 空=文字水印

protected:
    // 片6:预览画布拖拽微调——delta 按预览缩放比换算成源图像素累计到
    // m_offset(引擎 Placement::offset 语义);换锚点复位。
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void updatePreview();
    void selectEffect(int index);   // 效果四选一(0无/1阴影/2描边/3底板)
    double previewScale() const;    // previewBase / source 宽比(≤1)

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

    // P16 扩容:字体/旋转/边距/效果四选一/色板/Logo。
    QFontComboBox* m_font = nullptr;
    QSlider*   m_rotation = nullptr;
    QSlider*   m_margin   = nullptr;
    QVector<QPushButton*> m_fx;
    bool       m_backplate = false;
    QImage     m_logo;
    QLabel*    m_logoLabel = nullptr;

    // 片6:拖拽微调状态。
    QPoint m_offset;              // 源图像素偏移(placement() 透出)
    bool   m_dragging = false;
    QPoint m_dragLast;            // 预览坐标系上次位置
};
