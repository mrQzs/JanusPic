#pragma once

#include "janus/core/ScreenshotLibraryStore.h"
#include "janus/plugin/EventBus.h"
#include "janus/ui/janus_ui_export.h"

#include <QHash>
#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include <atomic>
#include <memory>
#include <thread>

class QCloseEvent;
class QComboBox;
class QEvent;
class QLabel;
class QLineEdit;
class QListWidget;
class QMimeData;
class QPushButton;
class QShowEvent;
class QStackedWidget;
class QTimer;
class QToolButton;

namespace janus::core {
class ICoreContext;
}

namespace janus::uikit {
class PinWindow;
class VectorAnnotationDoc;
}

namespace janus::ui {

class JANUS_UI_API ScreenshotLibraryWindow final : public QWidget {
    Q_OBJECT
public:
    explicit ScreenshotLibraryWindow(janus::core::ICoreContext* ctx,
                                     const QString& libraryRootOverride = {},
                                     QWidget* parent = nullptr);
    ~ScreenshotLibraryWindow() override;

    QString libraryRootDir() const;
    QString databasePath() const;

    void refreshLibrary();
    int  visibleRecordCount() const noexcept { return int(m_records.size()); }
    const QVector<janus::core::ScreenshotRecord>& visibleRecords() const noexcept { return m_records; }
    QVector<janus::core::ScreenshotRecord> selectedRecords() const;

    void selectAllRecords();
    bool selectRecordById(qint64 id);
    bool locateRecord(qint64 recordId, const QString& origPath = {});
    void openSelectedInViewer();
    janus::uikit::PinWindow* pinSelectedRecord();
    bool applyVectorAnnotationToRecord(qint64 id,
                                       const janus::uikit::VectorAnnotationDoc& doc,
                                       QString* errorOut = nullptr);
    bool openInlineAnnotationEditorForSelected();
    bool togglePinSelected();
    bool copySelectedToClipboard();
    bool editTagsForSelected(const QString& newTags);
    int  exportSelectedAsPngToDir(const QString& targetDir, QString* errorOut = nullptr);
    bool exportSingleRecordToFile(qint64 id, const QString& targetPath, QString* errorOut = nullptr);
    int  deleteSelectedRecords(bool removeDiskFiles = true);
    janus::core::ScreenshotCleanupResult runRetentionCleanup(QString* errorOut = nullptr);

    // Materializes lossless .png files for external drag-out (FM-10).
    std::unique_ptr<QMimeData> buildSelectionDragMimeData() const;

    void setSkipConfirmForTest(bool skip) noexcept { m_skipConfirm = skip; }
    void setDisplayLimitForTest(int limit) noexcept { m_displayLimit = limit; }
    int  displayLimit() const noexcept { return m_displayLimit; }
    bool recoveredFromCorruption() const noexcept { return m_recoveredFromCorruption; }

    QLineEdit*   searchEdit() const noexcept { return m_searchEdit; }
    QComboBox*   appCombo() const noexcept { return m_appCombo; }
    QComboBox*   formatCombo() const noexcept { return m_formatCombo; }
    QToolButton* pinnedOnlyButton() const noexcept { return m_pinnedOnlyBtn; }
    QListWidget* gridWidget() const noexcept { return m_grid; }
    QLabel*      summaryLabel() const noexcept { return m_summaryLabel; }

signals:
    void openImageRequested(const QString& origPath);
    void recordsChanged(int totalCount);

protected:
    void showEvent(QShowEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    bool ensureStoreOpen(janus::core::ScreenshotLibraryStore& store, QString* errorOut = nullptr);
    void applyTheme();
    void rebuildSourceAppFilter(const QStringList& apps);
    void populateGrid();
    void startThumbnailBatch(quint64 generation, const QVector<janus::core::ScreenshotRecord>& records);
    void joinThumbWorker();
    void onThumbnailsReady(quint64 generation, const QHash<qint64, QImage>& renderedCards);
    void updateSelectionActions();
    void updateSummaryText(const janus::core::ScreenshotStorageSummary& summary,
                           const QString& statusOverride = {});
    void showGridContextMenu(const QPoint& localPos);
    void promptEditTags();
    void promptExportSelected();
    void promptDeleteSelected();
    void onRunCleanupClicked();
    void openArchiveDirectory() const;

    janus::core::ICoreContext* m_ctx = nullptr;
    QString m_libraryRootOverride;

    QLineEdit*      m_searchEdit = nullptr;
    QTimer*         m_searchDebounce = nullptr;
    QComboBox*      m_appCombo = nullptr;
    QComboBox*      m_formatCombo = nullptr;
    QToolButton*    m_pinnedOnlyBtn = nullptr;
    QToolButton*    m_refreshBtn = nullptr;
    QStackedWidget* m_centerStack = nullptr;
    QListWidget*    m_grid = nullptr;
    QLabel*         m_emptyLabel = nullptr;
    QLabel*         m_summaryLabel = nullptr;
    QPushButton*    m_floatPinBtn = nullptr;
    QPushButton*    m_editAnnotationBtn = nullptr;
    QPushButton*    m_pinBtn = nullptr;
    QPushButton*    m_copyPngBtn = nullptr;
    QPushButton*    m_exportPngBtn = nullptr;
    QPushButton*    m_cleanupBtn = nullptr;
    QPushButton*    m_openDirBtn = nullptr;
    QPushButton*    m_deleteBtn = nullptr;

    QVector<janus::core::ScreenshotRecord> m_records;
    QHash<qint64, QImage> m_cardCache;
    quint64 m_generation = 0;
    std::shared_ptr<std::atomic_bool> m_thumbCancel;
    std::thread m_thumbWorker;

    janus::plugin::IEventBus::SubscriptionId m_archivedSub = 0;
    janus::plugin::IEventBus::SubscriptionId m_ocrIndexedSub = 0;
    janus::plugin::IEventBus::SubscriptionId m_syncChangedSub = 0;
    int  m_displayLimit = 500;
    bool m_applyingTheme = false;
    bool m_updatingFilterCombos = false;
    bool m_skipConfirm = false;
    bool m_recoveredFromCorruption = false;
};

}  // namespace janus::ui
