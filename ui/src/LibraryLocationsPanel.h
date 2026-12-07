#pragma once

#include "janus/core/LibraryIndexStore.h"

#include <QVector>
#include <QWidget>

class QLabel;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QToolButton;

namespace janus::ui {

// B5-T1: Compact library locations section shown in FileBrowserWindow's left sidebar.
// Displays registered library roots, online/offline state, incremental scan progress,
// and direct controls for adding, pausing/resuming, relocating, and rebuilding.
class LibraryLocationsPanel : public QWidget {
    Q_OBJECT
public:
    explicit LibraryLocationsPanel(QWidget* parent = nullptr);

    void setRoots(const QVector<janus::core::LibraryRoot>& roots);
    void setCurrentDir(const QString& dir);
    void setScanState(qint64 activeRootId, bool scanning, bool paused, int scannedCount);
    void setCorruptState(bool corrupt, const QString& detail = {});

    qint64 selectedRootId() const;
    int    rootCount() const;

signals:
    void navigateRequested(const QString& dir);
    void addRootRequested();
    void scanRootRequested(qint64 rootId);
    void relocateRootRequested(qint64 rootId);
    void removeRootRequested(qint64 rootId);
    void pauseResumeRequested();
    void rebuildRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void activateRootItem(QListWidgetItem* item);
    void rebuildList();
    void updateActionVisibility();

    QVector<janus::core::LibraryRoot> m_roots;
    QString m_currentDir;
    qint64  m_activeRootId = 0;
    bool    m_scanning = false;
    bool    m_paused = false;
    int     m_scannedCount = 0;
    bool    m_corrupt = false;

    QLabel*      m_title = nullptr;
    QToolButton* m_addBtn = nullptr;
    QToolButton* m_pauseBtn = nullptr;
    QToolButton* m_rebuildBtn = nullptr;
    QWidget*     m_corruptBar = nullptr;
    QLabel*      m_corruptLabel = nullptr;
    QPushButton* m_corruptRebuildBtn = nullptr;
    QListWidget* m_list = nullptr;
    QWidget*     m_offlineBar = nullptr;
    QPushButton* m_relocateBtn = nullptr;
    QLabel*      m_statusLabel = nullptr;
};

}  // namespace janus::ui
