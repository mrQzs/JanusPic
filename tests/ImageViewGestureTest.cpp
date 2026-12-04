#include "ImageView.h"

#include <QtTest>
#include <QApplication>
#include <QContextMenuEvent>
#include <QImage>
#include <QNativeGestureEvent>
#include <QScrollBar>
#include <QSignalSpy>
#include <QWheelEvent>

using janus::ui::ImageView;

// F35 片5 组件级:ImageView 手势事件链。**事件全部以 viewport 为 target**
// (设计 §5/一审低8:ContextMenu 的 receiver 是 viewport,送 view 测的是不
// 在链上的假路径);真实 QMouseEvent 链与 ContextMenu 吃/放行全覆盖。
class ImageViewGestureTest : public QObject {
    Q_OBJECT
private slots:
    void realMouseDragEmitsGesture();
    void staticRightClickPassesContextMenu();
    void gestureEatsNextContextMenuOnce();
    void keyboardReasonNeverEaten();
    void middleTriggerLeavesMenuFlagAlone();
    void subThresholdDragKeepsMenu();
    void unrecognizedDragStillEatsMenu();
    void otherButtonDuringGestureDoesNotBreak();
    void middleDoubleClickDragRecognized();
    void duplicateTriggerPressDuringGestureConsumed();
    void deactivateCancelsWithoutDispatch();
    void disabledPassthrough();
    void nativeGestureZoomSmartZoomAndRotate();
    void trackpadPixelDeltaScrollPansWithoutSteppingZoom();

private:
    struct Rig {
        ImageView view;
        QSignalSpy gesture{&view, &ImageView::gestureTriggered};
        QSignalSpy menu{&view, &QWidget::customContextMenuRequested};
        explicit Rig(Qt::MouseButton trigger = Qt::RightButton,
                     bool enabled = true) {
            view.resize(600, 400);
            view.setContextMenuPolicy(Qt::CustomContextMenu);   // 产品同策略
            view.setGestureConfig(enabled, trigger, 40);
            view.setGestureMapLookup([](const QString& seq) {
                return seq == QStringLiteral("R") ? QStringLiteral("next")
                                                  : QString();
            });
            view.show();
        }
        QWidget* vp() { return view.viewport(); }
        void press(Qt::MouseButton b, QPoint p) {
            QMouseEvent e(QEvent::MouseButtonPress, p,
                          vp()->mapToGlobal(p), b, b, {});
            QApplication::sendEvent(vp(), &e);
        }
        void move(QPoint p, Qt::MouseButtons held) {
            QMouseEvent e(QEvent::MouseMove, p, vp()->mapToGlobal(p),
                          Qt::NoButton, held, {});
            QApplication::sendEvent(vp(), &e);
        }
        void release(Qt::MouseButton b, QPoint p) {
            QMouseEvent e(QEvent::MouseButtonRelease, p,
                          vp()->mapToGlobal(p), b, Qt::NoButton, {});
            QApplication::sendEvent(vp(), &e);
        }
        // 返回事件是否被吃(accepted 且不再向上)。
        bool sendContextMenu(QContextMenuEvent::Reason reason,
                             QPoint p = {120, 120}) {
            QContextMenuEvent e(reason, p, vp()->mapToGlobal(p));
            QApplication::sendEvent(vp(), &e);
            return e.isAccepted();
        }
        void dragGesture(Qt::MouseButton b = Qt::RightButton) {
            press(b, {100, 100});
            move({140, 100}, b);   // 越 8px 静态阈值
            move({200, 100}, b);   // 越 minSeg → R
            release(b, {200, 100});
        }
    };
};

void ImageViewGestureTest::realMouseDragEmitsGesture() {
    Rig r;
    r.dragGesture();
    QCOMPARE(r.gesture.count(), 1);
    QCOMPARE(r.gesture.at(0).at(0).toString(), QStringLiteral("next"));
}

void ImageViewGestureTest::staticRightClickPassesContextMenu() {
    Rig r;
    r.press(Qt::RightButton, {100, 100});
    r.release(Qt::RightButton, {100, 100});   // 零移动:静态点击
    QCOMPARE(r.gesture.count(), 0);
    r.sendContextMenu(QContextMenuEvent::Mouse);
    QCOMPARE(r.menu.count(), 1);   // 菜单链原样(设计 T3 核心承诺)
}

void ImageViewGestureTest::gestureEatsNextContextMenuOnce() {
    Rig r;
    r.dragGesture();
    r.sendContextMenu(QContextMenuEvent::Mouse);
    QCOMPARE(r.menu.count(), 0);   // 本次被吃
    r.sendContextMenu(QContextMenuEvent::Mouse);
    QCOMPARE(r.menu.count(), 1);   // 旗标一次性:下次静态点击恢复正常
}

void ImageViewGestureTest::keyboardReasonNeverEaten() {
    Rig r;
    r.dragGesture();
    r.sendContextMenu(QContextMenuEvent::Keyboard);
    QCOMPARE(r.menu.count(), 1);   // 键盘菜单键不受旗标影响(一审高1)
    r.sendContextMenu(QContextMenuEvent::Mouse);
    QCOMPARE(r.menu.count(), 1);   // 旗标仍在,鼠标合成的这发被吃
}

void ImageViewGestureTest::middleTriggerLeavesMenuFlagAlone() {
    Rig r(Qt::MiddleButton);
    r.dragGesture(Qt::MiddleButton);
    QCOMPARE(r.gesture.count(), 1);
    r.sendContextMenu(QContextMenuEvent::Mouse);
    QCOMPARE(r.menu.count(), 1);   // 中键无 ContextMenu 合成,不置旗防误吃
}

void ImageViewGestureTest::subThresholdDragKeepsMenu() {
    Rig r;
    r.press(Qt::RightButton, {100, 100});
    r.move({104, 102}, Qt::RightButton);   // < 8px 静态阈值
    r.release(Qt::RightButton, {104, 102});
    QCOMPARE(r.gesture.count(), 0);
    r.sendContextMenu(QContextMenuEvent::Mouse);
    QCOMPARE(r.menu.count(), 1);   // 微动仍算点击,菜单照常
}

void ImageViewGestureTest::unrecognizedDragStillEatsMenu() {
    Rig r;
    r.press(Qt::RightButton, {100, 100});
    r.move({100, 200}, Qt::RightButton);   // D:lookup 无映射
    r.release(Qt::RightButton, {100, 200});
    QCOMPARE(r.gesture.count(), 0);        // 未识别不派发
    r.sendContextMenu(QContextMenuEvent::Mouse);
    QCOMPARE(r.menu.count(), 0);   // 但拖拽≠想要菜单:仍吃(设计 T3)
}

void ImageViewGestureTest::otherButtonDuringGestureDoesNotBreak() {
    Rig r;
    r.press(Qt::RightButton, {100, 100});
    r.move({160, 100}, Qt::RightButton);
    // 手势中左键点击:成对走基类,不破坏在途手势(二审中4 按钮身份)。
    r.press(Qt::LeftButton, {160, 100});
    r.release(Qt::LeftButton, {160, 100});
    r.move({220, 100}, Qt::RightButton | Qt::LeftButton);
    r.release(Qt::RightButton, {220, 100});
    QCOMPARE(r.gesture.count(), 1);
    QCOMPARE(r.gesture.at(0).at(0).toString(), QStringLiteral("next"));
}

void ImageViewGestureTest::middleDoubleClickDragRecognized() {
    // 契约(三审中2):中键双击拖拽完整支持(无菜单竞争)。第二按下走
    // mouseDoubleClickEvent → 按 press 同语义起手势。
    Rig r(Qt::MiddleButton);
    r.press(Qt::MiddleButton, {100, 100});
    r.release(Qt::MiddleButton, {100, 100});   // click1(静态)
    QMouseEvent dbl(QEvent::MouseButtonDblClick, QPoint(100, 100),
                    r.vp()->mapToGlobal(QPoint(100, 100)), Qt::MiddleButton,
                    Qt::MiddleButton, {});
    QApplication::sendEvent(r.vp(), &dbl);     // 双击第二按下
    r.move({200, 100}, Qt::MiddleButton);
    r.release(Qt::MiddleButton, {200, 100});
    QCOMPARE(r.gesture.count(), 1);
    QCOMPARE(r.gesture.at(0).at(0).toString(), QStringLiteral("next"));
}

void ImageViewGestureTest::duplicateTriggerPressDuringGestureConsumed() {
    // 片4/5 复核修正回归(低):活动手势中同触发键重复 press(异常流)须被
    // 消费——漏基类会与被吃的 release 形成不配对序列;手势本身照常完成。
    Rig r;
    r.press(Qt::RightButton, {100, 100});
    r.move({160, 100}, Qt::RightButton);
    QMouseEvent dup(QEvent::MouseButtonPress, QPoint(160, 100),
                    r.vp()->mapToGlobal(QPoint(160, 100)), Qt::RightButton,
                    Qt::RightButton, {});
    QApplication::sendEvent(r.vp(), &dup);
    QVERIFY(dup.isAccepted());                 // 被手势层消费,未漏基类
    r.move({220, 100}, Qt::RightButton);
    r.release(Qt::RightButton, {220, 100});
    QCOMPARE(r.gesture.count(), 1);
}

void ImageViewGestureTest::deactivateCancelsWithoutDispatch() {
    Rig r;
    r.press(Qt::RightButton, {100, 100});
    r.move({200, 100}, Qt::RightButton);
    QEvent deact(QEvent::WindowDeactivate);
    QApplication::sendEvent(&r.view, &deact);   // §6-6 取消挂点
    r.release(Qt::RightButton, {200, 100});
    QCOMPARE(r.gesture.count(), 0);             // 取消不派发
    r.sendContextMenu(QContextMenuEvent::Mouse);
    QCOMPARE(r.menu.count(), 1);                // 取消不置旗
}

void ImageViewGestureTest::disabledPassthrough() {
    Rig r(Qt::RightButton, /*enabled=*/false);
    r.dragGesture();
    QCOMPARE(r.gesture.count(), 0);   // 禁用:全程基类,零手势副作用
    r.sendContextMenu(QContextMenuEvent::Mouse);
    QCOMPARE(r.menu.count(), 1);
    r.view.simulateGestureForTest({{0, 0}, {200, 0}});
    QCOMPARE(r.gesture.count(), 0);   // 模拟缝同样尊重开关
}

void ImageViewGestureTest::nativeGestureZoomSmartZoomAndRotate() {
    Rig r;
    QImage img(400, 200, QImage::Format_RGB32);
    img.fill(Qt::darkCyan);
    r.view.setImage(img);
    r.view.fitToWindow();
    const qreal fitScale = r.view.transform().m11();

    QSignalSpy zoomSpy(&r.view, &ImageView::zoomChanged);
    const QPointF center = QRectF(r.vp()->rect()).center();
    const QPointF globalCenter = r.vp()->mapToGlobal(center.toPoint());

    QNativeGestureEvent beginEv(Qt::BeginNativeGesture, QPointingDevice::primaryPointingDevice(),
                                0, center, center, globalCenter, 0.0, QPointF{});
    QApplication::sendEvent(r.vp(), &beginEv);

    QNativeGestureEvent zoomEv(Qt::ZoomNativeGesture, QPointingDevice::primaryPointingDevice(),
                               0, center, center, globalCenter, 0.25, QPointF{});
    QApplication::sendEvent(r.vp(), &zoomEv);
    QVERIFY(zoomSpy.count() >= 1);
    QVERIFY(r.view.transform().m11() > fitScale);

    QNativeGestureEvent rotateEv(Qt::RotateNativeGesture, QPointingDevice::primaryPointingDevice(),
                                 0, center, center, globalCenter, 90.0, QPointF{});
    QApplication::sendEvent(r.vp(), &rotateEv);
    QCOMPARE(r.view.rotation(), 90);

    QNativeGestureEvent rotate180Ev(Qt::RotateNativeGesture, QPointingDevice::primaryPointingDevice(),
                                    0, center, center, globalCenter, 180.0, QPointF{});
    QApplication::sendEvent(r.vp(), &rotate180Ev);
    QCOMPARE(r.view.rotation(), 270);

    QNativeGestureEvent rotateNeg180Ev(Qt::RotateNativeGesture, QPointingDevice::primaryPointingDevice(),
                                       0, center, center, globalCenter, -180.0, QPointF{});
    QApplication::sendEvent(r.vp(), &rotateNeg180Ev);
    QCOMPARE(r.view.rotation(), 90);

    r.view.fitToWindow();
    QNativeGestureEvent smartZoomEv(Qt::SmartZoomNativeGesture, QPointingDevice::primaryPointingDevice(),
                                    0, center, center, globalCenter, 0.0, QPointF{});
    QApplication::sendEvent(r.vp(), &smartZoomEv);
    QCOMPARE(r.view.fitKind(), ImageView::FitKind::Actual);
    QApplication::sendEvent(r.vp(), &smartZoomEv);
    QCOMPARE(r.view.fitKind(), ImageView::FitKind::Window);

    QNativeGestureEvent endEv(Qt::EndNativeGesture, QPointingDevice::primaryPointingDevice(),
                              0, center, center, globalCenter, 0.0, QPointF{});
    QApplication::sendEvent(r.vp(), &endEv);
}

void ImageViewGestureTest::trackpadPixelDeltaScrollPansWithoutSteppingZoom() {
    Rig r;
    QImage img(1600, 1200, QImage::Format_RGB32);
    img.fill(Qt::darkBlue);
    r.view.setImage(img);
    r.view.actualSize();
    const qreal initialScale = r.view.transform().m11();
    const int initialVScroll = r.view.verticalScrollBar()->value();

    const QPointF center = QRectF(r.vp()->rect()).center();
    const QPointF globalCenter = r.vp()->mapToGlobal(center.toPoint());
    QWheelEvent panEv(center, globalCenter, QPoint(0, -40), QPoint(0, -40),
                      Qt::NoButton, Qt::NoModifier, Qt::ScrollUpdate, false,
                      Qt::MouseEventSynthesizedBySystem);
    QApplication::sendEvent(r.vp(), &panEv);

    QVERIFY(qFuzzyCompare(r.view.transform().m11(), initialScale));
    QVERIFY(r.view.verticalScrollBar()->value() > initialVScroll);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ImageViewGesture, ImageViewGestureTest)
#include "ImageViewGestureTest.moc"
