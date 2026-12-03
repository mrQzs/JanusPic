#pragma once

#include "WatermarkEngine.h"

#include <QDialog>
#include <QImage>

class QButtonGroup;
class QFontComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QSpinBox;

namespace janus::uikit {
class CompareSegment;
class EditSegment;
class EditSwitch;
}

// P16 水印对话框(B6-07 · T1 工具对话框):左预览(可拖动水印微调位置,原图 / 对比 /
// 结果),右三节参数——内容(文字或 Logo、字体、字号)、外观(内容色、效果、不透明度)、
// 位置(九宫格、平铺、旋转、边距)。accept 后由调用方取 textStyle()/placement() 应用。
class WatermarkDialog final : public QDialog {
    Q_OBJECT
public:
    explicit WatermarkDialog(const QImage& source, QWidget* parent = nullptr);

    watermark::TextStyle textStyle() const;
    watermark::Placement placement() const;
    // B7-T4「调整…」:带着这一步上次的文字水印参数打开。
    void setInitialState(const watermark::TextStyle& style, const watermark::Placement& placement);
    QImage logoImage() const { return m_logoMode ? m_logo : QImage(); }   // 空=文字水印
    bool saveAsRequested() const { return m_saveAsRequested; }   // 底栏「应用并另存为…」

protected:
    // 片6:预览画布拖拽微调——delta 按预览缩放比换算成源图像素累计到
    // m_offset(引擎 Placement::offset 语义);换锚点复位。
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void updatePreview();
    void selectEffect(int index);   // 效果四选一(0无/1阴影/2描边/3底板)
    void selectAnchor(int index);   // 九宫格(Anchor 枚举序)
    void setLogoMode(bool logo);
    void resetAll();
    double previewScale() const;    // previewBase / source 宽比(≤1)

    QImage     m_source;
    QImage     m_previewBase;
    QLineEdit* m_text     = nullptr;
    QSlider*   m_size     = nullptr;
    QLabel*    m_sizeValue = nullptr;
    QSlider*   m_opacity  = nullptr;
    QLabel*    m_opacityValue = nullptr;
    janus::uikit::EditSwitch* m_tile = nullptr;
    QSpinBox*  m_stroke   = nullptr;
    QWidget*   m_strokeRow = nullptr;
    QColor     m_color    = Qt::white;
    QLabel*    m_preview  = nullptr;
    janus::uikit::CompareSegment* m_compare = nullptr;

    QFontComboBox* m_font = nullptr;
    QSlider*   m_rotation = nullptr;
    QLabel*    m_rotationValue = nullptr;
    QSlider*   m_margin   = nullptr;
    QLabel*    m_marginValue = nullptr;
    janus::uikit::EditSegment* m_type = nullptr;   // 文字 / Logo
    janus::uikit::EditSegment* m_fx = nullptr;     // 无 / 阴影 / 描边 / 底板
    QButtonGroup* m_swatches = nullptr;
    QButtonGroup* m_anchors = nullptr;
    QLabel*    m_anchorValue = nullptr;
    int        m_anchorIndex = int(watermark::Anchor::BottomRight);
    QVector<QWidget*> m_textRows;
    QWidget*   m_logoRow = nullptr;
    bool       m_logoMode = false;
    QImage     m_logo;
    QLabel*    m_logoLabel = nullptr;
    bool       m_saveAsRequested = false;

    // 片6:拖拽微调状态。
    QPoint m_offset;              // 源图像素偏移(placement() 透出)
    bool   m_dragging = false;
    QPoint m_dragLast;            // 预览坐标系上次位置
};
