// P10 快速另存为：免对话框按格式默认参数保存（png/tif 无损，jpg q=92，webp q=85），
// 命名冲突自动追加 " (1)" / " (2)" …。覆盖路径解析与四种目标格式的实际写盘。

#include "janus/core/QuickSaver.h"
#include "janus/core/ImageExportSafety.h"

#include <QtTest>
#include <QColorSpace>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QRgba64>
#include <QStringList>
#include <QTemporaryDir>

using namespace janus;

namespace {

QImage makeTestImage(int w = 64, int h = 48) {
    QImage im(w, h, QImage::Format_RGB32);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            im.setPixelColor(x, y, QColor(x * 4 % 256, y * 5 % 256, (x + y) % 256));
    return im;
}

QImage makeTransparentImage() {
    QImage image(32, 24, QImage::Format_ARGB32);
    image.fill(QColor(210, 40, 30, 255));
    image.setPixelColor(0, 0, QColor(20, 40, 60, 64));
    return image;
}

void touch(const QString& path) {
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("x");
    f.close();
}

}  // namespace

class QuickSaverTest : public QObject {
    Q_OBJECT
private slots:
    void resolveReturnsPlainPathWhenFree();
    void resolveAppendsCounterOnConflict();
    void savePngRoundTripsLosslessly();
    void savePng16HighEntropyRoundTripsLosslessly();
    void saveJpgReadableBack();
    void saveWebpReadableBack();
    void saveTiffReadableBack();
    void saveResolvesNameConflict();
    void saveIntoMissingDirReturnsEmpty();
    void saveNullImageReturnsEmpty();
    void saveToOverwritesExisting();   // A5:覆盖分支直写目标路径
    void exportSafetyDetectsActualTransparency();
    void transparentImageRejectsJpegAndBmp();
    void transparentImagePreservesAlphaFormats();
    void opaqueArgbCanSaveJpegAndBmp();
};

void QuickSaverTest::resolveReturnsPlainPathWhenFree() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString p = core::QuickSaver::resolveOutputPath(
        tmp.path(), QStringLiteral("photo"), QStringLiteral("png"));
    QCOMPARE(p, QDir(tmp.path()).absoluteFilePath(QStringLiteral("photo.png")));
}

void QuickSaverTest::resolveAppendsCounterOnConflict() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    touch(dir.absoluteFilePath(QStringLiteral("photo.png")));
    QCOMPARE(core::QuickSaver::resolveOutputPath(
                 tmp.path(), QStringLiteral("photo"), QStringLiteral("png")),
             dir.absoluteFilePath(QStringLiteral("photo (1).png")));

    touch(dir.absoluteFilePath(QStringLiteral("photo (1).png")));
    QCOMPARE(core::QuickSaver::resolveOutputPath(
                 tmp.path(), QStringLiteral("photo"), QStringLiteral("png")),
             dir.absoluteFilePath(QStringLiteral("photo (2).png")));
}

void QuickSaverTest::savePngRoundTripsLosslessly() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QImage src = makeTestImage();
    const QString saved = core::QuickSaver::save(
        src, tmp.path(), QStringLiteral("photo"), QStringLiteral("png"));
    QVERIFY(!saved.isEmpty());
    QVERIFY(QFile::exists(saved));
    const QImage back = QImage(saved).convertToFormat(src.format());
    QCOMPARE(back, src);   // PNG 无损：像素必须一致
}

void QuickSaverTest::savePng16HighEntropyRoundTripsLosslessly() {
    // H1 回归：fast lossless (zlib level 1) 必须保持 16-bit 高熵像素、alpha、
    // ICC 色彩空间与 DPI 逐位无损往返。
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QImage src(128, 96, QImage::Format_RGBA64);
    src.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
    src.setDotsPerMeterX(3780);
    src.setDotsPerMeterY(5669);
    quint32 s = 0x9E3779B9u;
    const auto next = [&s] { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; };
    for (int y = 0; y < src.height(); ++y) {
        auto* row = reinterpret_cast<QRgba64*>(src.scanLine(y));
        for (int x = 0; x < src.width(); ++x) {
            const quint32 a = next(), b = next();
            row[x] = qRgba64(quint16(a & 0xFFFF), quint16(a >> 16),
                             quint16(b & 0xFFFF), quint16(b >> 16));
        }
    }
    const QString saved = core::QuickSaver::save(
        src, tmp.path(), QStringLiteral("deep_noise"), QStringLiteral("png"));
    QVERIFY(!saved.isEmpty());
    QImageReader reader(saved, "png");
    const QImage back = reader.read();
    QCOMPARE(back.format(), QImage::Format_RGBA64);
    QCOMPARE(back, src);
    QCOMPARE(back.colorSpace(), src.colorSpace());
    QCOMPARE(back.dotsPerMeterX(), src.dotsPerMeterX());
    QCOMPARE(back.dotsPerMeterY(), src.dotsPerMeterY());
}

void QuickSaverTest::saveJpgReadableBack() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString saved = core::QuickSaver::save(
        makeTestImage(), tmp.path(), QStringLiteral("photo"), QStringLiteral("jpg"));
    QVERIFY(!saved.isEmpty());
    QVERIFY(saved.endsWith(QStringLiteral(".jpg")));
    QImageReader r(saved);
    QCOMPARE(r.format(), QByteArrayLiteral("jpeg"));
    const QImage back = r.read();
    QCOMPARE(back.size(), QSize(64, 48));
}

void QuickSaverTest::saveWebpReadableBack() {
    // 规格要求 WebP 输出（quality=85）；Qt 部署必须带 webp 插件，缺失应视为环境损坏。
    QVERIFY(QImageWriter::supportedImageFormats().contains(QByteArrayLiteral("webp")));
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString saved = core::QuickSaver::save(
        makeTestImage(), tmp.path(), QStringLiteral("photo"), QStringLiteral("webp"));
    QVERIFY(!saved.isEmpty());
    QVERIFY(saved.endsWith(QStringLiteral(".webp")));
    const QImage back(saved);
    QCOMPARE(back.size(), QSize(64, 48));
}

void QuickSaverTest::saveTiffReadableBack() {
    QVERIFY(QImageWriter::supportedImageFormats().contains(QByteArrayLiteral("tiff")));
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString saved = core::QuickSaver::save(
        makeTestImage(), tmp.path(), QStringLiteral("photo"), QStringLiteral("tif"));
    QVERIFY(!saved.isEmpty());
    QVERIFY(saved.endsWith(QStringLiteral(".tif")));
    const QImage back(saved);
    QCOMPARE(back.size(), QSize(64, 48));
}

void QuickSaverTest::saveResolvesNameConflict() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    touch(dir.absoluteFilePath(QStringLiteral("photo.png")));
    const QString saved = core::QuickSaver::save(
        makeTestImage(), tmp.path(), QStringLiteral("photo"), QStringLiteral("png"));
    QCOMPARE(saved, dir.absoluteFilePath(QStringLiteral("photo (1).png")));
    QVERIFY(QFile::exists(saved));
}

void QuickSaverTest::saveIntoMissingDirReturnsEmpty() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString missing = QDir(tmp.path()).absoluteFilePath(QStringLiteral("no/such/dir"));
    const QString saved = core::QuickSaver::save(
        makeTestImage(), missing, QStringLiteral("photo"), QStringLiteral("png"));
    QVERIFY(saved.isEmpty());
}

void QuickSaverTest::saveNullImageReturnsEmpty() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString saved = core::QuickSaver::save(
        QImage(), tmp.path(), QStringLiteral("photo"), QStringLiteral("png"));
    QVERIFY(saved.isEmpty());
}

void QuickSaverTest::saveToOverwritesExisting() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString target = QDir(tmp.path()).absoluteFilePath(QStringLiteral("photo.png"));
    // 先写一张小图占位,再 saveTo 覆盖为测试图:同路径、内容更新、无副本。
    QImage small(8, 8, QImage::Format_RGB32);
    small.fill(Qt::black);
    QVERIFY(small.save(target, "PNG"));
    const QImage img = makeTestImage();
    const QString saved = core::QuickSaver::saveTo(img, target);
    QCOMPARE(saved, target);
    QCOMPARE(QImage(target).size(), img.size());   // 已覆盖(尺寸变化)
    QVERIFY(!QFile::exists(QDir(tmp.path())
                               .absoluteFilePath(QStringLiteral("photo (1).png"))));
}

void QuickSaverTest::exportSafetyDetectsActualTransparency() {
    QImage argb(2, 1, QImage::Format_ARGB32);
    argb.fill(QColor(10, 20, 30, 255));
    QVERIFY(argb.hasAlphaChannel());
    QVERIFY(!core::imageHasActualTransparency(argb));
    argb.setPixelColor(1, 0, QColor(10, 20, 30, 254));
    QVERIFY(core::imageHasActualTransparency(argb));

    // 16-bit 不能先量化到 8-bit：65534 虽可能显示为 255，仍是实际透明。
    QImage rgba64(2, 1, QImage::Format_RGBA64);
    auto* deep = reinterpret_cast<QRgba64*>(rgba64.scanLine(0));
    deep[0] = qRgba64(1000, 2000, 3000, 65535);
    deep[1] = qRgba64(1000, 2000, 3000, 65535);
    QVERIFY(!core::imageHasActualTransparency(rgba64));
    deep[1] = qRgba64(1000, 2000, 3000, 65534);
    QVERIFY(core::imageHasActualTransparency(rgba64));

    // 非快速路径格式走安全 fallback。
    QImage rgba8888(2, 1, QImage::Format_RGBA8888);
    rgba8888.fill(QColor(1, 2, 3, 255));
    QVERIFY(!core::imageHasActualTransparency(rgba8888));
    rgba8888.setPixelColor(0, 0, QColor(1, 2, 3, 127));
    QVERIFY(core::imageHasActualTransparency(rgba8888));

    QVERIFY(core::outputSuffixSupportsAlpha(QStringLiteral("png")));
    QVERIFY(core::outputSuffixSupportsAlpha(QStringLiteral("WEBP")));
    QVERIFY(core::outputSuffixSupportsAlpha(QStringLiteral("tif")));
    QVERIFY(core::outputSuffixSupportsAlpha(QStringLiteral("TIFF")));
    QVERIFY(core::outputSuffixSupportsAlpha(QStringLiteral("AvIf")));
    QVERIFY(!core::outputSuffixSupportsAlpha(QStringLiteral("jpg")));
    QVERIFY(!core::outputSuffixSupportsAlpha(QStringLiteral("jpeg")));
    QVERIFY(!core::outputSuffixSupportsAlpha(QStringLiteral("bmp")));

    QVERIFY(core::canExportWithoutDroppingAlpha(argb, QStringLiteral("png")));
    QVERIFY(!core::canExportWithoutDroppingAlpha(argb, QStringLiteral("jpg")));
    argb.fill(qRgba(1, 2, 3, 255));
    QVERIFY(core::canExportWithoutDroppingAlpha(argb, QStringLiteral("jpg")));
}

void QuickSaverTest::transparentImageRejectsJpegAndBmp() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QImage image = makeTransparentImage();
    const QStringList suffixes{QStringLiteral("jpg"), QStringLiteral("jpeg"),
                               QStringLiteral("bmp")};
    for (const QString& suffix : suffixes) {
        const QString saved = core::QuickSaver::save(
            image, tmp.path(), QStringLiteral("transparent"), suffix);
        QVERIFY2(saved.isEmpty(), qPrintable(suffix));
        QVERIFY(!QFile::exists(QDir(tmp.path()).absoluteFilePath(
            QStringLiteral("transparent.") + suffix)));

        const QString existing = QDir(tmp.path()).absoluteFilePath(
            QStringLiteral("existing.") + suffix);
        {
            QFile file(existing);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write("SENTINEL"), qint64(8));
        }
        QVERIFY(core::QuickSaver::saveTo(image, existing).isEmpty());
        QFile file(existing);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArrayLiteral("SENTINEL"));
    }
}

void QuickSaverTest::transparentImagePreservesAlphaFormats() {
    QVERIFY(QImageWriter::supportedImageFormats().contains(QByteArrayLiteral("webp")));
    QVERIFY(QImageWriter::supportedImageFormats().contains(QByteArrayLiteral("tiff")));
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QImage image = makeTransparentImage();
    QStringList suffixes{QStringLiteral("png"), QStringLiteral("webp"),
                         QStringLiteral("tif")};
    if (QImageWriter::supportedImageFormats().contains(QByteArrayLiteral("avif")))
        suffixes.append(QStringLiteral("avif"));
    for (const QString& suffix : suffixes) {
        const QString saved = core::QuickSaver::save(
            image, tmp.path(), QStringLiteral("transparent"), suffix);
        QVERIFY2(!saved.isEmpty(), qPrintable(suffix));
        const QImage roundTrip(saved);
        QVERIFY2(!roundTrip.isNull(), qPrintable(suffix));
        QVERIFY2(roundTrip.pixelColor(0, 0).alpha() < 255, qPrintable(suffix));
    }
}

void QuickSaverTest::opaqueArgbCanSaveJpegAndBmp() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QImage opaque(32, 24, QImage::Format_ARGB32);
    opaque.fill(QColor(10, 80, 170, 255));
    QVERIFY(opaque.hasAlphaChannel());
    QVERIFY(!core::imageHasActualTransparency(opaque));
    QVERIFY(!core::QuickSaver::save(
        opaque, tmp.path(), QStringLiteral("opaque"), QStringLiteral("jpg")).isEmpty());
    QVERIFY(!core::QuickSaver::save(
        opaque, tmp.path(), QStringLiteral("opaque"), QStringLiteral("bmp")).isEmpty());
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(QuickSaver, QuickSaverTest)
#include "QuickSaverTest.moc"
