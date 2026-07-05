#pragma once

#include "ResizeEngine.h"

#include <QDialog>
#include <QImage>

class QCheckBox;
class QComboBox;
class QSlider;
class QLabel;
class QSpinBox;

// P12 缩放对话框：像素宽高（纵横比锁定联动）、算法选择、目标 DPI、
// 实时小图预览 + 导出组(片11a:格式卡/质量/体积估算)。
// accept 后由调用方取 targetSize()/algorithm()/dpi() 执行。
class ResizeDialog final : public QDialog {
    Q_OBJECT
public:
    explicit ResizeDialog(const QImage& source, QWidget* parent = nullptr);

    QSize targetSize() const;
    resize_engine::Algorithm algorithm() const;
    int dpi() const;   // <=0 表示不修改 DPI

    // 片11a:导出组读数(设计 P12 右栏;导出流程片11b 接线)。
    QString exportFormat() const { return m_fmt; }   // jpg/png/webp/avif
    int     exportQuality() const;                   // 1..100(png 忽略)

private:
    void applyPresetSize(int w, int h);   // 预设 chips(w<0=百分比)
    void syncFromWidth();    // 比例锁定时由宽推高
    void syncFromHeight();   // 比例锁定时由高推宽
    void syncScaleSlider();  // 手改宽高回写比例滑杆
    void updatePreview();
    void updateEstimate();   // 片11a:小图真实编码按像素比外推体积

    QImage     m_source;
    double     m_ratio = 1.0;   // 源宽/高
    bool       m_syncing = false;
    QSpinBox*  m_width  = nullptr;
    QSpinBox*  m_height = nullptr;
    QCheckBox* m_lock   = nullptr;
    QComboBox* m_algo   = nullptr;
    QSlider*   m_scalePct = nullptr;   // P12 比例滑杆 5-200%
    QSpinBox*  m_dpi    = nullptr;
    QLabel*    m_preview = nullptr;

    // 片11a:导出组。
    QVector<QPushButton*> m_fmtCards;
    QString    m_fmt = QStringLiteral("jpg");
    QSlider*   m_quality = nullptr;
    QLabel*    m_estimate = nullptr;
    QImage     m_estimateBase;   // 估算用小图(编码源,构造时缩好)
};
