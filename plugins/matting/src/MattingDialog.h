#pragma once

#include "janus/plugin/IMattingService.h"
#include "MattingModelEngine.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>
#include <QPointF>
#include <QSize>
#include <QThreadPool>
#include <QVector>

#include <atomic>
#include <memory>

class QButtonGroup;
class QCheckBox;
class QCloseEvent;
class QComboBox;
class QLabel;
class QPushButton;
class QTimer;
class QWidget;

namespace janus::uikit {
class CompareSegment;
class EditCard;
class EditFooter;
class EditPanel;
class JanusSlider;
class ModelPrepCard;
class StageBanner;
}
namespace janus::ai { struct InstallProgress; }

namespace matting {

class MattingCanvas;

// Local background-removal workbench. Preview work runs against a
// bounded proxy while accepting the dialog always renders the full-resolution
// source.  The caller owns document validation and applies resultImage().
class MattingDialog final : public QDialog {
    Q_OBJECT
public:
    explicit MattingDialog(const QImage& source, QWidget* parent = nullptr);
    ~MattingDialog() override;

    QImage resultImage() const { return m_resultImage; }
    janus::plugin::IMattingService::Options options() const;
    bool saveAsRequested() const { return m_saveAsRequested; }   // 底栏「应用并另存为…」

public slots:
    void reject() override;

protected:
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void applyTheme();
    enum class JobKind { Preview, FullResolution, ModelInstall };
    struct WorkResult {
        quint64 generation = 0;
        JobKind kind = JobKind::Preview;
        QImage previewSource;
        QImage image;
        QString error;
        QColor sampledBackground;
        qreal previewScale = 1.0;
        int previewFeatherRadius = 0;
        bool cancelled = false;
        bool failed = false;
        int failure = 0;   // janus::ai::Failure(安装失败的大类)
    };

    void buildUi();
    void changeMode(int modeId);
    void selectMode(int modeId);
    void updateModelStatus();
    void installModel();
    void pollInstall();
    void resetParameters();
    void setViewMode(int mode);
    void armBackgroundPicker();
    void useAutomaticSample();
    void acceptBackgroundSample(const QPointF& normalizedPoint);
    void chooseOutputPreset(int preset);
    void updateSampleSwatch();
    void updateOutputSwatches();

    void schedulePreview();
    void startPreview();
    void startWork(JobKind kind, const QImage& input,
                   const janus::plugin::IMattingService::Options& options,
                   quint64 generation, const QSize& fullSourceSize);
    void finishWork();
    void applyFullResolution();
    void setPreview(const QImage& transparentResult);
    void setBusy(bool busy, bool applying = false);
    void beginClose();
    void requestClose();

    QImage m_source;
    QImage m_previewSource;
    QImage m_previewResult;
    QImage m_resultImage;

    MattingCanvas* m_canvas = nullptr;
    QWidget* m_controlsPanel = nullptr;
    QWidget* m_classicControls = nullptr;
    // B7-01 / B7-04:模式卡、模型准备块、取样与边缘两节、画布胶囊与处理状态条。
    QWidget* m_modeHost = nullptr;
    QButtonGroup* m_modeGroup = nullptr;
    QVector<janus::uikit::EditCard*> m_modeCards;
    QWidget* m_modelSection = nullptr;
    QWidget* m_sampleSection = nullptr;
    QWidget* m_edgeSection = nullptr;
    janus::uikit::EditPanel* m_panel = nullptr;
    janus::uikit::ModelPrepCard* m_modelCard = nullptr;
    janus::uikit::CompareSegment* m_views = nullptr;
    janus::uikit::StageBanner* m_banner = nullptr;
    janus::uikit::EditFooter* m_footer = nullptr;
    QString m_modelMessage;
    QPushButton* m_installModel = nullptr;
    QButtonGroup* m_sampleGroup = nullptr;
    QButtonGroup* m_outputGroup = nullptr;
    QPushButton* m_autoSample = nullptr;
    QPushButton* m_pickSample = nullptr;
    QPushButton* m_sampleSwatch = nullptr;
    janus::uikit::JanusSlider* m_tolerance = nullptr;
    janus::uikit::JanusSlider* m_feather = nullptr;
    QLabel* m_toleranceValue = nullptr;
    QLabel* m_featherValue = nullptr;
    QCheckBox* m_decontaminate = nullptr;
    QCheckBox* m_invert = nullptr;
    QPushButton* m_customOutput = nullptr;
    QLabel* m_status = nullptr;
    QPushButton* m_apply = nullptr;
    QPushButton* m_saveAs = nullptr;
    QPushButton* m_cancel = nullptr;
    QTimer* m_debounce = nullptr;
    QTimer* m_installPoll = nullptr;
    std::shared_ptr<janus::ai::InstallProgress> m_installProgress;
    bool m_installing = false;
    bool m_saveAsRequested = false;
    QFutureWatcher<WorkResult>* m_watcher = nullptr;

    QThreadPool m_workerPool;
    std::shared_ptr<std::atomic_bool> m_jobCancel;
    quint64 m_generation = 0;
    bool m_running = false;
    bool m_pendingPreview = false;
    bool m_previewValid = false;
    bool m_applying = false;
    bool m_closing = false;
    bool m_applyingTheme = false;
    bool m_pickArmed = false;
    bool m_modelAvailable = true;
    model::Mode m_mode = model::Mode::Classic;
    int m_outputPreset = 0;
    QColor m_sampleColor = Qt::white;
    QColor m_detectedColor;
    QColor m_backgroundColor = Qt::white;
};

}  // namespace matting
