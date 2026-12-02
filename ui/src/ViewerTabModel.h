#pragma once

#include "EditHistory.h"
#include "janus/core/EditorSession.h"
#include "janus/core/ExrDisplay.h"

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QPointF>
#include <QString>

#include <memory>
#include <optional>
#include <vector>

namespace janus::ui {

struct ViewerTabState {
    quint64 id = 0;

    // Document / target identity
    QString path;                     // Disk file, archive file, directory, or empty (blank tab)
    QString activeFilePath;           // Displayed file path (same as path for disk; temp page for archive)
    QString title;                    // Short label without dirty marker
    bool    isArchive = false;
    QString archivePath;
    int     archiveNaturalId = -1;
    QString archiveEntryDisplayPath;
    std::shared_ptr<void> archiveLease;
    int     page = 0;
    bool    dirty = false;            // Unpersisted unsaved pixel edits

    // Per-tab directory navigation / filter context
    QString sortMode;
    bool    sortDescending = false;
    QString nameFilter;
    int     nameFilterMode = 0;       // Maps to IDirectoryNavigator::NameFilterMode

    // Per-tab view state
    bool    hasViewState = false;
    qreal   zoom = 1.0;
    QPointF normalizedCenter{0.5, 0.5};
    int     rotation = 0;
    bool    flipH = false;
    bool    flipV = false;
    janus::core::FloatPreviewOptions floatPreview;

    // Per-tab isolated editor session & edit history while backgrounded
    std::unique_ptr<janus::core::EditorSession> stashedEditor;
    std::optional<EditHistory::TabSnapshot>     stashedHistory;
    qint64    stashedFileSize = -1;
    QDateTime stashedFileMtime;

    bool isBlank() const { return path.isEmpty() && activeFilePath.isEmpty() && !isArchive; }
};

struct PersistedTabEntry {
    QString path;
    qreal   zoom = 0.0;
    int     rotation = 0;
    bool    flipH = false;
    bool    flipV = false;
    int     page = 0;
};

struct PersistedTabSession {
    QList<PersistedTabEntry> tabs;
    int activeIndex = 0;
};

// Pure value/state model for multi-tab viewing (F45).
// Invariants: count() >= 1 and 0 <= activeIndex() < count() at all times.
class ViewerTabModel final {
public:
    static constexpr int kMaxTabs = 32;

    ViewerTabModel();

    int     count() const noexcept { return static_cast<int>(m_tabs.size()); }
    int     activeIndex() const noexcept { return m_activeIndex; }
    quint64 activeId() const noexcept;
    bool    atCapacity() const noexcept { return count() >= kMaxTabs; }

    ViewerTabState&       activeTab();
    const ViewerTabState& activeTab() const;
    ViewerTabState*       tabAt(int index);
    const ViewerTabState* tabAt(int index) const;

    int indexOfId(quint64 id) const noexcept;
    int findByPath(const QString& path) const;

    // Returns new tab index, or -1 if already at kMaxTabs.
    int  addTab(ViewerTabState initial = {}, bool activate = true);
    bool setActiveIndex(int index);
    bool moveTab(int from, int to);
    // Removes the tab at index. When only 1 tab remains, resets it to blank instead
    // of leaving an empty tab list.
    bool removeTab(int index);

    QList<int> dirtyTabIndices(int excludeIndex = -1) const;

    QJsonObject toSessionJson() const;
    static PersistedTabSession fromSessionJson(const QJsonObject& obj);

    static QString normalizedPathKey(const QString& path);
    static QString displayTitleFor(const ViewerTabState& tab);
    static QString tooltipFor(const ViewerTabState& tab);

private:
    quint64 nextId() noexcept { return m_nextId++; }

    std::vector<ViewerTabState> m_tabs;
    int     m_activeIndex = 0;
    quint64 m_nextId = 1;
};

}  // namespace janus::ui
