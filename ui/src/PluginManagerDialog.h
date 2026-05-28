#pragma once

#include "janus/plugin/PluginManager.h"

#include <QDialog>

class QTableWidget;

namespace janus::ui {

class PluginManagerDialog final : public QDialog {
    Q_OBJECT
public:
    explicit PluginManagerDialog(janus::plugin::IPluginManager* manager,
                                 QWidget* parent = nullptr);

private:
    void populate();
    void applyChanges();
    QString stateText(janus::plugin::PluginState state) const;

    janus::plugin::IPluginManager* m_manager = nullptr;
    QTableWidget* m_table = nullptr;
};

}  // namespace janus::ui
