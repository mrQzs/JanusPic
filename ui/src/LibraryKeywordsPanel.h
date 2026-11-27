#pragma once

#include "janus/core/LibraryIndexStore.h"

#include <QVector>
#include <QWidget>

class QLabel;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace janus::ui {

// B5-T2: Hierarchical keyword tree panel mounted in FileBrowserWindow's left sidebar.
// Supports creating root/child keywords, renaming, merging into another non-descendant
// keyword, deleting, batch-tagging selected files, and click-to-filter.
class LibraryKeywordsPanel : public QWidget {
    Q_OBJECT
public:
    explicit LibraryKeywordsPanel(QWidget* parent = nullptr);

    void setKeywords(const QVector<janus::core::KeywordNode>& nodes);
    void setActiveFilterKeywordId(qint64 keywordId);
    void setHasSelection(bool hasSelection);

    qint64 selectedKeywordId() const;
    int    keywordCount() const { return m_nodes.size(); }

signals:
    void createKeywordRequested(qint64 parentId);
    void renameKeywordRequested(qint64 keywordId);
    void mergeKeywordRequested(qint64 sourceId);
    void deleteKeywordRequested(qint64 keywordId);
    void tagSelectionRequested(qint64 keywordId);
    void untagSelectionRequested(qint64 keywordId);
    void filterByKeywordRequested(qint64 keywordId);   // 0 = clear

private:
    void rebuildTree();

    QVector<janus::core::KeywordNode> m_nodes;
    qint64 m_activeFilterId = 0;
    bool   m_hasSelection = false;

    QLabel*      m_title = nullptr;
    QToolButton* m_addBtn = nullptr;
    QTreeWidget* m_tree = nullptr;
};

}  // namespace janus::ui
