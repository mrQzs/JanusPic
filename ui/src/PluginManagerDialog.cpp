#include "PluginManagerDialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QTableWidget>
#include <QVBoxLayout>

namespace janus::ui {

namespace {

enum Column {
    EnabledColumn = 0,
    NameColumn,
    VersionColumn,
    StateColumn,
    AuthorColumn,
    IdColumn,
    PathColumn,
    ColumnCount,
};

constexpr auto kPluginIdProperty = "pluginId";

QTableWidgetItem* readonlyItem(const QString& text) {
    auto* item = new QTableWidgetItem(text);
    item->setFlags(item->flags() & ~Qt::ItemIsEditable);
    return item;
}

}  // namespace

PluginManagerDialog::PluginManagerDialog(janus::plugin::IPluginManager* manager,
                                         QWidget* parent)
    : QDialog(parent), m_manager(manager) {
    setWindowTitle(QStringLiteral("插件管理"));
    resize(860, 420);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);

    auto* note = new QLabel(QStringLiteral("启用状态保存后将在下次启动时生效。"), this);
    layout->addWidget(note);

    m_table = new QTableWidget(this);
    m_table->setColumnCount(ColumnCount);
    m_table->setHorizontalHeaderLabels({
        QStringLiteral("启用"),
        QStringLiteral("插件"),
        QStringLiteral("版本"),
        QStringLiteral("状态"),
        QStringLiteral("作者"),
        QStringLiteral("ID"),
        QStringLiteral("路径"),
    });
    m_table->verticalHeader()->setVisible(false);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->horizontalHeader()->setSectionResizeMode(EnabledColumn, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(NameColumn, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(VersionColumn, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(StateColumn, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(AuthorColumn, QHeaderView::ResizeToContents);
    layout->addWidget(m_table, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, [this]() {
        applyChanges();
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    populate();
}

void PluginManagerDialog::populate() {
    if (!m_table || !m_manager) return;

    const QList<janus::plugin::PluginEntry> entries = m_manager->entries();
    m_table->setRowCount(entries.size());

    for (int row = 0; row < entries.size(); ++row) {
        const auto& entry = entries.at(row);

        auto* enabled = new QCheckBox(m_table);
        enabled->setChecked(entry.enabled);
        enabled->setProperty(kPluginIdProperty, entry.metadata.id);
        enabled->setToolTip(QStringLiteral("保存后下次启动生效"));
        m_table->setCellWidget(row, EnabledColumn, enabled);

        m_table->setItem(row, NameColumn,
                         readonlyItem(entry.metadata.name.isEmpty()
                             ? entry.metadata.id
                             : entry.metadata.name));
        m_table->setItem(row, VersionColumn, readonlyItem(entry.metadata.version));
        m_table->setItem(row, StateColumn, readonlyItem(stateText(entry.state)));
        m_table->setItem(row, AuthorColumn, readonlyItem(entry.metadata.author));
        m_table->setItem(row, IdColumn, readonlyItem(entry.metadata.id));
        m_table->setItem(row, PathColumn, readonlyItem(entry.libraryPath));

        if (!entry.error.isEmpty()) {
            for (int col = 0; col < ColumnCount; ++col) {
                if (auto* item = m_table->item(row, col))
                    item->setToolTip(entry.error);
            }
        }
    }
}

void PluginManagerDialog::applyChanges() {
    if (!m_table || !m_manager) return;

    for (int row = 0; row < m_table->rowCount(); ++row) {
        auto* enabled = qobject_cast<QCheckBox*>(m_table->cellWidget(row, EnabledColumn));
        if (!enabled) continue;

        const QString id = enabled->property(kPluginIdProperty).toString();
        if (!id.isEmpty())
            m_manager->setPluginEnabled(id, enabled->isChecked());
    }
}

QString PluginManagerDialog::stateText(janus::plugin::PluginState state) const {
    switch (state) {
    case janus::plugin::PluginState::Unloaded:
        return QStringLiteral("未加载");
    case janus::plugin::PluginState::Loaded:
        return QStringLiteral("已加载");
    case janus::plugin::PluginState::Initialized:
        return QStringLiteral("已启用");
    case janus::plugin::PluginState::Active:
        return QStringLiteral("运行中");
    case janus::plugin::PluginState::Error:
        return QStringLiteral("错误");
    }
    return QStringLiteral("未知");
}

}  // namespace janus::ui
