// 全屏悬浮控制条:按钮/图标齐全、页码格式、点击发信号、随字体自适应(offscreen)。
// 对齐设计稿 .fs-bar:prev|页码|next ‖ fit|actual ‖ rotate|info ‖ exit。

#include "FullScreenBar.h"

#include <QSignalSpy>
#include <QToolButton>
#include <QtTest>

using janus::ui::FullScreenBar;

class FullScreenBarTest : public QObject {
    Q_OBJECT
private slots:
    void buttonsAndIconsPresent();
    void countTextFormats();
    void clicksEmitSignals();
    void heightScalesWithFont();
};

void FullScreenBarTest::buttonsAndIconsPresent() {
    QWidget host;
    FullScreenBar bar(&host);
    for (const char* name : {"fsPrev", "fsNext", "fsFit", "fsActual",
                             "fsRotate", "fsInfo", "fsExit"}) {
        auto* b = bar.findChild<QToolButton*>(QLatin1String(name));
        QVERIFY2(b, name);
        QVERIFY2(!b->icon().isNull(), name);   // 矢量图标已渲(非空)
    }
}

void FullScreenBarTest::countTextFormats() {
    QWidget host;
    FullScreenBar bar(&host);
    bar.setCount(7, 248);
    QCOMPARE(bar.countText(), QStringLiteral("7 / 248"));
    bar.setCount(0, 0);   // 无图:占位横线
    QCOMPARE(bar.countText(), QStringLiteral("– / –"));
}

void FullScreenBarTest::clicksEmitSignals() {
    QWidget host;
    FullScreenBar bar(&host);
    const struct { const char* btn; const char* sig; } wiring[] = {
        {"fsPrev",   SIGNAL(prevRequested())},
        {"fsNext",   SIGNAL(nextRequested())},
        {"fsFit",    SIGNAL(fitRequested())},
        {"fsActual", SIGNAL(actualRequested())},
        {"fsRotate", SIGNAL(rotateRequested())},
        {"fsInfo",   SIGNAL(infoRequested())},
        {"fsExit",   SIGNAL(exitRequested())},
    };
    for (const auto& w : wiring) {
        QSignalSpy spy(&bar, w.sig);
        QVERIFY2(spy.isValid(), w.btn);
        auto* b = bar.findChild<QToolButton*>(QLatin1String(w.btn));
        QVERIFY2(b, w.btn);
        b->click();
        QCOMPARE(spy.count(), 1);
    }
}

void FullScreenBarTest::heightScalesWithFont() {
    QWidget host;
    FullScreenBar bar(&host);
    QFont small = bar.font(); small.setPointSize(8);  bar.setFont(small);
    const int h1 = bar.sizeHint().height();
    QFont large = bar.font(); large.setPointSize(20); bar.setFont(large);
    const int h2 = bar.sizeHint().height();
    QVERIFY(h1 > 0);
    QVERIFY2(h2 > h1, "条高应随字号增大(自适应,非写死)");
}

QTEST_MAIN(FullScreenBarTest)
#include "FullScreenBarTest.moc"
