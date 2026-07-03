// P10 快速另存为：免对话框按格式默认参数保存（png/tif 无损，jpg q=92，webp q=85），
// 命名冲突自动追加 " (1)" / " (2)" …。覆盖路径解析与四种目标格式的实际写盘。

#include "janus/core/QuickSaver.h"

#include <QtTest>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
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
    void saveJpgReadableBack();
    void saveWebpReadableBack();
    void saveTiffReadableBack();
    void saveResolvesNameConflict();
    void saveIntoMissingDirReturnsEmpty();
    void saveNullImageReturnsEmpty();
    void saveToOverwritesExisting();   // A5:覆盖分支直写目标路径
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

QTEST_MAIN(QuickSaverTest)
#include "QuickSaverTest.moc"
