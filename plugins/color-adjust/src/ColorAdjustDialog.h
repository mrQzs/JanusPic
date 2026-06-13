#pragma once

#include "ColorAdjustEngine.h"

#include <QDialog>
#include <QImage>

class HistogramWidget;
class QComboBox;
class QLabel;
class QSlider;
class QTimer;

// P13 调色面板：8 参数滑杆 + 200ms 防抖实时预览（缩略路径）+ 一键复位 +
// 预设保存/应用（ConfigStore JSON）。accept 后由调用方取 params() 应用全图。
class ColorAdjustDialog final : public QDialog {
    Q_OBJECT
public:
    // presetStore/presetLoad 由插件注入（读写 ConfigStore），避免对话框依赖 ICoreContext。
    using PresetSaver  = std::function<void(const QString& name, const QString& json)>;
    using PresetLoader = std::function<QStringList()>;                       // 列出预设名
    using PresetReader = std::function<QString(const QString& name)>;       // 读预设 JSON

    ColorAdjustDialog(const QImage& source,
                      PresetSaver saver, PresetLoader lister, PresetReader reader,
                      QWidget* parent = nullptr);

    color_adjust::Params params() const;

private:
    void resetAll();
    void schedulePreview();   // 200ms 防抖
    void updatePreview();
    void reloadPresets();
    QSlider* addSlider(class QFormLayout* form, const QString& label,
                       const QString& objectName, int min, int max, int value);

    QImage   m_source;        // 全尺寸源
    QImage   m_previewBase;   // 预览缩略基图
    QSlider* m_brightness = nullptr;
    QSlider* m_contrast   = nullptr;   // 50..200 → /100
    QSlider* m_gamma      = nullptr;   // 10..500 → /100
    QSlider* m_saturation = nullptr;   // 0..300 → /100
    QSlider* m_temperature = nullptr;
    QSlider* m_tint        = nullptr;
    QSlider* m_shadows     = nullptr;
    QSlider* m_highlights  = nullptr;
    QLabel*  m_preview     = nullptr;
    HistogramWidget* m_histogram = nullptr;   // P13 切片 3：实时分通道直方图
    QComboBox* m_presets   = nullptr;
    QTimer*  m_debounce    = nullptr;

    PresetSaver  m_save;
    PresetLoader m_list;
    PresetReader m_read;
};
