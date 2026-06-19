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
};

QTEST_MAIN(FolderTreePanelTest)
#include "FolderTreePanelTest.moc"
