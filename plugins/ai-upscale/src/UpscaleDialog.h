#pragma once

#include "UpscaleEngine.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>
#include <QRect>
#include <QThreadPool>

#include <atomic>
#include <functional>
#include <memory>

class QCloseEvent;
class QLabel;
class QPushButton;
class QTimer;

namespace janus::uikit {
class CompareSegment;
class EditFooter;
class EditNote;
class EditPanel;
class EditSegment;
class ModelPrepCard;
class StageBanner;
}

namespace upscale {

class UpscaleCanvas;

// B7-02 AI 超分辨率(T2 工作台 + T6 模型准备块):画布显示整张图并虚线框出中心局部,
// 右上角放大镜按「原图 / 对比 / 结果」显示局部预览;右栏模型、倍率、输出读数;
// 整图处理在画布底部状态条里显示分块进度,可停止(停止后保留原图)。
class UpscaleDialog final : public QDialog {
    Q_OBJECT
public:
    using CommitHandler = std::function<bool(const QImage&)>;

    explicit UpscaleDialog(const QImage& source, QWidget* parent = nullptr);
    ~UpscaleDialog() override;
    void setCommitHandler(CommitHandler handler);
    QImage resultImage() const { return m_result; }
    bool saveAsRequested() const { return m_saveAsRequested; }   // 底栏「应用并另存为…」

public slots:
    void reject() override;

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    enum class Job { Preview, Apply, Install };
    struct WorkResult {
        Job kind = Job::Preview;
        quint64 generation = 0;
        QImage originalPreview;
        QImage image;
        QString error;
        bool cancelled = false;
        int failure = 0;   // janus::ai::Failure
    };

    void buildUi();
    Options options() const;
    void refreshModel();
    void refreshPlan();
    void schedulePreview();
    void startPreview();
    void startJob(Job kind);
    void finishJob();
    void updateProgress();
    void apply();
    void installModel();
    void setBusy(bool busy, bool exclusive = false);
    void beginClose();

    QImage m_source;
    QImage m_result;
    QRect m_previewRect;
    QRect m_contextRect;
    CommitHandler m_commit;
    UpscaleCanvas* m_canvas = nullptr;
    janus::uikit::EditPanel* m_controls = nullptr;
    janus::uikit::EditSegment* m_scale = nullptr;
    janus::uikit::ModelPrepCard* m_modelCard = nullptr;
    janus::uikit::CompareSegment* m_views = nullptr;
    janus::uikit::StageBanner* m_banner = nullptr;
    janus::uikit::EditFooter* m_footer = nullptr;
    QLabel* m_dimensions = nullptr;
    QLabel* m_memory = nullptr;
    QString m_modelMessage;
    QLabel* m_status = nullptr;
    QPushButton* m_install = nullptr;
    QPushButton* m_apply = nullptr;
    QPushButton* m_saveAs = nullptr;
    QPushButton* m_cancelButton = nullptr;
    QTimer* m_debounce = nullptr;
    QTimer* m_progressTimer = nullptr;
    QFutureWatcher<WorkResult>* m_watcher = nullptr;
    QThreadPool m_pool;
    std::shared_ptr<std::atomic_bool> m_cancel;
    std::shared_ptr<Progress> m_progress;
    std::shared_ptr<janus::ai::InstallProgress> m_installProgress;
    quint64 m_generation = 0;
    Job m_job = Job::Preview;
    bool m_running = false;
    bool m_pendingPreview = false;
    bool m_previewReady = false;
    bool m_available = false;
    bool m_planAllowed = false;
    bool m_exclusive = false;
    bool m_closing = false;
    bool m_documentChanged = false;
    bool m_saveAsRequested = false;
    QString m_planError;
};

} // namespace upscale
