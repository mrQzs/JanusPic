#include <QtTest>
#include <QImage>
#include <QImageReader>
#include <QMap>

// 应用图标与文件类型图标(从源码树读 ICO,逐帧核对来源;产品决定 2026-10-22):
// - JanusPic.ico(exe 图标):七档全用金属版(拉丝渐变,48 档以上可见金边)。
// - JanusPicFile.ico(关联文件图标):七档全用扁平版 Logo/Logo-flat.png(平涂
//   青 #00ACF0 / 绯 #E41880),无金边——主程序是金属版,关联文件独立用扁平版。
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
    // 不透明像素里落在 Logo-flat 平涂两色附近的比例:扁平版 ≥ 0.8,金属版 ≈ 0.1。
    static double flatRatio(const QImage& img) {
        int opaque = 0, flat = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x) {
                const QRgb px = img.pixel(x, y);
                if (qAlpha(px) < 230) continue;
                ++opaque;
                const auto near = [px](int r, int g, int b) {
                    return qAbs(qRed(px) - r) <= 16 && qAbs(qGreen(px) - g) <= 16
                        && qAbs(qBlue(px) - b) <= 16;
                };
                if (near(0x00, 0xAC, 0xF0) || near(0xE4, 0x18, 0x80)) ++flat;
            }
        return opaque ? double(flat) / opaque : 0.0;
    }
    // 中心 1/5 区域有无不透明像素:完整 Logo 有双人头,简化双弧是空心。
    static bool centreFilled(const QImage& img) {
        const int lo = img.width() * 2 / 5, hi = img.width() * 3 / 5;
        for (int y = lo; y <= hi; ++y)
            for (int x = lo; x <= hi; ++x)
                if (qAlpha(img.pixel(x, y)) > 128) return true;
        return false;
    }

private slots:
    void appIconIsMetalAtEverySize() {
        const auto f = frames(QStringLiteral(JANUS_SOURCE_DIR "/app/resources/JanusPic.ico"));
        QCOMPARE(f.keys(), (QList<int>{16, 24, 32, 48, 64, 128, 256}));
        for (auto it = f.cbegin(); it != f.cend(); ++it) {
            const int size = it.key();
            QVERIFY2(flatRatio(it.value()) < 0.25 && centreFilled(it.value()),
                     qPrintable(QStringLiteral("%1px 应为完整金属版 Logo").arg(size)));
            if (size >= 48)
                QVERIFY2(gold(it.value()) > 0,
                         qPrintable(QStringLiteral("%1px 金属版应带金边").arg(size)));
        }
    }

    void fileTypeIconIsFlatMaster() {
        const auto f = frames(QStringLiteral(JANUS_SOURCE_DIR "/app/resources/JanusPicFile.ico"));
        QCOMPARE(f.keys(), (QList<int>{16, 24, 32, 48, 64, 128, 256}));
        for (auto it = f.cbegin(); it != f.cend(); ++it) {
            QCOMPARE(gold(it.value()), 0);
            QVERIFY2(flatRatio(it.value()) > 0.75,
                     qPrintable(QStringLiteral("%1px 应为 Logo-flat 平涂版").arg(it.key())));
        }
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(BrandIcons, BrandIconsTest)
#include "BrandIconsTest.moc"
