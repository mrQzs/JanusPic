#include <QCoreApplication>
#include "KeybindingsDialog.h"
#include "KeybindingsStore.h"
#include "ShortcutBinding.h"
#include "janus/plugin/CommandRegistry.h"
#include <QApplication>
#include <QButtonGroup>
#include <QComboBox>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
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
constexpr int kCaptureRole  = Qt::UserRole + 2;   // 正在录制:已按住的修饰键文字(空串 = 还没按)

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
        if (const QVariant held = index.data(kCaptureRole); held.isValid()) {
            paintCapture(p, opt, held.toString());
            return;
        }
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
        if (f.pixelSize() > 0) f.setPixelSize(qMax(1, qRound(f.pixelSize() * 0.9)));
        else f.setPointSizeF(f.pointSizeF() > 0 ? f.pointSizeF() * 0.9 : 9);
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

private:
    // B10-08 录制中:强调色虚线框,框里是已按住的修饰键「Ctrl+Alt+…」和「请按下新的组合键」。
    static void paintCapture(QPainter* p, const QStyleOptionViewItem& opt, const QString& held) {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        QFont f = opt.font;
        if (f.pixelSize() > 0) f.setPixelSize(qMax(1, qRound(f.pixelSize() * 0.9)));
        else f.setPointSizeF(f.pointSizeF() > 0 ? f.pointSizeF() * 0.9 : 9);
        const QFontMetrics fm(f);
        const int h = fm.height() + 8;
        const QRectF box(opt.rect.left() + 4.5, opt.rect.center().y() - h / 2.0 + 0.5,
                         opt.rect.width() - 9.0, h - 1.0);
        const QColor accent = opt.palette.color(QPalette::Link);
        p->setPen(QPen(accent, 1.5, Qt::DashLine));
        p->setBrush(opt.palette.color(QPalette::Base));
        p->drawRoundedRect(box, 6, 6);
        const QRectF inner = box.adjusted(8, 0, -8, 0);
        qreal x = inner.left();
        if (!held.isEmpty()) {
            QFont bold = f;
            bold.setWeight(QFont::DemiBold);
            p->setFont(bold);
            p->setPen(accent);
            const QString lead = held + QStringLiteral("…");
            p->drawText(QRectF(x, inner.top(), inner.width(), inner.height()),
                        Qt::AlignVCenter | Qt::AlignLeft, lead);
            x += QFontMetrics(bold).horizontalAdvance(lead) + 6;
        }
        p->setFont(f);
        p->setPen(held.isEmpty() ? accent : opt.palette.color(QPalette::PlaceholderText));
        const QRectF rest(x, inner.top(), std::max<qreal>(0, inner.right() - x), inner.height());
        p->drawText(rest, Qt::AlignVCenter | Qt::AlignLeft,
                    fm.elidedText(qtTrId("请按下新的组合键"), Qt::ElideRight, int(rest.width())));
        p->restore();
    }
};

// 只按住修饰键时显示「Ctrl+Alt+」:QKeySequence 不能只有修饰键,拼一个占位键再去掉。
QString heldModifiersText(Qt::KeyboardModifiers mods) {
    mods &= Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier;
    if (!mods) return {};
    QString text = QKeySequence(QKeyCombination(mods, Qt::Key_A)).toString(QKeySequence::NativeText);
    text.chop(1);
    return text;
}

bool isModifierKey(int key) {
    return key == Qt::Key_Control || key == Qt::Key_Shift || key == Qt::Key_Alt
        || key == Qt::Key_Meta || key == Qt::Key_AltGr || key == Qt::Key_unknown;
}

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
    setWindowFlags(windowFlags() | Qt::WindowMinMaxButtonsHint);
    setSizeGripEnabled(true);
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
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    m_table->installEventFilter(this);
    layout->addWidget(m_table, 1);

    // ---- 表格下:当前操作的说明(录制中 / 冲突时换成对应的话)· 命令与冲突计数 ----
    auto* hintRow = new QHBoxLayout;
    m_hint = new QLabel(this);
    m_hint->setObjectName(QStringLiteral("keybindingsHint"));
    m_hint->setProperty("janusRole", "faint");
    m_hint->setWordWrap(true);
    hintRow->addWidget(m_hint, 1);
    m_count = new QLabel(this);
    m_count->setObjectName(QStringLiteral("keybindingsCount"));
    m_count->setProperty("janusRole", "faint");
    hintRow->addWidget(m_count);
    layout->addLayout(hintRow);

    auto* bottom = new QHBoxLayout;
    bottom->addStretch();
    auto* presetBtn = new QPushButton(qtTrId("恢复此预设默认"), this);
    presetBtn->setObjectName(QStringLiteral("keybindingsApplyPreset"));
    auto* closeBtn  = new QPushButton(qtTrId("关闭"), this);
    bottom->addWidget(presetBtn);
    bottom->addWidget(closeBtn);
    layout->addLayout(bottom);

    // 表格内操作不能让 Enter 被 autoDefault 按钮抢走（收藏夹面板同款教训）。
    for (QPushButton* btn : {presetBtn, importBtn, exportBtn, closeBtn, m_keepFirst, m_rebindSecond}) {
        btn->setAutoDefault(false);
        btn->setDefault(false);
    }

    // 换行即放弃正在录的那一行(按键不会落到别的命令上)。
    connect(m_table, &QTableWidget::currentCellChanged, this,
            [this](int, int, int, int) { endCapture(); });
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int) { startCapture(row); });
    connect(m_table, &QWidget::customContextMenuRequested, this, &KeybindingsDialog::showContextMenu);
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString&) { applyFilter(); });
    connect(m_filter, &QButtonGroup::idClicked, this, [this](int) { applyFilter(); });
    connect(presetBtn, &QPushButton::clicked, this, [this]() {
        if (!m_store) return;
        m_store->applyPreset(m_presets->currentText());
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
        startCapture(m_table->currentRow());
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
    showHint();
}

void KeybindingsDialog::reload() {
    if (!m_table) return;
    endCapture();
    const QString remembered = selectedCommandId();
    m_table->setRowCount(0);
    if (!m_registry) return;

    auto commands = m_registry->all();
    std::sort(commands.begin(), commands.end(),
              [](const janus::plugin::Command& a, const janus::plugin::Command& b) {
                  return a.id < b.id;
              });
    for (const auto& cmd : commands) {
        if (cmd.anchor.startsWith(QLatin1String("internal"))) continue;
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

void KeybindingsDialog::startCapture(int row) {
    QTableWidgetItem* command = m_table->item(row, kColCommand);
    if (!command || !m_store) return;
    endCapture();
    m_captureId = command->data(Qt::UserRole).toString();
    m_table->item(row, kColShortcut)->setData(kCaptureRole, QString());
    m_table->setFocus(Qt::OtherFocusReason);
    showHint();
}

void KeybindingsDialog::endCapture() {
    if (m_captureId.isEmpty()) return;
    m_captureId.clear();
    for (int row = 0; row < m_table->rowCount(); ++row)
        if (QTableWidgetItem* keys = m_table->item(row, kColShortcut); keys && keys->data(kCaptureRole).isValid())
            keys->setData(kCaptureRole, QVariant());
    showHint();
}

void KeybindingsDialog::captureKey(QKeyEvent* event) {
    const QString id = m_captureId;
    const int key = event->key();
    const Qt::KeyboardModifiers mods = event->modifiers() & ~Qt::KeypadModifier;
    if (isModifierKey(key)) {
        for (int row = 0; row < m_table->rowCount(); ++row)
            if (QTableWidgetItem* keys = m_table->item(row, kColShortcut); keys && keys->data(kCaptureRole).isValid())
                keys->setData(kCaptureRole, heldModifiersText(mods));
        return;
    }
    if (mods == Qt::NoModifier && key == Qt::Key_Escape) {
        endCapture();
        return;
    }
    const bool clear = mods == Qt::NoModifier && (key == Qt::Key_Backspace || key == Qt::Key_Delete);
    const QString shortcut = clear ? QString()
        : QKeySequence(QKeyCombination(mods, Qt::Key(key))).toString(QKeySequence::PortableText);
#ifdef Q_OS_MACOS
    if (!clear && janus::keybindings::isReservedMacShortcut(shortcut)) {
        showHint(qtTrId("%1 已被「%2」占用，换一个组合键，或按 Esc 取消。")
                     .arg(QKeySequence::fromString(shortcut).toString(QKeySequence::NativeText),
                          QStringLiteral("macOS")),
                 true);
        return;
    }
#endif
    if (const QString taken = m_store->conflictingCommand(id, shortcut); !taken.isEmpty()) {
        // 不落盘,留在录制里换一个(同一组键给两条命令时 Qt 哪个都不触发)。
        showHint(qtTrId("%1 已被「%2」占用，换一个组合键，或按 Esc 取消。")
                     .arg(QKeySequence::fromString(shortcut).toString(QKeySequence::NativeText),
                          titleOf(taken)),
                 true);
        return;
    }
    m_store->setOverride(id, shortcut);
    reload();
    selectCommand(id);
}

void KeybindingsDialog::showHint(const QString& text, bool problem) {
    m_hint->setText(!text.isEmpty() ? text
        : !m_captureId.isEmpty() ? qtTrId("Esc 取消 · Backspace 清除 · 按下后立即检查冲突")
                                 : qtTrId("双击一行录制新快捷键 · 改动即时生效"));
    const char* role = problem ? "danger" : "faint";
    if (m_hint->property("janusRole").toByteArray() != role) {
        m_hint->setProperty("janusRole", role);
        m_hint->style()->unpolish(m_hint);
        m_hint->style()->polish(m_hint);
    }
}

void KeybindingsDialog::showContextMenu(const QPoint& pos) {
    const int row = m_table->rowAt(pos.y());
    QTableWidgetItem* command = m_table->item(row, kColCommand);
    if (!command || !m_store) return;
    m_table->setCurrentCell(row, kColCommand);
    const QString id = command->data(Qt::UserRole).toString();
    QMenu menu(this);
    QAction* record = menu.addAction(qtTrId("录制新快捷键"));
    QAction* clear = menu.addAction(qtTrId("清除快捷键"));
    clear->setEnabled(!m_store->effectiveShortcut(id).isEmpty());
    QAction* restore = menu.addAction(qtTrId("恢复默认"));
    restore->setEnabled(m_store->hasOverride(id));
    QAction* chosen = menu.exec(m_table->viewport()->mapToGlobal(pos));
    if (chosen == record) {
        startCapture(row);
    } else if (chosen == clear) {
        m_store->setOverride(id, QString());
        reload();
    } else if (chosen == restore) {
        m_store->clearOverride(id);
        reload();
    }
}

bool KeybindingsDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched != m_table) return QDialog::eventFilter(watched, event);
    if (m_captureId.isEmpty()) {
        if (event->type() == QEvent::KeyPress) {
            const int key = static_cast<QKeyEvent*>(event)->key();
            if ((key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_F2)
                && m_table->currentRow() >= 0) {
                startCapture(m_table->currentRow());
                return true;
            }
        }
        return QDialog::eventFilter(watched, event);
    }
    switch (event->type()) {
    case QEvent::ShortcutOverride:   // 录制时按键一律归录制,不触发任何快捷键
        event->accept();
        return true;
    case QEvent::KeyPress:
        captureKey(static_cast<QKeyEvent*>(event));
        return true;
    case QEvent::KeyRelease:
        if (isModifierKey(static_cast<QKeyEvent*>(event)->key()))
            captureKey(static_cast<QKeyEvent*>(event));   // 松开修饰键:显示随之变回
        return true;
    case QEvent::FocusOut: {
        // 切去别的窗口(比如回主窗口试键)不算放弃;点到本窗别处才算。
        const Qt::FocusReason reason = static_cast<QFocusEvent*>(event)->reason();
        if (reason != Qt::ActiveWindowFocusReason && reason != Qt::PopupFocusReason) endCapture();
        break;
    }
    default:
        break;
    }
    return QDialog::eventFilter(watched, event);
}

QString KeybindingsDialog::selectedCommandId() const {
    if (!m_table) return {};
    const int row = m_table->currentRow();
    if (row < 0) return {};
    auto* item = m_table->item(row, kColCommand);
    return item ? item->data(Qt::UserRole).toString() : QString{};
}
