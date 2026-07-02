#pragma once

#include "ConvertEngine.h"

#include <QDialog>
#include <QImage>
#include <QVector>

class QComboBox;
class QLabel;
class QPushButton;
class QSlider;
class QTimer;

// P22 格式转换 / RAW 冲洗对话框：显像参数（白平衡/影调/偏好/细节）+
// 三态对比预览 + RGB 直方图与溢出灯 + 输出格式（格式卡/色彩空间/位深/质量/
// 体积估算）+ 冲洗预设 + 参数级撤销/重做 + 冲洗导出与批量冲洗。
// 非破坏：原文件不动，导出时冲洗参数写入 <源>.janusdev.json 配方。
class ConvertDialog final : public QDialog {
    Q_OBJECT
public:
    // source：冲洗基底（RAW 已全尺寸解码，否则当前显示图）；
    // sourcePath：源文件路径（铭牌 EXIF / 配方 sidecar / 默认导出名）；
    // folderEntries：所在目录有序文件清单（批量冲洗用，可为空）。
    ConvertDialog(const QImage& source, const QString& sourcePath,
                  const QStringList& folderEntries, QWidget* parent = nullptr);

    convert_engine::DevelopParams params() const;
    void setParams(const convert_engine::DevelopParams& p);

    QString selectedFormat() const;      // jpg / heic / tiff / dng
    int     selectedBitDepth() const;
    QString selectedColorSpace() const;
    int     quality() const;

    // 冲洗导出到指定路径（测试直连；按钮路径先弹文件对话框再调用）。
    Q_INVOKABLE bool exportTo(const QString& targetPath);
    // 批量冲洗目录内全部 RAW（设计稿"批量冲洗整个文件夹…"），返回 {成功,失败}。
    QPair<int, int> batchExportToDir(const QString& outDir);

private:
    struct SliderRow {
        QSlider* slider = nullptr;
        QLabel*  value  = nullptr;
    };
    SliderRow addSliderRow(class QGridLayout* grid, int row, const QString& label,
                           const QString& objectName, int min, int max, int def);
    QWidget* buildPreviewPane();
    QWidget* buildParamsPane();
    QWidget* buildFooter();

    void wireChanged();
    void schedulePreview();
    void updatePreview();
    void updateOutputInfo();
    void syncBitDepthButtons();
    void applyFormat(const QString& fmt);
    void applyPresetByIndex(int index);
    void pushUndoSnapshot();
    void undo();
    void redo();
    void resetAll();
    void onExportClicked();
    void onBatchClicked();

    QImage      m_source;                 // 冲洗基底（全尺寸）
    QImage      m_previewBase;            // 预览小图
    QImage      m_previewDeveloped;       // 最近一次预览冲洗结果
    QString     m_sourcePath;
    QStringList m_folderEntries;

    QString m_fmt = QStringLiteral("jpg");
    int     m_bit = 8;

    // 参数控件
    QComboBox* m_profile = nullptr;
    QComboBox* m_wbPreset = nullptr;
    SliderRow  m_temp, m_tint;
    SliderRow  m_exposure, m_contrast, m_highlights, m_shadows, m_whites, m_blacks;
    SliderRow  m_texture, m_clarity, m_dehaze, m_vibrance, m_saturation;
    SliderRow  m_sharpen, m_lumaNR, m_chromaNR;
    SliderRow  m_quality;

    // 输出控件
    QVector<QPushButton*> m_fmtCards;
    QPushButton* m_bit8 = nullptr;
    QPushButton* m_bit16 = nullptr;
    QComboBox*   m_colorSpace = nullptr;
    QWidget*     m_qualityRow = nullptr;
    QLabel*      m_outSize = nullptr;
    QLabel*      m_outDesc = nullptr;

    // 预览与直方图
    QLabel*  m_preview = nullptr;
    QWidget* m_histogram = nullptr;
    QLabel*  m_clipShadow = nullptr;
    QLabel*  m_clipHighlight = nullptr;
    QVector<QPushButton*> m_viewSeg;     // 原图/对比/冲洗后
    int      m_viewMode = 1;             // 0=原图 1=对比 2=冲洗后

    // 撤销/重做（参数快照栈）
    QVector<convert_engine::DevelopParams> m_undoStack;
    int  m_undoIndex = -1;
    bool m_restoring = false;

    QTimer* m_debounce = nullptr;
};
