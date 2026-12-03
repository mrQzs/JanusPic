// 片H1(F09/P26) 长图分割引擎:等分/高度上限切点 + 全宽裁切。插件私有引擎,直接编译源。

#include "SliceEngine.h"

#include <QImage>
#include <QtTest/QtTest>

#include <limits>

using namespace janus::longsplit;

namespace {

// 断言 ranges 无缝覆盖 [0,height):首片 y=0、片片相接、末片贴底、每片 h≥1。
void verifyContiguous(const QVector<SliceRange>& rs, int height) {
    QVERIFY(!rs.isEmpty());
    QCOMPARE(rs.first().y, 0);
    int prevEnd = 0;
    for (const SliceRange& r : rs) {
        QVERIFY2(r.h >= 1, "存在 0 高切片");
        QCOMPARE(r.y, prevEnd);          // 与上一片严丝合缝
        prevEnd = r.y + r.h;
    }
    QCOMPARE(prevEnd, height);            // 末片贴底,无遗漏无越界
}

}  // namespace

class SliceEngineTest : public QObject {
    Q_OBJECT
private slots:
    // ---- 等分 ----
    void equalEvenSplitsExactly() {
        const auto rs = equalSlices(100, 4);
        QCOMPARE(rs.size(), 4);
        for (const SliceRange& r : rs) QCOMPARE(r.h, 25);
        verifyContiguous(rs, 100);
    }

    void equalRemainderGoesToFrontSlices() {
        const auto rs = equalSlices(10, 3);      // 10/3 → [4,3,3]
        QCOMPARE(rs.size(), 3);
        QCOMPARE(rs.at(0).h, 4);
        QCOMPARE(rs.at(1).h, 3);
        QCOMPARE(rs.at(2).h, 3);
        verifyContiguous(rs, 10);
    }

    void equalCountBeyondHeightClampsToOnePxEach() {
        const auto rs = equalSlices(5, 10);      // 份数 > 行数 → 钳到 5 片,各 1px
        QCOMPARE(rs.size(), 5);
        for (const SliceRange& r : rs) QCOMPARE(r.h, 1);
        verifyContiguous(rs, 5);
    }

    void equalInvalidReturnsEmpty() {
        QVERIFY(equalSlices(0, 3).isEmpty());
        QVERIFY(equalSlices(100, 0).isEmpty());
        QVERIFY(equalSlices(-5, 3).isEmpty());
    }

    // ---- 高度上限 ----
    void maxHeightSplitsWithRemainderLast() {
        const auto rs = maxHeightSlices(100, 30);   // → [30,30,30,10]
        QCOMPARE(rs.size(), 4);
        QCOMPARE(rs.at(0).h, 30);
        QCOMPARE(rs.at(3).h, 10);
        verifyContiguous(rs, 100);
    }

    void maxHeightExactMultiple() {
        const auto rs = maxHeightSlices(90, 30);
        QCOMPARE(rs.size(), 3);
        for (const SliceRange& r : rs) QCOMPARE(r.h, 30);
        verifyContiguous(rs, 90);
    }

    void maxHeightAtLeastImageIsSingleSlice() {
        QCOMPARE(maxHeightSlices(100, 100).size(), 1);
        QCOMPARE(maxHeightSlices(100, 150).size(), 1);
        verifyContiguous(maxHeightSlices(100, 150), 100);
    }

    void maxHeightInvalidReturnsEmpty() {
        QVERIFY(maxHeightSlices(0, 30).isEmpty());
        QVERIFY(maxHeightSlices(100, 0).isEmpty());
    }

    // Codex 复核(中):按 h 推进而非 y+=maxH,规避超大高度/上限下的 int 溢出 UB。
    // 仅 2 片,不吃内存;旧实现(y+=maxH)会在此输入上溢出 → 越界/无限循环。
    void maxHeightNoIntOverflowNearIntMax() {
        const int H = std::numeric_limits<int>::max();
        const auto rs = maxHeightSlices(H, H - 1);
        QCOMPARE(rs.size(), 2);
        QCOMPARE(rs.at(0).y, 0);
        QCOMPARE(rs.at(0).h, H - 1);
        QCOMPARE(rs.at(1).y, H - 1);
        QCOMPARE(rs.at(1).h, 1);
    }

    // ---- 裁切 ----
    void sliceImageDimensionsAndClamp() {
        QImage src(40, 100, QImage::Format_RGB32);
        src.fill(Qt::white);
        QCOMPARE(sliceImage(src, {0, 30}).size(), QSize(40, 30));
        // 越界高度钳制:y=90 只剩 10 行。
        QCOMPARE(sliceImage(src, {90, 30}).size(), QSize(40, 10));
    }

    void sliceImagePixelsComeFromRightBand() {
        QImage src(8, 100, QImage::Format_RGB32);
        for (int y = 0; y < 100; ++y)
            for (int x = 0; x < 8; ++x)
                src.setPixelColor(x, y, y < 50 ? Qt::red : Qt::blue);   // 上红下蓝
        const QImage top = sliceImage(src, {0, 50});
        const QImage bot = sliceImage(src, {50, 50});
        QCOMPARE(top.pixelColor(4, 25), QColor(Qt::red));
        QCOMPARE(bot.pixelColor(4, 25), QColor(Qt::blue));
    }

    void sliceImageInvalidReturnsNull() {
        QVERIFY(sliceImage(QImage(), {0, 10}).isNull());
        QImage src(10, 10, QImage::Format_RGB32);
        QVERIFY(sliceImage(src, {0, 0}).isNull());
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(SliceEngine, SliceEngineTest)
#include "SliceEngineTest.moc"
