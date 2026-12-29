#pragma once

#include "ColorAdjustEngine.h"
#include "janus/uikit/IGpuGradingPreviewService.h"

#include <QDialog>
#include <QImage>

#include <functional>
#include <memory>

class HistogramWidget;
class QComboBox;
class QLabel;
class QPushButton;
class QSlider;
class QTimer;

namespace color_adjust { class CurveEditor; }
namespace janus::uikit {
class CompareSegment;
class EditPanel;
class EditSection;
class EditSwitch;
}

// P13 调色(B6-03 · T2 编辑工作台):左侧大预览(原图 / 对比 / 结果,溢出提示叠在
// 画面上),右侧 360px 分组可折叠参数——预设、直方图、白平衡、基本、色彩、细节、
// 色调曲线、HSL;底栏撤销 / 重做 / 重置 + 取消 / 应用并另存为… / 应用。200ms 防抖
// 实时预览(缩略路径),accept 后由调用方取 params() 应用全图。
class ColorAdjustDialog final : public QDialog {
    Q_OBJECT
public:
    // presetStore/presetLoad 由插件注入（读写 ConfigStore），避免对话框依赖 ICoreContext。
    using PresetSaver  = std::function<void(const QString& name, const QString& json)>;
    using PresetLoader = std::function<QStringList()>;                       // 列出预设名
    using PresetReader = std::function<QString(const QString& name)>;       // 读预设 JSON

    ColorAdjustDialog(const QImage& source,
                      PresetSaver saver, PresetLoader lister, PresetReader reader,
                      QWidget* parent = nullptr,
                      janus::uikit::IGpuGradingPreviewService* gpuService = nullptr);

    color_adjust::Params params() const;
    void setParams(const color_adjust::Params& p);   // 预设/内置 chips 共用
    // B3:「应用并另存为…」被点下时置位;插件 accepted 后据此发
    // save-as.requested(对话框不依赖 ICoreContext,总线由插件发)。
    bool saveAsRequested() const { return m_saveAsRequested; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;   // 吸管取样

private:
    using Format = std::function<QString(int)>;

    void resetAll();
    void schedulePreview();   // 200ms 防抖 CPU 结算 + 0ms 120Hz GPU 实时推送
    void pushLiveGpuPreview();
    void syncGpuPreviewGeometry();
    void updatePreview();
    void updateSummaries();   // 标题行「已调 N 项」与各节读数
    void reloadPresets();
    // 片10a:三态对比 + 参数快照撤销/重做(Convert P22 同范式)。
    void pushUndoSnapshot();
    void undo();
    void redo();
    QSlider* addSlider(janus::uikit::EditSection* section, const QString& label,
                       const QString& objectName, int min, int max, int value,
                       Format format, bool bipolar = true);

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
    janus::uikit::CompareSegment* m_compare = nullptr;
    QVector<QString> m_undoStack;   // paramsToJson 快照
    int m_undoIndex = -1;
    QSlider* m_hslHue = nullptr;
    QSlider* m_hslSat = nullptr;
    QSlider* m_hslLum = nullptr;
    std::array<color_adjust::HslShift, 8> m_hslState{};
    QLabel*  m_clipReadout = nullptr;
    janus::uikit::EditSwitch* m_clipToggle = nullptr;   // 溢出提示:红高光 / 蓝暗部叠在画面上
    double   m_clipHigh = 0.0;
    double   m_clipLow = 0.0;

    // B6-03:标题行、各节读数与滑杆读数。
    janus::uikit::EditPanel*   m_panel = nullptr;
    janus::uikit::EditSection* m_wbSec = nullptr;
    janus::uikit::EditSection* m_basicSec = nullptr;
    janus::uikit::EditSection* m_colorSec = nullptr;
    janus::uikit::EditSection* m_detailSec = nullptr;
    janus::uikit::EditSection* m_curveSec = nullptr;
    janus::uikit::EditSection* m_hslSec = nullptr;
    struct Readout { QSlider* slider; QLabel* label; Format format; };
    QVector<Readout> m_readouts;

    PresetSaver  m_save;
    PresetLoader m_list;
    PresetReader m_read;
    std::unique_ptr<janus::uikit::IGpuGradingPreviewCanvas> m_gpuPreview;
    QSize        m_gpuSourceSize;
};
