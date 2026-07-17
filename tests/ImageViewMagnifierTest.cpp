// 片G1(F04/P22) ImageView 画中画放大集成:启用/停用、悬停追踪(与取色共享)、面板显隐
// 随图。ImageView 为 ui/src 私有类,直接编译其源(同 Orientation/Compare 套路)。
// 离屏合成鼠标不可靠,故采样对齐由 tMagnifierPanel 覆盖,本测试验状态机 + 面板显隐 + 追踪。

#include "ImageView.h"
#include "MagnifierPanel.h"

#include <QAbstractButton>
#include <QImage>
#include <QMouseEvent>
#include <QSignalSpy>
#include <QtTest/QtTest>

using janus::ui::ImageView;
using janus::ui::MagnifierPanel;

namespace {

QImage solid(int w, int h, QColor c) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(c);
    return img;
}

void prepareView(ImageView& view, int w = 400, int h = 300) {
    view.resize(w, h);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
}

}  // namespace

class ImageViewMagnifierTest : public QObject {
    Q_OBJECT
private slots:
    void defaultOff() {
        ImageView view;
        QVERIFY(!view.magnifierEnabled());
        QVERIFY(view.findChild<MagnifierPanel*>());   // 构造即建,默认隐
    }

    void enableShowsPanelWithImage() {
        ImageView view;
        prepareView(view);
        view.setImage(solid(200, 150, Qt::blue));
        view.setMagnifierEnabled(true);
        QVERIFY(view.magnifierEnabled());
        QVERIFY(view.viewport()->hasMouseTracking());   // 悬停追踪开启
        auto* panel = view.findChild<MagnifierPanel*>();
        QVERIFY(panel);
        QVERIFY(!panel->isHidden());                    // 有图 → 面板现身
        QVERIFY(panel->hasSource());
    }

    void disableHidesPanelAndTracking() {
        ImageView view;
        prepareView(view);
        view.setImage(solid(200, 150, Qt::blue));
        view.setMagnifierEnabled(true);
        view.setMagnifierEnabled(false);
        QVERIFY(!view.magnifierEnabled());
        QVERIFY(!view.viewport()->hasMouseTracking());  // 取色也未开 → 追踪关
        QVERIFY(view.findChild<MagnifierPanel*>()->isHidden());
    }

    void trackingSharedWithPicker() {
        // 取色与放大面板共享悬停追踪:关其一,另一仍开着则追踪不断。
        ImageView view;
        prepareView(view);
        view.setImage(solid(200, 150, Qt::blue));
        view.setMagnifierEnabled(true);
        view.setColorPickerMode(true);
        view.setMagnifierEnabled(false);                // 关放大,取色仍在
        QVERIFY(view.viewport()->hasMouseTracking());
        view.setColorPickerMode(false);                 // 两者皆关
        QVERIFY(!view.viewport()->hasMouseTracking());
    }

    void enableWithoutImageHidesUntilLoad() {
        ImageView view;
        prepareView(view);
        view.setMagnifierEnabled(true);                 // 无图启用
        auto* panel = view.findChild<MagnifierPanel*>();
        QVERIFY(panel->isHidden());                     // 无图 → 隐
        view.setImage(solid(200, 150, Qt::green));      // 开图
        QVERIFY(!panel->isHidden());                    // 面板现身
        QVERIFY(panel->hasSource());
    }

    void clearImageHidesPanelKeepsEnabled() {
        ImageView view;
        prepareView(view);
        view.setImage(solid(200, 150, Qt::blue));
        view.setMagnifierEnabled(true);
        auto* panel = view.findChild<MagnifierPanel*>();
        QVERIFY(!panel->isHidden());
        view.clearImage();                              // 关文档
        QVERIFY(panel->isHidden());                     // 面板隐
        QVERIFY(!panel->hasSource());                   // 复核中 3:采样源清空,不驻留旧帧
        QVERIFY(view.magnifierEnabled());               // 但仍保持启用(常驻)
        view.setImage(solid(200, 150, Qt::red));        // 再开图
        QVERIFY(!panel->isHidden());                    // 自动回来
    }

    void focusRefreshesOnImageSwitchWithoutMouseMove() {
        // Codex 复核中 2:不动鼠标换图,面板聚焦点须按末次悬停重算(否则滞留旧 scene 坐标)。
        // 视口足够大 → 小图 1:1 居中,mapToScene(视口中心)=图像中心。
        ImageView view;
        prepareView(view, 520, 420);
        view.setImage(solid(100, 80, Qt::blue));
        view.setMagnifierEnabled(true);                 // 聚焦=视口中心显示像素≈图A中心(50,40)
        auto* panel = view.findChild<MagnifierPanel*>();
        const QPoint f1 = panel->focusPointForTest();
        QVERIFY2(qAbs(f1.x() - 50) <= 12 && qAbs(f1.y() - 40) <= 12, qPrintable(
                     QStringLiteral("图A聚焦 %1,%2").arg(f1.x()).arg(f1.y())));

        view.setImage(solid(200, 150, Qt::green));       // 不动鼠标换图B
        const QPoint f2 = panel->focusPointForTest();
        QVERIFY2(qAbs(f2.x() - 100) <= 12 && qAbs(f2.y() - 75) <= 12, qPrintable(
                     QStringLiteral("图B聚焦应重算至中心≈100,75,实际 %1,%2").arg(f2.x()).arg(f2.y())));
    }

    void pinnedFreezesFocus() {
        // F04 片1:固定取样点后,悬停移动/视图变换都不再挪聚焦;解除后恢复。
        ImageView view;
        prepareView(view, 520, 420);
        view.setImage(solid(100, 80, Qt::blue));
        view.setMagnifierEnabled(true);
        auto* panel = view.findChild<MagnifierPanel*>();
        QVERIFY(panel);
        const QPoint frozen = panel->focusPointForTest();
        panel->setPinned(true);

        // 悬停移动(直送 viewport,走真实事件链)不更新聚焦。
        const QPoint vpPos(30, 30);
        QMouseEvent mv(QEvent::MouseMove, QPointF(vpPos), QPointF(vpPos),
                       view.viewport()->mapToGlobal(vpPos), Qt::NoButton,
                       Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(view.viewport(), &mv);
        QCOMPARE(panel->focusPointForTest(), frozen);

        // 解除固定 → 悬停恢复更新。
        panel->setPinned(false);
        QMouseEvent mv2(QEvent::MouseMove, QPointF(vpPos), QPointF(vpPos),
                        view.viewport()->mapToGlobal(vpPos), Qt::NoButton,
                        Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(view.viewport(), &mv2);
        QVERIFY(panel->focusPointForTest() != frozen);
    }

    void disableClearsPin() {
        // 关面板即解除固定:重开不带陈旧冻结态。
        ImageView view;
        prepareView(view);
        view.setImage(solid(200, 150, Qt::blue));
        view.setMagnifierEnabled(true);
        auto* panel = view.findChild<MagnifierPanel*>();
        panel->setPinned(true);
        view.setMagnifierEnabled(false);
        QVERIFY(!panel->isPinned());
    }

    void readoutTracksSourceTruthColor() {
        // F04 片2:读数=聚焦像素的源真值色+源坐标(非降8显示帧)。
        // 视口中心 1:1 居中 → 初始聚焦≈图中心;中心铺 20px 品红块吸收取整偏差。
        ImageView view;
        prepareView(view, 520, 420);
        QImage img = solid(100, 80, Qt::blue);
        for (int y = 30; y < 50; ++y)
            for (int x = 40; x < 60; ++x)
                img.setPixelColor(x, y, QColor(255, 0, 255));
        QSignalSpy spy(&view, &ImageView::magnifierReadoutChanged);
        QVERIFY(spy.isValid());
        view.setImage(img);
        view.setMagnifierEnabled(true);
        auto* panel = view.findChild<MagnifierPanel*>();
        QVERIFY(panel->hasReadoutForTest());
        QCOMPARE(panel->readoutHexForTest(), QStringLiteral("#FF00FF"));
        const QPoint sp = panel->readoutPointForTest();
        QVERIFY2(sp.x() >= 40 && sp.x() < 60 && sp.y() >= 30 && sp.y() < 50,
                 qPrintable(QStringLiteral("%1,%2").arg(sp.x()).arg(sp.y())));
        // 状态栏镜像信号已发(valid=true)。
        QVERIFY(!spy.isEmpty());
        QVERIFY(spy.last().at(0).toBool());
    }

    void sameSizeImageSwitchRefreshesReadout() {
        // 动画换帧走 setDisplayImage 同路径:同尺寸换图不动鼠标,读数须刷新色。
        ImageView view;
        prepareView(view, 520, 420);
        view.setImage(solid(100, 80, Qt::blue));
        view.setMagnifierEnabled(true);
        auto* panel = view.findChild<MagnifierPanel*>();
        QCOMPARE(panel->readoutHexForTest(), QStringLiteral("#0000FF"));
        view.setImage(solid(100, 80, Qt::red));
        QCOMPARE(panel->readoutHexForTest(), QStringLiteral("#FF0000"));
    }

    void wheelZoomWithoutScrollRefreshesFocus() {
        // 片1复核中2:小图居中无滚动条时 Ctrl+滚轮缩放不触发 scrollContentsBy,
        // 光标下显示像素已变——聚焦须就地重算(修复前滞留旧坐标)。
        ImageView view;
        prepareView(view, 520, 420);
        view.setImage(solid(100, 80, Qt::blue));
        view.setMagnifierEnabled(true);
        auto* panel = view.findChild<MagnifierPanel*>();
        // 悬停到偏心显示像素(20,20)。
        const QPoint vp = view.mapFromScene(QPointF(20, 20));
        QMouseEvent mv(QEvent::MouseMove, QPointF(vp), QPointF(vp),
                       view.viewport()->mapToGlobal(vp), Qt::NoButton,
                       Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(view.viewport(), &mv);
        const QPoint before = panel->focusPointForTest();
        QVERIFY(qAbs(before.x() - 20) <= 3 && qAbs(before.y() - 20) <= 3);
        // Ctrl+滚轮放大(绕过滚轮翻页语义)。
        QWheelEvent we(QPointF(vp), view.viewport()->mapToGlobal(vp), QPoint(),
                       QPoint(0, 120), Qt::NoButton, Qt::ControlModifier,
                       Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(view.viewport(), &we);
        QVERIFY2(panel->focusPointForTest() != before,
                 "缩放后聚焦仍滞留旧显示坐标");
    }

    void closeRequestForwarded() {
        // 面板关闭钮 → ImageView 转发信号(宿主用来取消勾选菜单动作)。
        ImageView view;
        prepareView(view);
        view.setImage(solid(200, 150, Qt::blue));
        view.setMagnifierEnabled(true);
        QSignalSpy spy(&view, &ImageView::magnifierCloseRequested);
        QVERIFY(spy.isValid());
        auto* btn = view.findChild<QAbstractButton*>(QStringLiteral("magClose"));
        QVERIFY(btn);
        QTest::mouseClick(btn, Qt::LeftButton);
        QCOMPARE(spy.count(), 1);
    }
};

QTEST_MAIN(ImageViewMagnifierTest)
#include "ImageViewMagnifierTest.moc"
