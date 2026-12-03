#pragma once

#include "ResizeEngine.h"
#include "ResizeExportWorker.h"

#include <QDialog>
#include <QImage>

#include <functional>

class QCheckBox;
class QComboBox;
class QFrame;
class QSlider;
class QLabel;
class QSpinBox;

namespace janus::uikit {
class CompareSegment;
class EditSegment;
class StageTag;
}

// P12 缩放对话框：像素宽高（纵横比锁定联动）、算法选择、目标 DPI、
// 实时小图预览 + 导出组(片11a:格式卡/质量/体积估算)。
// accept 后由调用方取 targetSize()/algorithm()/dpi() 执行。
class ResizeDialog final : public QDialog {
    Q_OBJECT
public:
    explicit ResizeDialog(const QImage& source, const QString& sourcePath = {},
                          QWidget* parent = nullptr, resize_export::Worker* worker = nullptr);
    ~ResizeDialog() override;

    QSize targetSize() const;
    resize_engine::Algorithm algorithm() const;
    int dpi() const;   // <=0 表示不修改 DPI
    // B7-T4「调整…」:带着这一步上次的目标尺寸 / 算法 / DPI 打开。
    void setInitialState(QSize target, resize_engine::Algorithm algorithm, int dpi);

    // 片11a:导出组读数(设计 P12 右栏;导出流程片11b 接线)。
    QString exportFormat() const { return m_fmt; }   // jpg/png/webp/avif
    int     exportQuality() const;                   // 1..100(png 忽略)

    // 片11b:「批量处理…」转发回调(插件注入,经 CommandRegistry 触发
    // batch 对话框;未注入按钮隐藏)。
    void setBatchLauncher(std::function<void()> launcher);
    // 片11b:导出到指定路径(测试直连;运行时按钮经 QFileDialog 取路径)。
    // 全尺寸按所选算法缩放,按格式/质量编码,可选嵌入 sRGB。
    Q_INVOKABLE bool exportTo(const QString& targetPath);

    void done(int result) override;

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void applyPresetSize(int w, int h);   // 预设 chips(w<0=百分比)
    void syncFromWidth();    // 比例锁定时由宽推高
    void syncFromHeight();   // 比例锁定时由高推宽
    void syncScaleSlider();  // 手改宽高回写比例滑杆
    void updatePreview();       // 参数变化:重画预览并让导出文件失效
    void renderPreview();       // 只重画预览(切换对比、窗口尺寸变化)
    void resetAll();            // B6-02 底栏「重置」:回到原图尺寸与默认导出参数
    void setSizeTone(const char* tone);   // 体积提示块语气:info / success / warning
    void updateEstimate();      // 片11a:重启防抖(200ms 后真算)
    void updateEstimateNow();   // 小图真实编码按像素比外推体积
    resize_export::Parameters exportParameters() const;
    void prepareExactExport();
    void acceptExportResult(quint64 revision, resize_export::Result result);
    bool savePreparedExport(const QString& targetPath);
    void invalidateExport();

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
    // B6-02:对比胶囊、预览读数、预设芯片、单位分段(像素 / 百分比两组行互换)。
    janus::uikit::CompareSegment* m_compare = nullptr;
    janus::uikit::StageTag*       m_tag = nullptr;
    janus::uikit::EditSegment*    m_unit = nullptr;
    QVector<QPushButton*>      m_presetChips;
    QWidget*   m_pxRows = nullptr;
    QWidget*   m_pctRow = nullptr;
    QLabel*    m_pctValue = nullptr;
    QLabel*    m_qualityValue = nullptr;
    QFrame*    m_sizeNote = nullptr;
    QImage     m_previewBase;      // 预览用缩小源(按预览框缓存,免每次从全尺寸重采样)
    QSize      m_previewBaseBox;
    QString    m_saveAsTip;
    bool       m_previewPending = false;

    // 片11a:导出组。
    QVector<QPushButton*> m_fmtCards;
    QString    m_fmt = QStringLiteral("jpg");
    QSlider*   m_quality = nullptr;
    QLabel*    m_estimate = nullptr;
    QImage     m_estimateBase;   // 估算用小图(编码源,构造时缩好)

    // 片11b:导出选项与流程。
    QString    m_sourcePath;               // 建议目录/文件名来源(可空)
    QCheckBox* m_srgb = nullptr;           // 嵌入 sRGB(默认开)
    QCheckBox* m_suffix = nullptr;         // 文件名追加 _宽x高(默认开)
    QLabel*    m_exportNote = nullptr;     // 导出结果即席提示
    QPushButton* m_batchBtn = nullptr;     // 批量处理…(回调注入后显示)
    std::function<void()> m_batchLauncher;
    class QTimer* m_estimateTimer = nullptr;   // 估算防抖(WebP 编码防卡)
    class QTimer* m_exactTimer = nullptr;
    QPushButton* m_exportBtn = nullptr;
    QLabel* m_exactSize = nullptr;
    resize_export::Worker* m_exportWorker = nullptr; // plugin-owned, outlives dialogs
    resize_export::CancelToken m_exportCancel;
    std::shared_ptr<const resize_export::EncodedArtifact> m_artifact;
    quint64 m_exportRevision = 0;
    quint64 m_artifactRevision = 0;
    qint64 m_sourceBytes = 0;
    bool m_closed = false;
};
