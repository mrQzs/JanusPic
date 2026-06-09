#include "RecentHistoryDialog.h"

#include <QDateTime>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QHeaderView>
#include <QPushButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace janus::ui {

namespace {

constexpr int kPathRole = Qt::UserRole;

// 把"最近打开时间"映射到分组下标；下标越小越近。无效时间归入"更早"。
int bucketOf(const QDateTime& dt, const QDate& today) {
    if (!dt.isValid()) return 4;
    const qint64 days = dt.date().daysTo(today);
    if (days <= 0) return 0;    // 今天（含异常的未来时间）
    if (days == 1) return 1;    // 昨天
    if (days <= 7) return 2;    // 过去 7 天
    if (days <= 30) return 3;   // 过去 30 天
    return 4;                   // 更早
}

// 列 1 的时间文本：今天/昨天只给时分，更久给日期，无效给空。
QString timeText(const QDateTime& dt, int bucket) {
    if (!dt.isValid()) return {};
    if (bucket == 0 || bucket == 1) return dt.toString(QStringLiteral("HH:mm"));
    return dt.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

}  // namespace

RecentHistoryDialog::RecentHistoryDialog(const QList<janus::core::RecentEntry>& entries,
                                         QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("浏览历史"));
    resize(560, 460);

    auto* layout = new QVBoxLayout(this);

    m_tree = new QTreeWidget(this);
    m_tree->setColumnCount(2);
    m_tree->setHeaderLabels({QStringLiteral("文件"), QStringLiteral("最近打开")});
    m_tree->setRootIsDecorated(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tree->setAlternatingRowColors(true);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    layout->addWidget(m_tree);

    buildTree(entries);

    auto* buttons = new QDialogButtonBox(this);
    auto* openBtn = buttons->addButton(QStringLiteral("打开"), QDialogButtonBox::AcceptRole);
    openBtn->setDefault(true);
    auto* clearBtn = buttons->addButton(QStringLiteral("清除历史"), QDialogButtonBox::DestructiveRole);
    buttons->addButton(QStringLiteral("关闭"), QDialogButtonBox::RejectRole);
    layout->addWidget(buttons);

    connect(m_tree, &QTreeWidget::itemDoubleClicked, this,
            [this](QTreeWidgetItem* it, int) { chooseItem(it); });
    connect(openBtn, &QPushButton::clicked, this, &RecentHistoryDialog::chooseCurrent);
    connect(clearBtn, &QPushButton::clicked, this, [this]() {
        emit clearRequested();
        reject();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

void RecentHistoryDialog::buildTree(const QList<janus::core::RecentEntry>& entries) {
    static const char* const kLabels[] = {
        "今天", "昨天", "过去 7 天", "过去 30 天", "更早"};

    const QDate today = QDate::currentDate();
    QTreeWidgetItem* groups[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};

    for (const janus::core::RecentEntry& e : entries) {
        if (e.path.isEmpty()) continue;
        const int b = bucketOf(e.lastOpened, today);
        if (!groups[b]) {
            groups[b] = new QTreeWidgetItem(m_tree);
            groups[b]->setText(0, QString::fromUtf8(kLabels[b]));
            groups[b]->setFirstColumnSpanned(true);
            groups[b]->setFlags(Qt::ItemIsEnabled);   // 组标题不可选/不可打开
            QFont f = groups[b]->font(0);
            f.setBold(true);
            groups[b]->setFont(0, f);
            groups[b]->setExpanded(true);
        }
        auto* item = new QTreeWidgetItem(groups[b]);
        item->setText(0, QFileInfo(e.path).fileName());
        item->setText(1, timeText(e.lastOpened, b));
        item->setToolTip(0, e.path);
        item->setData(0, kPathRole, e.path);
    }

    if (m_tree->topLevelItemCount() == 0) {
        auto* empty = new QTreeWidgetItem(m_tree);
        empty->setText(0, QStringLiteral("（暂无历史记录）"));
        empty->setFlags(Qt::ItemIsEnabled);
    }
}

void RecentHistoryDialog::chooseCurrent() {
    chooseItem(m_tree ? m_tree->currentItem() : nullptr);
}

void RecentHistoryDialog::chooseItem(QTreeWidgetItem* it) {
    if (!it) return;
    const QString p = it->data(0, kPathRole).toString();
    if (p.isEmpty()) return;   // 组标题或占位行：忽略（双击组标题不应打开上次选中项）
    m_selectedPath = p;
    accept();
}

}  // namespace janus::ui
