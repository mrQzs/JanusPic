#pragma once

#include <janus/ui/DailyToolbarLayout.h>
#include <QDialog>

class QTreeWidget;
class QTreeWidgetItem;
class QListWidget;

namespace janus::ui {

// A draft editor: only the caller's Accepted handler persists result().
class DailyToolbarLayoutDialog final : public QDialog {
public:
    explicit DailyToolbarLayoutDialog(const DailyToolbarLayout& layout, QWidget* parent = nullptr,
                                      bool unsupportedStoredSchema = false);
    [[nodiscard]] DailyToolbarLayout result() const { return m_layout; }

private:
    void populate(const QString& selectedId = {});
    void moveSelected(int delta);
    void hideSelected();
    void showSelected();
    void groupSelected();
    void ungroupSelected();
    void dropVisible(const QStringList& ids, QTreeWidgetItem* target, int edge);
    void dropHidden(const QStringList& ids, int targetRow);
    [[nodiscard]] QStringList selectedIds() const;
    [[nodiscard]] int positionOf(const QString& id) const;

    DailyToolbarLayout m_layout;
    QTreeWidget* m_visible = nullptr;
    QListWidget* m_hidden = nullptr;
};

} // namespace janus::ui
