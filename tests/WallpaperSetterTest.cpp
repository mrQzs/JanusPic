// 片F4(P31)/片F4a(Codex 复核修正):设为壁纸纯逻辑测试——注册表值映射、
// 按样式区分的降采样(Fill=2×cover,Center/Tile 原尺寸)、alpha 黑底合成、
// 位深收口、唯一命名与旧产物清理、目录创建与失败路径。applySystem(真实
// 注册表+SPI)不在自动化内(会改测试机壁纸),留手测矩阵。
#include "WallpaperSetter.h"

#include <QtTest>
#include <QDateTime>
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
    void fillDownscalesOversizeToTwiceCover();
    void fillKeepsExtremePanoramaUncrushed();
    void centerAndTileKeepOriginalSize();
    void prepareSkipsDownscaleWithoutScreenSize();
    void prepareNormalizesDeepColor();
    void alphaCompositesToBlackBackground();
    void prepareCreatesMissingDirectory();
    void prepareRejectsNullImage();
    void uniqueTargetPathAppendsSequenceOnCollision();
    void cleanupKeepsOnlyLatestWallpaper();
#ifdef Q_OS_MACOS
    void applySystemFailsGracefullyForMissingFileMac();
#endif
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
    QVERIFY2(WallpaperSetter::prepareImageFile(src, QSize(1920, 1080),
                                               WallpaperStyle::Fill, target, &err),
             qPrintable(err));

    const QImage back(target);
    QCOMPARE(back.size(), QSize(100, 80));
    QCOMPARE(back.pixelColor(5, 5), QColor(30, 120, 220));
}

// Fill 超过 2×cover:等比缩到 2×cover——任何一边不低于屏幕,系统填充
// 不需二次放大(10000×5000 @1920×1080:cover=0.216 → ×2 → 4320×2160)。
void WallpaperSetterTest::fillDownscalesOversizeToTwiceCover() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString target = QDir(tmp.path()).absoluteFilePath(QStringLiteral("w.png"));

    QImage src(10000, 5000, QImage::Format_RGB32);
    src.fill(QColor(90, 90, 200));
    QVERIFY(WallpaperSetter::prepareImageFile(src, QSize(1920, 1080),
                                              WallpaperStyle::Fill, target));

    const QImage back(target);
    QCOMPARE(back.size(), QSize(4320, 2160));
    QVERIFY(back.width() >= 1920 && back.height() >= 1080);   // cover 不破
}

// Fill 极端全景(10000×800):贴屏高的 cover 因子已 >0.5,2×cover>1,
// 不降采样——片F4a 修正前会被压进 fit 盒导致高度远小于屏、系统再放大糊图。
void WallpaperSetterTest::fillKeepsExtremePanoramaUncrushed() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString target = QDir(tmp.path()).absoluteFilePath(QStringLiteral("w.png"));

    QImage src(10000, 800, QImage::Format_RGB32);
    src.fill(QColor(200, 60, 60));
    QVERIFY(WallpaperSetter::prepareImageFile(src, QSize(1920, 1080),
                                              WallpaperStyle::Fill, target));
    QCOMPARE(QImage(target).size(), QSize(10000, 800));
}

// Center/Tile:原尺寸即语义(1:1 居中/平铺单元),超大也不降。
void WallpaperSetterTest::centerAndTileKeepOriginalSize() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QImage src(10000, 5000, QImage::Format_RGB32);
    src.fill(QColor(40, 180, 90));

    const QString tCenter = QDir(tmp.path()).absoluteFilePath(QStringLiteral("c.png"));
    QVERIFY(WallpaperSetter::prepareImageFile(src, QSize(1920, 1080),
                                              WallpaperStyle::Center, tCenter));
    QCOMPARE(QImage(tCenter).size(), QSize(10000, 5000));

    const QString tTile = QDir(tmp.path()).absoluteFilePath(QStringLiteral("t.png"));
    QVERIFY(WallpaperSetter::prepareImageFile(src, QSize(1920, 1080),
                                              WallpaperStyle::Tile, tTile));
    QCOMPARE(QImage(tTile).size(), QSize(10000, 5000));
}

// 屏幕尺寸未知(无效/空):跳过降采样,保原尺寸(壁纸内容不打折)。
void WallpaperSetterTest::prepareSkipsDownscaleWithoutScreenSize() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString target = QDir(tmp.path()).absoluteFilePath(QStringLiteral("w.png"));

    QImage src(5000, 3000, QImage::Format_RGB32);
    src.fill(QColor(200, 60, 60));
    QVERIFY(WallpaperSetter::prepareImageFile(src, QSize(),
                                              WallpaperStyle::Fill, target));
    QCOMPARE(QImage(target).size(), QSize(5000, 3000));
}

// 16-bit 帧(A1 管线)收口为 8-bit,系统转码器可稳定读取。
void WallpaperSetterTest::prepareNormalizesDeepColor() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString target = QDir(tmp.path()).absoluteFilePath(QStringLiteral("w.png"));

    QImage src(160, 120, QImage::Format_RGBX64);
    src.fill(QColor(30, 120, 220));
    QVERIFY(WallpaperSetter::prepareImageFile(src, QSize(1920, 1080),
                                              WallpaperStyle::Fill, target));

    const QImage back(target);
    QCOMPARE(back.depth(), 32);
    QCOMPARE(back.pixelColor(5, 5), QColor(30, 120, 220));
}

// 片F4a:带 alpha 的帧预合成到黑底——桌面无透明合成语义,直接交系统
// 转码黑边表现不一致。半透明红(a=128)合成后应为 (128,0,0) 不透明。
void WallpaperSetterTest::alphaCompositesToBlackBackground() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString target = QDir(tmp.path()).absoluteFilePath(QStringLiteral("w.png"));

    QImage src(60, 40, QImage::Format_ARGB32);
    src.fill(QColor(255, 0, 0, 128));
    QVERIFY(WallpaperSetter::prepareImageFile(src, QSize(1920, 1080),
                                              WallpaperStyle::Fill, target));

    const QImage back(target);
    QVERIFY(!back.hasAlphaChannel());
    const QColor c = back.pixelColor(5, 5);
    QVERIFY2(qAbs(c.red() - 128) <= 1 && c.green() == 0 && c.blue() == 0,
             qPrintable(QStringLiteral("合成色偏差过大: %1").arg(c.name())));
}

// 目标父目录不存在:自动创建(AppData 首次使用场景)。
void WallpaperSetterTest::prepareCreatesMissingDirectory() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString target = QDir(tmp.path())
        .absoluteFilePath(QStringLiteral("nested/deeper/w.png"));

    QImage src(60, 40, QImage::Format_RGB32);
    src.fill(QColor(40, 180, 90));
    QVERIFY(WallpaperSetter::prepareImageFile(src, QSize(1920, 1080),
                                              WallpaperStyle::Fill, target));
    QVERIFY(QFile::exists(target));
}

// 空图:拒绝并给出错误说明。
void WallpaperSetterTest::prepareRejectsNullImage() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString target = QDir(tmp.path()).absoluteFilePath(QStringLiteral("w.png"));

    QString err;
    QVERIFY(!WallpaperSetter::prepareImageFile(QImage(), QSize(1920, 1080),
                                               WallpaperStyle::Fill, target, &err));
    QVERIFY(!err.isEmpty());
    QVERIFY(!QFile::exists(target));
}

// 片F4a:唯一命名——同时间戳已被占用时追加序号,不就地覆盖旧壁纸源。
void WallpaperSetterTest::uniqueTargetPathAppendsSequenceOnCollision() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QDateTime now(QDate(2026, 7, 7), QTime(15, 30, 0, 123));

    const QString first = WallpaperSetter::uniqueTargetPath(tmp.path(), now);
    QCOMPARE(QFileInfo(first).fileName(),
             QStringLiteral("wallpaper_20260707_153000123.png"));

    QFile occupy(first);   // 占位模拟已存在
    QVERIFY(occupy.open(QIODevice::WriteOnly));
    occupy.close();

    const QString second = WallpaperSetter::uniqueTargetPath(tmp.path(), now);
    QCOMPARE(QFileInfo(second).fileName(),
             QStringLiteral("wallpaper_20260707_153000123_2.png"));
}

// 片F4a:设置成功后清理旧产物——仅删 wallpaper_*.png 且保留新文件,
// 无关文件不动。
void WallpaperSetterTest::cleanupKeepsOnlyLatestWallpaper() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QDir dir(tmp.path());
    const auto touch = [&dir](const QString& name) {
        QFile f(dir.absoluteFilePath(name));
        QVERIFY2(f.open(QIODevice::WriteOnly), qPrintable(name));
        f.close();
    };
    touch(QStringLiteral("wallpaper_old1.png"));
    touch(QStringLiteral("wallpaper_old2.png"));
    touch(QStringLiteral("unrelated.png"));
    const QString keep = dir.absoluteFilePath(QStringLiteral("wallpaper_new.png"));
    touch(QStringLiteral("wallpaper_new.png"));

    WallpaperSetter::cleanupOldWallpapers(tmp.path(), keep);

    QVERIFY(!QFile::exists(dir.absoluteFilePath(QStringLiteral("wallpaper_old1.png"))));
    QVERIFY(!QFile::exists(dir.absoluteFilePath(QStringLiteral("wallpaper_old2.png"))));
    QVERIFY(QFile::exists(keep));
    QVERIFY(QFile::exists(dir.absoluteFilePath(QStringLiteral("unrelated.png"))));
}

#ifdef Q_OS_MACOS
void WallpaperSetterTest::applySystemFailsGracefullyForMissingFileMac() {
    QString err;
    QVERIFY(!WallpaperSetter::applySystem(
        QStringLiteral("/nonexistent/januspic/wallpaper.png"),
        WallpaperStyle::Fill, &err));
    QVERIFY(!err.isEmpty());
}
#endif

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(WallpaperSetter, WallpaperSetterTest)
#include "WallpaperSetterTest.moc"
