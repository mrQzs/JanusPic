#pragma once

#include "FrameEngine.h"

#include <QDialog>
#include <QImage>

class QButtonGroup;
class QLabel;
class QPushButton;
class QSlider;
class QSpinBox;

namespace janus::uikit {
class CompareSegment;
class EditSection;
class EditSegment;
class EditSwitch;
class StageTag;
}

// P18 边框对话框(B6-08 · T1 工具对话框):样式卡六选、底色(内容色)、宽度 / 圆角 /
// 投影、底边 EXIF 铭牌;四边像素在可折叠的「四边」里微调。实时预览按源图比例缩放,
// accept 后由调用方取 spec() 应用全图。
class FrameDialog final : public QDialog {
    Q_OBJECT
public:
    // exifCaption：由插件从当前图 EXIF 预生成的摘要（可空）。
    FrameDialog(const QImage& source, const QString& exifCaption,
                const QString& exifLine2 = QString(), QWidget* parent = nullptr);

    frame::Spec spec() const;
    int widthStep() const;   // 宽度滑杆档位(半个百分点一档)
    // B7-T4「调整…」:带着这一步上次的样式 / 四边 / 颜色 / EXIF 打开。
    void setInitialState(const frame::Spec& spec, int widthStep);
    bool saveAsRequested() const { return m_saveAsRequested; }   // 底栏「应用并另存为…」

private:
    void selectLook(frame::Look look);
    void applyWidthPct();   // 百分比→四边像素(拍立得厚底)
    void updatePreview();
    void resetAll();

    QImage     m_source;
    QImage     m_previewBase;
    QSpinBox*  m_left = nullptr;
    QSpinBox*  m_top = nullptr;
    QSpinBox*  m_right = nullptr;
    QSpinBox*  m_bottom = nullptr;
    janus::uikit::EditSegment* m_fill = nullptr;   // 纯色 / 竖向渐变
    janus::uikit::EditSwitch*  m_embedExif = nullptr;
    QColor     m_color = Qt::white;
    QColor     m_color2 = QColor(200, 200, 200);
    QString    m_exifCaption;
    QLabel*    m_preview = nullptr;
    janus::uikit::CompareSegment* m_compare = nullptr;
    janus::uikit::StageTag*       m_tag = nullptr;
    QLabel*    m_readout = nullptr;   // 「四边各 120 px · 输出 4272 × 3264」

    QVector<QPushButton*> m_lookCards;
    frame::Look m_look = frame::Look::Solid;
    QButtonGroup* m_swatches = nullptr;
    QWidget*    m_colorRow = nullptr;
    QSlider*    m_widthPct = nullptr;    // 0..36 = 0..18%(step 0.5)
    QLabel*     m_widthValue = nullptr;
    QSlider*    m_corner   = nullptr;    // 0..40
    QLabel*     m_cornerValue = nullptr;
    QSlider*    m_shadow   = nullptr;    // 0..100
    QLabel*     m_shadowValue = nullptr;
    janus::uikit::EditSegment* m_exifSeg = nullptr;   // 精简/详细/徽标
    QWidget*    m_exifLayoutRow = nullptr;
    frame::ExifLayout m_exifLayout = frame::ExifLayout::Compact;
    QString     m_exifLine2;
    bool        m_saveAsRequested = false;
};
