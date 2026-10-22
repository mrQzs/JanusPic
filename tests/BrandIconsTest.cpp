#include <QtTest>
#include <QImage>
#include <QImageReader>
#include <QMap>

// B1-03 应用图标与文件类型图标(从源码树读 ICO,逐帧核对来源):
// - JanusPic.ico(exe 图标):256 / 128 / 64 金属版(带金边)、48 扁平版、
//   32 / 24 / 16 简化标志(只有青、绯两色的双弧,无金边、无人头)。
// - JanusPicFile.ico(关联文件图标):七档全扁平版,无金边——主程序换金属版后
//   关联文件的图标不跟着变。
class BrandIconsTest : public QObject {
    Q_OBJECT

    static QMap<int, QImage> frames(const QString& path) {
        QMap<int, QImage> out;
        QImageReader reader(path);
        for (int i = 0; i < reader.imageCount(); ++i) {
            if (!reader.jumpToImage(i)) break;
            const QImage img = reader.read().convertToFormat(QImage::Format_ARGB32);
            if (!img.isNull() && img.width() == img.height()) out.insert(img.width(), img);
        }
        return out;
    }
    static int gold(const QImage& img) {
        int n = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x) {
                const QRgb px = img.pixel(x, y);
                if (qAlpha(px) < 200) continue;
                const int r = qRed(px), g = qGreen(px), b = qBlue(px);
                if (r > 170 && g > 110 && g < 215 && b < 100 && r > g + 20) ++n;
            }
        return n;
    }
    // 不透明像素基本都是青 #15A4D3 / 绯 #D0307C(扁平版与简化标志共用这两色)。
    static bool brandColoursOnly(const QImage& img) {
        int cyan = 0, crimson = 0, other = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x) {
                const QRgb px = img.pixel(x, y);
                if (qAlpha(px) < 230) continue;
                const auto near = [px](int r, int g, int b) {
                    return qAbs(qRed(px) - r) <= 24 && qAbs(qGreen(px) - g) <= 24
                        && qAbs(qBlue(px) - b) <= 24;
                };
                if (near(0x15, 0xA4, 0xD3)) ++cyan;
                else if (near(0xD0, 0x30, 0x7C)) ++crimson;
                else ++other;
            }
        return cyan > 0 && crimson > 0 && other * 10 <= cyan + crimson;
    }
    // 中心 1/5 区域有无不透明像素:扁平版有双人头,简化标志是空心双弧。
    static bool centreFilled(const QImage& img) {
        const int lo = img.width() * 2 / 5, hi = img.width() * 3 / 5;
        for (int y = lo; y <= hi; ++y)
            for (int x = lo; x <= hi; ++x)
                if (qAlpha(img.pixel(x, y)) > 128) return true;
        return false;
    }

private slots:
    void appIconMixesMetalFlatAndSimplifiedMark() {
        const auto f = frames(QStringLiteral(JANUS_SOURCE_DIR "/app/resources/JanusPic.ico"));
        QCOMPARE(f.keys(), (QList<int>{16, 24, 32, 48, 64, 128, 256}));
        for (int size : {64, 128, 256})
            QVERIFY2(gold(f.value(size)) > 0, qPrintable(QStringLiteral("%1px 应为金属版").arg(size)));
        QCOMPARE(gold(f.value(48)), 0);
        QVERIFY2(brandColoursOnly(f.value(48)) && centreFilled(f.value(48)),
                 "48px 应为扁平版(平涂青绯 + 中央人头剪影)");
        for (int size : {16, 24, 32}) {
            QCOMPARE(gold(f.value(size)), 0);
            QVERIFY2(brandColoursOnly(f.value(size)) && !centreFilled(f.value(size)),
                     qPrintable(QStringLiteral("%1px 应为简化标志(空心青绯双弧)").arg(size)));
        }
    }

    void fileTypeIconStaysFlat() {
        const auto f = frames(QStringLiteral(JANUS_SOURCE_DIR "/app/resources/JanusPicFile.ico"));
        QCOMPARE(f.keys(), (QList<int>{16, 24, 32, 48, 64, 128, 256}));
        for (auto it = f.cbegin(); it != f.cend(); ++it)
            QVERIFY2(gold(it.value()) == 0,
                     qPrintable(QStringLiteral("%1px 文件类型图标应为扁平版").arg(it.key())));
        // 母版是 Logo/Logo-flat.png(青 #00ACF0 / 绯 #E41880,产品负责人指定),
        // 不是标题栏用的旧扁平版(#15A4D3 / #D0307C)。
        const QImage big = f.value(256);
        int master = 0, legacy = 0;
        for (int y = 0; y < big.height(); ++y)
            for (int x = 0; x < big.width(); ++x) {
                const QRgb px = big.pixel(x, y);
                if (qAlpha(px) < 230) continue;
                const auto near = [px](int r, int g, int b) {
                    return qAbs(qRed(px) - r) <= 16 && qAbs(qGreen(px) - g) <= 16
                        && qAbs(qBlue(px) - b) <= 16;
                };
                if (near(0x00, 0xAC, 0xF0) || near(0xE4, 0x18, 0x80)) ++master;
                if (near(0x15, 0xA4, 0xD3) || near(0xD0, 0x30, 0x7C)) ++legacy;
            }
        QVERIFY2(master > legacy * 10,
                 qPrintable(QStringLiteral("Logo-flat 色 %1,旧扁平色 %2").arg(master).arg(legacy)));
    }
};

QTEST_MAIN(BrandIconsTest)
#include "BrandIconsTest.moc"
