#pragma once

#include "BatchJournalCoordinator.h"
#include "BatchTypes.h"

#include <QDialog>
#include <QList>
#include <QStringList>
#include <QVector>

class BatchPreviewController;
class BatchRunCoordinator;
class BatchThumbLoader;
class BatchWatchCoordinator;
class QCheckBox;
class QCloseEvent;
class QFrame;
class QLabel;
class QLineEdit;
class QListWidget;
class QMenu;
class QProgressBar;
class QPushButton;
class QSlider;
class QStackedWidget;
class QToolButton;
class QTreeWidget;

namespace janus::core {
class ICoreContext;
}
namespace janus::uikit {
class EditCard;
class EditSegment;
}

class BatchDialog final : public QDialog {
    Q_OBJECT
public:
    explicit BatchDialog(janus::core::ICoreContext* ctx, QWidget* parent = nullptr);
    ~BatchDialog() override;

    Q_INVOKABLE void addFiles(const QStringList& paths);
    Q_INVOKABLE void setOutputDir(const QString& dir);
    Q_INVOKABLE void startProcessing();
    Q_INVOKABLE int  queueCount() const;
    Q_INVOKABLE void setSource(const QStringList& selection, const QStringList& folder,
                               const QString& folderName);
    Q_INVOKABLE bool savePreset(const QString& name);
    Q_INVOKABLE bool loadPreset(const QString& name);
    Q_INVOKABLE bool startWatch(const QString& dir);
    Q_INVOKABLE void stopWatch();
    Q_INVOKABLE bool watching() const;
    Q_INVOKABLE void setWatchStableMs(int ms);

private:
    QWidget* buildQueueColumn();
    QWidget* buildPipelineColumn();
    QWidget* buildOutputColumn();
    QWidget* buildResultPage();
    QWidget* buildFooter();
    QWidget* buildSourceBar();

    bool prepareRun();
    void setEditingLocked(bool locked);
    QList<batch_engine::PipelinePreset> storedPresets() const;
    void storePresets(const QList<batch_engine::PipelinePreset>& presets);
    void rebuildPresetMenu();
    void refreshPresetUi();
    void applyOutputSettings(const batch_engine::OutputSpec& spec);
    void resumeFrom(const batch_engine::RunJournal& journal, const QStringList& paths);

    void replaceQueue(const QStringList& paths);
    void refreshQueueFoot();
    void refreshQueueRow(int index);
    void refreshPipelineList();
    void schedulePreview();
    void updateEffectPreview();
    void applyPreviewResult(const batch_internal::PreviewResult& result,
                            const QVector<batch_engine::Step>& steps);
    void refreshNamePreview();
    void refreshFooterIdle();
    void refreshOutputValidity();
    void requestVisibleThumbnails();
    void showSettings();
    void showResult();
    void addStep(batch_engine::StepType type);
    void moveStep(int index, int delta);
    void setFormat(const QString& id);
    batch_engine::OutputSpec outputSpec() const;
    batch_engine::Services services() const;
    void processNext();
    void consumeResult(const batch_internal::WorkResult& result);
    void finishRun();
    void cancelRun();
    void checkCloseWhenIdle();
    void publishProgress();
    QString reportText() const;
    void applyTheme();

protected:
    void closeEvent(QCloseEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    janus::core::ICoreContext* m_ctx = nullptr;

    QVector<batch_internal::QueueItem> m_queue;
    QVector<batch_engine::Step> m_steps;

    BatchThumbLoader* m_thumbLoader = nullptr;
    BatchPreviewController* m_previewCtrl = nullptr;
    BatchRunCoordinator* m_run = nullptr;
    BatchWatchCoordinator* m_watchCtrl = nullptr;
    BatchJournalCoordinator m_journal;

    QFrame*      m_sourceBar = nullptr;
    QLabel*      m_sourceIcon = nullptr;
    QLabel*      m_sourceTitle = nullptr;
    QLabel*      m_sourceSub = nullptr;
    janus::uikit::EditSegment* m_sourceSeg = nullptr;
    QStringList  m_selectionPaths;
    QStringList  m_folderPaths;
    QString      m_folderName;

    QTreeWidget* m_queueList = nullptr;
    QLabel*      m_queueCountBadge = nullptr;
    QLabel*      m_queueFoot = nullptr;
    QPushButton* m_addFiles = nullptr;
    QPushButton* m_clearFiles = nullptr;

    QWidget*     m_pipeColumn = nullptr;
    QListWidget* m_pipeList = nullptr;
    QLabel*      m_pipeBadge = nullptr;
    QPushButton* m_addOp = nullptr;
    QToolButton* m_presetBtn = nullptr;
    QMenu*       m_presetMenu = nullptr;
    QFrame*      m_presetWarn = nullptr;
    QLabel*      m_presetWarnText = nullptr;
    QString      m_presetName;
    int          m_presetVersion = 0;

    QLabel*      m_previewBefore = nullptr;
    QLabel*      m_previewAfter  = nullptr;
    QLabel*      m_previewInfo   = nullptr;

    QStackedWidget* m_rightStack = nullptr;
    QWidget*   m_settingsPage = nullptr;
    QLineEdit* m_outDir = nullptr;
    QLabel*    m_outDirError = nullptr;
    QCheckBox* m_keepSubdirs = nullptr;
    QLineEdit* m_nameTemplate = nullptr;
    QLabel*    m_namePreview = nullptr;
    QVector<janus::uikit::EditCard*> m_fmtCards;
    QString    m_fmt = QStringLiteral("jpg");
    QWidget*   m_qualityRow = nullptr;
    QSlider*   m_quality = nullptr;
    janus::uikit::EditSegment* m_conflictSeg = nullptr;
    QCheckBox* m_keepExif = nullptr;
    QCheckBox* m_stripGps = nullptr;
    QCheckBox* m_toSrgb = nullptr;
    QCheckBox* m_openWhenDone = nullptr;
    QLabel*    m_kpiOk = nullptr;
    QLabel*    m_kpiSkip = nullptr;
    QLabel*    m_kpiFail = nullptr;
    QLabel*    m_problems = nullptr;
    QLabel*    m_resultInfo = nullptr;

    QLabel*       m_statusDot = nullptr;
    QLabel*       m_statusText = nullptr;
    QLabel*       m_etaText = nullptr;
    QProgressBar* m_progress = nullptr;
    QPushButton*  m_startBtn = nullptr;
    QPushButton*  m_cancelBtn = nullptr;
    QPushButton*  m_watchBtn = nullptr;

    bool          m_closeWhenIdle = false;
    bool          m_applyingTheme = false;
};
