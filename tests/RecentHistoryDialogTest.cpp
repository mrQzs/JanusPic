// P09：浏览历史对话框的时间分组与"双击组标题不应打开上次选中项"回归。
// RecentHistoryDialog 为 ui/src 私有类，单测直接编译其源文件。

#include "RecentHistoryDialog.h"

#include "janus/core/RecentFiles.h"

#include <QtTest>
#include <QApplication>
#include <QDateTime>
#include <QTreeWidget>
#include <QTreeWidgetItem>

using namespace janus;

namespace {
QList<core::RecentEntry> sampleEntries() {
    QList<core::RecentEntry> es;
    es.append({QStringLiteral("C:/a/today.png"),  QDateTime::currentDateTime()});
    es.append({QStringLiteral("C:/a/recent.png"), QDateTime::currentDateTime().addDays(-3)});
    es.append({QStringLiteral("C:/a/old.png"),    QDateTime::currentDateTime().addDays(-40)});
    es.append({QStringLiteral("C:/a/unknown.png"), QDateTime()});   // 无时间 -> 更早
    return es;
}
}  // namespace

class RecentHistoryDialogTest : public QObject {
    Q_OBJECT
private slots:
    void groupsEntriesByTime();
    void doubleClickGroupHeaderDoesNotOpen();
    void doubleClickFileOpensIt();
};

void RecentHistoryDialogTest::groupsEntriesByTime() {
    ui::RecentHistoryDialog dlg(sampleEntries());
    auto* tree = dlg.findChild<QTreeWidget*>();
    QVERIFY(tree);

    // 首见顺序：今天 / 过去 7 天 / 更早（-40 天与无时间都归更早）
    QCOMPARE(tree->topLevelItemCount(), 3);
    QCOMPARE(tree->topLevelItem(0)->text(0), QStringLiteral("今天"));
    QCOMPARE(tree->topLevelItem(0)->childCount(), 1);
    QVERIFY(tree->topLevelItem(0)->child(0)->data(0, Qt::UserRole)
                .toString().endsWith(QStringLiteral("today.png")));
    QCOMPARE(tree->topLevelItem(1)->text(0), QStringLiteral("过去 7 天"));
    QCOMPARE(tree->topLevelItem(2)->text(0), QStringLiteral("更早"));
    QCOMPARE(tree->topLevelItem(2)->childCount(), 2);

    // 组标题本身不携带路径
    QVERIFY(tree->topLevelItem(0)->data(0, Qt::UserRole).toString().isEmpty());
}

void RecentHistoryDialogTest::doubleClickGroupHeaderDoesNotOpen() {
    ui::RecentHistoryDialog dlg(sampleEntries());
    auto* tree = dlg.findChild<QTreeWidget*>();
    QVERIFY(tree);
    QTreeWidgetItem* group = tree->topLevelItem(0);          // "今天" 组标题
    QTreeWidgetItem* file  = group->child(0);
    QVERIFY(group && file);

    // 先让一个文件项成为 currentItem，再"双击"组标题：修复前(用 currentItem())会误开该文件。
    tree->setCurrentItem(file);
    QMetaObject::invokeMethod(tree, "itemDoubleClicked",
                              Q_ARG(QTreeWidgetItem*, group), Q_ARG(int, 0));
    QVERIFY(dlg.selectedPath().isEmpty());
    QVERIFY(dlg.result() != QDialog::Accepted);   // 未被当作选中项 accept()
}

void RecentHistoryDialogTest::doubleClickFileOpensIt() {
    ui::RecentHistoryDialog dlg(sampleEntries());
    auto* tree = dlg.findChild<QTreeWidget*>();
    QVERIFY(tree);
    QTreeWidgetItem* file = tree->topLevelItem(0)->child(0);
    QVERIFY(file);

    QMetaObject::invokeMethod(tree, "itemDoubleClicked",
                              Q_ARG(QTreeWidgetItem*, file), Q_ARG(int, 0));
    QVERIFY(dlg.selectedPath().endsWith(QStringLiteral("today.png")));
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    RecentHistoryDialogTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "RecentHistoryDialogTest.moc"
