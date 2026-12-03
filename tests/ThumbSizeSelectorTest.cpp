// 缩略图大小步进器:setSize 钳制并静默更新、−/+ 按步长调整并发信号、边界禁用与不发、
// 文本 "NN px"、宽度随字体自适应。

#include "ThumbSizeSelector.h"

#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QtTest>

using janus::ui::ThumbSizeSelector;

class ThumbSizeSelectorTest : public QObject {
    Q_OBJECT
    static ThumbSizeSelector* make() { return new ThumbSizeSelector(32, 256, 16); }
private slots:
    void setSizeClampsAndShows();
    void setSizeIsSilent();
    void incrementStepsAndEmits();
    void decrementStepsAndEmits();
    void clampsAtBoundsWithoutEmit();
    void buttonsDisableAtBounds();
    void widthScalesWithFont();
};

void ThumbSizeSelectorTest::setSizeClampsAndShows() {
    ThumbSizeSelector sel(32, 256, 16);
    sel.setSize(96);
    QCOMPARE(sel.size(), 96);
    QCOMPARE(sel.sizeText(), QStringLiteral("96 px"));
    sel.setSize(9999);
    QCOMPARE(sel.size(), 256);          // 上钳
    sel.setSize(0);
    QCOMPARE(sel.size(), 32);           // 下钳
}

void ThumbSizeSelectorTest::setSizeIsSilent() {
    ThumbSizeSelector sel(32, 256, 16);
    QSignalSpy spy(&sel, &ThumbSizeSelector::sizeChanged);
    sel.setSize(128);
    QCOMPARE(spy.count(), 0);           // 静默回灌不发信号(避免回环)
}

void ThumbSizeSelectorTest::incrementStepsAndEmits() {
    ThumbSizeSelector sel(32, 256, 16);
    sel.setSize(96);
    QSignalSpy spy(&sel, &ThumbSizeSelector::sizeChanged);
    sel.findChild<QPushButton*>(QStringLiteral("thumbSizeInc"))->click();
    QCOMPARE(sel.size(), 112);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.takeFirst().at(0).toInt(), 112);
}

void ThumbSizeSelectorTest::decrementStepsAndEmits() {
    ThumbSizeSelector sel(32, 256, 16);
    sel.setSize(96);
    QSignalSpy spy(&sel, &ThumbSizeSelector::sizeChanged);
    sel.findChild<QPushButton*>(QStringLiteral("thumbSizeDec"))->click();
    QCOMPARE(sel.size(), 80);
    QCOMPARE(spy.count(), 1);
}

void ThumbSizeSelectorTest::clampsAtBoundsWithoutEmit() {
    ThumbSizeSelector sel(32, 256, 16);
    sel.setSize(256);
    QSignalSpy spy(&sel, &ThumbSizeSelector::sizeChanged);
    sel.findChild<QPushButton*>(QStringLiteral("thumbSizeInc"))->click();   // 已达上限
    QCOMPARE(sel.size(), 256);
    QCOMPARE(spy.count(), 0);
}

void ThumbSizeSelectorTest::buttonsDisableAtBounds() {
    ThumbSizeSelector sel(32, 256, 16);
    auto* dec = sel.findChild<QPushButton*>(QStringLiteral("thumbSizeDec"));
    auto* inc = sel.findChild<QPushButton*>(QStringLiteral("thumbSizeInc"));
    sel.setSize(32);
    QVERIFY(!dec->isEnabled());
    QVERIFY(inc->isEnabled());
    sel.setSize(256);
    QVERIFY(dec->isEnabled());
    QVERIFY(!inc->isEnabled());
    sel.setSize(96);
    QVERIFY(dec->isEnabled() && inc->isEnabled());
}

void ThumbSizeSelectorTest::widthScalesWithFont() {
    ThumbSizeSelector sel(32, 256, 16);
    sel.setSize(128);
    QFont small = sel.font(); small.setPointSize(8);  sel.setFont(small);
    const int wSmall = sel.sizeHint().width();
    QFont large = sel.font(); large.setPointSize(22); sel.setFont(large);
    const int wLarge = sel.sizeHint().width();
    QVERIFY2(wLarge > wSmall, "步进器宽度应随字号增大(自适应,非写死)");
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ThumbSizeSelector, ThumbSizeSelectorTest)
#include "ThumbSizeSelectorTest.moc"
