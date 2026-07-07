// 片F5(P24) Before/After 对比滑块 · 看图态。ImageView 为 ui/src 私有类,单测直接
// 编译其源文件(同 Orientation/Crop/Lock 套路),连带 AerialOverlay + CompareController
// (复用 splitXForCanvas/splitPercentForX 几何自由函数)。
// 语义:原图(before)按竖直分界叠在当前显示帧(after)左半,拖动揭示。离屏合成鼠标不可靠,
// 故 split 数学靠 CompareController 纯函数覆盖,本测试验状态机 + 绘制不崩 + 分界左右像素归属。

#include "ImageView.h"

#include <QImage>
#include <QPixmap>
#include <QtTest/QtTest>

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
};

QTEST_MAIN(ImageViewCompareTest)
#include "ImageViewCompareTest.moc"
