#pragma once

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>
#include <QThreadPool>

#include <atomic>
#include <functional>
#include <memory>

class QLabel;
class QProgressBar;
class QPushButton;
class QSpinBox;

namespace inpaint {

class InpaintCanvas;

class InpaintDialog final : public QDialog {
    Q_OBJECT
public:
    using CommitHandler = std::function<bool(const QImage&)>;
    explicit InpaintDialog(const QImage& source, QWidget* parent = nullptr);
    ~InpaintDialog() override;
    void setCommitHandler(CommitHandler handler);
    QImage resultImage() const { return m_result; }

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
    };
    void buildUi();
    void refreshModel();
    void refreshPlan();
    void invalidatePreview();
    void updateControls();
    void startJob(Job kind);
    void finishJob();
    void apply();
    void beginClose();

    QImage m_source;
    QImage m_result;
    CommitHandler m_commit;
    InpaintCanvas* m_canvas = nullptr;
    QPushButton* m_brush = nullptr;
    QPushButton* m_erase = nullptr;
    QPushButton* m_undo = nullptr;
    QPushButton* m_redo = nullptr;
    QPushButton* m_clear = nullptr;
    QSpinBox* m_diameter = nullptr;
    QPushButton* m_maskView = nullptr;
    QPushButton* m_originalView = nullptr;
    QPushButton* m_resultView = nullptr;
    QPushButton* m_install = nullptr;
    QPushButton* m_preview = nullptr;
    QPushButton* m_apply = nullptr;
    QPushButton* m_stop = nullptr;
    QLabel* m_modelStatus = nullptr;
    QLabel* m_description = nullptr;
    QLabel* m_planLabel = nullptr;
    QLabel* m_status = nullptr;
    QLabel* m_zoomLabel = nullptr;
    QProgressBar* m_progress = nullptr;
    QFutureWatcher<WorkResult>* m_watcher = nullptr;
    QThreadPool m_pool;
    std::shared_ptr<std::atomic_bool> m_cancel;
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
};

} // namespace inpaint
