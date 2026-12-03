// 分段控件:段数/默认选中、setCurrentIndex 选中并发信号、点击发信号、互斥、
// 越界忽略、宽度随字体自适应(1080p/4K 不写死像素)。

#include "SegmentedControl.h"

#include <QPushButton>
#include <QSignalSpy>
#include <QtTest>

using janus::ui::SegmentedControl;

class SegmentedControlTest : public QObject {
    Q_OBJECT
private slots:
    void segmentsAndDefaultSelection();
    void setCurrentIndexSelectsAndEmits();
    void clickEmitsCurrentIndexChanged();
    void clickingSelectedSegmentDoesNotEmit();
    void exclusiveSelection();
    void outOfRangeIgnored();
    void clearSelectionWithMinusOne();
    void rebuildReplacesButtonsSynchronously();
    void clearingSegmentsEmitsMinusOne();
    void singleSegmentMarkedOnly();
    void widthScalesWithFont();
};

void SegmentedControlTest::segmentsAndDefaultSelection() {
    SegmentedControl seg;
    seg.setSegments({QStringLiteral("子串"), QStringLiteral("通配符"), QStringLiteral("正则")});
    QCOMPARE(seg.count(), 3);
    QCOMPARE(seg.currentIndex(), 0);   // 默认选中第 0 段
}

void SegmentedControlTest::setCurrentIndexSelectsAndEmits() {
    SegmentedControl seg;
    seg.setSegments({QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("C")});
    QSignalSpy spy(&seg, &SegmentedControl::currentIndexChanged);
    seg.setCurrentIndex(2);
    QCOMPARE(seg.currentIndex(), 2);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.takeFirst().at(0).toInt(), 2);
    seg.setCurrentIndex(2);            // 已选中:不重复发
    QCOMPARE(spy.count(), 0);
}

void SegmentedControlTest::clickEmitsCurrentIndexChanged() {
    SegmentedControl seg;
    seg.setSegments({QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("C")});
    const auto buttons = seg.findChildren<QPushButton*>();
    QCOMPARE(buttons.size(), 3);
    QSignalSpy spy(&seg, &SegmentedControl::currentIndexChanged);
    buttons.at(1)->click();
    QCOMPARE(seg.currentIndex(), 1);
    QVERIFY(spy.count() >= 1);
    QCOMPARE(spy.last().at(0).toInt(), 1);
}

// Codex review P2 回归:点击已选中段不应发 currentIndexChanged(索引未变)。
void SegmentedControlTest::clickingSelectedSegmentDoesNotEmit() {
    SegmentedControl seg;
    seg.setSegments({QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("C")});
    seg.setCurrentIndex(1);
    const auto buttons = seg.findChildren<QPushButton*>();
    QSignalSpy spy(&seg, &SegmentedControl::currentIndexChanged);
    buttons.at(1)->click();            // 点已选中段
    QCOMPARE(spy.count(), 0);          // 不发信号
    QCOMPARE(seg.currentIndex(), 1);
}

void SegmentedControlTest::exclusiveSelection() {
    SegmentedControl seg;
    seg.setSegments({QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("C")});
    seg.setCurrentIndex(2);
    int checked = 0;
    for (QPushButton* b : seg.findChildren<QPushButton*>())
        if (b->isChecked()) ++checked;
    QCOMPARE(checked, 1);              // 始终仅一个选中
}

void SegmentedControlTest::outOfRangeIgnored() {
    SegmentedControl seg;
    seg.setSegments({QStringLiteral("A"), QStringLiteral("B")});
    seg.setCurrentIndex(99);          // 越界:忽略,不崩
    QCOMPARE(seg.currentIndex(), 0);
}

// F04 确认轮:-1=清除选中(消费方倍率为非档位值时不留陈旧高亮),
// 清除后再点任意段照常选中并发信号。
void SegmentedControlTest::clearSelectionWithMinusOne() {
    SegmentedControl seg;
    seg.setSegments({QStringLiteral("A"), QStringLiteral("B"),
                     QStringLiteral("C")});
    seg.setCurrentIndex(1);
    QSignalSpy spy(&seg, &SegmentedControl::currentIndexChanged);
    seg.setCurrentIndex(-1);
    QCOMPARE(seg.currentIndex(), -1);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.takeFirst().at(0).toInt(), -1);
    const auto btns = seg.findChildren<QPushButton*>();
    for (auto* b : btns) QVERIFY(!b->isChecked());   // 全部无高亮
    seg.setCurrentIndex(-1);                          // 幂等不重发
    QCOMPARE(spy.count(), 0);
    seg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&seg));
    QTest::mouseClick(btns.at(2), Qt::LeftButton);    // 清除后可再选
    QCOMPARE(seg.currentIndex(), 2);
    QCOMPARE(spy.count(), 1);
}

// Codex review P2 回归:重建后旧按钮须同步消失,不残留(findChildren 立即只剩新段)。
void SegmentedControlTest::rebuildReplacesButtonsSynchronously() {
    SegmentedControl seg;
    seg.setSegments({QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("C")});
    seg.setSegments({QStringLiteral("X"), QStringLiteral("Y")});   // 重建为 2 段
    QCOMPARE(seg.count(), 2);
    const auto buttons = seg.findChildren<QPushButton*>();
    QCOMPARE(buttons.size(), 2);                                   // 旧 3 段不残留
    QCOMPARE(buttons.at(0)->text(), QStringLiteral("X"));
    QCOMPARE(seg.currentIndex(), 0);
}

// Codex review P2 回归:清空段后须发 currentIndexChanged(-1),索引归 -1。
void SegmentedControlTest::clearingSegmentsEmitsMinusOne() {
    SegmentedControl seg;
    seg.setSegments({QStringLiteral("A"), QStringLiteral("B")});
    seg.setCurrentIndex(1);
    QSignalSpy spy(&seg, &SegmentedControl::currentIndexChanged);
    seg.setSegments({});                          // 清空
    QCOMPARE(seg.count(), 0);
    QCOMPARE(seg.currentIndex(), -1);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.takeFirst().at(0).toInt(), -1);
}

// Codex review P3 回归:单段须标 janusSegmentPos="only"(两侧圆角)。
void SegmentedControlTest::singleSegmentMarkedOnly() {
    SegmentedControl seg;
    seg.setSegments({QStringLiteral("唯一")});
    const auto buttons = seg.findChildren<QPushButton*>();
    QCOMPARE(buttons.size(), 1);
    QCOMPARE(buttons.at(0)->property("janusSegmentPos").toString(), QStringLiteral("only"));
}

void SegmentedControlTest::widthScalesWithFont() {
    SegmentedControl seg;
    seg.setSegments({QStringLiteral("子串"), QStringLiteral("通配符"), QStringLiteral("正则")});
    QFont small = seg.font(); small.setPointSize(8);  seg.setFont(small);
    const int wSmall = seg.sizeHint().width();
    QFont large = seg.font(); large.setPointSize(22); seg.setFont(large);
    const int wLarge = seg.sizeHint().width();
    QVERIFY2(wLarge > wSmall, "分段宽度应随字号增大(按文本自适应,非写死)");
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(SegmentedControl, SegmentedControlTest)
#include "SegmentedControlTest.moc"
