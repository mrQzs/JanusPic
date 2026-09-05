#pragma once

#include "BatchEngine.h"

#include "janus/core/ImageMetadata.h"

#include <QDialog>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QList>
#include <QStringList>
#include <QThreadPool>
#include <QVector>

#include <atomic>
#include <memory>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QPushButton;
class QSlider;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;
class QCloseEvent;

namespace janus::core {
class ICoreContext;
class IImageSourceRegistry;
}

// P20 批处理工作台：三栏（任务队列 | 处理流水线 | 输出设置）+ 底部进度。
// 流水线复用跨插件服务（IResizeService/IFilterService/IWatermarkService/
// IFrameService/IAutoEnhanceService/IMattingService，缺席步骤降级）；逐张事件循环推进，
// 可取消；全部操作非破坏，仅写输出副本。
class BatchDialog final : public QDialog {
    Q_OBJECT
public:
    explicit BatchDialog(janus::core::ICoreContext* ctx, QWidget* parent = nullptr);
    ~BatchDialog() override;

    // 测试直连入口（运行时按钮路径弹文件对话框）。
    Q_INVOKABLE void addFiles(const QStringList& paths);
    Q_INVOKABLE void setOutputDir(const QString& dir);
    Q_INVOKABLE void startProcessing();
    Q_INVOKABLE int  queueCount() const;

private:
    enum class ItemState { Wait, Run, Done, Err, Skip, Cancelled };
    enum class WorkState { Done, Err, Skip, Cancelled };
    struct WorkResult {
        int index = -1;
        WorkState state = WorkState::Err;
        QString detail;
    };
    struct PreviewResult {
        quint64 generation = 0;
        QString path;
        QImage before;
        QImage after;
        janus::core::ImageMetadata metadata;
    };
    struct QueueItem {
        QString   path;
        ItemState state = ItemState::Wait;
        QString   detail;
        qint64    bytes = 0;
    };

    QWidget* buildQueueColumn();
    QWidget* buildPipelineColumn();
    QWidget* buildOutputColumn();
    QWidget* buildFooter();

    void refreshQueueFoot();
    void refreshQueueRow(int index);
    void refreshPipelineList();
    void schedulePreview();        // 片9:debounce 后重算效果预览
    void updateEffectPreview();    // 片9:原图→输出 对比条
    void refreshNamePreview();
    void refreshFooterIdle();
    void addStep(batch_engine::StepType type);
    batch_engine::OutputSpec outputSpec() const;
    batch_engine::Services services() const;
    void processNext();
    void consumeResult(const WorkResult& result);
    void finishRun();
    void cancelRun();

protected:
    void closeEvent(QCloseEvent* event) override;

private:

    janus::core::ICoreContext* m_ctx = nullptr;

    QVector<QueueItem>              m_queue;
    QVector<batch_engine::Step>     m_steps;

    // 队列列
    QTreeWidget* m_queueList = nullptr;
    QLabel*      m_queueCountBadge = nullptr;
    QLabel*      m_queueFoot = nullptr;

    // 流水线列
    QListWidget* m_pipeList = nullptr;
    QLabel*      m_pipeBadge = nullptr;
    QLabel*      m_previewBefore = nullptr;   // 片9:效果预览 原图
    QLabel*      m_previewAfter  = nullptr;   // 片9:效果预览 输出
    QTimer*      m_previewTimer  = nullptr;   // 片9:debounce
    QString      m_previewMetaPath;           // 片9:metadata 缓存键
    janus::core::ImageMetadata m_previewMeta; // 片9:按 path 缓存的 EXIF
    QThreadPool m_previewPool;
    QList<QFutureWatcher<PreviewResult>*> m_previewWatchers;
    std::shared_ptr<std::atomic<quint64>> m_previewGeneration;

    // 输出列
    QLineEdit* m_outDir = nullptr;
    QCheckBox* m_keepSubdirs = nullptr;
    QLineEdit* m_nameTemplate = nullptr;
    QLabel*    m_namePreview = nullptr;
    QVector<QPushButton*> m_fmtCards;
    QString    m_fmt = QStringLiteral("jpg");
    QWidget*   m_qualityRow = nullptr;
    QSlider*   m_quality = nullptr;
    QVector<QPushButton*> m_conflictSeg;
    int        m_conflict = 2;   // 0 覆盖 1 跳过 2 自动改名（设计默认）
    QCheckBox* m_keepExif = nullptr;
    QCheckBox* m_stripGps = nullptr;
    QCheckBox* m_toSrgb = nullptr;
    QCheckBox* m_openWhenDone = nullptr;

    // 底栏
    QLabel*       m_statusDot = nullptr;
    QLabel*       m_statusText = nullptr;
    QLabel*       m_etaText = nullptr;
    QProgressBar* m_progress = nullptr;
    QPushButton*  m_startBtn = nullptr;
    QPushButton*  m_cancelBtn = nullptr;

    // 运行态
    bool          m_running = false;
    bool          m_cancelRequested = false;
    bool          m_closeWhenIdle = false;
    int           m_cursor = 0;
    int           m_okCount = 0, m_skipCount = 0, m_failCount = 0;
    int           m_seq = 0;
    QElapsedTimer m_elapsed;

    // 一张一张处理以保持输出命名/冲突语义确定，同时把整条重活链移出 GUI。
    QThreadPool m_workerPool;
    QFutureWatcher<WorkResult>* m_workWatcher = nullptr;
    std::shared_ptr<std::atomic_bool> m_cancelFlag;
    QVector<batch_engine::Step> m_runSteps;
    batch_engine::Services m_runServices;
    batch_engine::OutputSpec m_runSpec;
    bool m_runKeepSubdirs = false;
    QString m_runCommonRoot;
    janus::core::IImageSourceRegistry* m_runSources = nullptr;
};
