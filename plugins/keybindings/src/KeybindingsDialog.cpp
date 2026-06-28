#include "KeybindingsDialog.h"

#include "KeybindingsStore.h"

#include "janus/plugin/CommandRegistry.h"

#include <QComboBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

KeybindingsDialog::KeybindingsDialog(KeybindingsStore* store,
                                     janus::plugin::ICommandRegistry* registry,
                                     QWidget* parent)
    : QDialog(parent), m_store(store), m_registry(registry) {
    setObjectName(QStringLiteral("keybindingsDialog"));
    setWindowTitle(QStringLiteral("快捷键管理器"));
    resize(600, 460);

    auto* layout = new QVBoxLayout(this);

    m_table = new QTableWidget(this);
    m_table->setObjectName(QStringLiteral("keybindingsTable"));
    m_table->setColumnCount(2);
    m_table->setHorizontalHeaderLabels({QStringLiteral("命令"), QStringLiteral("快捷键")});
    m_table->verticalHeader()->setVisible(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    layout->addWidget(m_table);

    auto* editRow = new QHBoxLayout;
    editRow->addWidget(new QLabel(QStringLiteral("新快捷键:"), this));
    m_edit = new QKeySequenceEdit(this);
    m_edit->setObjectName(QStringLiteral("keybindingsEdit"));
    auto* applyBtn = new QPushButton(QStringLiteral("应用"), this);
    auto* clearBtn = new QPushButton(QStringLiteral("恢复默认"), this);
    applyBtn->setObjectName(QStringLiteral("keybindingsApply"));
    clearBtn->setObjectName(QStringLiteral("keybindingsClear"));
    editRow->addWidget(m_edit, /*stretch=*/1);
    editRow->addWidget(applyBtn);
    editRow->addWidget(clearBtn);
    layout->addLayout(editRow);

    m_conflict = new QLabel(this);
    m_conflict->setObjectName(QStringLiteral("keybindingsConflictLabel"));
    m_conflict->setProperty("janusRole", "danger");   // 危险色随全局主题（Danger 令牌）
    layout->addWidget(m_conflict);

    auto* bottom = new QHBoxLayout;
    m_presets = new QComboBox(this);
    m_presets->setObjectName(QStringLiteral("keybindingsPresets"));
    m_presets->addItems(KeybindingsStore::presetNames());
    auto* presetBtn = new QPushButton(QStringLiteral("应用预设"), this);
    auto* importBtn = new QPushButton(QStringLiteral("导入..."), this);
    auto* exportBtn = new QPushButton(QStringLiteral("导出..."), this);
    auto* closeBtn  = new QPushButton(QStringLiteral("关闭"), this);
    presetBtn->setObjectName(QStringLiteral("keybindingsApplyPreset"));
    bottom->addWidget(new QLabel(QStringLiteral("预设:"), this));
    bottom->addWidget(m_presets);
    bottom->addWidget(presetBtn);
    bottom->addWidget(importBtn);
    bottom->addWidget(exportBtn);
    bottom->addStretch();
    bottom->addWidget(closeBtn);
    layout->addLayout(bottom);

    // 表格内操作不能让 Enter 被 autoDefault 按钮抢走（收藏夹面板同款教训）。
    for (QPushButton* btn : {applyBtn, clearBtn, presetBtn, importBtn, exportBtn, closeBtn}) {
        btn->setAutoDefault(false);
        btn->setDefault(false);
    }

    connect(m_table, &QTableWidget::currentCellChanged, this,
            [this](int, int, int, int) {
                m_conflict->clear();
                if (m_edit && m_store) {
                    const QString sc = m_store->effectiveShortcut(selectedCommandId());
                    m_edit->setKeySequence(sc.isEmpty() ? QKeySequence()
                                                        : QKeySequence::fromString(sc));
                }
            });
    connect(applyBtn, &QPushButton::clicked, this, [this]() { applyCurrent(); });
    connect(clearBtn, &QPushButton::clicked, this, [this]() { clearCurrent(); });
    connect(presetBtn, &QPushButton::clicked, this, [this]() {
        if (!m_store) return;
        m_store->applyPreset(m_presets->currentText());
        m_conflict->clear();
        reload();
    });
    connect(importBtn, &QPushButton::clicked, this, [this]() {
        if (!m_store) return;
        const QString path = QFileDialog::getOpenFileName(
            this, QStringLiteral("导入快捷键配置"), QString(),
            QStringLiteral("JSON 配置 (*.json)"));
        if (!path.isEmpty()) {
            m_store->importJson(path);
            reload();
        }
    });
    connect(exportBtn, &QPushButton::clicked, this, [this]() {
        if (!m_store) return;
        const QString path = QFileDialog::getSaveFileName(
            this, QStringLiteral("导出快捷键配置"), QStringLiteral("keybindings.json"),
            QStringLiteral("JSON 配置 (*.json)"));
        if (!path.isEmpty()) m_store->exportJson(path);
    });
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::close);

    reload();
}

void KeybindingsDialog::reload() {
    if (!m_table) return;
    const QString remembered = selectedCommandId();
    m_table->setRowCount(0);
    if (!m_registry) return;

    auto commands = m_registry->all();
    std::sort(commands.begin(), commands.end(),
              [](const janus::plugin::Command& a, const janus::plugin::Command& b) {
                  return a.id < b.id;
              });
    for (const auto& cmd : commands) {
        const int row = m_table->rowCount();
        m_table->insertRow(row);
        auto* titleItem = new QTableWidgetItem(cmd.title.isEmpty() ? cmd.id : cmd.title);
        titleItem->setData(Qt::UserRole, cmd.id);
        titleItem->setToolTip(cmd.id);
        m_table->setItem(row, 0, titleItem);
        const QString effective = m_store ? m_store->effectiveShortcut(cmd.id) : cmd.shortcut;
        auto* keyItem = new QTableWidgetItem(effective);
        if (m_store && m_store->hasOverride(cmd.id)) {
            QFont font = keyItem->font();
            font.setBold(true);   // 加粗标识已自定义
            keyItem->setFont(font);
        }
        m_table->setItem(row, 1, keyItem);
        if (cmd.id == remembered) m_table->setCurrentCell(row, 0);
    }
}

void KeybindingsDialog::applyCurrent() {
    const QString id = selectedCommandId();
    if (id.isEmpty() || !m_store) return;
    const QString shortcut = m_edit ? m_edit->keySequence().toString() : QString();
    const QString conflictId = m_store->conflictingCommand(id, shortcut);
    if (!conflictId.isEmpty()) {
        m_conflict->setText(QStringLiteral("快捷键 %1 已被 %2 占用").arg(shortcut, conflictId));
        return;
    }
    m_conflict->clear();
    m_store->setOverride(id, shortcut);
    reload();
}

void KeybindingsDialog::clearCurrent() {
    const QString id = selectedCommandId();
    if (id.isEmpty() || !m_store) return;
    m_store->clearOverride(id);
    m_conflict->clear();
    reload();
}

QString KeybindingsDialog::selectedCommandId() const {
    if (!m_table) return {};
    const int row = m_table->currentRow();
    if (row < 0) return {};
    auto* item = m_table->item(row, 0);
    return item ? item->data(Qt::UserRole).toString() : QString{};
}
