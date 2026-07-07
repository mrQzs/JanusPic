// 片G1(F04/P22) ImageView 画中画放大集成:启用/停用、悬停追踪(与取色共享)、面板显隐
// 随图。ImageView 为 ui/src 私有类,直接编译其源(同 Orientation/Compare 套路)。
// 离屏合成鼠标不可靠,故采样对齐由 tMagnifierPanel 覆盖,本测试验状态机 + 面板显隐 + 追踪。

#include "ImageView.h"
#include "MagnifierPanel.h"

#include <QImage>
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
};

QTEST_MAIN(ImageViewMagnifierTest)
#include "ImageViewMagnifierTest.moc"
