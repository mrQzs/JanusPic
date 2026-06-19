#include "FolderTreePanel.h"

#include <QtTest/QtTest>
#include <QListWidget>
#include <QSignalSpy>

using janus::ui::FolderTreePanel;

class FolderTreePanelTest : public QObject {
    Q_OBJECT
private slots:
    void quickAccessHasStandardLocations() {
        FolderTreePanel panel;
        auto* list = panel.findChild<QListWidget*>();
        QVERIFY(list);
        QVERIFY(list->count() >= 1);
        for (int i = 0; i < list->count(); ++i)
            QVERIFY(!list->item(i)->data(Qt::UserRole).toString().isEmpty());
    }
    void activatingQuickItemEmitsNavigate() {
        FolderTreePanel panel;
        auto* list = panel.findChild<QListWidget*>();
        QVERIFY(list && list->count() >= 1);
        QSignalSpy spy(&panel, &FolderTreePanel::navigate);
        list->setCurrentRow(0);
        QTest::keyClick(list, Qt::Key_Return);   // 键盘激活（离屏可靠）
        QTRY_COMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(),
                 list->item(0)->data(Qt::UserRole).toString());
    }
    void setCurrentDirSyncsQuickAccess() {
        FolderTreePanel panel;
        auto* list = panel.findChild<QListWidget*>();
        QVERIFY(list && list->count() >= 1);
        const QString p = list->item(0)->data(Qt::UserRole).toString();
        QSignalSpy spy(&panel, &FolderTreePanel::navigate);
        panel.setCurrentDir(p);
        QCOMPARE(list->currentRow(), 0);          // 快速访问选中已同步
        QCOMPARE(spy.count(), 0);                 // setCurrentDir 不得发 navigate
    }
};

QTEST_MAIN(FolderTreePanelTest)
#include "FolderTreePanelTest.moc"
