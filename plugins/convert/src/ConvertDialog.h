#pragma once

#include "ConvertEngine.h"

#include <QDialog>
#include <QElapsedTimer>
#include <QFuture>
#include <QImage>
#include <QThreadPool>
#include <QVector>

#include <atomic>
#include <functional>
#include <memory>

class QComboBox;
class QFrame;
class QLabel;
class QPushButton;
class QSlider;
class QTimer;

namespace janus::uikit {
class CompareSegment;
class EditFooter;
class EditSection;
class EditSegment;
}

// P22 / B9-04 格式转换 / RAW 冲洗(T2 工作台):左预览(RAW / 对比 / 冲洗后胶囊),右分节参数
// (直方图与溢出灯、相机与白平衡、影调还原、偏好、细节、输出、冲洗预设),统一底栏(参数级撤销 /
// 重做 / 重置全部、批量冲洗整个文件夹…、冲洗导出)。B9-05 批量冲洗在对话框上盖一层进度卡。
// 非破坏：原文件不动，导出时冲洗参数写入 <源>.janusdev.json 配方。
class ConvertDialog final : public QDialog {
    Q_OBJECT
public:
    // source：冲洗基底（RAW 已全尺寸解码，否则当前显示图）；
    // sourcePath：源文件路径（铭牌 EXIF / 配方 sidecar / 默认导出名）；
    // folderEntries：所在目录有序文件清单（批量冲洗用，可为空）。
    ConvertDialog(const QImage& source, const QString& sourcePath,
                  const QStringList& folderEntries, QWidget* parent = nullptr);
    // H5b:取消并 join 在飞批量 worker——闭包执行的是本插件 DLL 代码段,
    // shutdown/unloadAll 解映射前必须归零(ImageToPdfDialog 同纪律)。
    ~ConvertDialog() override;

    convert_engine::DevelopParams params() const;
    void setParams(const convert_engine::DevelopParams& p);

    QString selectedFormat() const;      // jpg / heic / tiff / dng
    int     selectedBitDepth() const;
    QString selectedColorSpace() const;
    int     quality() const;

    // 冲洗导出到指定路径（测试直连；按钮路径先弹文件对话框再调用）。
    Q_INVOKABLE bool exportTo(const QString& targetPath);
    // 批量冲洗目录内全部 RAW（设计稿"批量冲洗整个文件夹…"），返回 {成功,失败}。
    // 同步执行体(测试直连);按钮路径走 startBatchExport 异步同一执行体。
    QPair<int, int> batchExportToDir(const QString& outDir);
    // H5b(审查遗留):异步批量——RAW 全尺寸冲洗逐张秒级,同步循环会冻
    // GUI 线程。worker 串行逐文件,进度/完成经 queued 回 GUI;运行期批量
    // 键变「取消批量」、导出键禁用;单飞,运行中再调为 no-op。
    // Q_INVOKABLE:类型在插件 DLL 内,E2E 经元对象驱动(exportTo 同款)。
    Q_INVOKABLE void startBatchExport(const QString& outDir);
    bool batchRunningForTest() const { return m_batchRunning; }

protected:
    void resizeEvent(QResizeEvent* event) override;

signals:
    // H5b 观察点:done 从 1 起(第 done/total 张开始冲洗时发)。
    void batchProgress(int done, int total, const QString& name);
    void batchFinished(int okCount, int failCount, bool cancelled);

private:
    struct SliderRow {
        QSlider* slider = nullptr;
        QLabel*  value  = nullptr;
    };
    SliderRow addSliderRow(janus::uikit::EditSection* section, const QString& label,
                           const QString& objectName, int min, int max, int def);
    QWidget* buildPreviewPane();
    QWidget* buildParamsPane();
    QWidget* buildFooter();
    void buildBatchCard();
    void renderShown();                  // 当前视图按预览尺寸贴图
    QString recipeSummary() const;       // 「Adobe 标准 · 5200 K · 高光 −30」
    void showBatchCard(const QString& outDir, int total);
    void finishBatchCard(int ok, int fail, bool cancelled, const QStringList& failures);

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
    // H5b 批量执行体:纯数据入参(GUI 线程快照后按值下发,不触 widget),
    // worker 与同步路径共用;cancel 在 item 间与 load/develop/encode 阶段
    // 间轮询——**取消优先于计数**(阶段后先查令牌再记 ok/fail,取消项不
    // 算失败);cancelled 由 worker 自证(复核:完成槽读令牌会把「最后一
    // 张已完成才点取消」误报成已取消)。progress 可空(同步路径)。
    struct BatchOutcome {
        int  ok = 0;
        int  fail = 0;
        bool cancelled = false;
        QStringList processed;   // 已经处理过(成功或失败)的文件
        QStringList failures;    // 「名称 · 原因」
    };
    static BatchOutcome runBatch(
        const QStringList& entries, const QString& outDir,
        const QString& sourcePath, const QImage& sourceFallback,
        const convert_engine::DevelopParams& params, const QString& fmt,
        int bit, int quality, const QString& colorSpace,
        const std::shared_ptr<std::atomic<bool>>& cancel,
        const std::function<void(int, int, const QString&)>& progress);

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
    QStringList  m_colorSpaces;
    QWidget*     m_qualityRow = nullptr;
    QLabel*      m_outSize = nullptr;
    QLabel*      m_outDesc = nullptr;
    QPushButton* m_exportBtn = nullptr;   // H5b:批量运行期禁用
    QPushButton* m_batchBtn = nullptr;    // H5b:运行期变「取消批量」

    // H5b 批量 worker 态:自有池(析构 join,DLL 卸载安全)+ 取消令牌
    // (每次运行独立,worker 闭包共持)。
    QThreadPool m_batchPool;
    QFuture<BatchOutcome> m_batchFuture;
    std::shared_ptr<std::atomic<bool>> m_batchCancel;
    bool m_batchRunning = false;

    // 预览与直方图
    QLabel*  m_preview = nullptr;
    QImage   m_shown;                    // 当前视图(原图 / 对比 / 冲洗后)的预览图
    qint64   m_shownKey = 0;             // 已贴到预览上的那张图与尺寸(没变就不重缩)
    QSize    m_shownFor;
    QWidget* m_histogram = nullptr;
    QLabel*  m_clipShadow = nullptr;
    QLabel*  m_clipHighlight = nullptr;
    janus::uikit::CompareSegment* m_views = nullptr;
    int      m_viewMode = 1;             // 0=原图 1=对比 2=冲洗后
    janus::uikit::EditSegment* m_colorSpaceSeg = nullptr;
    janus::uikit::EditSegment* m_bitSeg = nullptr;
    janus::uikit::EditFooter* m_footer = nullptr;
    int      m_rawCount = 0;             // 所在文件夹里的 RAW 张数(批量冲洗的对象)

    // B9-05 批量冲洗进度卡
    QWidget* m_batchScrim = nullptr;
    QLabel*  m_batchLead = nullptr;
    QLabel*  m_batchInfo = nullptr;
    QWidget* m_batchBar = nullptr;
    QLabel*  m_batchLeft = nullptr;
    QLabel*  m_batchRight = nullptr;
    QLabel*  m_batchFailures = nullptr;
    QLabel*  m_batchNote = nullptr;
    QPushButton* m_batchClose = nullptr;
    QPushButton* m_batchSecondary = nullptr;
    QPushButton* m_batchPrimary = nullptr;
    QString  m_batchOutDir;
    QStringList m_batchProcessed;        // 本轮已处理的文件(取消后「继续剩下的」用)
    QString  m_batchReport;
    qint64   m_batchStartedMs = 0;
    void startBatchOn(const QStringList& entries, const QString& outDir);

    // 撤销/重做（参数快照栈）
    QVector<convert_engine::DevelopParams> m_undoStack;
    int  m_undoIndex = -1;
    bool m_restoring = false;

    QTimer* m_debounce = nullptr;
};
