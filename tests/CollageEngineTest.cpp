// 片I1(F10/P27) 图片拼接引擎:横/竖/网格合成的画布尺寸、图块落位、底色、间距、缩放、空图。
// 插件私有引擎,直接编译源。

#include "CollageEngine.h"

#include <QImage>
#include <QtTest/QtTest>

#include <limits>

using namespace janus::collage;

namespace {

QImage solid(int w, int h, QColor c) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(c);
    return img;
}

}  // namespace

class CollageEngineTest : public QObject {
    Q_OBJECT
private slots:
    void horizontalSizeAndPlacement() {
        CollageOptions opt;
        opt.layout = Layout::Horizontal;
        opt.spacing = 10;
        opt.background = Qt::white;
        const QImage out = compose({solid(30, 30, Qt::red), solid(30, 30, Qt::blue)}, opt);
        // w = 10*(2+1) + 30*2 = 90;h = 10*2 + 30 = 50。
        QCOMPARE(out.size(), QSize(90, 50));
        QCOMPARE(out.pixelColor(20, 25), QColor(Qt::red));    // 图0 在 [10,40)
        QCOMPARE(out.pixelColor(65, 25), QColor(Qt::blue));   // 图1 在 [50,80)
        QCOMPARE(out.pixelColor(45, 25), QColor(Qt::white));  // 图间缝隙=底色
        QCOMPARE(out.pixelColor(5, 5),   QColor(Qt::white));  // 外边距=底色
    }

    void verticalSizeAndPlacement() {
        CollageOptions opt;
        opt.layout = Layout::Vertical;
        opt.spacing = 10;
        opt.background = Qt::white;
        const QImage out = compose({solid(30, 30, Qt::red), solid(30, 30, Qt::blue)}, opt);
        QCOMPARE(out.size(), QSize(50, 90));                  // w=10*2+30;h=10*3+60
        QCOMPARE(out.pixelColor(25, 20), QColor(Qt::red));    // 图0 在 y[10,40)
        QCOMPARE(out.pixelColor(25, 65), QColor(Qt::blue));   // 图1 在 y[50,80)
        QCOMPARE(out.pixelColor(25, 45), QColor(Qt::white));  // 竖向缝隙
    }

    void gridSizePlacementAndEmptyCell() {
        CollageOptions opt;
        opt.layout = Layout::Grid;
        opt.spacing = 5;
        opt.columns = 2;
        opt.background = Qt::white;
        const QImage out = compose(
            {solid(20, 20, Qt::red), solid(20, 20, Qt::green), solid(20, 20, Qt::blue)}, opt);
        // cols=2,rows=2,cell 20x20 → w=5*3+40=55,h=5*3+40=55。
        QCOMPARE(out.size(), QSize(55, 55));
        QCOMPARE(out.pixelColor(10, 10), QColor(Qt::red));     // 格(0,0)
        QCOMPARE(out.pixelColor(40, 10), QColor(Qt::green));   // 格(0,1)
        QCOMPARE(out.pixelColor(10, 40), QColor(Qt::blue));    // 格(1,0)
        QCOMPARE(out.pixelColor(40, 40), QColor(Qt::white));   // 第4格空 → 底色
    }

    void horizontalScalesToMinHeight() {
        CollageOptions opt;
        opt.layout = Layout::Horizontal;
        opt.spacing = 0;
        // 图0 40x60、图1 40x30 → 公共高 30;图0 缩到 20x30、图1 40x30。
        const QImage out = compose({solid(40, 60, Qt::red), solid(40, 30, Qt::blue)}, opt);
        QCOMPARE(out.size(), QSize(60, 30));                  // 20+40 宽,30 高
        QCOMPARE(out.pixelColor(10, 15), QColor(Qt::red));    // 图0 [0,20)
        QCOMPARE(out.pixelColor(40, 15), QColor(Qt::blue));   // 图1 [20,60)
    }

    void backgroundColorRespected() {
        CollageOptions opt;
        opt.layout = Layout::Horizontal;
        opt.spacing = 8;
        opt.background = QColor(10, 20, 30);
        const QImage out = compose({solid(20, 20, Qt::red), solid(20, 20, Qt::red)}, opt);
        QCOMPARE(out.pixelColor(2, 2), QColor(10, 20, 30));   // 外边距为设定底色
    }

    void zeroSpacingNoGaps() {
        CollageOptions opt;
        opt.layout = Layout::Horizontal;
        opt.spacing = 0;
        const QImage out = compose({solid(30, 30, Qt::red), solid(30, 30, Qt::blue)}, opt);
        QCOMPARE(out.size(), QSize(60, 30));
        QCOMPARE(out.pixelColor(29, 15), QColor(Qt::red));    // 无缝:图1 紧接图0
        QCOMPARE(out.pixelColor(30, 15), QColor(Qt::blue));
    }

    void ignoresNullImages() {
        CollageOptions opt;
        opt.layout = Layout::Horizontal;
        opt.spacing = 0;
        // 混入空图应被忽略,只拼有效两张。
        const QImage out = compose({QImage(), solid(30, 30, Qt::red), QImage(),
                                    solid(30, 30, Qt::blue)}, opt);
        QCOMPARE(out.size(), QSize(60, 30));
    }

    void emptyOrAllNullReturnsNull() {
        CollageOptions opt;
        QVERIFY(compose({}, opt).isNull());
        QVERIFY(compose({QImage(), QImage()}, opt).isNull());
    }

    void gridColumnsClampedAtLeastOne() {
        CollageOptions opt;
        opt.layout = Layout::Grid;
        opt.columns = 0;               // 非法 → 钳到 1 列
        opt.spacing = 0;
        const QImage out = compose({solid(10, 10, Qt::red), solid(10, 10, Qt::blue)}, opt);
        QCOMPARE(out.size(), QSize(10, 20));   // 1 列 2 行
    }

    // Codex 复核(高):列数上限钳到图片数,避免 rows=(n+cols-1)/cols 在超大 cols 下 int 溢出。
    void gridColumnsClampedToImageCount() {
        CollageOptions opt;
        opt.layout = Layout::Grid;
        opt.spacing = 0;
        opt.columns = std::numeric_limits<int>::max();
        const QImage out = compose({solid(10, 10, Qt::red), solid(10, 10, Qt::blue)}, opt);
        QVERIFY(!out.isNull());
        QCOMPARE(out.size(), QSize(20, 10));   // cols 钳到 2 → 1 行两列
    }

    // Codex 复核(高):画布单边超上限 → 返回空图(64 位计尺寸),不再被 max(1,·) 静默裁成 1px。
    void oversizeCanvasReturnsNull() {
        CollageOptions opt;
        opt.layout = Layout::Horizontal;
        opt.spacing = 0;
        const QImage wide = solid(kMaxCanvasDim + 1, 1, Qt::red);
        QVERIFY(compose({wide}, opt).isNull());
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(CollageEngine, CollageEngineTest)
#include "CollageEngineTest.moc"
