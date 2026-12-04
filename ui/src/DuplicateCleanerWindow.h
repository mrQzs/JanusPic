#pragma once

#include "janus/core/DuplicateFinder.h"
#include "janus/ui/janus_ui_export.h"

#include <QHash>
#include <QImage>
#include <QStringList>
#include <QWidget>

#include <atomic>
#include <functional>
#include <memory>
#include <thread>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace janus::core {
class ICoreContext;
}

namespace janus::ui {

// F29: Duplicate and visually similar image cleaner window.
// Scans a directory off the UI thread, groups exact (SHA-256) and perceptual
// (dHash) duplicates, enforces a >=1 keeper invariant per group, and safely
// moves selected duplicates to the recycle bin.
class JANUS_UI_API DuplicateCleanerWindow final : public QWidget {
    Q_OBJECT
public:
    explicit DuplicateCleanerWindow(janus::core::ICoreContext* ctx,
                                    const QString& initialDir = {},
                                    QWidget* parent = nullptr);
    ~DuplicateCleanerWindow() override;

    void setDirectory(const QString& dir);
    QString directory() const;
    void startScan();
    void cancelScan();
    bool isScanning() const noexcept { return m_scanning; }

    // Test hooks (controlled failure injection & non-modal execution in CI tests).
    void setTrashHandlerForTest(std::function<bool(const QString&)> fn);
    void setSkipConfirmForTest(bool skip) noexcept { m_skipConfirm = skip; }

    QTreeWidget* resultTree() const noexcept { return m_tree; }
    QPushButton* scanButton() const noexcept { return m_scanBtn; }
    QPushButton* trashButton() const noexcept { return m_trashBtn; }
    QComboBox*   policyCombo() const noexcept { return m_policyCombo; }
    QComboBox*   modeCombo() const noexcept { return m_modeCombo; }
    QLabel*      summaryLabel() const noexcept { return m_summaryLabel; }
    const QVector<janus::core::DuplicateGroup>& groups() const noexcept { return m_groups; }

signals:
    void scanFinished(int groupCount, qint64 reclaimableBytes);
    void openImageRequested(const QString& path);
    void filesMovedToTrash(const QStringList& movedPaths);

protected:
    void showEvent(QShowEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void applyTheme();
    void joinWorker();
    void onScanDelivered(quint64 gen,
                         janus::core::DuplicateScanResult result,
                         QHash<QString, QImage> thumbs);
    void rebuildTree();
    void onTreeItemChanged(QTreeWidgetItem* item, int column);
    void onPolicyChanged();
    void reapplyRecommendedSelection();
    void onTrashSelected();
    void refreshSummary(const QString& statusOverride = {});
    janus::core::DuplicateKeepPolicy selectedPolicy() const;
    QSet<QString> checkedPaths() const;

    janus::core::ICoreContext* m_ctx = nullptr;
    QLineEdit*    m_dirEdit = nullptr;
    QPushButton*  m_browseBtn = nullptr;
    QCheckBox*    m_recursiveCheck = nullptr;
    QComboBox*    m_modeCombo = nullptr;
    QComboBox*    m_policyCombo = nullptr;
    QPushButton*  m_scanBtn = nullptr;
    QProgressBar* m_progress = nullptr;
    QTreeWidget*  m_tree = nullptr;
    QLabel*       m_summaryLabel = nullptr;
    QPushButton*  m_reapplyBtn = nullptr;
    QPushButton*  m_trashBtn = nullptr;

    bool m_scanning = false;
    bool m_updatingTree = false;
    bool m_applyingTheme = false;
    bool m_skipConfirm = false;
    quint64 m_generation = 0;
    std::shared_ptr<std::atomic_bool> m_cancel;
    std::thread m_worker;

    QVector<janus::core::DuplicateGroup> m_groups;
    QHash<QString, QImage> m_thumbs;
    int m_lastScannedFiles = 0;
    int m_lastUnreadableFiles = 0;
    std::function<bool(const QString&)> m_trashHandler;
};

}  // namespace janus::ui
