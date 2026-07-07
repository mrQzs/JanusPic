// 片F4(P31):设为壁纸纯逻辑测试——注册表值映射、降采样规则、位深收口、
// 目录创建与失败路径。applySystem(真实注册表+SPI)不在自动化内(会改
// 测试机壁纸),留手测矩阵;其存在性由编译链接保证。
#include "WallpaperSetter.h"

#include <QtTest>
#include <QDir>
#include <QImage>
#include <QTemporaryDir>

using janus::ui::WallpaperSetter;
using janus::ui::WallpaperStyle;

class WallpaperSetterTest : public QObject {
    Q_OBJECT
private slots:
    void registryMappingPerStyle();
    void prepareKeepsSmallImageAndWritesPng();
    void prepareDownscalesOversizeToTwiceScreen();
    void prepareSkipsDownscaleWithoutScreenSize();
    void prepareNormalizesDeepColor();
    void prepareCreatesMissingDirectory();
    void prepareRejectsNullImage();
};

// 注册表值映射:填充 {10,0} 居中 {0,0} 平铺 {0,1}(REG_SZ 字符串)。
void WallpaperSetterTest::registryMappingPerStyle() {
    QString style, tile;
    WallpaperSetter::styleRegistryValues(WallpaperStyle::Fill, &style, &tile);
    QCOMPARE(style, QStringLiteral("10"));
    QCOMPARE(tile,  QStringLiteral("0"));
    WallpaperSetter::styleRegistryValues(WallpaperStyle::Center, &style, &tile);
    QCOMPARE(style, QStringLiteral("0"));
    QCOMPARE(tile,  QStringLiteral("0"));
    WallpaperSetter::styleRegistryValues(WallpaperStyle::Tile, &style, &tile);
    QCOMPARE(style, QStringLiteral("0"));
    QCOMPARE(tile,  QStringLiteral("1"));
}

// 小于阈值的图不降采样,原尺寸写出 PNG,像素往返一致。
void WallpaperSetterTest::prepareKeepsSmallImageAndWritesPng() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString target = QDir(tmp.path()).absoluteFilePath(QStringLiteral("w.png"));

    QImage src(100, 80, QImage::Format_RGB32);
    src.fill(QColor(30, 120, 220));
    QString err;
    QVERIFY2(WallpaperSetter::prepareImageFile(src, QSize(1920, 1080), target, &err),
             qPrintable(err));

    const QImage back(target);
    QCOMPARE(back.size(), QSize(100, 80));
    QCOMPARE(back.pixelColor(5, 5), QColor(30, 120, 220));
}

// 线性尺寸超过 2×屏幕:等比缩到 2× 盒内(10000×5000 @1920×1080 → 3840×1920)。
void WallpaperSetterTest::prepareDownscalesOversizeToTwiceScreen() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString target = QDir(tmp.path()).absoluteFilePath(QStringLiteral("w.png"));

    QImage src(10000, 5000, QImage::Format_RGB32);
    src.fill(QColor(90, 90, 200));
    QVERIFY(WallpaperSetter::prepareImageFile(src, QSize(1920, 1080), target));

    const QImage back(target);
    QCOMPARE(back.size(), QSize(3840, 1920));   // 装入 3840×2160,保持 2:1
}

// 屏幕尺寸未知(无效/空):跳过降采样,保原尺寸(壁纸内容不打折)。
void WallpaperSetterTest::prepareSkipsDownscaleWithoutScreenSize() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString target = QDir(tmp.path()).absoluteFilePath(QStringLiteral("w.png"));

    QImage src(5000, 3000, QImage::Format_RGB32);
    src.fill(QColor(200, 60, 60));
    QVERIFY(WallpaperSetter::prepareImageFile(src, QSize(), target));
    QCOMPARE(QImage(target).size(), QSize(5000, 3000));
}

// 16-bit 帧(A1 管线)收口为 8-bit,系统转码器可稳定读取。
void WallpaperSetterTest::prepareNormalizesDeepColor() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString target = QDir(tmp.path()).absoluteFilePath(QStringLiteral("w.png"));

    QImage src(160, 120, QImage::Format_RGBX64);
    src.fill(QColor(30, 120, 220));
    QVERIFY(WallpaperSetter::prepareImageFile(src, QSize(1920, 1080), target));

    const QImage back(target);
    QCOMPARE(back.depth(), 32);
    QCOMPARE(back.pixelColor(5, 5), QColor(30, 120, 220));
}

// 目标父目录不存在:自动创建(AppData 首次使用场景)。
void WallpaperSetterTest::prepareCreatesMissingDirectory() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString target = QDir(tmp.path())
        .absoluteFilePath(QStringLiteral("nested/deeper/w.png"));

    QImage src(60, 40, QImage::Format_RGB32);
    src.fill(QColor(40, 180, 90));
    QVERIFY(WallpaperSetter::prepareImageFile(src, QSize(1920, 1080), target));
    QVERIFY(QFile::exists(target));
}

// 空图:拒绝并给出错误说明。
void WallpaperSetterTest::prepareRejectsNullImage() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString target = QDir(tmp.path()).absoluteFilePath(QStringLiteral("w.png"));

    QString err;
    QVERIFY(!WallpaperSetter::prepareImageFile(QImage(), QSize(1920, 1080), target, &err));
    QVERIFY(!err.isEmpty());
    QVERIFY(!QFile::exists(target));
}

QTEST_MAIN(WallpaperSetterTest)
#include "WallpaperSetterTest.moc"
