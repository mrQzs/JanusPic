// 无边框主窗口的非客户区命中判定(设计稿 B2-12):最大化键报系统最大化按钮
// (Windows 11 悬停弹贴靠布局),压过缩放边;其它按钮归客户区;最大化 / 全屏无缩放边。

#include "TitleBarHitTest.h"

#include <QtTest>

using janus::ui::TitleHit;
using janus::ui::TitleHitQuery;
using janus::ui::titleBarHit;

class TitleBarHitTestTest : public QObject {
    Q_OBJECT
private slots:
    void maxButtonWinsOverTheTopEdge();
    void otherButtonsStayClient();
    void edgesAndCornersResizeOnlyWhenResizable();
    void captionAndClient();
    void hiddenMaxButtonIsNeverReported();
};

namespace {
TitleHitQuery base() {
    TitleHitQuery q;
    q.size = QSize(1000, 700);
    q.border = 8;
    q.maxButton = QRect(908, 0, 46, 40);   // 最小化 | 最大化 | 关闭,各 46 宽
    return q;
}
}  // namespace

void TitleBarHitTestTest::maxButtonWinsOverTheTopEdge() {
    TitleHitQuery q = base();
    q.local = QPoint(930, 20);
    QCOMPARE(titleBarHit(q), TitleHit::MaxButton);
    q.local = QPoint(930, 0);          // 贴着上缘:仍是最大化键,不是上缩放边
    q.onButton = true;
    QCOMPARE(titleBarHit(q), TitleHit::MaxButton);
    q.resizable = false;               // 最大化后同样
    QCOMPARE(titleBarHit(q), TitleHit::MaxButton);
}

void TitleBarHitTestTest::otherButtonsStayClient() {
    TitleHitQuery q = base();
    q.local = QPoint(980, 2);          // 关闭键贴上缘
    q.onButton = true;
    QCOMPARE(titleBarHit(q), TitleHit::Client);
    q.local = QPoint(880, 3);          // 最小化键
    QCOMPARE(titleBarHit(q), TitleHit::Client);
}

void TitleBarHitTestTest::edgesAndCornersResizeOnlyWhenResizable() {
    TitleHitQuery q = base();
    const struct { QPoint p; TitleHit hit; } cases[] = {
        {{2, 300}, TitleHit::Left},      {{997, 300}, TitleHit::Right},
        {{400, 2}, TitleHit::Top},       {{400, 697}, TitleHit::Bottom},
        {{2, 2}, TitleHit::TopLeft},     {{997, 697}, TitleHit::BottomRight},
        {{2, 697}, TitleHit::BottomLeft},
    };
    for (const auto& c : cases) {
        q.local = c.p;
        QCOMPARE(titleBarHit(q), c.hit);
    }
    q.resizable = false;               // 最大化 / 全屏:没有缩放边
    q.local = QPoint(2, 300);
    QCOMPARE(titleBarHit(q), TitleHit::Client);
    q.local = QPoint(400, 2);
    q.inCaption = true;
    QCOMPARE(titleBarHit(q), TitleHit::Caption);
}

void TitleBarHitTestTest::captionAndClient() {
    TitleHitQuery q = base();
    q.local = QPoint(600, 20);
    q.inCaption = true;
    QCOMPARE(titleBarHit(q), TitleHit::Caption);
    q.inCaption = false;
    q.local = QPoint(500, 400);
    QCOMPARE(titleBarHit(q), TitleHit::Client);
}

void TitleBarHitTestTest::hiddenMaxButtonIsNeverReported() {
    TitleHitQuery q = base();
    q.maxButton = QRect();             // 全屏:窗控随菜单栏收起
    q.resizable = false;
    q.local = QPoint(930, 20);
    QCOMPARE(titleBarHit(q), TitleHit::Client);
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(TitleBarHitTest, TitleBarHitTestTest)
#include "TitleBarHitTestTest.moc"
