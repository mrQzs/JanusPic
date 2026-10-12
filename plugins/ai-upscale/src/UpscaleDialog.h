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
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QTimer;

namespace upscale {

class UpscaleCanvas;

class UpscaleDialog final : public QDialog {
    Q_OBJECT
public:
    using CommitHandler = std::function<bool(const QImage&)>;

    explicit UpscaleDialog(const QImage& source, QWidget* parent = nullptr);
    ~UpscaleDialog() override;
    void setCommitHandler(CommitHandler handler);
    QImage resultImage() const { return m_result; }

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
    QWidget* m_controls = nullptr;
    QComboBox* m_scale = nullptr;
    QLabel* m_dimensions = nullptr;
    QLabel* m_memory = nullptr;
    QLabel* m_modelStatus = nullptr;
    QLabel* m_description = nullptr;
    QLabel* m_status = nullptr;
    QPushButton* m_originalView = nullptr;
    QPushButton* m_resultView = nullptr;
    QPushButton* m_install = nullptr;
    QPushButton* m_apply = nullptr;
    QPushButton* m_cancelButton = nullptr;
    QProgressBar* m_progressBar = nullptr;
    QTimer* m_debounce = nullptr;
    QTimer* m_progressTimer = nullptr;
    QFutureWatcher<WorkResult>* m_watcher = nullptr;
    QThreadPool m_pool;
    std::shared_ptr<std::atomic_bool> m_cancel;
    std::shared_ptr<Progress> m_progress;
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
    QString m_planError;
};

} // namespace upscale
