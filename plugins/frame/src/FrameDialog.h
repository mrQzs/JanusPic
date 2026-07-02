#pragma once

#include "FrameEngine.h"

#include <QDialog>
#include <QImage>

class QCheckBox;
class QSlider;
class QComboBox;
class QLabel;
class QPushButton;
class QLineEdit;
class QSpinBox;

// P18 边框对话框：四边宽度、纯色/渐变、预设（纯白/纯黑/Polaroid/渐变）、
// 底边 EXIF 文字，实时预览。accept 后由调用方取 spec() 应用全图。
class FrameDialog final : public QDialog {
    Q_OBJECT
public:
    // exifCaption：由插件从当前图 EXIF 预生成的摘要（可空）。
    FrameDialog(const QImage& source, const QString& exifCaption,
                const QString& exifLine2 = QString(), QWidget* parent = nullptr);

    frame::Spec spec() const;

private:
    void applyPreset(int idx);
    void selectLook(frame::Look look);
    void applyWidthPct();   // 百分比→四边像素(拍立得厚底)
    void updatePreview();

    QImage     m_source;
    QImage     m_previewBase;
    QSpinBox*  m_left = nullptr;
    QSpinBox*  m_top = nullptr;
    QSpinBox*  m_right = nullptr;
    QSpinBox*  m_bottom = nullptr;
    QComboBox* m_fill = nullptr;
    QComboBox* m_preset = nullptr;
    QCheckBox* m_embedExif = nullptr;
    QColor     m_color = Qt::white;
    QColor     m_color2 = QColor(200, 200, 200);
    QString    m_exifCaption;
    QLabel*    m_preview = nullptr;

    // P18 扩容:样式六选/百分比宽度/圆角/投影/EXIF 布局。
    QVector<QPushButton*> m_lookSeg;
    frame::Look m_look = frame::Look::Solid;
    QVector<QPushButton*> m_swatches;
    QSlider*    m_widthPct = nullptr;    // 0..36 = 0..18%(step 0.5)
    QSlider*    m_corner   = nullptr;    // 0..40
    QSlider*    m_shadow   = nullptr;    // 0..100
    QVector<QPushButton*> m_exifSeg;     // 精简/详细/徽标
    frame::ExifLayout m_exifLayout = frame::ExifLayout::Compact;
    QString     m_exifLine2;
};
