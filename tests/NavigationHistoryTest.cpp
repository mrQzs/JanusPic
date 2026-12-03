// 片7 导航历史双栈:visit 入栈清前进分支/同址去重,goBack/goForward
// 搬移,空栈返回空串。

#include "NavigationHistory.h"

#include <QtTest>

using janus::ui::NavigationHistory;

class NavigationHistoryTest : public QObject {
    Q_OBJECT
private slots:
    void visitAndBackForward() {
        NavigationHistory h;
        QVERIFY(!h.canBack());
        QVERIFY(!h.canForward());
        QCOMPARE(h.goBack(), QString());        // 空栈安全

        h.visit(QStringLiteral("C:/a"));
        h.visit(QStringLiteral("C:/b"));
        h.visit(QStringLiteral("C:/c"));
        QCOMPARE(h.current(), QStringLiteral("C:/c"));
        QVERIFY(h.canBack());
        QVERIFY(!h.canForward());

        QCOMPARE(h.goBack(), QStringLiteral("C:/b"));
        QCOMPARE(h.goBack(), QStringLiteral("C:/a"));
        QVERIFY(!h.canBack());
        QVERIFY(h.canForward());
        QCOMPARE(h.goBack(), QString());        // 到底

        QCOMPARE(h.goForward(), QStringLiteral("C:/b"));
        QCOMPARE(h.goForward(), QStringLiteral("C:/c"));
        QVERIFY(!h.canForward());
        QCOMPARE(h.goForward(), QString());
    }

    void newVisitClearsForwardBranch() {
        NavigationHistory h;
        h.visit(QStringLiteral("C:/a"));
        h.visit(QStringLiteral("C:/b"));
        QCOMPARE(h.goBack(), QStringLiteral("C:/a"));
        QVERIFY(h.canForward());
        h.visit(QStringLiteral("C:/x"));        // 分叉:b 分支失效
        QVERIFY(!h.canForward());
        QCOMPARE(h.goBack(), QStringLiteral("C:/a"));
    }

    void duplicateAndEmptyVisitIgnored() {
        NavigationHistory h;
        h.visit(QStringLiteral("C:/a"));
        h.visit(QStringLiteral("C:/a"));        // 同址去重(刷新不入栈)
        h.visit(QString());                     // 空路径忽略
        QVERIFY(!h.canBack());
        QCOMPARE(h.current(), QStringLiteral("C:/a"));
    }

    void backStackCappedAtLimit() {
        NavigationHistory h;
        for (int i = 0; i <= 150; ++i)          // 超 100 上限
            h.visit(QStringLiteral("C:/d%1").arg(i));
        int steps = 0;
        while (h.canBack()) { h.goBack(); ++steps; }
        QCOMPARE(steps, 100);                   // 最旧被裁,栈深恒 ≤ 上限
        QCOMPARE(h.current(), QStringLiteral("C:/d50"));   // 150-100
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(NavigationHistory, NavigationHistoryTest)
#include "NavigationHistoryTest.moc"
