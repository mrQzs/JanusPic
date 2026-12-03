// F21 浏览器片2:ArchiveModeBar 双形态契约(设计 #arcbar/#loadbar)。
#include "ArchiveModeBar.h"

#include <QtTest/QtTest>
#include <QLabel>
#include <QSignalSpy>
#include <QToolButton>

using janus::ui::ArchiveModeBar;

class ArchiveModeBarTest : public QObject {
    Q_OBJECT
private slots:
    void loadingStateShowsShimmerAndCount() {
        ArchiveModeBar bar;
        QCOMPARE(bar.objectName(), QStringLiteral("fbArcBar"));
        bar.setLoading(QStringLiteral("Comic.cbz"), 0);
        QVERIFY(bar.isLoadingForTest());
        QCOMPARE(bar.metaTextForTest(), QStringLiteral("正在读取压缩包…"));
        bar.setLoading(QStringLiteral("Comic.cbz"), 37);
        // 片2 复核低1:计数与「进行中」主文案组合并存,不得替换。
        QCOMPARE(bar.metaTextForTest(),
                 QStringLiteral("正在读取压缩包… 已抽取 37 张图片"));
        // 加载态:关闭钮/只读徽标隐藏。
        for (auto* b : bar.findChildren<QToolButton*>())
            if (b->property("janusArcClose").toBool()) QVERIFY(!b->isVisibleTo(&bar));
    }

    void readyStateMetaAndBadge() {
        ArchiveModeBar bar;
        bar.setReady(QStringLiteral("蔚蓝列车 v03.cbz"), QStringLiteral("CBZ"),
                     187, 184ull * 1024 * 1024, 11ull * 1024 * 1024);
        QVERIFY(!bar.isLoadingForTest());
        const QString meta = bar.metaTextForTest();
        QVERIFY2(meta.contains(QStringLiteral("187 张图片")), qPrintable(meta));
        QVERIFY2(meta.contains(QStringLiteral("解压")), qPrintable(meta));
        QVERIFY2(meta.contains(QStringLiteral("压缩率 6%")), qPrintable(meta));
        bool badge = false, ro = false, closeVis = false;
        for (auto* l : bar.findChildren<QLabel*>()) {
            if (l->property("janusArcBadge").toBool() && l->isVisibleTo(&bar)
                && l->text() == QStringLiteral("CBZ")) badge = true;
            if (l->property("janusArcRo").toBool() && l->isVisibleTo(&bar)) ro = true;
        }
        for (auto* b : bar.findChildren<QToolButton*>())
            if (b->property("janusArcClose").toBool() && b->isVisibleTo(&bar))
                closeVis = true;
        QVERIFY(badge); QVERIFY(ro); QVERIFY(closeVis);
    }

    void compressionRatioOmittedWhenUnknown() {
        ArchiveModeBar bar;
        bar.setReady(QStringLiteral("a.zip"), QStringLiteral("ZIP"), 3,
                     /*unpacked=*/0, /*file=*/123);
        QVERIFY(!bar.metaTextForTest().contains(QStringLiteral("压缩率")));
        bar.setReady(QStringLiteral("a.zip"), QStringLiteral("ZIP"), 3,
                     /*unpacked=*/100, /*file=*/200);   // 文件比解压还大:不显示
        QVERIFY(!bar.metaTextForTest().contains(QStringLiteral("压缩率")));
    }

    void closeButtonEmits() {
        ArchiveModeBar bar;
        bar.setReady(QStringLiteral("a.zip"), QStringLiteral("ZIP"), 1, 10, 5);
        QSignalSpy spy(&bar, &ArchiveModeBar::closeRequested);
        for (auto* b : bar.findChildren<QToolButton*>())
            if (b->property("janusArcClose").toBool()) { b->click(); break; }
        QCOMPARE(spy.count(), 1);
    }

    void fontChangeRecalculatesHeight() {
        ArchiveModeBar bar;
        const int h0 = bar.height();
        QFont f = bar.font(); f.setPointSizeF(f.pointSizeF() * 1.8);
        bar.setFont(f);
        QCoreApplication::processEvents();
        QVERIFY(bar.height() >= h0);      // 字高派生:放大不裁切
        QVERIFY(bar.height() >= 34);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ArchiveModeBar, ArchiveModeBarTest)
#include "ArchiveModeBarTest.moc"
