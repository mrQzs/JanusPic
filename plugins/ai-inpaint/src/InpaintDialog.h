#pragma once

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>
#include <QThreadPool>

#include <atomic>
#include <functional>
#include <memory>

class QLabel;
class QPushButton;
class QSlider;
class QTimer;

namespace janus::ai { struct InstallProgress; }
namespace janus::uikit {
class CompareSegment;
class EditFooter;
class EditPanel;
class EditSegment;
class ModelPrepCard;
class StageBanner;
}

namespace inpaint {

class InpaintCanvas;

// B7-03 AI 消除(T2 工作台 + T6 模型准备块):画布上涂抹要消除的区域(滚轮缩放、空格或
// 中键平移),「选区 / 原图 / 结果」三种视图;右栏模型、选区工具与笔径、预览消除;
// 处理中在画布底部状态条显示,可停止。
class InpaintDialog final : public QDialog {
    Q_OBJECT
public:
    using CommitHandler = std::function<bool(const QImage&)>;
    explicit InpaintDialog(const QImage& source, QWidget* parent = nullptr);
    ~InpaintDialog() override;
    void setCommitHandler(CommitHandler handler);
    QImage resultImage() const { return m_result; }
    bool saveAsRequested() const { return m_saveAsRequested; }   // 底栏「应用并另存为…」

public slots:
    void reject() override;

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    enum class Job { Preview, Install };
    struct WorkResult {
        Job kind = Job::Preview;
        quint64 generation = 0;
        QImage image;
        QString error;
        bool cancelled = false;
        int failure = 0;   // janus::ai::Failure
    };
    void buildUi();
    void refreshModel();
    void refreshPlan();
    void invalidatePreview();
    void updateControls();
    void startJob(Job kind);
    void finishJob();
    void pollInstall();
    void apply();
    void beginClose();

    QImage m_source;
    QImage m_result;
    CommitHandler m_commit;
    InpaintCanvas* m_canvas = nullptr;
    janus::uikit::EditPanel* m_panel = nullptr;
    janus::uikit::EditSegment* m_tool = nullptr;
    janus::uikit::ModelPrepCard* m_modelCard = nullptr;
    janus::uikit::CompareSegment* m_views = nullptr;
    janus::uikit::StageBanner* m_banner = nullptr;
    janus::uikit::EditFooter* m_footer = nullptr;
    QPushButton* m_brush = nullptr;
    QPushButton* m_erase = nullptr;
    QPushButton* m_undo = nullptr;
    QPushButton* m_redo = nullptr;
    QPushButton* m_clear = nullptr;
    QSlider* m_diameter = nullptr;
    QLabel* m_diameterValue = nullptr;
    QPushButton* m_maskView = nullptr;
    QPushButton* m_originalView = nullptr;
    QPushButton* m_resultView = nullptr;
    QPushButton* m_install = nullptr;
    QPushButton* m_preview = nullptr;
    QPushButton* m_apply = nullptr;
    QPushButton* m_saveAs = nullptr;
    QPushButton* m_stop = nullptr;
    QString m_modelMessage;
    QLabel* m_planLabel = nullptr;
    QLabel* m_status = nullptr;
    QLabel* m_zoomLabel = nullptr;
    QTimer* m_installPoll = nullptr;
    QFutureWatcher<WorkResult>* m_watcher = nullptr;
    QThreadPool m_pool;
    std::shared_ptr<std::atomic_bool> m_cancel;
    std::shared_ptr<janus::ai::InstallProgress> m_installProgress;
    quint64 m_generation = 0;
    quint64 m_previewGeneration = 0;
    Job m_job = Job::Preview;
    bool m_sourceAllowed = false;
    bool m_planAllowed = false;
    bool m_available = false;
    bool m_running = false;
    bool m_ready = false;
    bool m_closing = false;
    bool m_documentChanged = false;
    bool m_saveAsRequested = false;
};

} // namespace inpaint
