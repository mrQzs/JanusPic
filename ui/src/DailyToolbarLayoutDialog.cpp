#include "DailyToolbarLayoutDialog.h"

#include <QDialogButtonBox>
#include <QApplication>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QMimeData>
#include <QPushButton>
#include <QPointer>
#include <QTreeWidget>
#include <QTimer>
#include <QUuid>
#include <QVBoxLayout>
#include <functional>

namespace janus::ui {
namespace {
constexpr auto mimeType = "application/x-janus-daily-toolbar-tools";
constexpr int idsRole = Qt::UserRole;

QString toolLabel(const QString& id) {
    if (id == QLatin1String("open")) return qtTrId("打开");
    if (id == QLatin1String("browse")) return qtTrId("浏览");
    if (id == QLatin1String("prev")) return qtTrId("上一张");
    if (id == QLatin1String("next")) return qtTrId("下一张");
    if (id == QLatin1String("fit")) return qtTrId("适应窗口");
    if (id == QLatin1String("actual")) return qtTrId("实际大小");
    if (id == QLatin1String("zoomOut")) return qtTrId("缩小");
    if (id == QLatin1String("zoomIn")) return qtTrId("放大");
    if (id == QLatin1String("properties")) return qtTrId("属性");
    if (id == QLatin1String("fullscreen")) return qtTrId("全屏");
    return id;
}

// The editor owns all moves. Qt's default model copy/remove must not run after
// a drop: a group and a leaf are two presentations of the same stable IDs.
class ToolDrag {
public:
    explicit ToolDrag(QWidget* owner) {
        m_token = owner->property("dailyToolbarDragToken").toString();
        if (m_token.isEmpty()) {
            m_token = QUuid::createUuid().toString(QUuid::WithoutBraces);
            owner->setProperty("dailyToolbarDragToken", m_token);
        }
    }
    void schedule(QWidget* source, const QStringList& ids) const {
        if (ids.isEmpty() || source->property("dailyToolbarDragPending").toBool()) return;
        source->setProperty("dailyToolbarDragPending", true);
        // QAbstractItemView accesses its private state after startDrag returns.
        // Leave that mouseMove stack before entering OLE's nested event loop,
        // where closing the dialog can destroy the entire source view.
        const QPointer<QWidget> guard(source);
        QTimer::singleShot(0, qApp, [copy = *this, guard, ids] {
            if (!guard) return;
            if (!guard->isVisible() || !(QGuiApplication::mouseButtons() & Qt::LeftButton)) {
                guard->setProperty("dailyToolbarDragPending", false);
                return;
            }
            copy.start(guard, ids);
            if (guard) guard->setProperty("dailyToolbarDragPending", false);
        });
    }
    void start(QWidget* source, const QStringList& ids) const {
        if (ids.isEmpty()) return;
        auto* mime = new QMimeData;
        QJsonArray payload;
        payload.append(m_token);
        for (const auto& id : ids) payload.append(id);
        mime->setData(mimeType, QJsonDocument(payload).toJson(QJsonDocument::Compact));
        // Windows OLE can call QDrag after the originating editor closes.
        // Keep both the drag and its QObject source alive for the native loop;
        // the editor-scoped MIME token, not QDropEvent::source(), authorizes a
        // move. QDragPrivate stores source as a raw pointer in Qt 6.10.1.
        QPointer<QDrag> drag = new QDrag(qApp);
        const auto sourceGone = QObject::connect(source, &QObject::destroyed, drag,
                                                [] { QDrag::cancel(); });
        drag->setMimeData(mime);
        drag->exec(Qt::MoveAction, Qt::MoveAction);
        QObject::disconnect(sourceGone);
        if (drag) drag->deleteLater();
    }
    QStringList ids(const QMimeData* mime) const {
        if (!mime->hasFormat(mimeType)) return {};
        const QJsonArray payload = QJsonDocument::fromJson(mime->data(mimeType)).array();
        if (payload.size() < 2 || payload.first().toString() != m_token) return {};
        QStringList result;
        for (qsizetype i = 1; i < payload.size(); ++i) {
            const auto id = payload[i].toString();
            if (!DailyToolbarLayoutModel::knownIds().contains(id) || result.contains(id))
                return {};
            result.append(id);
        }
        return result;
    }
private:
    QString m_token;
};

class ToolTree final : public QTreeWidget {
public:
    explicit ToolTree(QWidget* owner) : QTreeWidget(owner), drag(owner) {
        setHeaderHidden(true);
        setDragDropMode(QAbstractItemView::DragDrop);
        setDefaultDropAction(Qt::MoveAction);
        setSelectionMode(QAbstractItemView::SingleSelection);
        setDragEnabled(true);
        setAcceptDrops(true);
    }
    std::function<void(const QStringList&, QTreeWidgetItem*, int)> dropped;
protected:
    void startDrag(Qt::DropActions) override {
        if (auto* item = currentItem()) drag.schedule(this, item->data(0, idsRole).toStringList());
    }
    void dragEnterEvent(QDragEnterEvent* event) override {
        if (!drag.ids(event->mimeData()).isEmpty()) event->acceptProposedAction();
    }
    void dragMoveEvent(QDragMoveEvent* event) override {
        if (!drag.ids(event->mimeData()).isEmpty()) event->acceptProposedAction();
    }
    void dropEvent(QDropEvent* event) override {
        const auto ids = drag.ids(event->mimeData());
        if (ids.isEmpty()) return;
        auto* item = itemAt(event->position().toPoint());
        int edge = 0;
        if (item) {
            const QRect rect = visualItemRect(item);
            const qreal relativeY = event->position().y() - rect.top();
            if (relativeY < rect.height() / 4.0) edge = -1;
            else if (relativeY >= rect.height() * 3.0 / 4.0) edge = 1;
        }
        if (dropped) dropped(ids, item, edge);
        event->setDropAction(Qt::MoveAction);
        event->accept();
    }
private:
    ToolDrag drag;
};

class HiddenTools final : public QListWidget {
public:
    explicit HiddenTools(QWidget* owner) : QListWidget(owner), drag(owner) {
        setDragDropMode(QAbstractItemView::DragDrop);
        setDefaultDropAction(Qt::MoveAction);
        setDragEnabled(true);
        setAcceptDrops(true);
    }
    std::function<void(const QStringList&, int)> dropped;
protected:
    void startDrag(Qt::DropActions) override {
        if (auto* item = currentItem()) drag.schedule(this, {item->data(idsRole).toString()});
    }
    void dragEnterEvent(QDragEnterEvent* event) override {
        if (!drag.ids(event->mimeData()).isEmpty()) event->acceptProposedAction();
    }
    void dragMoveEvent(QDragMoveEvent* event) override {
        if (!drag.ids(event->mimeData()).isEmpty()) event->acceptProposedAction();
    }
    void dropEvent(QDropEvent* event) override {
        const auto ids = drag.ids(event->mimeData());
        if (ids.isEmpty()) return;
        auto* item = itemAt(event->position().toPoint());
        int target = item ? row(item) : count();
        if (item && event->position().y() > visualItemRect(item).center().y()) ++target;
        if (dropped) dropped(ids, target);
        event->setDropAction(Qt::MoveAction);
        event->accept();
    }
private:
    ToolDrag drag;
};
} // namespace

DailyToolbarLayoutDialog::DailyToolbarLayoutDialog(const DailyToolbarLayout& layout,
                                                   QWidget* parent, bool unsupportedStoredSchema)
    : QDialog(parent), m_layout(DailyToolbarLayoutModel::normalize(layout)) {
    setObjectName(QStringLiteral("dailyToolbarLayoutDialog"));
    setWindowTitle(qtTrId("自定义工具栏"));
    resize(fontMetrics().horizontalAdvance(windowTitle()) * 8, fontMetrics().height() * 30);
    auto* root = new QVBoxLayout(this);
    auto* help = new QLabel(qtTrId("拖到工具中央可合并为组；拖到顶层行边缘或下方空白可拆出按钮；组内行边缘用于排序。也可使用下方按钮。"), this);
    help->setWordWrap(true);
    root->addWidget(help);
    auto* rule = new QLabel(qtTrId("工具组主按钮始终使用组内最下方的可用工具，不记忆最近使用项。日常看图、编辑和更多入口固定保留。"), this);
    rule->setWordWrap(true);
    root->addWidget(rule);
    if (unsupportedStoredSchema) {
        auto* warning = new QLabel(qtTrId("已保存的布局来自不支持的版本。当前显示默认布局；仅点击确定或恢复日常布局时替换已保存内容。"), this);
        warning->setObjectName(QStringLiteral("dailyToolbarSchemaNotice"));
        warning->setWordWrap(true);
        root->addWidget(warning);
    }
    auto* lists = new QHBoxLayout;
    auto* left = new QVBoxLayout;
    auto* visibleLabel = new QLabel(qtTrId("工具栏中显示"), this);
    left->addWidget(visibleLabel);
    auto* visible = new ToolTree(this);
    m_visible = visible;
    m_visible->setObjectName(QStringLiteral("dailyToolbarVisibleList"));
    m_visible->setAccessibleName(visibleLabel->text());
    visibleLabel->setBuddy(m_visible);
    left->addWidget(m_visible, 1);
    lists->addLayout(left, 2);
    auto* right = new QVBoxLayout;
    auto* hiddenLabel = new QLabel(qtTrId("隐藏工具"), this);
    right->addWidget(hiddenLabel);
    auto* hidden = new HiddenTools(this);
    m_hidden = hidden;
    m_hidden->setObjectName(QStringLiteral("dailyToolbarHiddenList"));
    m_hidden->setAccessibleName(hiddenLabel->text());
    hiddenLabel->setBuddy(m_hidden);
    connect(m_visible, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem* item) { if (item) m_hidden->setCurrentRow(-1); });
    connect(m_hidden, &QListWidget::currentItemChanged, this,
            [this](QListWidgetItem* item) { if (item) m_visible->setCurrentItem(nullptr); });
    right->addWidget(m_hidden, 1);
    lists->addLayout(right, 1);
    root->addLayout(lists, 1);
    auto* controls = new QHBoxLayout;
    const auto addButton = [&](const char* label, const char* name, auto operation) {
        auto* button = new QPushButton(qtTrId(label), this);
        button->setObjectName(QLatin1String(name));
        controls->addWidget(button);
        connect(button, &QPushButton::clicked, this, operation);
        return button;
    };
    addButton(QT_TRID_NOOP("上移"), "dailyToolbarUpButton", [this] { moveSelected(-1); });
    addButton(QT_TRID_NOOP("下移"), "dailyToolbarDownButton", [this] { moveSelected(1); });
    addButton(QT_TRID_NOOP("并入上一组"), "dailyToolbarGroupButton", [this] { groupSelected(); });
    addButton(QT_TRID_NOOP("拆为独立按钮"), "dailyToolbarUngroupButton", [this] { ungroupSelected(); });
    addButton(QT_TRID_NOOP("隐藏"), "dailyToolbarHideButton", [this] { hideSelected(); });
    addButton(QT_TRID_NOOP("显示"), "dailyToolbarShowButton", [this] { showSelected(); });
    root->addLayout(controls);
    auto* reset = new QPushButton(qtTrId("恢复默认"), this);
    reset->setObjectName(QStringLiteral("dailyToolbarResetButton"));
    root->addWidget(reset, 0, Qt::AlignLeft);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->setObjectName(QStringLiteral("dailyToolbarDialogButtons"));
    root->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(reset, &QPushButton::clicked, this, [this] {
        m_layout = DailyToolbarLayoutModel::defaults(); populate();
    });
    visible->dropped = [this](const QStringList& ids, QTreeWidgetItem* target, int edge) {
        dropVisible(ids, target, edge);
    };
    hidden->dropped = [this](const QStringList& ids, int row) { dropHidden(ids, row); };
    populate();
}

void DailyToolbarLayoutDialog::populate(const QString& selectedId) {
    m_visible->clear();
    m_hidden->clear();
    for (const auto& position : m_layout.positions) {
        auto* item = new QTreeWidgetItem(m_visible);
        item->setData(0, idsRole, position);
        if (position.size() == 1) item->setText(0, toolLabel(position.first()));
        else {
            item->setText(0, qtTrId("工具组（%1 项）").arg(position.size()));
            for (const auto& id : position) {
                auto* child = new QTreeWidgetItem(item, {toolLabel(id)});
                child->setData(0, idsRole, QStringList{id});
                if (id == selectedId) m_visible->setCurrentItem(child);
            }
            item->setExpanded(true);
        }
        if (position.size() == 1 && position.first() == selectedId) m_visible->setCurrentItem(item);
    }
    for (const auto& id : m_layout.hidden) {
        auto* item = new QListWidgetItem(toolLabel(id), m_hidden);
        item->setData(idsRole, id);
        if (id == selectedId) m_hidden->setCurrentItem(item);
    }
    if (m_visible->currentItem()) m_visible->scrollToItem(m_visible->currentItem());
}

QStringList DailyToolbarLayoutDialog::selectedIds() const {
    return m_visible->currentItem() ? m_visible->currentItem()->data(0, idsRole).toStringList() : QStringList{};
}

int DailyToolbarLayoutDialog::positionOf(const QString& id) const {
    for (int i = 0; i < m_layout.positions.size(); ++i)
        if (m_layout.positions[i].contains(id)) return i;
    return -1;
}

void DailyToolbarLayoutDialog::moveSelected(int delta) {
    if (auto* item = m_hidden->currentItem()) {
        const int row = m_hidden->row(item);
        if (row + delta < 0 || row + delta >= m_hidden->count()) return;
        const QString id = item->data(idsRole).toString();
        m_layout = DailyToolbarLayoutModel::moveToHidden(m_layout, id, row + (delta > 0 ? 2 : -1));
        populate(id);
        return;
    }
    const auto ids = selectedIds();
    if (ids.isEmpty()) return;
    const int pos = positionOf(ids.first());
    if (pos < 0) return;
    auto* item = m_visible->currentItem();
    if (item->parent()) {
        const int index = m_layout.positions[pos].indexOf(ids.first());
        if (index + delta < 0 || index + delta >= m_layout.positions[pos].size()) return;
        m_layout = DailyToolbarLayoutModel::stackInPosition(m_layout, ids.first(), pos,
                                                            index + (delta > 0 ? 2 : -1));
    } else {
        if (pos + delta < 0 || pos + delta >= m_layout.positions.size()) return;
        m_layout = DailyToolbarLayoutModel::movePosition(m_layout, pos, pos + (delta > 0 ? 2 : -1));
    }
    populate(ids.first());
    // Keep whole-position selection when moving a group via the keyboard.
    if (ids.size() > 1 && m_visible->currentItem())
        m_visible->setCurrentItem(m_visible->currentItem()->parent());
}

void DailyToolbarLayoutDialog::hideSelected() {
    const auto ids = selectedIds();
    dropHidden(ids, m_layout.hidden.size());
}

void DailyToolbarLayoutDialog::showSelected() {
    if (auto* item = m_hidden->currentItem()) {
        const QString id = item->data(idsRole).toString();
        m_layout = DailyToolbarLayoutModel::moveToPosition(m_layout, id, m_layout.positions.size());
        populate(id);
    }
}

void DailyToolbarLayoutDialog::groupSelected() {
    const auto ids = selectedIds();
    if (ids.isEmpty()) return;
    const int pos = positionOf(ids.first());
    if (pos <= 0) return;
    const QString anchor = m_layout.positions[pos - 1].first();
    for (const auto& id : ids) {
        const int target = positionOf(anchor);
        m_layout = DailyToolbarLayoutModel::stackInPosition(m_layout, id, target,
                                                            m_layout.positions[target].size());
    }
    populate(ids.first());
}

void DailyToolbarLayoutDialog::ungroupSelected() {
    const auto ids = selectedIds();
    if (ids.isEmpty()) return;
    const int pos = positionOf(ids.first());
    if (pos < 0 || m_layout.positions[pos].size() == 1) return;
    // A selected group splits in place; a selected member moves immediately
    // after its former group. Use the stable previous ID when indices shift.
    if (ids.size() > 1) {
        m_layout.positions.removeAt(pos);
        int target = pos;
        for (const auto& id : ids) m_layout.positions.insert(target++, QStringList{id});
    } else {
        m_layout = DailyToolbarLayoutModel::moveToPosition(m_layout, ids.first(), pos + 1);
    }
    populate(ids.first());
}

void DailyToolbarLayoutDialog::dropVisible(const QStringList& ids, QTreeWidgetItem* target, int edge) {
    if (ids.isEmpty()) return;
    const auto targetIds = target ? target->data(0, idsRole).toStringList() : QStringList{};
    for (const auto& id : ids) if (targetIds.contains(id)) return;
    const QString anchor = targetIds.value(0);
    if (target && (target->parent() || edge == 0)) {
        int insert = target->parent() ? m_layout.positions[positionOf(anchor)].indexOf(anchor) + (edge > 0 ? 1 : 0)
                                     : m_layout.positions[positionOf(anchor)].size();
        for (const auto& id : ids) {
            const int position = positionOf(anchor);
            const int oldIndex = m_layout.positions[position].indexOf(id);
            m_layout = DailyToolbarLayoutModel::stackInPosition(m_layout, id, position, insert);
            if (oldIndex < 0 || oldIndex >= insert) ++insert;
        }
    } else {
        int insert = target ? positionOf(anchor) + (edge > 0 ? 1 : 0) : m_layout.positions.size();
        const int from = positionOf(ids.first());
        if (from >= 0 && m_layout.positions[from] == ids)
            m_layout = DailyToolbarLayoutModel::movePosition(m_layout, from, insert);
        else {
            // A member or hidden item is detached as a standalone position.
            for (const auto& id : ids) {
                m_layout = DailyToolbarLayoutModel::moveToPosition(m_layout, id, insert);
                insert = positionOf(id) + 1;
            }
        }
    }
    populate(ids.first());
}

void DailyToolbarLayoutDialog::dropHidden(const QStringList& ids, int targetRow) {
    for (const auto& id : ids) {
        m_layout = DailyToolbarLayoutModel::moveToHidden(m_layout, id, targetRow);
        targetRow = m_layout.hidden.indexOf(id) + 1;
    }
    populate(ids.value(0));
}
} // namespace janus::ui
