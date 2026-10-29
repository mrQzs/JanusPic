#pragma once

#include "BatchEngine.h"

#include "janus/core/ImageMetadata.h"
#include "janus/plugin/ThemeTypes.h"

#include <QDialog>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QHash>
#include <QImage>
#include <QList>
#include <QSet>
#include <QStringList>
#include <QThreadPool>
#include <QVector>

#include <atomic>
#include <memory>

class QCheckBox;
class QFrame;
class QLabel;
class QLineEdit;
class QListWidget;
class QMenu;
class QToolButton;
class QProgressBar;
class QPushButton;
class QSlider;
class QStackedWidget;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;
class QCloseEvent;
class FolderWatch;

namespace janus::core {
class ICoreContext;
class IImageSourceRegistry;
}
namespace janus::ui {
class EditCard;
class EditSegment;
}

// P20 / B9-01..03 批处理工作台：三栏卡片（任务队列 | 处理流水线 | 输出设置 / 处理结果）+
// 底栏(状态点 · 进度 · 关闭 / 开始)。流水线复用跨插件服务（IResizeService/IFilterService/
// IWatermarkService/IFrameService/IAutoEnhanceService/IMattingService，缺席步骤降级）；
// 逐张事件循环推进，可取消；全部操作非破坏，仅写输出副本。B9-09:从文件浏览带入选中集合时
// 顶部出一条来源条,可在「浏览窗选中 / 当前文件夹」之间切换。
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
    // B9-09:输入来自文件浏览的选中集合(folder 为同文件夹全部图片,可切回去)。
    Q_INVOKABLE void setSource(const QStringList& selection, const QStringList& folder,
                               const QString& folderName);
    // B9-T1 流水线预设:存当前步骤与输出设置(同名版本 +1)/ 按名字载入。
    Q_INVOKABLE bool savePreset(const QString& name);
    Q_INVOKABLE bool loadPreset(const QString& name);
    // B9-T3 文件夹监控:冻结当前流水线和输出设置,之后新来的图片逐张处理。
    Q_INVOKABLE bool startWatch(const QString& dir);
    Q_INVOKABLE void stopWatch();
    Q_INVOKABLE bool watching() const;
    Q_INVOKABLE void setWatchStableMs(int ms);   // 测试把「稳定 3 秒」调短

private:
    enum class ItemState { Wait, Run, Done, Err, Skip, Cancelled };
    enum class WorkState { Done, Err, Skip, Cancelled };
    struct WorkResult {
        int index = -1;
        WorkState state = WorkState::Err;
        QString detail;
        QString output;          // 写出的文件(成功时)
    };
    struct PreviewResult {
        quint64 generation = 0;
        QString path;
        QImage before;
        QImage after;
        QSize sourceSize;
        janus::core::ImageMetadata metadata;
    };
    // 一张图的一次处理所需的全部输入(都是值,可以交给工作线程)。
    struct RunJob {
        int index = -1;
        QString path;
        int seq = 0;
        QVector<batch_engine::Step> steps;
        batch_engine::Services services;
        batch_engine::OutputSpec spec;
        QString commonRoot;
        bool keepSubdirs = false;
        janus::core::IImageSourceRegistry* sources = nullptr;
        std::shared_ptr<std::atomic_bool> cancelled;
        QString presetName;
    };
    static WorkResult runOne(RunJob job);
    struct QueueItem {
        QString   path;
        ItemState state = ItemState::Wait;
        QString   detail;
        QString   output;
        qint64    bytes = 0;
    };

    QWidget* buildQueueColumn();
    QWidget* buildPipelineColumn();
    QWidget* buildOutputColumn();
    QWidget* buildResultPage();
    QWidget* buildFooter();
    QWidget* buildSourceBar();
    QWidget* buildWatchBar();
    QWidget* buildWatchPage();
    bool prepareRun();   // 校验输出位置并冻结步骤 / 服务 / 输出设置(批量和监控共用)
    void setEditingLocked(bool locked);
    void watchNext();
    void logWatch(const QString& path, const QString& status, janus::plugin::ThemeToken tone);
    QList<batch_engine::PipelinePreset> storedPresets() const;
    void storePresets(const QList<batch_engine::PipelinePreset>& presets);
    void rebuildPresetMenu();
    void refreshPresetUi();
    void applyOutputSettings(const batch_engine::OutputSpec& spec);
    // B9-T2 任务日志与恢复
    QString journalPath() const;
    void writeJournal();
    void offerRecovery();
    void resumeFrom(const batch_engine::RunJournal& journal, const QStringList& paths);

    void replaceQueue(const QStringList& paths);
    void refreshQueueFoot();
    void refreshQueueRow(int index);
    void refreshPipelineList();
    void schedulePreview();        // 片9:debounce 后重算效果预览
    void updateEffectPreview();    // 片9:原图→输出 对比条
    void refreshNamePreview();
    void refreshFooterIdle();
    void refreshOutputValidity();
    void requestVisibleThumbnails();   // 只解码队列里看得见的行
    void showSettings();               // 右栏回到「输出设置」
    void showResult();                 // 右栏换成「处理结果」
    void addStep(batch_engine::StepType type);
    void moveStep(int index, int delta);
    void setFormat(const QString& id);
    batch_engine::OutputSpec outputSpec() const;
    batch_engine::Services services() const;
    void processNext();
    void consumeResult(const WorkResult& result);
    void finishRun();
    void cancelRun();
    void publishProgress();   // B2-10:告诉主窗口这一批跑到哪了(topics::kTaskProgress)
    QString reportText() const;

protected:
    void closeEvent(QCloseEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:

    janus::core::ICoreContext* m_ctx = nullptr;

    QVector<QueueItem>              m_queue;
    QVector<batch_engine::Step>     m_steps;

    // 来源条(B9-09)
    QFrame*      m_sourceBar = nullptr;
    QLabel*      m_sourceTitle = nullptr;
    QLabel*      m_sourceSub = nullptr;
    janus::ui::EditSegment* m_sourceSeg = nullptr;
    QStringList  m_selectionPaths;
    QStringList  m_folderPaths;
    QString      m_folderName;

    // 队列列
    QTreeWidget* m_queueList = nullptr;
    QLabel*      m_queueCountBadge = nullptr;
    QLabel*      m_queueFoot = nullptr;
    QPushButton* m_addFiles = nullptr;
    QPushButton* m_clearFiles = nullptr;
    QThreadPool  m_thumbPool;
    QHash<QString, QImage> m_thumbs;
    QSet<QString> m_thumbPending;
    QList<QFutureWatcherBase*> m_thumbWatchers;
    std::shared_ptr<std::atomic_bool> m_thumbCancel;
    QTimer*      m_thumbTimer = nullptr;

    // 流水线列
    QWidget*     m_pipeColumn = nullptr;
    QListWidget* m_pipeList = nullptr;
    QLabel*      m_pipeBadge = nullptr;
    QPushButton* m_addOp = nullptr;
    QToolButton* m_presetBtn = nullptr;       // B9-T1 预设下拉
    QMenu*       m_presetMenu = nullptr;
    QFrame*      m_presetWarn = nullptr;      // 载入的预设里有跑不了的步骤
    QLabel*      m_presetWarnText = nullptr;
    QString      m_presetName;                // 当前载入 / 刚存的预设,空 = 没有
    int          m_presetVersion = 0;
    batch_engine::RunJournal m_journal;       // B9-T2 本次运行的日志(跑完删)
    bool         m_recoveryOffered = false;
    QLabel*      m_previewBefore = nullptr;   // 片9:效果预览 原图
    QLabel*      m_previewAfter  = nullptr;   // 片9:效果预览 输出
    QLabel*      m_previewInfo   = nullptr;
    QTimer*      m_previewTimer  = nullptr;   // 片9:debounce
    QString      m_previewMetaPath;           // 片9:metadata 缓存键
    janus::core::ImageMetadata m_previewMeta; // 片9:按 path 缓存的 EXIF
    QThreadPool m_previewPool;
    QList<QFutureWatcher<PreviewResult>*> m_previewWatchers;
    std::shared_ptr<std::atomic<quint64>> m_previewGeneration;

    // 输出列 / 结果
    QStackedWidget* m_rightStack = nullptr;
    QWidget*   m_settingsPage = nullptr;
    QLineEdit* m_outDir = nullptr;
    QLabel*    m_outDirError = nullptr;
    QCheckBox* m_keepSubdirs = nullptr;
    QLineEdit* m_nameTemplate = nullptr;
    QLabel*    m_namePreview = nullptr;
    QVector<janus::ui::EditCard*> m_fmtCards;
    QString    m_fmt = QStringLiteral("jpg");
    QWidget*   m_qualityRow = nullptr;
    QSlider*   m_quality = nullptr;
    janus::ui::EditSegment* m_conflictSeg = nullptr;
    QCheckBox* m_keepExif = nullptr;
    QCheckBox* m_stripGps = nullptr;
    QCheckBox* m_toSrgb = nullptr;
    QCheckBox* m_openWhenDone = nullptr;
    QLabel*    m_kpiOk = nullptr;
    QLabel*    m_kpiSkip = nullptr;
    QLabel*    m_kpiFail = nullptr;
    QLabel*    m_problems = nullptr;
    QLabel*    m_resultInfo = nullptr;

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
    int           m_runDone = 0;          // 已处理完的张数(含失败 / 跳过)
    int           m_runEtaSeconds = -1;   // 按平均耗时外推的剩余秒数,未知为 -1
    QString       m_runCurrent;           // 正在处理的文件名
    int           m_seq = 0;
    qint64        m_lastRunMs = 0;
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

    // B9-T3 文件夹监控
    FolderWatch*  m_watch = nullptr;
    QFrame*       m_watchBar = nullptr;
    QWidget*      m_watchPage = nullptr;
    QLabel*       m_watchDot = nullptr;
    QLabel*       m_watchState = nullptr;
    QLabel*       m_watchPaths = nullptr;
    QPushButton*  m_watchPause = nullptr;
    QTreeWidget*  m_watchLog = nullptr;
    QPushButton*  m_watchBtn = nullptr;
    QStringList   m_watchQueue;
    bool          m_watchBusy = false;
    int           m_watchDone = 0;
    QFutureWatcher<WorkResult>* m_watchWatcher = nullptr;
};
