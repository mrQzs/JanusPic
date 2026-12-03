// C2 相似排序纯函数:dHash 对相同图零距、近似图距小于迥异图;
// 贪心排序把打乱的连拍(同款近似)聚拢回相邻;退化输入安全。

#include "SimilaritySort.h"

#include <QtTest/QtTest>
#include <QImage>
#include <QPainter>

using namespace janus::ui;

namespace {

// 可控图案:横向渐变 + 一个方块;方块位置微移 = "连拍近似帧"。
QImage patternImage(int blockX, QColor blockColor) {
    QImage img(64, 48, QImage::Format_RGB32);
    QPainter p(&img);
    for (int x = 0; x < 64; ++x) {
        p.setPen(QColor(x * 4, x * 4, x * 4));
        p.drawLine(x, 0, x, 47);
    }
    p.fillRect(blockX, 12, 18, 18, blockColor);
    return img;
}

}  // namespace

class SimilaritySortTest : public QObject {
    Q_OBJECT
private slots:
    void identicalImagesZeroDistance() {
        const QImage a = patternImage(10, Qt::red);
        QCOMPARE(hammingDistance(dHash64(a), dHash64(a)), 0);
    }

    void nearDuplicateCloserThanDifferent() {
        const quint64 base  = dHash64(patternImage(10, Qt::red));
        const quint64 near_ = dHash64(patternImage(12, Qt::red));    // 微移
        // 迥异:反向渐变 + 大反差块。
        QImage other(64, 48, QImage::Format_RGB32);
        {
            QPainter p(&other);
            for (int x = 0; x < 64; ++x) {
                p.setPen(QColor(255 - x * 4, 255 - x * 4, 255 - x * 4));
                p.drawLine(x, 0, x, 47);
            }
            p.fillRect(40, 4, 20, 40, Qt::white);
        }
        const quint64 diff = dHash64(other);
        QVERIFY(hammingDistance(base, near_) < hammingDistance(base, diff));
    }

    void greedyClustersBurstPairs() {
        // 两组"连拍"(A/A' 与 B/B')打乱为 A B A' B':排序后同组相邻。
        const quint64 A  = dHash64(patternImage(10, Qt::red));
        const quint64 A2 = dHash64(patternImage(12, Qt::red));
        QImage bImg(64, 48, QImage::Format_RGB32);
        bImg.fill(Qt::black);
        {
            QPainter p(&bImg);
            p.fillRect(2, 2, 60, 20, Qt::white);
        }
        QImage b2Img = bImg;
        {
            QPainter p(&b2Img);
            p.fillRect(2, 26, 10, 10, Qt::white);   // 微差
        }
        const quint64 B  = dHash64(bImg);
        const quint64 B2 = dHash64(b2Img);

        const QVector<int> order =
            greedyOrderBySimilarity({A, B, A2, B2});   // 打乱输入
        QCOMPARE(int(order.size()), 4);
        // 从 A(0)起:A' (2) 应紧随其后;B 组两张亦相邻。
        QCOMPARE(order.at(0), 0);
        QCOMPARE(order.at(1), 2);
        const int posB  = order.indexOf(1);
        const int posB2 = order.indexOf(3);
        QCOMPARE(qAbs(posB - posB2), 1);
    }

    void anchorIndexLeadsOrder() {
        // 锚点参数:排序从用户正看的那张起(它保持第一);越界钳 0。
        const quint64 A  = dHash64(patternImage(10, Qt::red));
        const quint64 A2 = dHash64(patternImage(12, Qt::red));
        const quint64 C  = dHash64(patternImage(40, Qt::blue));
        const QVector<int> fromC = greedyOrderBySimilarity({A, A2, C}, 2);
        QCOMPARE(fromC.at(0), 2);
        const QVector<int> oob = greedyOrderBySimilarity({A, A2, C}, 99);
        QCOMPARE(oob.at(0), 0);   // 越界钳 0
    }

    void degenerateInputsSafe() {
        QVERIFY(greedyOrderBySimilarity({}).isEmpty());
        QCOMPARE(greedyOrderBySimilarity({42}), QVector<int>{0});
        QCOMPARE(dHash64(QImage()), quint64(0));
        QCOMPARE(hammingDistance(0, ~quint64(0)), 64);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(SimilaritySort, SimilaritySortTest)
#include "SimilaritySortTest.moc"
