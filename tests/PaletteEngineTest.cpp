// 片G2(F05/P29) 调色板提取引擎:主色提取(占比降序/空簇过滤/k 上界)+ 色卡渲染。
// 断言均为方法无关(OpenCV kmeans 与无 OpenCV 直方图降级两路都成立)。插件私有引擎,直接编译源。

#include "PaletteEngine.h"

#include <QImage>
#include <QtTest/QtTest>

using palette::Swatch;

namespace {

QImage solid(int w, int h, QColor c) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(c);
    return img;
}

// 左右各半的双色图。
QImage twoColor(int w, int h, QColor left, QColor right) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(right);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w / 2; ++x)
            img.setPixelColor(x, y, left);
    return img;
}

bool nearColor(QColor a, QColor b, int tol = 30) {
    return qAbs(a.red() - b.red()) <= tol && qAbs(a.green() - b.green()) <= tol
        && qAbs(a.blue() - b.blue()) <= tol;
}

bool hasColorNear(const QVector<Swatch>& sw, QColor c, int tol = 30) {
    for (const Swatch& s : sw)
        if (nearColor(s.color, c, tol)) return true;
    return false;
}

}  // namespace

class PaletteEngineTest : public QObject {
    Q_OBJECT
private slots:
    void solidImageOneDominant() {
        const auto sw = palette::extract(solid(64, 48, QColor(200, 40, 60)), 5);
        QVERIFY(!sw.isEmpty());
        QVERIFY2(nearColor(sw.first().color, QColor(200, 40, 60)),
                 qPrintable(sw.first().color.name()));
        QVERIFY(sw.first().proportion > 0.9);   // 纯色:头一色近乎独占
    }

    void twoColorBothPresent() {
        const auto sw = palette::extract(twoColor(80, 60, Qt::red, Qt::blue), 2);
        QCOMPARE(sw.size(), 2);
        QVERIFY(hasColorNear(sw, Qt::red));
        QVERIFY(hasColorNear(sw, Qt::blue));
        // 各半:两色占比都在 0.5 附近。
        QVERIFY(sw.at(0).proportion > 0.3 && sw.at(0).proportion < 0.7);
    }

    void highFrequencyEdgesStayFaithful() {
        // Codex 复核中 1:2px 红蓝棋盘格(>128 触发降采样)。平滑插值会把 2×2 块平均成
        // 原图不存在的紫色污染主色;最近邻(2:1 抽样后仍是棋盘)保红/蓝双真实主色,不捏造。
        QImage board(256, 256, QImage::Format_RGB32);
        for (int y = 0; y < 256; ++y)
            for (int x = 0; x < 256; ++x)
                board.setPixelColor(x, y, ((x / 2 + y / 2) % 2) ? Qt::blue : Qt::red);
        const auto sw = palette::extract(board, 2);
        QVERIFY2(hasColorNear(sw, Qt::red), "棋盘丢失红主色(疑降采样平滑污染成紫)");
        QVERIFY2(hasColorNear(sw, Qt::blue), "棋盘丢失蓝主色(疑降采样平滑污染成紫)");
    }

    void proportionsSumToOneOnTwoColor() {
        // 双色图仅两桶/两簇,k=5 两路都保留全部 → 占比和≈1。
        const auto sw = palette::extract(twoColor(80, 60, Qt::green, Qt::black), 5);
        double sum = 0;
        for (const Swatch& s : sw) sum += s.proportion;
        QVERIFY2(qAbs(sum - 1.0) < 0.02, qPrintable(QString::number(sum)));
    }

    void respectsKUpperBound() {
        // 多色渐变:提取数不得超过 k。
        QImage grad(100, 20, QImage::Format_RGB32);
        for (int x = 0; x < 100; ++x)
            for (int y = 0; y < 20; ++y)
                grad.setPixelColor(x, y, QColor(x * 255 / 99, (99 - x) * 255 / 99, 128));
        QVERIFY(palette::extract(grad, 3).size() <= 3);
        QVERIFY(palette::extract(grad, 8).size() <= 8);
    }

    void nullAndInvalidReturnEmpty() {
        QVERIFY(palette::extract(QImage(), 5).isEmpty());
        QVERIFY(palette::extract(solid(10, 10, Qt::red), 0).isEmpty());
    }

    void renderCardBandsMatchColors() {
        QVector<Swatch> sw{{QColor(220, 20, 20), 0.6}, {QColor(20, 20, 220), 0.4}};
        const QImage card = palette::renderCard(sw, 240);
        QVERIFY(!card.isNull());
        QCOMPARE(card.width(), 240);
        QCOMPARE(card.height() % sw.size(), 0);
        const int band = card.height() / sw.size();
        // 每带左缘(文字缩进内侧)为该主色。
        QVERIFY(nearColor(card.pixelColor(2, band / 2), QColor(220, 20, 20)));
        QVERIFY(nearColor(card.pixelColor(2, band + band / 2), QColor(20, 20, 220)));
    }

    void renderCardEmptyReturnsNull() {
        QVERIFY(palette::renderCard({}, 240).isNull());
        QVERIFY(palette::renderCard({{Qt::red, 1.0}}, 4).isNull());   // 宽度过小
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(PaletteEngine, PaletteEngineTest)
#include "PaletteEngineTest.moc"
