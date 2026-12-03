#include "BreadcrumbBar.h"

#include <QtTest/QtTest>
#include <QDir>
#include <QLabel>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QToolButton>

using janus::ui::BreadcrumbBar;

class BreadcrumbBarTest : public QObject {
    Q_OBJECT
private slots:
    // S-BROWSE 片2:凹槽+段药丸契约——容器 objectName/段属性/当前段唯一
    // 加权/分隔 faint 属性(样式经 rebuildStyleSheet 全局段命中)。
    void crumbPillPropertiesContract() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkpath("a/b"));
        BreadcrumbBar bar;
        QCOMPARE(bar.objectName(), QStringLiteral("fbCrumbs"));
        QVERIFY(bar.height() >= 28);              // 凹槽固定高(字高派生)
        bar.setPath(QDir(tmp.path()).absoluteFilePath("a/b"));
        const auto segs = bar.findChildren<QToolButton*>();
        QVERIFY(segs.size() >= 3);
        int curCount = 0;
        for (auto* s : segs) {
            QVERIFY(s->property("janusCrumbSeg").toBool());
            if (s->property("janusCrumbCur").toBool()) ++curCount;
        }
        QCOMPARE(curCount, 1);                     // 当前段唯一
        QVERIFY(segs.last()->property("janusCrumbCur").toBool());
        int seps = 0;
        for (auto* l : bar.findChildren<QLabel*>())
            if (l->property("janusCrumbSep").toBool()) ++seps;
        QCOMPARE(seps, int(segs.size()) - 1);      // 分隔=段数-1
        // 重设更短路径:cur 标记随重建迁移,不残留旧段。
        bar.setPath(tmp.path());
        int curAfter = 0;
        for (auto* s : bar.findChildren<QToolButton*>())
            if (s->property("janusCrumbCur").toBool()) ++curAfter;
        QCOMPARE(curAfter, 1);
    }

    void splitsPathIntoSegments() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkpath("alpha/beta"));
        const QString leaf = QDir(tmp.path()).absoluteFilePath("alpha/beta");
        BreadcrumbBar bar;
        bar.setPath(leaf);
        const auto btns = bar.findChildren<QToolButton*>();
        QVERIFY(btns.size() >= 2);
        QCOMPARE(btns.last()->text(), QStringLiteral("beta"));
    }
    void clickingSegmentEmitsCumulativePath() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkpath("alpha/beta"));
        const QString alpha = QDir(tmp.path()).absoluteFilePath("alpha");
        const QString leaf  = QDir(tmp.path()).absoluteFilePath("alpha/beta");
        BreadcrumbBar bar;
        bar.setPath(leaf);
        QSignalSpy spy(&bar, &BreadcrumbBar::navigate);
        QToolButton* alphaBtn = nullptr;
        for (QToolButton* b : bar.findChildren<QToolButton*>())
            if (b->text() == QStringLiteral("alpha")) alphaBtn = b;
        QVERIFY(alphaBtn);
        alphaBtn->click();
        QCOMPARE(spy.count(), 1);
        QCOMPARE(QDir(spy.at(0).at(0).toString()).absolutePath(), QDir(alpha).absolutePath());
    }
    void uncPathKeepsDoubleSlash() {
        BreadcrumbBar bar;
        bar.setPath(QStringLiteral("//server/share/photos"));
        QSignalSpy spy(&bar, &BreadcrumbBar::navigate);
        for (QToolButton* b : bar.findChildren<QToolButton*>())
            if (b->text() == QStringLiteral("share")) { b->click(); break; }
        QCOMPARE(spy.count(), 1);
        QVERIFY2(spy.at(0).at(0).toString().startsWith(QStringLiteral("//server/share")),
                 qPrintable(spy.at(0).at(0).toString()));
    }
    // F21 浏览器片2:归档感知段(设计 §4.3)。
    void archiveContextSegmentsAndProperties() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        BreadcrumbBar bar;
        bar.setArchiveContext(tmp.path(), QStringLiteral("Comic.cbz"),
                              QStringLiteral("ch01/extras"));
        QCOMPARE(QDir(bar.path()).absolutePath(), QDir(tmp.path()).absolutePath());
        QToolButton* arc = nullptr;
        int curCount = 0;
        for (auto* b : bar.findChildren<QToolButton*>()) {
            QVERIFY(b->property("janusCrumbSeg").toBool());   // 段族属性齐
            if (b->property("janusCrumbArc").toBool()) arc = b;
            if (b->property("janusCrumbCur").toBool()) ++curCount;
        }
        QVERIFY(arc);
        QCOMPARE(arc->text(), QStringLiteral("Comic.cbz"));
        QVERIFY(!arc->icon().isNull());                       // i-archive 图标
        QCOMPARE(curCount, 1);                                // 当前段唯一=extras
        bool extrasCur = false;
        for (auto* b : bar.findChildren<QToolButton*>())
            if (b->text() == QStringLiteral("extras"))
                extrasCur = b->property("janusCrumbCur").toBool();
        QVERIFY(extrasCur);
    }

    void archiveSegmentClicksEmitProperSignals() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QVERIFY(QDir(tmp.path()).mkpath("sub"));
        const QString diskDir = QDir(tmp.path()).absoluteFilePath("sub");
        BreadcrumbBar bar;
        bar.setArchiveContext(diskDir, QStringLiteral("A.zip"),
                              QStringLiteral("ch01/extras"));
        QSignalSpy nav(&bar, &BreadcrumbBar::navigate);
        QSignalSpy arc(&bar, &BreadcrumbBar::archiveNavigate);
        for (auto* b : bar.findChildren<QToolButton*>()) {
            if (b->text() == QStringLiteral("sub")) b->click();       // 磁盘段
            if (b->property("janusCrumbArc").toBool()) b->click();    // 压缩包段
            if (b->text() == QStringLiteral("ch01")) b->click();      // 虚拟段
        }
        QCOMPARE(nav.count(), 1);                              // 磁盘段 → navigate
        QCOMPARE(QDir(nav.at(0).at(0).toString()).absolutePath(),
                 QDir(diskDir).absolutePath());
        QCOMPARE(arc.count(), 2);
        QCOMPARE(arc.at(0).at(0).toString(), QString());       // 压缩包段 → 根
        QCOMPARE(arc.at(1).at(0).toString(), QStringLiteral("ch01"));
    }

    void archiveRootHasArchiveSegmentCurrent() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        BreadcrumbBar bar;
        bar.setArchiveContext(tmp.path(), QStringLiteral("A.zip"), QString());
        QToolButton* arc = nullptr;
        for (auto* b : bar.findChildren<QToolButton*>())
            if (b->property("janusCrumbArc").toBool()) arc = b;
        QVERIFY(arc);
        QVERIFY(arc->property("janusCrumbCur").toBool());      // 根态压缩包段=当前
    }

    void backToSetPathClearsArchiveSegments() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        BreadcrumbBar bar;
        bar.setArchiveContext(tmp.path(), QStringLiteral("A.zip"),
                              QStringLiteral("x"));
        bar.setPath(tmp.path());
        for (auto* b : bar.findChildren<QToolButton*>())
            QVERIFY(!b->property("janusCrumbArc").toBool());   // 归档段不残留
    }

    void repeatedSetPathDoesNotAccumulate() {
        BreadcrumbBar bar;
        bar.setPath(QStringLiteral("/a/b/c/d"));
        bar.setPath(QStringLiteral("/x/y"));
        // 第二次 setPath 后,叶子段应是 y,不应残留上一次的段
        const auto btns = bar.findChildren<QToolButton*>(QString(), Qt::FindDirectChildrenOnly);
        // 取当前布局里的按钮(已 setParent(nullptr) 的旧按钮不再是子对象)
        bool hasY = false, hasD = false;
        for (QToolButton* b : bar.findChildren<QToolButton*>()) {
            if (b->text() == QStringLiteral("y")) hasY = true;
            if (b->text() == QStringLiteral("d")) hasD = true;
        }
        QVERIFY(hasY);
        QVERIFY(!hasD);   // 旧段已从对象树摘除
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(BreadcrumbBar, BreadcrumbBarTest)
#include "BreadcrumbBarTest.moc"
