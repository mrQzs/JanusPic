// 片G1(F04/P22) 画中画放大面板:采样对齐(聚焦点落 loupe 视口中心)+ 倍数钳位 + 绘制不崩。
// F04 片1:玻璃外壳 + 头部栏(pin/dock/close)+ loupe 区鼠标转发回父件。
// MagnifierPanel 为 ui/src 私有控件,直接编译其源(依赖 janus-core 的 OklchColor 准星色)。

#include "MagnifierPanel.h"
#include "SegmentedControl.h"

#include <QAbstractButton>
#include <QContextMenuEvent>
#include <QImage>
#include <QMouseEvent>
#include <QPixmap>
#include <QPushButton>
#include <QSignalSpy>
#include <QtTest/QtTest>

using janus::ui::MagnifierPanel;
using janus::ui::SegmentedControl;

namespace {

// 左半红、右半蓝的大图:聚焦点落哪半,loupe 中心即那色。
QImage halves(int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(Qt::blue);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w / 2; ++x)
            img.setPixelColor(x, y, Qt::red);
    return img;
}

bool nearColor(QColor a, QColor b, int tol = 24) {
    return qAbs(a.red() - b.red()) <= tol && qAbs(a.green() - b.green()) <= tol
        && qAbs(a.blue() - b.blue()) <= tol;
}

// F04 片1:采样对齐契约改「loupe 视口中心」口径(面板中心落在外壳 chrome 上)。
QColor loupeCenterPixel(MagnifierPanel& panel) {
    return panel.grab().toImage().pixelColor(panel.loupeRectForTest().center());
}

// B3-03:中心画了十字线与强调色像素框,取色避开它们(斜下 10px,4× 下约 2.5 个源像素)。
QColor loupeNearCenterPixel(MagnifierPanel& panel) {
    return panel.grab().toImage().pixelColor(panel.loupeRectForTest().center() + QPoint(10, 10));
}

// 记录收到的鼠标事件的父件(loupe 区转发观察靶)。
// 须开 mouseTracking:QApplication::notify 会丢弃「无按键且目标未开
// tracking」的 MouseMove;真实宿主(viewport)在放大镜激活时恒开 tracking
// (ImageView::syncMouseTracking),此处如实复刻。
class RecordingParent : public QWidget {
public:
    RecordingParent() { setMouseTracking(true); }
    int moves = 0, presses = 0, releases = 0, menus = 0;
    QPoint lastPos;
protected:
    void mouseMoveEvent(QMouseEvent* e) override {
        ++moves;
        lastPos = e->position().toPoint();
        QWidget::mouseMoveEvent(e);
    }
    void mousePressEvent(QMouseEvent*) override { ++presses; }
    void mouseReleaseEvent(QMouseEvent*) override { ++releases; }
    void contextMenuEvent(QContextMenuEvent*) override { ++menus; }
};

// 造带按键态的鼠标事件直送面板(拖拽会话观察)。
void sendMouse(QWidget* w, QEvent::Type type, QPoint pos, Qt::MouseButton btn,
               Qt::MouseButtons buttons) {
    QMouseEvent e(type, QPointF(pos), QPointF(pos), w->mapToGlobal(pos), btn,
                  buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &e);
}

}  // namespace

class MagnifierPanelTest : public QObject {
    Q_OBJECT
private slots:
    void defaults() {
        MagnifierPanel panel;
        QVERIFY(!panel.hasSource());
        QCOMPARE(panel.zoom(), 4);   // F04 片3:默认档改 4×(设计 defaultZoom)
        // F04 片1:撤销整幅穿透(header 可点);默认未固定。
        QVERIFY(!panel.testAttribute(Qt::WA_TransparentForMouseEvents));
        QVERIFY(!panel.isPinned());
        // 头部三钮在位(objectName 是对外契约);dock 片3 起可用。
        QVERIFY(panel.findChild<QAbstractButton*>(QStringLiteral("magPin")));
        auto* dock = panel.findChild<QAbstractButton*>(QStringLiteral("magDock"));
        QVERIFY(dock && dock->isEnabled());
        QVERIFY(panel.findChild<QAbstractButton*>(QStringLiteral("magClose")));
        // 倍率分段:2×/4×/8×,默认选中 4×(索引 1)。
        auto* seg = panel.findChild<SegmentedControl*>(
            QStringLiteral("magZoomSeg"));
        QVERIFY(seg);
        QCOMPARE(seg->count(), 3);
        QCOMPARE(seg->currentIndex(), 1);
        // loupe 视口(B3-03):4:3 横向,在头部栏之下、面板界内。
        const QRect lr = panel.loupeRectForTest();
        QVERIFY(lr.width() > lr.height());
        QVERIFY(lr.top() > 0);
        QVERIFY(panel.rect().contains(lr));
    }

    void zoomSegmentSyncsBothWays() {
        // F04 片3:分段→倍率、setZoom→分段 双向同步。
        MagnifierPanel panel;
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        auto* seg = panel.findChild<SegmentedControl*>(
            QStringLiteral("magZoomSeg"));
        QVERIFY(seg);
        const auto btns = seg->findChildren<QPushButton*>();
        QCOMPARE(btns.size(), 3);
        QTest::mouseClick(btns.at(2), Qt::LeftButton);   // 8×
        QCOMPARE(panel.zoom(), 8);
        panel.setZoom(2);
        QCOMPARE(seg->currentIndex(), 0);
    }

    void wheelCyclesZoomLadder() {
        // F04 片3:面板上滚轮在 [2,4,8] 档间步进(有界,不再转发画布;
        // 记录在案偏差:设计「循环」改有界,到顶/到底钳住防误回卷)。
        MagnifierPanel panel;
        const QPoint at = panel.loupeRectForTest().center();
        auto wheel = [&](int dy) {
            QWheelEvent e(QPointF(at), panel.mapToGlobal(at), QPoint(),
                          QPoint(0, dy), Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(&panel, &e);
        };
        QCOMPARE(panel.zoom(), 4);
        wheel(120);
        QCOMPARE(panel.zoom(), 8);
        wheel(120);
        QCOMPARE(panel.zoom(), 8);   // 上界钳住
        wheel(-120);
        QCOMPARE(panel.zoom(), 4);
        wheel(-120);
        QCOMPARE(panel.zoom(), 2);
        wheel(-120);
        QCOMPARE(panel.zoom(), 2);   // 下界钳住
    }

    void nonLadderZoomClearsSegmentAndStepsAdjacent() {
        // 终轮:非档位倍率(API 设 5/16)→ 分段高亮清除,可再点回原档;
        // 滚轮从非档位起步进到**相邻**档且单调(5 升 8、5 降 4、16 降 8、
        // 16 升保持)。
        MagnifierPanel panel;
        auto* seg = panel.findChild<SegmentedControl*>(
            QStringLiteral("magZoomSeg"));
        QVERIFY(seg);
        panel.setZoom(5);
        QCOMPARE(seg->currentIndex(), -1);   // 高亮清除
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        const auto btns = seg->findChildren<QPushButton*>();
        QTest::mouseClick(btns.at(1), Qt::LeftButton);   // 点 4× 可回档
        QCOMPARE(panel.zoom(), 4);
        QCOMPARE(seg->currentIndex(), 1);

        const QPoint at = panel.loupeRectForTest().center();
        auto wheel = [&](int dy) {
            QWheelEvent e(QPointF(at), panel.mapToGlobal(at), QPoint(),
                          QPoint(0, dy), Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(&panel, &e);
        };
        panel.setZoom(5);
        wheel(120);
        QCOMPARE(panel.zoom(), 8);    // 5 升 → 相邻更高档
        panel.setZoom(5);
        wheel(-120);
        QCOMPARE(panel.zoom(), 4);    // 5 降 → 相邻更低档
        panel.setZoom(16);
        wheel(-120);
        QCOMPARE(panel.zoom(), 8);    // 16 降 → 8
        panel.setZoom(16);
        wheel(120);
        QCOMPARE(panel.zoom(), 16);   // 16 升 → 无更高档,保持
    }

    void wheelAccumulatesFineDeltas() {
        // 终轮:高精度滚轮按 120 单位累计——3×40 才一档;240 一次两档;
        // 仅 pixelDelta 的触控板按 ~48px 一档。
        MagnifierPanel panel;
        const QPoint at = panel.loupeRectForTest().center();
        auto wheelAngle = [&](int dy) {
            QWheelEvent e(QPointF(at), panel.mapToGlobal(at), QPoint(),
                          QPoint(0, dy), Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(&panel, &e);
        };
        QCOMPARE(panel.zoom(), 4);
        wheelAngle(40);
        QCOMPARE(panel.zoom(), 4);    // 不足一档,累计
        wheelAngle(40);
        QCOMPARE(panel.zoom(), 4);
        wheelAngle(40);
        QCOMPARE(panel.zoom(), 8);    // 凑满 120 → 一档
        panel.setZoom(2);
        wheelAngle(240);
        QCOMPARE(panel.zoom(), 8);    // 两档:2→4→8
        // 触控板:仅 pixelDelta。
        panel.setZoom(4);
        QWheelEvent px(QPointF(at), panel.mapToGlobal(at), QPoint(0, 50),
                       QPoint(), Qt::NoButton, Qt::NoModifier,
                       Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&panel, &px);
        QCOMPARE(panel.zoom(), 8);    // 50px ≥ 48 → 一档

        // 确认轮:方向反转丢弃旧余量——+100 后 -40 不得凑成 +60 上跳,
        // 再 -80 凑满 -120 才降档。
        panel.setZoom(4);
        wheelAngle(100);
        QCOMPARE(panel.zoom(), 4);    // 余量 +100
        wheelAngle(-40);
        QCOMPARE(panel.zoom(), 4);    // 反向:余量重记 -40
        wheelAngle(-80);
        QCOMPARE(panel.zoom(), 2);    // -120 → 降一档

        // 收官轮低1:方向记忆跨设备——angle +100 后触控板反向,angle
        // 余量一并作废,随后 angle +20 不得借旧余量上跳。
        panel.setZoom(4);
        wheelAngle(100);
        QCOMPARE(panel.zoom(), 4);
        QWheelEvent px2(QPointF(at), panel.mapToGlobal(at), QPoint(0, -48),
                        QPoint(), Qt::NoButton, Qt::NoModifier,
                        Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&panel, &px2);
        QCOMPARE(panel.zoom(), 2);    // 触控板整步降档,angle 余量已清
        wheelAngle(20);
        QCOMPARE(panel.zoom(), 2);    // 无陈旧 +100 可借
    }

    void contextMenuAfterReleaseFollowsRightPressRoute() {
        // 终轮中1:Windows 真实序=release 先清会话、菜单事件随后——
        // 跨区右键拖动的菜单沿用**按下时**路由。
        RecordingParent parent;
        parent.resize(600, 500);
        auto* panel = new MagnifierPanel(&parent);
        panel->move(50, 40);
        parent.show();
        QVERIFY(QTest::qWaitForWindowExposed(&parent));
        const QPoint inLoupe = panel->loupeRectForTest().center();
        const QPoint inHeader(panel->width() / 2,
                              panel->loupeRectForTest().top() / 4);
        // loupe 右键按下(Forward)→ 拖入头部释放 → 菜单落头部:仍转发。
        sendMouse(panel, QEvent::MouseButtonPress, inLoupe, Qt::RightButton,
                  Qt::RightButton);
        sendMouse(panel, QEvent::MouseButtonRelease, inHeader, Qt::RightButton,
                  Qt::NoButton);
        QContextMenuEvent cm(QContextMenuEvent::Mouse, inHeader,
                             panel->mapToGlobal(inHeader));
        QCoreApplication::sendEvent(panel, &cm);
        QCOMPARE(parent.menus, 1);
        // 存底单次消费:再来一个无按下前导的头部菜单 → 吞掉。
        QContextMenuEvent cm2(QContextMenuEvent::Mouse, inHeader,
                              panel->mapToGlobal(inHeader));
        QCoreApplication::sendEvent(panel, &cm2);
        QCOMPARE(parent.menus, 1);

        // 收官轮中1:键盘菜单绝不吃鼠标存底——右键序列后先来键盘菜单
        // (头部)被吞;随后 Mouse 菜单仍可消费存底转发。
        sendMouse(panel, QEvent::MouseButtonPress, inLoupe, Qt::RightButton,
                  Qt::RightButton);
        sendMouse(panel, QEvent::MouseButtonRelease, inHeader, Qt::RightButton,
                  Qt::NoButton);
        QContextMenuEvent kb(QContextMenuEvent::Keyboard, inHeader,
                             panel->mapToGlobal(inHeader));
        QCoreApplication::sendEvent(panel, &kb);
        QCOMPARE(parent.menus, 1);            // 键盘菜单按区域(头部)吞
        QContextMenuEvent cm3(QContextMenuEvent::Mouse, inHeader,
                              panel->mapToGlobal(inHeader));
        QCoreApplication::sendEvent(panel, &cm3);
        QCOMPARE(parent.menus, 2);            // 存底仍在,Mouse 菜单消费转发
    }

    void dockButtonEmitsCycleRequest() {
        MagnifierPanel panel;
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        QSignalSpy spy(&panel, &MagnifierPanel::dockCycleRequested);
        QVERIFY(spy.isValid());
        auto* btn = panel.findChild<QAbstractButton*>(QStringLiteral("magDock"));
        QVERIFY(btn);
        QTest::mouseClick(btn, Qt::LeftButton);
        QCOMPARE(spy.count(), 1);
    }

    void zoomClamps() {
        MagnifierPanel panel;
        panel.setZoom(1);   QCOMPARE(panel.zoom(), 2);    // 下限
        panel.setZoom(100); QCOMPARE(panel.zoom(), 16);   // 上限
        panel.setZoom(5);   QCOMPARE(panel.zoom(), 5);
    }

    void focusMapsToLoupeCenter() {
        // 聚焦红区 → loupe 中心为红;聚焦蓝区 → 中心为蓝。验证「聚焦点对准
        // loupe 视口中心」(F04 片1:外壳加入后契约锚点从面板中心改为 loupe 中心)。
        MagnifierPanel panel;
        panel.setSource(halves(400, 400));
        QVERIFY(panel.hasSource());

        panel.setFocusPoint(QPoint(100, 200));   // 红区深处(x<200)
        QVERIFY2(nearColor(loupeNearCenterPixel(panel), Qt::red),
                 qPrintable(loupeNearCenterPixel(panel).name()));

        panel.setFocusPoint(QPoint(300, 200));   // 蓝区深处
        QVERIFY2(nearColor(loupeNearCenterPixel(panel), Qt::blue),
                 qPrintable(loupeNearCenterPixel(panel).name()));
    }

    void edgeFocusDoesNotCrash() {
        // 聚焦角点:源区被裁,聚焦点仍对准中心,绘制不崩。
        MagnifierPanel panel;
        panel.setSource(halves(200, 200));
        panel.setFocusPoint(QPoint(0, 0));
        QVERIFY(!panel.grab().isNull());
        panel.setFocusPoint(QPoint(199, 199));
        QVERIFY(!panel.grab().isNull());
    }

    void emptySourcePaintsBareCrosshair() {
        // 无源图:只画外壳 + 深底 + 准星,不崩。
        MagnifierPanel panel;
        QVERIFY(!panel.hasSource());
        QVERIFY(!panel.grab().isNull());
    }

    void closeButtonEmitsCloseRequested() {
        MagnifierPanel panel;
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        QSignalSpy spy(&panel, &MagnifierPanel::closeRequested);
        QVERIFY(spy.isValid());
        auto* btn = panel.findChild<QAbstractButton*>(QStringLiteral("magClose"));
        QVERIFY(btn);
        QVERIFY(btn->isHidden());   // B3-03 头部不放关闭钮;程序触发仍可用
        btn->click();
        QCOMPARE(spy.count(), 1);
    }

    void pinButtonTogglesPinned() {
        MagnifierPanel panel;
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        QSignalSpy spy(&panel, &MagnifierPanel::pinnedChanged);
        QVERIFY(spy.isValid());
        auto* btn = panel.findChild<QAbstractButton*>(QStringLiteral("magPin"));
        QVERIFY(btn);
        QTest::mouseClick(btn, Qt::LeftButton);
        QVERIFY(panel.isPinned());
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.takeFirst().at(0).toBool(), true);
        QTest::mouseClick(btn, Qt::LeftButton);
        QVERIFY(!panel.isPinned());
        // setPinned 幂等:重复设同值不再发信号。
        panel.setPinned(false);
        QCOMPARE(spy.count(), 1);
    }

    void sourceSizeChangeClearsPin() {
        // 换不同尺寸源(换图/旋转)→ 固定点坐标失义,自动解除;同尺寸(动画
        // 换帧)→ 固定保持。
        MagnifierPanel panel;
        panel.setSource(halves(200, 200));
        panel.setPinned(true);
        panel.setSource(halves(200, 200));   // 同尺寸:动画帧
        QVERIFY(panel.isPinned());
        panel.setSource(halves(300, 200));   // 变尺寸:换图
        QVERIFY(!panel.isPinned());
        panel.setPinned(true);
        panel.setSource(QImage());           // 清源(关文档)
        QVERIFY(!panel.isPinned());
    }

    void readoutStoresSourceTruth() {
        // F04 片2:读数行存源真值坐标+色;HEX 口径=大写零填充(同状态栏)。
        MagnifierPanel panel;
        QVERIFY(!panel.hasReadoutForTest());
        panel.setReadout(QPoint(2184, 1130), QColor(74, 138, 162));
        QVERIFY(panel.hasReadoutForTest());
        QCOMPARE(panel.readoutPointForTest(), QPoint(2184, 1130));
        QCOMPARE(panel.readoutHexForTest(), QStringLiteral("#4A8AA2"));
        panel.setReadout(QPoint(0, 0), QColor(4, 8, 12));
        QCOMPARE(panel.readoutHexForTest(), QStringLiteral("#04080C"));
        panel.clearReadout();
        QVERIFY(!panel.hasReadoutForTest());
    }

    void gridDefaultsOnButtonToggles() {
        // B3-03:像素网格默认关(设计 props grid=off),G 钮激活态双向同步。
        MagnifierPanel panel;
        QVERIFY(!panel.pixelGridEnabled());
        auto* btn = panel.findChild<QAbstractButton*>(QStringLiteral("magGrid"));
        QVERIFY(btn);
        QVERIFY(btn->isCheckable());
        QVERIFY(!btn->isChecked());
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        QTest::mouseClick(btn, Qt::LeftButton);
        QVERIFY(panel.pixelGridEnabled());
        panel.setPixelGridEnabled(false);
        QVERIFY(!btn->isChecked());
    }

    void gridPaintsOnlyAtZoom4Plus() {
        // B3-03:像素网格默认关;开后各倍率都画(黑 35%,间距 = 倍率)——白图上网格线变暗。
        MagnifierPanel panel;
        QImage white(400, 400, QImage::Format_RGB32);
        white.fill(Qt::white);
        panel.setSource(white);
        panel.setFocusPoint(QPoint(200, 200));
        panel.setZoom(8);
        QVERIFY(!panel.pixelGridEnabled());   // 默认关
        const QRect lr = panel.loupeRectForTest();
        // loupe 上部一行、中心十字线左侧一段:数偏暗的像素。
        const auto darkCount = [&]() {
            const QImage shot = panel.grab().toImage();
            const int y = lr.top() + lr.height() / 4 + 1;
            int n = 0;
            for (int x = lr.left() + 4; x < lr.center().x() - 12; ++x)
                if (shot.pixelColor(x, y).red() < 200) ++n;
            return n;
        };
        QCOMPARE(darkCount(), 0);              // 关:纯白
        panel.setPixelGridEnabled(true);
        QVERIFY(darkCount() >= 3);             // 开:每 8px 一条竖线
        panel.setZoom(2);
        QVERIFY(darkCount() >= 3);             // 低倍率照画
        panel.setPixelGridEnabled(false);
        QCOMPARE(darkCount(), 0);
    }

    void singlePixelCenteredUnderPixBox() {
        // 片1复核高2:聚焦像素的**中心**须落 loupe 中心(半格修正)——
        // 黑图单白像素,zoom 8 时白块应铺 [c-4,c+4),中心即白、+6 即黑。
        MagnifierPanel panel;
        QImage img(400, 400, QImage::Format_RGB32);
        img.fill(Qt::black);
        img.setPixelColor(200, 200, Qt::white);
        panel.setSource(img);
        panel.setFocusPoint(QPoint(200, 200));
        panel.setZoom(8);
        panel.setPixelGridEnabled(false);       // 免网格线干扰取样
        const QImage shot = panel.grab().toImage();
        const QPoint c = panel.loupeRectForTest().center();
        // in:焦点像素内(避开中心刻度线行/列);out:相邻源像素,避开
        // 刻度线行(y=c)与像素框深描边(x≈c±5)。
        const QColor in = shot.pixelColor(c.x() - 2, c.y() - 2);
        const QColor out = shot.pixelColor(c.x() + 7, c.y() + 2);
        QVERIFY2(in.red() >= 200 && in.green() >= 200 && in.blue() >= 200,
                 qPrintable(in.name()));
        QVERIFY2(out.red() <= 60 && out.green() <= 60, qPrintable(out.name()));
    }

    void loupeAreaForwardsMouseToParent() {
        // loupe 区不拦鼠标:移动事件转发回父件(悬停追踪不断);头部栏自留。
        RecordingParent parent;
        parent.resize(600, 500);
        auto* panel = new MagnifierPanel(&parent);
        panel->move(50, 40);
        parent.show();
        QVERIFY(QTest::qWaitForWindowExposed(&parent));

        const QPoint inLoupe = panel->loupeRectForTest().center();
        QMouseEvent mv(QEvent::MouseMove, QPointF(inLoupe), QPointF(inLoupe),
                       panel->mapToGlobal(inLoupe), Qt::NoButton, Qt::NoButton,
                       Qt::NoModifier);
        QCoreApplication::sendEvent(panel, &mv);
        QCOMPARE(parent.moves, 1);
        // 转发坐标已换算到父件坐标系。
        QCOMPARE(parent.lastPos, panel->mapToParent(inLoupe));

        // 头部栏(loupe 之上)的移动不转发。
        const QPoint inHeader(panel->width() / 2,
                              panel->loupeRectForTest().top() / 4);
        QMouseEvent mv2(QEvent::MouseMove, QPointF(inHeader), QPointF(inHeader),
                        panel->mapToGlobal(inHeader), Qt::NoButton,
                        Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(panel, &mv2);
        QCOMPARE(parent.moves, 1);

        // 玻璃留白(loupe 左缘之外)也自留(片1复核中1:转发域=loupe)。
        const QPoint inMargin(panel->loupeRectForTest().left() / 2,
                              panel->loupeRectForTest().center().y());
        QMouseEvent mv3(QEvent::MouseMove, QPointF(inMargin), QPointF(inMargin),
                        panel->mapToGlobal(inMargin), Qt::NoButton,
                        Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(panel, &mv3);
        QCOMPARE(parent.moves, 1);
    }

    void dragSessionKeepsRouteAcrossRegions() {
        // 片1复核高1:loupe 按下的整段拖拽(跨入头部的移动+释放)全程转发
        // ——viewport 不会收到孤儿 press 而卡在平移态。
        RecordingParent parent;
        parent.resize(600, 500);
        auto* panel = new MagnifierPanel(&parent);
        panel->move(50, 40);
        parent.show();
        QVERIFY(QTest::qWaitForWindowExposed(&parent));

        const QPoint inLoupe = panel->loupeRectForTest().center();
        const QPoint inHeader(panel->width() / 2,
                              panel->loupeRectForTest().top() / 4);
        sendMouse(panel, QEvent::MouseButtonPress, inLoupe, Qt::LeftButton,
                  Qt::LeftButton);
        QCOMPARE(parent.presses, 1);
        sendMouse(panel, QEvent::MouseMove, inHeader, Qt::NoButton,
                  Qt::LeftButton);                       // 拖入头部:仍转发
        QCOMPARE(parent.moves, 1);
        sendMouse(panel, QEvent::MouseButtonRelease, inHeader, Qt::LeftButton,
                  Qt::NoButton);                         // 头部释放:仍转发
        QCOMPARE(parent.releases, 1);
        // 会话已结束:头部无按键移动回到自留。
        sendMouse(panel, QEvent::MouseMove, inHeader, Qt::NoButton,
                  Qt::NoButton);
        QCOMPARE(parent.moves, 1);
    }

    void chromePressNeverForwardsEvenIntoLoupe() {
        // 反向:头部按下的整段拖拽(哪怕移入 loupe)全程自留——不产生
        // 无对应 press 的 move/release 误触画布取色。
        RecordingParent parent;
        parent.resize(600, 500);
        auto* panel = new MagnifierPanel(&parent);
        panel->move(50, 40);
        parent.show();
        QVERIFY(QTest::qWaitForWindowExposed(&parent));

        const QPoint inLoupe = panel->loupeRectForTest().center();
        const QPoint inHeader(panel->width() / 2,
                              panel->loupeRectForTest().top() / 4);
        sendMouse(panel, QEvent::MouseButtonPress, inHeader, Qt::LeftButton,
                  Qt::LeftButton);
        sendMouse(panel, QEvent::MouseMove, inLoupe, Qt::NoButton,
                  Qt::LeftButton);
        sendMouse(panel, QEvent::MouseButtonRelease, inLoupe, Qt::LeftButton,
                  Qt::NoButton);
        QCOMPARE(parent.presses, 0);
        QCOMPARE(parent.moves, 0);
        QCOMPARE(parent.releases, 0);
    }

    void staleRouteSelfHealsOnFreshPress() {
        // 确认轮中1:配对 release 被弹窗/隐藏吞掉后,残留路由不得跨会话
        // ——首键按下(无其他键按住)一律重新定界。
        RecordingParent parent;
        parent.resize(600, 500);
        auto* panel = new MagnifierPanel(&parent);
        panel->move(50, 40);
        parent.show();
        QVERIFY(QTest::qWaitForWindowExposed(&parent));
        const QPoint inLoupe = panel->loupeRectForTest().center();
        const QPoint inHeader(panel->width() / 2,
                              panel->loupeRectForTest().top() / 4);
        sendMouse(panel, QEvent::MouseButtonPress, inLoupe, Qt::LeftButton,
                  Qt::LeftButton);
        QCOMPARE(parent.presses, 1);         // Forward 会话已建
        // release 丢失(不发);新首键落在头部 → 必须重定界为自留。
        sendMouse(panel, QEvent::MouseButtonPress, inHeader, Qt::LeftButton,
                  Qt::LeftButton);
        QCOMPARE(parent.presses, 1);
    }

    void contextMenuFollowsActiveSession() {
        // 确认轮中2:多键交错时右键菜单沿用会话路由(chrome 按住期间
        // 拖入 loupe 点右键,菜单与按键序列同去向=都自留)。
        RecordingParent parent;
        parent.resize(600, 500);
        auto* panel = new MagnifierPanel(&parent);
        panel->move(50, 40);
        parent.show();
        QVERIFY(QTest::qWaitForWindowExposed(&parent));
        const QPoint inLoupe = panel->loupeRectForTest().center();
        const QPoint inHeader(panel->width() / 2,
                              panel->loupeRectForTest().top() / 4);
        sendMouse(panel, QEvent::MouseButtonPress, inHeader, Qt::MiddleButton,
                  Qt::MiddleButton);          // Self 会话
        QContextMenuEvent cm(QContextMenuEvent::Mouse, inLoupe,
                             panel->mapToGlobal(inLoupe));
        QCoreApplication::sendEvent(panel, &cm);
        QCOMPARE(parent.menus, 0);            // 沿用 Self,不转发
        sendMouse(panel, QEvent::MouseButtonRelease, inHeader,
                  Qt::MiddleButton, Qt::NoButton);
    }

    void doubleClickPairsWithFirstPressRoute() {
        // 确认轮中3/终轮:双击第二击在双击**距离内**跨界(chrome↔loupe
        // 边界两侧近点、同键、同间隔)才配对沿用首击路由——viewport 不收
        // 无首击的孤儿双击;远点/异键不配对,按区域路由。
        RecordingParent parent;
        parent.resize(600, 500);
        auto* panel = new MagnifierPanel(&parent);
        panel->move(50, 40);
        parent.show();
        QVERIFY(QTest::qWaitForWindowExposed(&parent));
        const QRect loupe = panel->loupeRectForTest();
        const QPoint justAbove(loupe.center().x(), loupe.top() - 2);   // chrome 留白
        const QPoint justBelow(loupe.center().x(), loupe.top() + 2);   // loupe 内
        sendMouse(panel, QEvent::MouseButtonPress, justAbove, Qt::LeftButton,
                  Qt::LeftButton);
        sendMouse(panel, QEvent::MouseButtonRelease, justAbove, Qt::LeftButton,
                  Qt::NoButton);
        // 近点+同键+同间隔(合成时间戳同为 0)→ 配对沿用 chrome 自留。
        sendMouse(panel, QEvent::MouseButtonDblClick, justBelow, Qt::LeftButton,
                  Qt::LeftButton);
        QCOMPARE(parent.presses, 0);
        sendMouse(panel, QEvent::MouseButtonRelease, justBelow, Qt::LeftButton,
                  Qt::NoButton);
        QCOMPARE(parent.releases, 0);

        // 远点(loupe 中心,距首击远超双击距离)不配对 → 按区域=转发。
        sendMouse(panel, QEvent::MouseButtonPress, justAbove, Qt::LeftButton,
                  Qt::LeftButton);
        sendMouse(panel, QEvent::MouseButtonRelease, justAbove, Qt::LeftButton,
                  Qt::NoButton);
        sendMouse(panel, QEvent::MouseButtonDblClick, loupe.center(),
                  Qt::LeftButton, Qt::LeftButton);
        QCOMPARE(parent.presses, 1);   // 双击按 loupe 区域转发
        sendMouse(panel, QEvent::MouseButtonRelease, loupe.center(),
                  Qt::LeftButton, Qt::NoButton);
    }

    void contextMenuChromeSwallowedLoupeForwards() {
        // 片1复核低1:chrome 右键吞掉(不穿透画布菜单);loupe 右键转发。
        RecordingParent parent;
        parent.resize(600, 500);
        auto* panel = new MagnifierPanel(&parent);
        panel->move(50, 40);
        parent.show();
        QVERIFY(QTest::qWaitForWindowExposed(&parent));

        const QPoint inHeader(panel->width() / 2,
                              panel->loupeRectForTest().top() / 4);
        QContextMenuEvent ch(QContextMenuEvent::Mouse, inHeader,
                             panel->mapToGlobal(inHeader));
        QCoreApplication::sendEvent(panel, &ch);
        QCOMPARE(parent.menus, 0);

        const QPoint inLoupe = panel->loupeRectForTest().center();
        QContextMenuEvent cl(QContextMenuEvent::Mouse, inLoupe,
                             panel->mapToGlobal(inLoupe));
        QCoreApplication::sendEvent(panel, &cl);
        QCOMPARE(parent.menus, 1);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MagnifierPanel, MagnifierPanelTest)
#include "MagnifierPanelTest.moc"
