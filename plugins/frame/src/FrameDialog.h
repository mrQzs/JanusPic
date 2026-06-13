#pragma once

#include "FrameEngine.h"

#include <QDialog>
#include <QImage>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QSpinBox;

// P18 边框对话框：四边宽度、纯色/渐变、预设（纯白/纯黑/Polaroid/渐变）、
// 底边 EXIF 文字，实时预览。accept 后由调用方取 spec() 应用全图。
class FrameDialog final : public QDialog {
    Q_OBJECT
public:
    // exifCaption：由插件从当前图 EXIF 预生成的摘要（可空）。
    FrameDialog(const QImage& source, const QString& exifCaption, QWidget* parent = nullptr);

    frame::Spec spec() const;

private:
    void applyPreset(int idx);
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
};
