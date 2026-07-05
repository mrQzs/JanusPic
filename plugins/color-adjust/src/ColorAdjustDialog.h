#pragma once

#include "ColorAdjustEngine.h"

#include <QDialog>
#include <QImage>

class HistogramWidget;
class QComboBox;
class QLabel;
class QPushButton;
class QSlider;
class QTimer;

namespace color_adjust { class CurveEditor; }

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
    void setParams(const color_adjust::Params& p);   // 预设/内置 chips 共用
    // B3:「应用并另存为…」被点下时置位;插件 accepted 后据此发
    // save-as.requested(对话框不依赖 ICoreContext,总线由插件发)。
    bool saveAsRequested() const { return m_saveAsRequested; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;   // 吸管取样

private:
    void resetAll();
    void schedulePreview();   // 200ms 防抖
    void updatePreview();
    void reloadPresets();
    // 片10a:三态对比 + 参数快照撤销/重做(Convert P22 同范式)。
    void pushUndoSnapshot();
    void undo();
    void redo();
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

    // P13 扩容:白/黑/清晰/自然饱和/锐化/降噪 + 白平衡预设/吸管 +
    // 曲线(4 通道) + HSL 八域 + 内置预设 chips + 溢出读数。
    QSlider* m_whites   = nullptr;
    QSlider* m_blacks   = nullptr;
    QSlider* m_clarity  = nullptr;
    QSlider* m_vibrance = nullptr;
    QSlider* m_sharpen  = nullptr;
    QSlider* m_denoise  = nullptr;
    QComboBox* m_wbPresetBox = nullptr;
    QPushButton* m_wbPick = nullptr;
    bool m_pickArmed = false;
    bool m_saveAsRequested = false;   // B3:应用并另存为
    color_adjust::CurveEditor* m_curve = nullptr;
    QVector<QPushButton*> m_curveSeg;
    int m_curveChannel = 0;                       // 0=RGB 1=R 2=G 3=B
    std::array<color_adjust::CurvePoints, 4> m_curves;
    QVector<QPushButton*> m_hslChips;
    int m_hslIndex = 0;

    // 片10a:三态对比(0 原图/1 对比/2 结果)与撤销栈(JSON 快照去重)。
    int m_viewMode = 2;
    QVector<QPushButton*> m_viewSeg;
    QVector<QString> m_undoStack;   // paramsToJson 快照
    int m_undoIndex = -1;
    QSlider* m_hslHue = nullptr;
    QSlider* m_hslSat = nullptr;
    QSlider* m_hslLum = nullptr;
    std::array<color_adjust::HslShift, 8> m_hslState{};
    QLabel*  m_clipReadout = nullptr;

    PresetSaver  m_save;
    PresetLoader m_list;
    PresetReader m_read;
};
