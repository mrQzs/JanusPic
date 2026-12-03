// 片F5(P24) Before/After 对比滑块 · 看图态。ImageView 为 ui/src 私有类,单测直接
// 编译其源文件(同 Orientation/Crop/Lock 套路),连带 AerialOverlay + CompareController
// (复用 splitXForCanvas/splitPercentForX 几何自由函数)。
// 语义:原图(before)按竖直分界叠在当前显示帧(after)左半,拖动揭示。离屏合成鼠标不可靠,
// 故 split 数学靠 CompareController 纯函数覆盖,本测试验状态机 + 绘制不崩 + 分界左右像素归属。

#include "ImageView.h"

#include <QImage>
#include <QPixmap>
#include <QPointer>
#include <QScrollBar>
#include <QSignalSpy>
#include <QtTest/QtTest>

using CompareStyle = janus::ui::ImageView::CompareStyle;
using CompareAxis  = janus::ui::ImageView::CompareAxis;

using janus::ui::ImageView;

namespace {

QImage solid(int w, int h, QColor c) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(c);
    return img;
}

// 视口尺寸参与 fit/actual 决策与分界几何,须先曝光取得确定尺寸(同 ImageViewLockTest)。
void prepareView(ImageView& view, int w = 400, int h = 300) {
    view.resize(w, h);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
}

bool nearColor(QColor a, QColor b, int tol = 16) {
    return qAbs(a.red() - b.red())     <= tol
        && qAbs(a.green() - b.green()) <= tol
        && qAbs(a.blue() - b.blue())   <= tol;
}

}  // namespace

class ImageViewCompareTest : public QObject {
    Q_OBJECT

private slots:
    void defaultsOff() {
        ImageView view;
        QVERIFY(!view.compareEnabled());
        QVERIFY(!view.compareActive());
        QCOMPARE(view.compareSplit(), 50);
    }

    void splitClamps() {
        ImageView view;
        view.setCompareSplit(-5);
        QCOMPARE(view.compareSplit(), 0);
        view.setCompareSplit(150);
        QCOMPARE(view.compareSplit(), 100);
        view.setCompareSplit(60);
        QCOMPARE(view.compareSplit(), 60);
    }

    void activeRequiresBeforeAndImage() {
        ImageView view;
        prepareView(view);
        // 仅启用,无 before、无图:不活动。
        view.setCompareEnabled(true);
        QVERIFY(view.compareEnabled());
        QVERIFY(!view.compareActive());
        // 有图但无 before:仍不活动。
        view.setImage(solid(200, 150, Qt::blue));
        QVERIFY(!view.compareActive());
        // 补 before:活动。
        view.setCompareBefore(solid(200, 150, Qt::red));
        QVERIFY(view.compareActive());
    }

    void paintSmokeAcrossSplits() {
        ImageView view;
        prepareView(view);
        view.setImage(solid(200, 150, Qt::blue));
        view.setCompareBefore(solid(200, 150, Qt::red));
        view.setCompareEnabled(true);
        QVERIFY(view.compareActive());
        // 三个极端 split 各绘一次(含中缝抓手绘制路径):不崩即通过。
        for (int pct : {0, 50, 100}) {
            view.setCompareSplit(pct);
            const QPixmap pm = view.viewport()->grab();
            QVERIFY(!pm.isNull());
        }
    }

    void seamPartitionsBeforeAndAfter() {
        // 1:1 居中显示(小于视口),视口中心落在图内。before=红、after=蓝:
        // split=100 分界在最右→原图铺满→中心为红;split=0 分界在最左→原图隐→中心为蓝。
        ImageView view;
        prepareView(view);
        view.setImage(solid(200, 150, Qt::blue));
        view.setCompareBefore(solid(200, 150, Qt::red));
        view.setCompareEnabled(true);
        view.actualSize();   // 1:1,图居中且完全可见
        QVERIFY(view.compareActive());

        const QPoint c = view.viewport()->rect().center();

        view.setCompareSplit(100);
        QColor beforeSide = view.viewport()->grab().toImage().pixelColor(c);
        QVERIFY2(nearColor(beforeSide, Qt::red),
                 qPrintable(QStringLiteral("split=100 中心应为原图(红),实际 %1")
                                .arg(beforeSide.name())));

        view.setCompareSplit(0);
        QColor afterSide = view.viewport()->grab().toImage().pixelColor(c);
        QVERIFY2(nearColor(afterSide, Qt::blue),
                 qPrintable(QStringLiteral("split=0 中心应为结果(蓝),实际 %1")
                                .arg(afterSide.name())));
    }

    void clearImageResetsCompare() {
        ImageView view;
        prepareView(view);
        view.setImage(solid(200, 150, Qt::blue));
        view.setCompareBefore(solid(200, 150, Qt::red));
        view.setCompareEnabled(true);
        QVERIFY(view.compareActive());
        view.clearImage();   // 关文档语义:对比态一并清
        QVERIFY(!view.compareActive());
        QVERIFY(!view.compareEnabled());
    }

    void setBeforeNullClears() {
        ImageView view;
        prepareView(view);
        view.setImage(solid(200, 150, Qt::blue));
        view.setCompareBefore(solid(200, 150, Qt::red));
        view.setCompareEnabled(true);
        QVERIFY(view.compareActive());
        view.setCompareBefore(QImage());   // 撤下原图
        QVERIFY(!view.compareActive());
        QVERIFY(view.compareEnabled());    // 启用位保留,只是无内容可绘
    }

    void orientationKeepsActive() {
        // 旋转后 before 缓存随之重建,保持活动 + 绘制不崩(与 after 对齐)。
        ImageView view;
        prepareView(view);
        view.setImage(solid(200, 150, Qt::blue));
        view.setCompareBefore(solid(200, 150, Qt::red));
        view.setCompareEnabled(true);
        view.rotateRight();
        QVERIFY(view.compareActive());
        const QPixmap pm = view.viewport()->grab();
        QVERIFY(!pm.isNull());
    }

    void beforeCacheRealignsAfterRotateThenSetImage() {
        // Codex 复核高危 2:旋转(after+before 同为 150×200)后,撤销/重做走 setImage 复位
        // 朝向——before 缓存须随之重建回 200×150 与 after 对齐,否则残留旋转尺寸致错位。
        ImageView view;
        prepareView(view);
        view.setImage(solid(200, 150, Qt::blue));
        view.setCompareBefore(solid(200, 150, Qt::red));
        view.setCompareEnabled(true);
        QCOMPARE(view.compareBeforeDisplayForTest().size(),
                 view.displayedImageForTest().size());        // 初始 200×150 == 200×150

        view.rotateRight();                                   // 90°:两者同为 150×200
        QCOMPARE(view.compareBeforeDisplayForTest().size(),
                 view.displayedImageForTest().size());

        view.setImage(solid(200, 150, Qt::green));            // 模拟撤销/重做:复位朝向
        QCOMPARE(view.compareBeforeDisplayForTest().size(),
                 view.displayedImageForTest().size());        // before 重建回 200×150 对齐
    }

    void setImageKeepsCompare() {
        // 换帧(编辑/撤销重做走 setImage)不清对比态——只有 clearImage(关文档)才清。
        ImageView view;
        prepareView(view);
        view.setImage(solid(200, 150, Qt::blue));
        view.setCompareBefore(solid(200, 150, Qt::red));
        view.setCompareEnabled(true);
        QVERIFY(view.compareActive());
        view.setImage(solid(200, 150, Qt::green));   // 模拟应用编辑换 after
        QVERIFY(view.compareActive());
        QVERIFY(view.compareEnabled());
    }

    // ---- 片F6a:方向(竖/横)+ 淡入淡出 ----

    void styleAxisFadeDefaults() {
        ImageView view;
        QVERIFY(view.compareStyle() == CompareStyle::Split);
        QVERIFY(view.compareAxis()  == CompareAxis::Vertical);
        QCOMPARE(view.compareFade(), 50);
    }

    void fadeClamps() {
        ImageView view;
        view.setCompareFade(-5);
        QCOMPARE(view.compareFade(), 0);
        view.setCompareFade(150);
        QCOMPARE(view.compareFade(), 100);
        view.setCompareFade(30);
        QCOMPARE(view.compareFade(), 30);
    }

    void horizontalSplitPartitions() {
        // 水平分界:split% 沿 y。split=100 分界在最下→原图铺满→中心为红(before);
        // split=0 分界在最上→原图隐→中心为蓝(after)。
        ImageView view;
        prepareView(view);
        view.setImage(solid(200, 150, Qt::blue));
        view.setCompareBefore(solid(200, 150, Qt::red));
        view.setCompareEnabled(true);
        view.setCompareAxis(CompareAxis::Horizontal);
        view.actualSize();
        QVERIFY(view.compareActive());
        const QPoint c = view.viewport()->rect().center();

        view.setCompareSplit(100);
        QVERIFY2(nearColor(view.viewport()->grab().toImage().pixelColor(c), Qt::red),
                 "水平 split=100 中心应为原图(红)");
        view.setCompareSplit(0);
        QVERIFY2(nearColor(view.viewport()->grab().toImage().pixelColor(c), Qt::blue),
                 "水平 split=0 中心应为结果(蓝)");
    }

    void fadeBlendsCenter() {
        // 淡入淡出:before 按不透明度整幅混合。fade=100 中心≈红、fade=0≈蓝、fade=50≈红蓝各半。
        ImageView view;
        prepareView(view);
        view.setImage(solid(200, 150, Qt::blue));
        view.setCompareBefore(solid(200, 150, Qt::red));
        view.setCompareEnabled(true);
        view.setCompareStyle(CompareStyle::Fade);
        view.actualSize();
        QVERIFY(view.compareActive());
        const QPoint c = view.viewport()->rect().center();

        view.setCompareFade(100);
        QColor full = view.viewport()->grab().toImage().pixelColor(c);
        QVERIFY2(full.red() > 200 && full.blue() < 60, qPrintable(full.name()));   // ≈红

        view.setCompareFade(0);
        QColor none = view.viewport()->grab().toImage().pixelColor(c);
        QVERIFY2(none.blue() > 200 && none.red() < 60, qPrintable(none.name()));   // ≈蓝

        view.setCompareFade(50);
        QColor half = view.viewport()->grab().toImage().pixelColor(c);
        QVERIFY2(half.red() > 80 && half.red() < 180 && half.blue() > 80 && half.blue() < 180,
                 qPrintable(half.name()));                                          // 红蓝混合
    }

    void paintSmokeAllStylesAxes() {
        ImageView view;
        prepareView(view);
        view.setImage(solid(200, 150, Qt::blue));
        view.setCompareBefore(solid(200, 150, Qt::red));
        view.setCompareEnabled(true);
        // Split 竖 / Split 横 / Fade,各若干参数值绘一遍不崩。
        for (auto axis : {CompareAxis::Vertical, CompareAxis::Horizontal}) {
            view.setCompareStyle(CompareStyle::Split);
            view.setCompareAxis(axis);
            for (int pct : {0, 50, 100}) {
                view.setCompareSplit(pct);
                QVERIFY(!view.viewport()->grab().isNull());
            }
        }
        view.setCompareStyle(CompareStyle::Fade);
        for (int f : {0, 50, 100}) {
            view.setCompareFade(f);
            QVERIFY(!view.viewport()->grab().isNull());
        }
    }

    void clearImageEmitsCompareChangedWhenActive() {
        // Codex 复核中 1:关文档(clearImage)静默关对比时必须发 compareChanged,
        // 否则宿主控制条(仅靠该信号驱动显隐)残留在欢迎/错误页。
        ImageView view;
        prepareView(view);
        view.setImage(solid(200, 150, Qt::blue));
        view.setCompareBefore(solid(200, 150, Qt::red));
        view.setCompareEnabled(true);
        QVERIFY(view.compareActive());
        QSignalSpy spy(&view, &ImageView::compareChanged);
        view.clearImage();
        QVERIFY(!view.compareActive());
        QCOMPARE(spy.count(), 1);          // 关态已通知
    }

    void compareChangedSignalFires() {
        // 悬浮控制条靠 compareChanged 同步:开关/拖动/样式/方向/不透明度变更各发一次。
        ImageView view;
        prepareView(view);
        view.setImage(solid(200, 150, Qt::blue));
        view.setCompareBefore(solid(200, 150, Qt::red));
        QSignalSpy spy(&view, &ImageView::compareChanged);
        view.setCompareEnabled(true);            QCOMPARE(spy.count(), 1);
        view.setCompareSplit(20);                QCOMPARE(spy.count(), 2);
        view.setCompareStyle(CompareStyle::Fade); QCOMPARE(spy.count(), 3);
        view.setCompareFade(30);                 QCOMPARE(spy.count(), 4);
        view.setCompareAxis(CompareAxis::Horizontal); QCOMPARE(spy.count(), 5);
        view.setCompareSplit(20);                QCOMPARE(spy.count(), 5);   // 同值不发
    }

    void viewportOverlayTrackerPreservesExternalChildrenOnScroll() {
        ImageView view;
        prepareView(view, 400, 300);
        view.setImage(solid(2000, 1500, Qt::blue));
        view.actualSize();

        QPointer<QWidget> externalOverlay = new QWidget(view.viewport());
        externalOverlay->setGeometry(14, 18, 60, 28);
        externalOverlay->show();

        // Scroll BEFORE processEvents (tests O(1) child count sync before ChildAdded event delivers),
        // then processEvents and scroll again (tests ChildAdded event filter path).
        view.horizontalScrollBar()->setValue(120);
        view.verticalScrollBar()->setValue(90);
        QCOMPARE(externalOverlay->geometry(), QRect(14, 18, 60, 28));

        QCoreApplication::processEvents();
        view.horizontalScrollBar()->setValue(240);
        view.verticalScrollBar()->setValue(180);
        QCOMPARE(externalOverlay->geometry(), QRect(14, 18, 60, 28));

        delete externalOverlay.data();
        QCoreApplication::processEvents();
        view.horizontalScrollBar()->setValue(40);
        view.verticalScrollBar()->setValue(30);
        QVERIFY(externalOverlay.isNull());
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ImageViewCompare, ImageViewCompareTest)
#include "ImageViewCompareTest.moc"
