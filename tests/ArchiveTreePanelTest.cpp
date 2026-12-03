// F21 浏览器片2:ArchiveTreePanel 虚拟树契约(设计左栏「虚拟目录」/.tnode)。
#include "ArchiveTreePanel.h"

#include <QtTest/QtTest>
#include <QSignalSpy>
#include <QTreeWidget>

using janus::ui::ArchiveTreeNode;
using janus::ui::ArchiveTreePanel;

namespace {

ArchiveTreeNode sampleTree() {
    // 根(2 图) ├─ ch01(3 图) │ └─ extras(1 图) └─ ch02(5 图)
    ArchiveTreeNode root;
    root.relPath = QString();
    root.imageCount = 2;
    ArchiveTreeNode ch01; ch01.name = QStringLiteral("ch01");
    ch01.relPath = QStringLiteral("ch01"); ch01.imageCount = 3;
    ArchiveTreeNode extras; extras.name = QStringLiteral("extras");
    extras.relPath = QStringLiteral("ch01/extras"); extras.imageCount = 1;
    ch01.dirs.append(extras);
    ArchiveTreeNode ch02; ch02.name = QStringLiteral("ch02");
    ch02.relPath = QStringLiteral("ch02"); ch02.imageCount = 5;
    root.dirs.append(ch01);
    root.dirs.append(ch02);
    return root;
}

}  // namespace

class ArchiveTreePanelTest : public QObject {
    Q_OBJECT
private slots:
    void buildsItemsWithCountsAndRoot() {
        ArchiveTreePanel panel;
        panel.setTree(sampleTree(), QStringLiteral("Comic.cbz"));
        QCOMPARE(panel.itemCountForTest(), 4);   // 根+ch01+extras+ch02
        auto* tree = panel.findChild<QTreeWidget*>();
        QVERIFY(tree);
        auto* root = tree->topLevelItem(0);
        QCOMPARE(root->text(0), QStringLiteral("Comic.cbz"));
        QCOMPARE(root->text(1), QStringLiteral("2"));      // 直属图片数徽标
        QCOMPARE(root->child(0)->text(0), QStringLiteral("ch01"));
        QCOMPARE(root->child(0)->child(0)->text(1), QStringLiteral("1"));
        QVERIFY(root->isExpanded());                       // 整树默认展开
    }

    void clickEmitsRelPath() {
        ArchiveTreePanel panel;
        panel.setTree(sampleTree(), QStringLiteral("Comic.cbz"));
        auto* tree = panel.findChild<QTreeWidget*>();
        QSignalSpy spy(&panel, &ArchiveTreePanel::navigate);
        emit tree->itemClicked(tree->topLevelItem(0)->child(0)->child(0), 0);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("ch01/extras"));
        emit tree->itemClicked(tree->topLevelItem(0), 0);  // 根 → ""
        QCOMPARE(spy.at(1).at(0).toString(), QString());
    }

    void setCurrentDirHighlightsWithoutSignal() {
        ArchiveTreePanel panel;
        panel.setTree(sampleTree(), QStringLiteral("Comic.cbz"));
        QSignalSpy spy(&panel, &ArchiveTreePanel::navigate);
        panel.setCurrentDir(QStringLiteral("ch02"));
        auto* tree = panel.findChild<QTreeWidget*>();
        QVERIFY(tree->currentItem());
        QCOMPARE(tree->currentItem()->text(0), QStringLiteral("ch02"));
        QCOMPARE(spy.count(), 0);                          // 同步高亮零信号
    }

    // 片2 复核中1:真实键盘路径——Tab 聚焦树,方向键选中后 Enter 须发
    // navigate(不再以 emit itemClicked 模拟,防假绿)。
    void keyboardEnterActivatesNavigate() {
        ArchiveTreePanel panel;
        panel.setTree(sampleTree(), QStringLiteral("Comic.cbz"));
        panel.show();
        auto* tree = panel.findChild<QTreeWidget*>();
        tree->setFocus();
        panel.setCurrentDir(QStringLiteral("ch02"));
        QSignalSpy spy(&panel, &ArchiveTreePanel::navigate);
        QTest::keyClick(tree, Qt::Key_Return);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("ch02"));
    }

    void rebuildDoesNotAccumulate() {
        ArchiveTreePanel panel;
        panel.setTree(sampleTree(), QStringLiteral("A.cbz"));
        ArchiveTreeNode flat; flat.imageCount = 7;         // 无子目录
        panel.setTree(flat, QStringLiteral("B.zip"));
        QCOMPARE(panel.itemCountForTest(), 1);             // 仅根,旧树不残留
        panel.clear();
        QCOMPARE(panel.itemCountForTest(), 0);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ArchiveTreePanel, ArchiveTreePanelTest)
#include "ArchiveTreePanelTest.moc"
