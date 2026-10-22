// 全屏悬浮控制条:按钮/图标齐全、页码格式、点击发信号、随字体自适应(offscreen)。
// 对齐设计稿 .fs-bar:prev|页码|next ‖ fit|actual ‖ rotate|info ‖ exit。

#include "FullScreenBar.h"

#include <QLabel>
#include <QSignalSpy>
#include <QToolButton>
#include <QWindow>
#include <QtTest>

using janus::ui::FullScreenBar;

namespace {
// 全屏时的兄弟控件(提示、把手)挂在控制条的父控件上。
QWidget* sibling(QWidget& host, const char* name) {
    return host.findChild<QWidget*>(QLatin1String(name));
}

bool centred(const QWidget& w, const QWidget& host) {
    return std::abs(w.x() - (host.width() - w.width()) / 2) <= 1;
}
}  // namespace

class FullScreenBarTest : public QObject {
    Q_OBJECT
private slots:
    void buttonsAndIconsPresent();
    void countTextFormats();
    void clicksEmitSignals();
    void heightScalesWithFont();
    void countHighlightsCurrentIndexAndNamesControls();
    void autoHidesAfterIdleAndRecallsAtTheBottom();
    void activityAndHoverKeepTheBarShown();
    void leaveTearsDownAndReentryStartsShown();
    void staysAnchoredWhenTheParentResizesMidAnimation();
    void hintDropsItsSentenceWhenTooNarrow();
    void enteringBeforeTheWindowExistsStillRecalls();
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

// 设计稿 B2-08:当前序号用浮层强调色;退出是唯一带字的按钮;其余按钮都有读屏名。
void FullScreenBarTest::countHighlightsCurrentIndexAndNamesControls() {
    QWidget host;
    FullScreenBar bar(&host);
    FullScreenBar::Colors colors;
    colors.accent = QColor(0xFF, 0x4F, 0x9D);
    bar.retint(colors);
    bar.setCount(37, 248);
    auto* count = bar.findChild<QLabel*>(QStringLiteral("fsCount"));
    QVERIFY(count);
    QVERIFY(count->text().contains(QStringLiteral("#ff4f9d")));
    QCOMPARE(bar.countText(), QStringLiteral("37 / 248"));
    QCOMPARE(count->accessibleName(), QStringLiteral("37 / 248"));

    auto* exit = bar.findChild<QToolButton*>(QStringLiteral("fsExit"));
    QVERIFY(exit);
    QCOMPARE(exit->text(), QStringLiteral("退出全屏 (Esc)"));
    QCOMPARE(exit->accessibleName(), QStringLiteral("退出全屏"));
    for (auto* button : bar.findChildren<QToolButton*>()) {
        QVERIFY2(!button->accessibleName().isEmpty(), qPrintable(button->objectName()));
        if (button != exit) QVERIFY(button->text().isEmpty());
    }
    QCOMPARE(bar.accessibleName(), QStringLiteral("全屏控制条"));
}

// 无操作到点淡出,只留底部把手;中部移动、按键都不唤回,移到底部才唤回;
// 提示只陪第一次亮相。
void FullScreenBarTest::autoHidesAfterIdleAndRecallsAtTheBottom() {
    QWidget host;
    host.resize(900, 600);
    FullScreenBar bar(&host);
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    QWidget* hint = sibling(host, "fullScreenHint");
    QWidget* handle = sibling(host, "fullScreenHandle");
    QVERIFY(hint && handle);
    QSignalSpy shown(&bar, &FullScreenBar::shownChanged);

    bar.setIdleTimeout(150);
    bar.enterFullScreen();
    QVERIFY(bar.isActive());
    QVERIFY(bar.isVisible() && bar.barShown());
    QVERIFY(hint->isVisible());
    QVERIFY(!handle->isVisible());
    QCOMPARE(shown.count(), 1);
    QVERIFY(centred(*hint, host));
    QVERIFY(hint->y() < host.height() / 8);

    QTRY_VERIFY(!bar.isVisible());
    QVERIFY(!bar.barShown());
    QVERIFY(!hint->isVisible());
    QVERIFY(handle->isVisible());
    QVERIFY(!bar.graphicsEffect());   // 透明度效果只在进出场期间挂着
    QCOMPARE(shown.count(), 2);
    QVERIFY(centred(*handle, host));
    QVERIFY(handle->geometry().bottom() < host.height());
    QVERIFY(handle->y() > host.height() - 40);

    QTest::mouseMove(host.windowHandle(), QPoint(450, 200));
    QTest::keyClick(host.windowHandle(), Qt::Key_Right);
    QTest::qWait(50);
    QVERIFY(!bar.isVisible());

    bar.setIdleTimeout(5000);   // 下面要看落定位置,别让它再收起
    QTest::mouseMove(host.windowHandle(), QPoint(450, host.height() - 6));
    QVERIFY(bar.isVisible() && bar.barShown());
    QVERIFY(!handle->isVisible());
    QVERIFY(!hint->isVisible());
    QTRY_VERIFY(!bar.graphicsEffect());
    QVERIFY(bar.isVisible());
    QCOMPARE(bar.y(), bar.restingTop());
    QVERIFY(centred(bar, host));
}

// 显示期间任何操作都重新计时;指针停在条上不收;移开后照常收起。
void FullScreenBarTest::activityAndHoverKeepTheBarShown() {
    QWidget host;
    host.resize(900, 600);
    FullScreenBar bar(&host);
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    bar.setIdleTimeout(250);
    bar.enterFullScreen();
    for (int i = 0; i < 8; ++i) {
        QTest::mouseMove(host.windowHandle(), QPoint(300 + i * 10, 200));
        QTest::qWait(80);
    }
    QVERIFY(bar.barShown());
    QTRY_VERIFY(!bar.graphicsEffect());

    QTest::mouseMove(host.windowHandle(), bar.geometry().center());
    QTest::qWait(700);
    QVERIFY(bar.barShown());
    QVERIFY(bar.isVisible());

    QTest::mouseMove(host.windowHandle(), QPoint(450, 100));
    QTRY_VERIFY(!bar.isVisible());
}

// 退出全屏要收干净:计时、淡出、窗口事件过滤、提示与把手;再进入从「显示」开始。
void FullScreenBarTest::leaveTearsDownAndReentryStartsShown() {
    QWidget host;
    host.resize(900, 600);
    FullScreenBar bar(&host);
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    QWidget* hint = sibling(host, "fullScreenHint");
    QWidget* handle = sibling(host, "fullScreenHandle");
    bar.setIdleTimeout(100);

    bar.enterFullScreen();
    bar.leaveFullScreen();
    QTest::qWait(400);
    QVERIFY(!bar.isActive());
    QVERIFY(!bar.isVisible() && !hint->isVisible() && !handle->isVisible());
    QVERIFY(!bar.graphicsEffect() && !hint->graphicsEffect());
    QTest::mouseMove(host.windowHandle(), QPoint(450, host.height() - 6));
    QVERIFY(!bar.isVisible());   // 过滤已摘掉

    bar.enterFullScreen();
    QTRY_VERIFY(handle->isVisible());   // 收起后只剩把手
    bar.leaveFullScreen();
    QVERIFY(!handle->isVisible());

    bar.enterFullScreen();
    QVERIFY(bar.isVisible() && bar.barShown());
    QVERIFY(hint->isVisible());
    QVERIFY(!handle->isVisible());
    bar.leaveFullScreen();
}

// 全屏几何常在进场动画途中才到:动画按当前父尺寸现算位置,落定在新的底部居中。
void FullScreenBarTest::staysAnchoredWhenTheParentResizesMidAnimation() {
    QWidget host;
    host.resize(600, 400);
    FullScreenBar bar(&host);
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    bar.enterFullScreen();
    host.resize(1000, 700);
    QTRY_COMPARE(host.height(), 700);
    QTRY_VERIFY(!bar.graphicsEffect());
    QCOMPARE(bar.y(), bar.restingTop());
    QVERIFY(centred(bar, host));
    const int gap = host.height() - bar.geometry().bottom() - 1;
    QVERIFY2(gap >= 16 && gap <= 60, qPrintable(QString::number(gap)));
    QWidget* hint = sibling(host, "fullScreenHint");
    QVERIFY(centred(*hint, host));
    bar.leaveFullScreen();
}

// 屏幕(逻辑像素)很窄时提示不出界:只留「已进入全屏 · Esc 退出」,说明句留在读屏描述里。
void FullScreenBarTest::hintDropsItsSentenceWhenTooNarrow() {
    QWidget host;
    host.resize(1000, 600);
    FullScreenBar bar(&host);
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    bar.enterFullScreen();
    QWidget* hint = sibling(host, "fullScreenHint");
    const int full = hint->width();
    bar.leaveFullScreen();

    host.resize(full - 40, 600);
    QTRY_COMPARE(host.width(), full - 40);
    bar.enterFullScreen();
    QVERIFY(hint->width() < full);
    QVERIFY(hint->geometry().left() >= 0 && hint->geometry().right() < host.width());
    QVERIFY(hint->accessibleDescription().contains(QStringLiteral("鼠标移到底部即可唤回")));
    bar.leaveFullScreen();
}

// 启动即全屏:进入全屏时顶层窗口还没创建。窗口出现时补装输入过滤并从头计时
// (冷启动慢于无操作时长也不会一睁眼就收起),之后照常收起、移到底部唤回。
void FullScreenBarTest::enteringBeforeTheWindowExistsStillRecalls() {
    QWidget host;
    host.resize(900, 600);
    FullScreenBar bar(&host);
    QVERIFY(!host.windowHandle());
    QWidget* hint = sibling(host, "fullScreenHint");
    bar.setIdleTimeout(150);
    bar.enterFullScreen();
    QTest::qWait(400);   // 冷启动慢:计时先到点,条在窗口出现前就收了
    QVERIFY(!bar.barShown());

    host.show();         // Show 事件里补装过滤、重新亮相
    QVERIFY(bar.barShown());
    QVERIFY(hint->isVisibleTo(&host));
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    QTRY_VERIFY(!bar.isVisible());

    QTest::mouseMove(host.windowHandle(), QPoint(450, 200));
    QTest::mouseMove(host.windowHandle(), QPoint(450, host.height() - 6));
    QVERIFY(bar.barShown());
    QVERIFY(bar.isVisible());
    bar.leaveFullScreen();
}

QTEST_MAIN(FullScreenBarTest)
#include "FullScreenBarTest.moc"
