#include <QCoreApplication>
#include "KeybindingsDialog.h"
#include "KeybindingsStore.h"
#include "janus/plugin/CommandRegistry.h"
#include <QApplication>
#include <QButtonGroup>
#include <QComboBox>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QKeySequence>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>

namespace {
constexpr int kColCommand  = 0;
constexpr int kColShortcut = 1;
constexpr int kColWhere    = 2;
constexpr int kModifiedRole = Qt::UserRole + 1;

// 快捷键列画成键帽:「Ctrl+Shift+S」→ Ctrl / Shift / S 各一枚;文字本身仍是单元格的
// DisplayRole(读屏与测试读它)。
class KeyCapDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);
        const QString text = opt.text;
        opt.text.clear();
        const QStyle* style = opt.widget ? opt.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, p, opt.widget);
        if (text.isEmpty()) return;
        QStringList keys;
        for (const QString& chord : text.split(QStringLiteral(", "), Qt::SkipEmptyParts)) {
            if (!keys.isEmpty()) keys << QStringLiteral(",");
            QString rest = chord;
            if (rest.endsWith(QStringLiteral("++"))) {
                rest.chop(2);
                keys << rest.split(u'+', Qt::SkipEmptyParts) << QStringLiteral("+");
            } else {
                keys << rest.split(u'+', Qt::SkipEmptyParts);
            }
        }
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        QFont f = opt.font;
        f.setPointSizeF(f.pointSizeF() > 0 ? f.pointSizeF() * 0.9 : 9);
        p->setFont(f);
        const QFontMetrics fm(f);
        const QColor ink = opt.palette.color(QPalette::Text);
        QColor edge = ink;
        edge.setAlpha(90);
        const int h = fm.height() + 6;
        int x = opt.rect.left() + 6;
        const int y = opt.rect.center().y() - h / 2;
        for (const QString& k : std::as_const(keys)) {
            if (k == QLatin1String(",")) {
                p->setPen(ink);
                p->drawText(QRect(x, y, 8, h), Qt::AlignCenter, k);
                x += 10;
                continue;
            }
            const int w = std::max(h, fm.horizontalAdvance(k) + 12);
            if (x + w > opt.rect.right()) break;
            const QRectF cap(x + 0.5, y + 0.5, w - 1, h - 1);
            p->setPen(QPen(edge, 1));
            p->setBrush(Qt::NoBrush);
            p->drawRoundedRect(cap, 4, 4);
            p->drawLine(QPointF(cap.left() + 3, cap.bottom()), QPointF(cap.right() - 3, cap.bottom()));
            p->setPen(ink);
            p->drawText(cap, Qt::AlignCenter, k);
            x += w + 4;
        }
        p->restore();
    }
};

// 命令所在位置:anchor "main_menu/<menu>/…" 的菜单段;认不出就原样给段名。
QString whereOf(const QString& anchor) {
    const QStringList parts = anchor.split(u'/', Qt::SkipEmptyParts);
    if (parts.size() < 2) return {};
    static const QHash<QString, const char*> kMenus{
        {QStringLiteral("file"), QT_TRID_NOOP("文件")},  {QStringLiteral("edit"), QT_TRID_NOOP("编辑")},
        {QStringLiteral("view"), QT_TRID_NOOP("视图")},  {QStringLiteral("image"), QT_TRID_NOOP("图像")},
        {QStringLiteral("tools"), QT_TRID_NOOP("工具")}, {QStringLiteral("plugins"), QT_TRID_NOOP("插件")},
        {QStringLiteral("plugin"), QT_TRID_NOOP("插件")}, {QStringLiteral("help"), QT_TRID_NOOP("帮助")},
    };
    const auto it = kMenus.constFind(parts.at(1));
    return it == kMenus.constEnd() ? parts.at(1) : qtTrId(it.value());
}

// 菜单标题去助记符:「收藏夹(&B)...」→「收藏夹...」。
QString displayTitle(QString title) {
    static const QRegularExpression kMnemonic(QStringLiteral(R"(\(&.\))"));
    title.remove(kMnemonic);
    title.remove(u'&');
    return title.trimmed();
}

QString canonicalKeys(const QString& shortcut) {
    return shortcut.isEmpty() ? QString()
                              : QKeySequence::fromString(shortcut).toString(QKeySequence::PortableText);
}
}  // namespace

KeybindingsDialog::KeybindingsDialog(KeybindingsStore* store,
                                     janus::plugin::ICommandRegistry* registry,
                                     QWidget* parent)
    : QDialog(parent), m_store(store), m_registry(registry) {
    setObjectName(QStringLiteral("keybindingsDialog"));
    setWindowTitle(qtTrId("快捷键管理器"));
    const int fh = fontMetrics().height();
    resize(qMax(640, fh * 50), qMax(460, fh * 32));

    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(qRound(fh * 0.55));

    // ---- 顶栏:搜索 · 筛选 · 预设 / 导入 / 导出 ----
    auto* top = new QHBoxLayout;
    top->setSpacing(qRound(fh * 0.55));
    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("keybindingsSearch"));
    m_search->setPlaceholderText(qtTrId("搜索命令或按键"));
    m_search->setAccessibleName(qtTrId("搜索命令或按键"));
    m_search->setClearButtonEnabled(true);
    m_search->setFixedWidth(qRound(fh * 14.5));
    top->addWidget(m_search);
    m_filter = new QButtonGroup(this);
    m_filter->setExclusive(true);
    const QStringList filters{qtTrId("全部"), qtTrId("已修改"), qtTrId("冲突")};
    for (int i = 0; i < filters.size(); ++i) {
        auto* chip = new QToolButton(this);
        chip->setObjectName(QStringLiteral("keybindingsFilter%1").arg(i));
        chip->setText(filters.at(i));
        chip->setCheckable(true);
        chip->setProperty("janusFilterChip", true);
        chip->setCursor(Qt::PointingHandCursor);
        m_filter->addButton(chip, i);
        top->addWidget(chip);
        if (i == 2) m_conflictChip = chip;
    }
    m_filter->button(0)->setChecked(true);
    top->addStretch(1);
    top->addWidget(new QLabel(qtTrId("预设"), this));
    m_presets = new QComboBox(this);
    m_presets->setObjectName(QStringLiteral("keybindingsPresets"));
    m_presets->addItems(KeybindingsStore::presetNames());
    m_presets->setAccessibleName(qtTrId("预设"));
    top->addWidget(m_presets);
    auto* importBtn = new QPushButton(qtTrId("导入..."), this);
    auto* exportBtn = new QPushButton(qtTrId("导出..."), this);
    importBtn->setObjectName(QStringLiteral("keybindingsImport"));
    exportBtn->setObjectName(QStringLiteral("keybindingsExport"));
    top->addWidget(importBtn);
    top->addWidget(exportBtn);
    layout->addLayout(top);

    // ---- 冲突横幅:两条命令抢同一组键 ----
    m_banner = new QFrame(this);
    m_banner->setObjectName(QStringLiteral("keybindingsConflictBanner"));
    m_banner->setProperty("janusWarnBanner", true);
    auto* bl = new QHBoxLayout(m_banner);
    bl->setContentsMargins(qRound(fh * 0.66), qRound(fh * 0.45), qRound(fh * 0.66), qRound(fh * 0.45));
    bl->setSpacing(qRound(fh * 0.55));
    m_bannerText = new QLabel(m_banner);
    m_bannerText->setWordWrap(true);
    bl->addWidget(m_bannerText, 1);
    m_keepFirst = new QPushButton(m_banner);
    m_keepFirst->setObjectName(QStringLiteral("keybindingsKeepFirst"));
    m_rebindSecond = new QPushButton(m_banner);
    m_rebindSecond->setObjectName(QStringLiteral("keybindingsRebindSecond"));
    bl->addWidget(m_keepFirst);
    bl->addWidget(m_rebindSecond);
    m_banner->hide();
    layout->addWidget(m_banner);

    m_table = new QTableWidget(this);
    m_table->setObjectName(QStringLiteral("keybindingsTable"));
    m_table->setColumnCount(3);
    m_table->setHorizontalHeaderLabels({qtTrId("命令"), qtTrId("快捷键"), qtTrId("位置")});
    m_table->verticalHeader()->setVisible(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setShowGrid(false);
    m_table->setItemDelegateForColumn(kColShortcut, new KeyCapDelegate(m_table));
    m_table->verticalHeader()->setDefaultSectionSize(qRound(fh * 2.0));
    m_table->horizontalHeader()->setSectionResizeMode(kColCommand, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(kColShortcut, QHeaderView::Interactive);
    m_table->horizontalHeader()->setSectionResizeMode(kColWhere, QHeaderView::Interactive);
    m_table->setColumnWidth(kColShortcut, fh * 12);
    m_table->setColumnWidth(kColWhere, fh * 7);
    layout->addWidget(m_table, 1);

    auto* editRow = new QHBoxLayout;
    editRow->addWidget(new QLabel(qtTrId("新快捷键:"), this));
    m_edit = new QKeySequenceEdit(this);
    m_edit->setObjectName(QStringLiteral("keybindingsEdit"));
    m_edit->setAccessibleName(qtTrId("新快捷键"));
    auto* applyBtn = new QPushButton(qtTrId("应用"), this);
    auto* clearBtn = new QPushButton(qtTrId("恢复默认"), this);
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
    m_count = new QLabel(this);
    m_count->setObjectName(QStringLiteral("keybindingsCount"));
    m_count->setProperty("janusRole", "faint");
    bottom->addWidget(m_count);
    bottom->addStretch();
    auto* presetBtn = new QPushButton(qtTrId("恢复此预设默认"), this);
    presetBtn->setObjectName(QStringLiteral("keybindingsApplyPreset"));
    auto* closeBtn  = new QPushButton(qtTrId("关闭"), this);
    bottom->addWidget(presetBtn);
    bottom->addWidget(closeBtn);
    layout->addLayout(bottom);

    // 表格内操作不能让 Enter 被 autoDefault 按钮抢走（收藏夹面板同款教训）。
    for (QPushButton* btn : {applyBtn, clearBtn, presetBtn, importBtn, exportBtn, closeBtn,
                             m_keepFirst, m_rebindSecond}) {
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
    // 双击某行 = 准备给它录新键(焦点进录键框,清掉旧值等按键)。
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int, int) {
        m_edit->clear();
        m_edit->setFocus();
    });
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString&) { applyFilter(); });
    connect(m_filter, &QButtonGroup::idClicked, this, [this](int) { applyFilter(); });
    connect(applyBtn, &QPushButton::clicked, this, [this]() { applyCurrent(); });
    connect(clearBtn, &QPushButton::clicked, this, [this]() { clearCurrent(); });
    connect(presetBtn, &QPushButton::clicked, this, [this]() {
        if (!m_store) return;
        m_store->applyPreset(m_presets->currentText());
        m_conflict->clear();
        reload();
    });
    connect(m_keepFirst, &QPushButton::clicked, this, [this]() {
        // 保留给前一条:后一条解除绑定(空覆盖,仍可在这里重新绑)。
        if (!m_store || m_bannerPair.size() < 2) return;
        m_store->setOverride(m_bannerPair.at(1), QString());
        reload();
    });
    connect(m_rebindSecond, &QPushButton::clicked, this, [this]() {
        if (m_bannerPair.size() < 2) return;
        if (m_filter->checkedId() != 0) m_filter->button(0)->setChecked(true);
        m_search->clear();
        applyFilter();
        selectCommand(m_bannerPair.at(1));
        m_edit->clear();
        m_edit->setFocus();
    });
    connect(importBtn, &QPushButton::clicked, this, [this]() {
        if (!m_store) return;
        const QString path = QFileDialog::getOpenFileName(
            this, qtTrId("导入快捷键配置"), QString(),
            qtTrId("JSON 配置 (*.json)"));
        if (!path.isEmpty()) {
            m_store->importJson(path);
            reload();
        }
    });
    connect(exportBtn, &QPushButton::clicked, this, [this]() {
        if (!m_store) return;
        const QString path = QFileDialog::getSaveFileName(
            this, qtTrId("导出快捷键配置"), QStringLiteral("keybindings.json"),
            qtTrId("JSON 配置 (*.json)"));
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
        auto* titleItem = new QTableWidgetItem(cmd.title.isEmpty() ? cmd.id : displayTitle(cmd.title));
        titleItem->setData(Qt::UserRole, cmd.id);
        titleItem->setToolTip(cmd.id);
        m_table->setItem(row, kColCommand, titleItem);
        const QString effective = m_store ? m_store->effectiveShortcut(cmd.id) : cmd.shortcut;
        auto* keyItem = new QTableWidgetItem(
            effective.isEmpty() ? QString()
                                : QKeySequence::fromString(effective).toString(QKeySequence::NativeText));
        const bool modified = m_store && m_store->hasOverride(cmd.id);
        titleItem->setData(kModifiedRole, modified);
        if (modified) {
            QFont font = titleItem->font();
            font.setBold(true);   // 加粗标识已自定义
            titleItem->setFont(font);
        }
        m_table->setItem(row, kColShortcut, keyItem);
        m_table->setItem(row, kColWhere, new QTableWidgetItem(whereOf(cmd.anchor)));
        if (cmd.id == remembered) m_table->setCurrentCell(row, 0);
    }
    refreshConflicts();
    applyFilter();
}

void KeybindingsDialog::refreshConflicts() {
    // 生效键相同的命令归一组;两条以上即冲突(Qt 遇到同键歧义时哪个都不触发)。
    QHash<QString, QStringList> byKeys;
    for (int row = 0; row < m_table->rowCount(); ++row) {
        const QString id = m_table->item(row, kColCommand)->data(Qt::UserRole).toString();
        const QString keys = canonicalKeys(m_store ? m_store->effectiveShortcut(id) : QString());
        if (!keys.isEmpty()) byKeys[keys] << id;
    }
    m_conflictIds.clear();
    m_conflictGroups = 0;
    m_bannerPair.clear();
    QString bannerKeys;
    QStringList sortedKeys = byKeys.keys();
    std::sort(sortedKeys.begin(), sortedKeys.end());
    for (const QString& keys : std::as_const(sortedKeys)) {
        const QStringList& ids = byKeys.value(keys);
        if (ids.size() < 2) continue;
        ++m_conflictGroups;
        for (const QString& id : ids) m_conflictIds.insert(id);
        if (m_bannerPair.isEmpty()) {
            m_bannerPair = {ids.at(0), ids.at(1)};
            bannerKeys = QKeySequence::fromString(keys).toString(QKeySequence::NativeText);
        }
    }
    const QIcon warn = style()->standardIcon(QStyle::SP_MessageBoxWarning);
    for (int row = 0; row < m_table->rowCount(); ++row) {
        auto* item = m_table->item(row, kColCommand);
        const bool hit = m_conflictIds.contains(item->data(Qt::UserRole).toString());
        item->setIcon(hit ? warn : QIcon());
        item->setData(Qt::AccessibleDescriptionRole, hit ? qtTrId("快捷键冲突") : QString());
    }
    if (!m_bannerPair.isEmpty()) {
        const QString a = titleOf(m_bannerPair.at(0)), b = titleOf(m_bannerPair.at(1));
        m_bannerText->setText(qtTrId("%1 同时分配给「%2」和「%3」，按下时哪个都不会执行。")
                                  .arg(bannerKeys, a, b));
        m_keepFirst->setText(qtTrId("保留给「%1」").arg(a));
        m_rebindSecond->setText(qtTrId("给「%1」换一个…").arg(b));
    }
    m_banner->setVisible(!m_bannerPair.isEmpty());
    m_conflictChip->setText(m_conflictGroups > 0 ? qtTrId("冲突 %1").arg(m_conflictGroups)
                                                 : qtTrId("冲突"));
    m_conflictChip->setVisible(m_conflictGroups > 0);
    if (m_conflictGroups == 0 && m_filter->checkedId() == 2) m_filter->button(0)->setChecked(true);
    m_count->setText(m_conflictGroups > 0
        ? qtTrId("%1 条命令 · %2 处冲突").arg(m_table->rowCount()).arg(m_conflictGroups)
        : qtTrId("%1 条命令").arg(m_table->rowCount()));
}

void KeybindingsDialog::applyFilter() {
    const QString q = m_search ? m_search->text().trimmed() : QString();
    const int mode = m_filter ? m_filter->checkedId() : 0;
    for (int row = 0; row < m_table->rowCount(); ++row) {
        auto* item = m_table->item(row, kColCommand);
        const QString id = item->data(Qt::UserRole).toString();
        bool show = mode != 1 || item->data(kModifiedRole).toBool();
        show = show && (mode != 2 || m_conflictIds.contains(id));
        if (show && !q.isEmpty())
            show = item->text().contains(q, Qt::CaseInsensitive) || id.contains(q, Qt::CaseInsensitive)
                || m_table->item(row, kColShortcut)->text().contains(q, Qt::CaseInsensitive)
                || m_table->item(row, kColWhere)->text().contains(q, Qt::CaseInsensitive);
        m_table->setRowHidden(row, !show);
    }
}

void KeybindingsDialog::selectCommand(const QString& id) {
    for (int row = 0; row < m_table->rowCount(); ++row)
        if (m_table->item(row, kColCommand)->data(Qt::UserRole).toString() == id) {
            m_table->setCurrentCell(row, kColCommand);
            m_table->scrollToItem(m_table->item(row, kColCommand));
            return;
        }
}

QString KeybindingsDialog::titleOf(const QString& id) const {
    for (int row = 0; row < m_table->rowCount(); ++row) {
        auto* item = m_table->item(row, kColCommand);
        if (item->data(Qt::UserRole).toString() == id) return item->text();
    }
    return id;
}

void KeybindingsDialog::applyCurrent() {
    const QString id = selectedCommandId();
    if (id.isEmpty() || !m_store) return;
    const QString shortcut = m_edit
        ? m_edit->keySequence().toString(QKeySequence::PortableText) : QString();
    const QString conflictId = m_store->conflictingCommand(id, shortcut);
    if (!conflictId.isEmpty()) {
        m_conflict->setText(qtTrId("快捷键 %1 已被「%2」占用")
                                .arg(QKeySequence::fromString(shortcut).toString(QKeySequence::NativeText),
                                     titleOf(conflictId)));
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
    auto* item = m_table->item(row, kColCommand);
    return item ? item->data(Qt::UserRole).toString() : QString{};
}
