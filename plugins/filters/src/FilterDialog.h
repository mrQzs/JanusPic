#pragma once

#include <QDialog>
#include <QImage>
#include <QString>

class QLabel;
class QListWidget;
class QSlider;

// P19 滤镜库对话框：左侧滤镜列表（含小预览），右侧大预览 + 强度滑杆，
// 支持导入自定义 .cube。accept 后由调用方取 selectedCube()/strength() 应用。
class FilterDialog final : public QDialog {
    Q_OBJECT
public:
    // presetNames + 一个把 (cubeText, strength) 套到预览缩略图的回调由插件注入，
    // 避免对话框依赖 Lut3D / 插件内部类型。
    using CubeForPreset = std::function<QString(const QString&)>;
    using ApplyFn = std::function<QImage(const QImage& src, const QString& cube, double)>;

    FilterDialog(const QImage& source, const QStringList& presets,
                 CubeForPreset cubeForPreset, ApplyFn applyFn, QWidget* parent = nullptr);

    QString selectedCube() const { return m_selectedCube; }
    double  strength() const;

private:
    void rebuildList();
    void updatePreview();

    QImage        m_source;
    QImage        m_previewBase;
    QStringList   m_presets;
    CubeForPreset m_cubeForPreset;
    ApplyFn       m_apply;
    QString       m_selectedCube;   // 当前选中滤镜的 cube 文本（自定义导入也存这）
    QListWidget*  m_list = nullptr;
    QSlider*      m_strength = nullptr;
    QLabel*       m_preview = nullptr;
};
