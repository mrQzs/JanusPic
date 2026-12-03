#include "ViewerTabBar.h"

#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QMenu>
#include <QMouseEvent>
#include <QSignalSpy>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QtTest>

using janus::ui::ViewerTabBar;

class ViewerTabBarTest : public QObject {
    Q_OBJECT
private slots:
    void initialStateAndSyncTabsWithoutSpuriousSignals();
    void addButtonMiddleClickAndEmptyAreaDoubleClick();
    void moveTabAndRetintIcons();
    void contextMenuEnablementAndActions();
};

void ViewerTabBarTest::initialStateAndSyncTabsWithoutSpuriousSignals() {
    ViewerTabBar bar;
    QCOMPARE(bar.objectName(), QStringLiteral("viewerTabStrip"));
    QCOMPARE(bar.tabCount(), 0);
    QCOMPARE(bar.currentIndex(), -1);
    QVERIFY(bar.tabBar() != nullptr);
    QVERIFY(bar.addButton() != nullptr);

    QSignalSpy selSpy(&bar, &ViewerTabBar::tabSelected);
    bar.syncTabs({QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("C")},
                 {QStringLiteral("tipA"), QStringLiteral("tipB")},
                 {QStringLiteral("C:/a.png"), QString(), QStringLiteral("C:/c.png")}, 1);
    QCOMPARE(bar.tabCount(), 3);
    QCOMPARE(bar.currentIndex(), 1);
    QCOMPARE(bar.tabBar()->tabToolTip(0), QStringLiteral("tipA"));
    QCOMPARE(bar.tabBar()->tabToolTip(1), QStringLiteral("tipB"));
    QVERIFY(bar.tabBar()->tabToolTip(2).isEmpty());
    QCOMPARE(selSpy.count(), 0);

    // Out-of-range activeIndex is ignored without crash
    bar.syncTabs({QStringLiteral("A2"), QStringLiteral("B2"), QStringLiteral("C2")},
                 {}, {}, 99);
    QCOMPARE(bar.currentIndex(), 1);
    QCOMPARE(bar.tabBar()->tabText(0), QStringLiteral("A2"));

    // Shrink tabs
    bar.syncTabs({QStringLiteral("Only")}, {QStringLiteral("onlyTip")}, {}, 0);
    QCOMPARE(bar.tabCount(), 1);
    QCOMPARE(bar.currentIndex(), 0);
    QCOMPARE(bar.tabBar()->tabText(0), QStringLiteral("Only"));
    QCOMPARE(selSpy.count(), 0);

    bar.syncTabs({}, {}, {}, -1);
    QCOMPARE(bar.tabCount(), 0);
    QCOMPARE(bar.currentIndex(), -1);
}

void ViewerTabBarTest::addButtonMiddleClickAndEmptyAreaDoubleClick() {
    ViewerTabBar bar;
    bar.resize(520, 40);
    bar.show();
    QVERIFY(QTest::qWaitForWindowExposed(&bar));

    QSignalSpy newSpy(&bar, &ViewerTabBar::newTabRequested);
    QSignalSpy closeSpy(&bar, &ViewerTabBar::tabCloseRequested);

    bar.addButton()->click();
    QCOMPARE(newSpy.count(), 1);

    bar.syncTabs({QStringLiteral("Tab1"), QStringLiteral("Tab2")}, {}, {}, 0);
    QCoreApplication::processEvents();
    QTabBar* tb = bar.tabBar();
    QVERIFY(tb->count() == 2);

    const QPoint tab1Center = tb->tabRect(1).center();
    QTest::mouseClick(tb, Qt::MiddleButton, Qt::NoModifier, tab1Center);
    QCOMPARE(closeSpy.count(), 1);
    QCOMPARE(closeSpy.takeFirst().at(0).toInt(), 1);

    // Double click on an existing tab must NOT trigger newTabRequested
    const QPoint tab0Center = tb->tabRect(0).center();
    QTest::mouseDClick(tb, Qt::LeftButton, Qt::NoModifier, tab0Center);
    QCOMPARE(newSpy.count(), 1);

    // Ensure empty area outside tabs exists by widening tabBar for hit-test
    tb->setMinimumWidth(420);
    QCoreApplication::processEvents();
    const QPoint emptyPos(tb->width() - 10, tb->height() / 2);
    QVERIFY(tb->tabAt(emptyPos) < 0);

    QTest::mouseClick(tb, Qt::MiddleButton, Qt::NoModifier, emptyPos);
    QCOMPARE(closeSpy.count(), 0);

    QTest::mouseDClick(tb, Qt::LeftButton, Qt::NoModifier, emptyPos);
    QCOMPARE(newSpy.count(), 2);
}

void ViewerTabBarTest::moveTabAndRetintIcons() {
    ViewerTabBar bar;
    bar.syncTabs({QStringLiteral("One"), QStringLiteral("Two")}, {}, {}, 0);
    QSignalSpy moveSpy(&bar, &ViewerTabBar::tabMoved);

    bar.tabBar()->moveTab(0, 1);
    QCOMPARE(moveSpy.count(), 1);
    QCOMPARE(moveSpy.at(0).at(0).toInt(), 0);
    QCOMPARE(moveSpy.at(0).at(1).toInt(), 1);

    bar.retintIcons(QColor(0x21, 0xd3, 0xef), 2.0);
    QVERIFY(!bar.addButton()->icon().isNull());
}

void ViewerTabBarTest::contextMenuEnablementAndActions() {
    ViewerTabBar bar;
    bar.resize(520, 40);
    bar.show();
    QVERIFY(QTest::qWaitForWindowExposed(&bar));

    QTabBar* tb = bar.tabBar();
    QSignalSpy newSpy(&bar, &ViewerTabBar::newTabRequested);
    QSignalSpy closeSpy(&bar, &ViewerTabBar::tabCloseRequested);
    QSignalSpy closeOthersSpy(&bar, &ViewerTabBar::closeOtherTabsRequested);
    QSignalSpy closeRightSpy(&bar, &ViewerTabBar::closeTabsToRightRequested);
    QSignalSpy copySpy(&bar, &ViewerTabBar::copyTabPathRequested);

    // Empty area context menu does nothing
    tb->setMinimumWidth(400);
    QCoreApplication::processEvents();
    const QPoint emptyPos(tb->width() - 8, tb->height() / 2);
    QVERIFY(tb->tabAt(emptyPos) < 0);
    emit tb->customContextMenuRequested(emptyPos);
    QVERIFY(!QApplication::activePopupWidget());

    // Single tab with empty filePath: closeOthers & closeRight disabled, no copy action
    bar.syncTabs({QStringLiteral("Solo")}, {}, {QString()}, 0);
    QCoreApplication::processEvents();
    const QPoint p0 = tb->tabRect(0).center();
    bool sawOthersDisabled = false;
    bool sawRightDisabled = false;
    bool hasCopyAct = false;
    QTimer::singleShot(0, &bar, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (!menu) return;
        for (QAction* act : menu->actions()) {
            if (act->text() == QStringLiteral("关闭其他标签页")) sawOthersDisabled = !act->isEnabled();
            if (act->text() == QStringLiteral("关闭右侧标签页")) sawRightDisabled = !act->isEnabled();
            if (act->text() == QStringLiteral("复制文件路径")) hasCopyAct = true;
        }
        menu->close();
    });
    emit tb->customContextMenuRequested(p0);
    QVERIFY(sawOthersDisabled);
    QVERIFY(sawRightDisabled);
    QVERIFY(!hasCopyAct);

    // 3 tabs with filePath on tab 0, empty path on tab 2
    bar.syncTabs({QStringLiteral("T0"), QStringLiteral("T1"), QStringLiteral("T2")},
                 {},
                 {QStringLiteral("D:/t0.png"), QStringLiteral("D:/t1.png"), QString()}, 0);
    QCoreApplication::processEvents();
    const QPoint tab0Pt = tb->tabRect(0).center();
    bool othersEnabled = false;
    bool rightEnabled = false;
    QTimer::singleShot(0, &bar, [&] {
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            QAction* copyAct = nullptr;
            for (QAction* act : menu->actions()) {
                if (act->text() == QStringLiteral("关闭其他标签页")) othersEnabled = act->isEnabled();
                if (act->text() == QStringLiteral("关闭右侧标签页")) rightEnabled = act->isEnabled();
                if (act->text() == QStringLiteral("复制文件路径")) copyAct = act;
            }
            if (copyAct) copyAct->trigger();
            menu->close();
        }
    });
    emit tb->customContextMenuRequested(tab0Pt);
    QVERIFY(othersEnabled);
    QVERIFY(rightEnabled);
    QCOMPARE(copySpy.count(), 1);
    QCOMPARE(copySpy.takeFirst().at(0).toInt(), 0);

    // Trigger closeOtherTabs on tab 2 (last tab: closeRight disabled)
    const QPoint tab2Pt = tb->tabRect(2).center();
    bool lastRightDisabled = false;
    QTimer::singleShot(0, &bar, [&] {
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            QAction* othersAct = nullptr;
            for (QAction* act : menu->actions()) {
                if (act->text() == QStringLiteral("关闭右侧标签页")) lastRightDisabled = !act->isEnabled();
                if (act->text() == QStringLiteral("关闭其他标签页")) othersAct = act;
            }
            if (othersAct) othersAct->trigger();
            menu->close();
        }
    });
    emit tb->customContextMenuRequested(tab2Pt);
    QVERIFY(lastRightDisabled);
    QCOMPARE(closeOthersSpy.count(), 1);
    QCOMPARE(closeOthersSpy.takeFirst().at(0).toInt(), 2);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ViewerTabBar, ViewerTabBarTest)
#include "ViewerTabBarTest.moc"
