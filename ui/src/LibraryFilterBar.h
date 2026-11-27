#pragma once

#include "janus/core/LibraryIndexStore.h"

#include <QVector>
#include <QWidget>

class QComboBox;
class QLabel;
class QPushButton;

namespace janus::ui {

// B5-T2: Compact combined filter & saved-views strip above the browse grid.
class LibraryFilterBar : public QWidget {
    Q_OBJECT
public:
    explicit LibraryFilterBar(QWidget* parent = nullptr);

    void setKeywords(const QVector<janus::core::KeywordNode>& nodes);
    void setSavedViews(const QVector<janus::core::SavedView>& views);
    void setFilter(const janus::core::LibraryFilter& filter);
    janus::core::LibraryFilter currentFilter() const;
    qint64 selectedSavedViewId() const;

signals:
    void filterChanged(const janus::core::LibraryFilter& filter);
    void saveViewRequested(const janus::core::LibraryFilter& filter);
    void deleteSavedViewRequested(qint64 viewId);
    void resetRequested();

private:
    void emitCurrentFilter();

    QComboBox*   m_rating = nullptr;
    QComboBox*   m_verdict = nullptr;
    QComboBox*   m_format = nullptr;
    QComboBox*   m_keyword = nullptr;
    QComboBox*   m_savedViews = nullptr;
    QPushButton* m_saveBtn = nullptr;
    QPushButton* m_deleteViewBtn = nullptr;
    QPushButton* m_resetBtn = nullptr;
    QVector<janus::core::SavedView> m_views;
    janus::core::LibraryFilter m_extraFields;
    bool m_updating = false;
};

}  // namespace janus::ui
