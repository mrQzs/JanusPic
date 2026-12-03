// P07 安全另存为：擦除策略（擦除全部 / 保留拍摄参数）+ 原子写盘。
// 夹具沿用 ImageMetadataTest 的思路：libexif 合成 EXIF 块拼入 JPEG APP1，
// 含拍摄参数（Make/Model/DateTimeOriginal）与隐私字段（GPS、机身序列号），
// 经 SafeSaver 写出后用 readImageMetadata 读回断言。

#include "janus/core/SafeSaver.h"

#include "ExifTestSupport.h"
#include "janus/core/ImageMetadata.h"

#include <libexif/exif-data.h>
#include <libexif/exif-entry.h>
#include <libexif/exif-ifd.h>
#include <libexif/exif-mem.h>
#include <libexif/exif-tag.h>

#include <QBuffer>
#include <QByteArray>
#include <QColorSpace>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageWriter>
#include <QStringList>
#include <QTemporaryDir>
#include <QtTest>

#include <cstring>

using janus::core::ExifGroup;
using janus::core::ImageMetadata;
using janus::core::readImageMetadata;
using janus::core::SafeSaver;

namespace {

constexpr quint16 kTagBodySerial = 0xA431;   // EXIF BodySerialNumber
constexpr quint16 kTagGpsLatRef  = 0x0001;   // GPSLatitudeRef（GPS IFD）

void setStringEntry(ExifData* exif, ExifIfd ifd, ExifTag tag, const char* value) {
    const size_t len = std::strlen(value) + 1;
    ExifMem* mem = exif_mem_new_default();
    ExifEntry* entry = exif_entry_new_mem(mem);
    void* buf = exif_mem_alloc(mem, static_cast<ExifLong>(len));
    std::memcpy(buf, value, len);
    entry->data       = static_cast<unsigned char*>(buf);
    entry->size       = static_cast<unsigned int>(len);
    entry->tag        = tag;
    entry->components = static_cast<unsigned long>(len);
    entry->format     = EXIF_FORMAT_ASCII;
    exif_content_add_entry(exif->ifd[ifd], entry);
    exif_mem_unref(mem);
    exif_entry_unref(entry);
}

// 写一张带拍摄参数 + 隐私字段的 64x48 JPEG，返回路径；失败返回空串。
QString writeExifJpeg(const QDir& dir, const QString& name, QColor color) {
    ExifData* exif = exif_data_new();
    exif_data_set_option(exif, EXIF_DATA_OPTION_FOLLOW_SPECIFICATION);
    exif_data_set_data_type(exif, EXIF_DATA_TYPE_COMPRESSED);
    exif_data_set_byte_order(exif, EXIF_BYTE_ORDER_INTEL);
    exif_data_fix(exif);

    setStringEntry(exif, EXIF_IFD_0, EXIF_TAG_MAKE, "JanusCam");
    setStringEntry(exif, EXIF_IFD_0, EXIF_TAG_MODEL, "JX-100");
    setStringEntry(exif, EXIF_IFD_EXIF, EXIF_TAG_DATE_TIME_ORIGINAL,
                   "2024:05:01 10:20:30");
    setStringEntry(exif, EXIF_IFD_EXIF, static_cast<ExifTag>(kTagBodySerial),
                   "SN-12345");
    setStringEntry(exif, EXIF_IFD_GPS, static_cast<ExifTag>(kTagGpsLatRef), "N");

    unsigned char* exifData = nullptr;
    unsigned int exifLen = 0;
    exif_data_save_data(exif, &exifData, &exifLen);
    exif_data_unref(exif);
    if (!exifData || exifLen == 0) { janus::test::exifFree(exifData); return {}; }

    QByteArray jpeg;
    {
        QImage img(64, 48, QImage::Format_RGB32);
        img.fill(color);
        QBuffer buf(&jpeg);
        buf.open(QIODevice::WriteOnly);
        if (!img.save(&buf, "JPEG")) { janus::test::exifFree(exifData); return {}; }
    }
    if (jpeg.size() < 2 || static_cast<unsigned char>(jpeg[0]) != 0xFF
        || static_cast<unsigned char>(jpeg[1]) != 0xD8) {
        janus::test::exifFree(exifData);
        return {};
    }
    QByteArray app1;
    const int segLen = static_cast<int>(exifLen) + 2;
    auto u8 = [](int v) { return static_cast<char>(static_cast<unsigned char>(v & 0xFF)); };
    app1.append(u8(0xFF));
    app1.append(u8(0xE1));
    app1.append(u8(segLen >> 8));
    app1.append(u8(segLen));
    app1.append(reinterpret_cast<const char*>(exifData), static_cast<int>(exifLen));
    janus::test::exifFree(exifData);

    QByteArray out;
    out.append(jpeg.constData(), 2);
    out.append(app1);
    out.append(jpeg.constData() + 2, jpeg.size() - 2);

    const QString path = dir.absoluteFilePath(name);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return {};
    f.write(out);
    f.close();
    return path;
}

bool hasTag(const ImageMetadata& meta, quint16 tag) {
    for (const auto& e : meta.all)
        if (e.tag == tag) return true;
    return false;
}

bool hasGroup(const ImageMetadata& meta, ExifGroup group) {
    for (const auto& e : meta.all)
        if (e.group == group) return true;
    return false;
}

QImage makeTransparentImage() {
    QImage image(32, 24, QImage::Format_ARGB32);
    image.fill(QColor(210, 40, 30, 255));
    image.setPixelColor(0, 0, QColor(20, 40, 60, 64));
    return image;
}

}  // namespace

class SafeSaverTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { janus::test::failFastOnCrtReports(); }
    void keepShootingSupportedInLibexifBuild();
    void eraseAllStripsEverything();
    void keepShootingKeepsParamsStripsPrivacy();
    void keepShootingToPngDegradesToNoExif();
    void keepShootingWithoutSourceExifDegrades();
    void failureKeepsExistingTarget();
    void overwritesExistingTargetAtomically();
    void nullImageFails();
    void transparentImageRejectsJpegAndBmpWithoutTouchingTargets();
    void transparentImagePreservesAlphaFormats();
    void opaqueArgbCanSaveJpegAndBmp();
};

void SafeSaverTest::keepShootingSupportedInLibexifBuild() {
    // 本测试 target 仅在 JANUS_HAS_LIBEXIF 下构建：能力查询必须为 true。
    // （无 libexif 构建该查询返回 false，UI 据此禁用"保留拍摄参数"选项。）
    QVERIFY(SafeSaver::keepShootingSupported());
}

void SafeSaverTest::eraseAllStripsEverything() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString src = writeExifJpeg(dir, QStringLiteral("src.jpg"), QColor(200, 60, 20));
    QVERIFY2(!src.isEmpty(), "failed to synthesize EXIF JPEG");
    QVERIFY(readImageMetadata(src).hasExif);   // 前置：源确实带 EXIF

    QImage img(64, 48, QImage::Format_RGB32);
    img.fill(QColor(200, 60, 20));
    const QString target = dir.absoluteFilePath(QStringLiteral("out.jpg"));
    QCOMPARE(SafeSaver::save(img, src, target, SafeSaver::Strategy::EraseAll),
             SafeSaver::Result::SavedClean);

    QVERIFY(QFile::exists(target));
    QCOMPARE(QImage(target).size(), QSize(64, 48));
    const ImageMetadata meta = readImageMetadata(target);
    QVERIFY2(!meta.hasExif, "EraseAll 输出不应携带任何 EXIF");
}

void SafeSaverTest::keepShootingKeepsParamsStripsPrivacy() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString src = writeExifJpeg(dir, QStringLiteral("src.jpg"), QColor(60, 90, 160));
    QVERIFY2(!src.isEmpty(), "failed to synthesize EXIF JPEG");

    QImage img(64, 48, QImage::Format_RGB32);
    img.fill(QColor(60, 90, 160));
    // The edited pixels may carry Qt text and a different ICC profile from the
    // source JPEG. KeepShooting must strip those text entries while merging
    // only the source EXIF whitelist, without losing the pixel color space.
    img.setColorSpace(QColorSpace::DisplayP3);
    img.setText(QStringLiteral("Author"), QStringLiteral("private-editor-author"));
    img.setText(QStringLiteral("Comment"), QStringLiteral("private-editor-location"));
    const QString target = dir.absoluteFilePath(QStringLiteral("out.jpg"));
    // 真正回填成功时必须如实报告 SavedKeptShooting。
    QCOMPARE(SafeSaver::save(img, src, target, SafeSaver::Strategy::KeepShooting),
             SafeSaver::Result::SavedKeptShooting);

    const QImage saved(target);
    QCOMPARE(saved.size(), QSize(64, 48));
    QVERIFY2(saved.textKeys().isEmpty(), qPrintable(saved.textKeys().join(',')));
    QCOMPARE(saved.colorSpace(), img.colorSpace());
    const ImageMetadata meta = readImageMetadata(target);
    QVERIFY2(meta.hasExif, "KeepShooting 输出应保留拍摄参数 EXIF");
    QCOMPARE(meta.cameraMake, QStringLiteral("JanusCam"));
    QCOMPARE(meta.cameraModel, QStringLiteral("JX-100"));
    QCOMPARE(meta.dateTimeOriginal, QStringLiteral("2024:05:01 10:20:30"));
    QVERIFY2(!hasGroup(meta, ExifGroup::Gps), "GPS 字段必须被擦除");
    QVERIFY2(!hasTag(meta, kTagBodySerial), "机身序列号必须被擦除");
}

void SafeSaverTest::keepShootingToPngDegradesToNoExif() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString src = writeExifJpeg(dir, QStringLiteral("src.jpg"), QColor(10, 200, 30));
    QVERIFY2(!src.isEmpty(), "failed to synthesize EXIF JPEG");

    QImage img(64, 48, QImage::Format_RGB32);
    img.fill(QColor(10, 200, 30));
    const QString target = dir.absoluteFilePath(QStringLiteral("out.png"));
    // 非 JPEG 输出退化为全擦除：结果必须如实报告 SavedClean，而非"已保留"。
    QCOMPARE(SafeSaver::save(img, src, target, SafeSaver::Strategy::KeepShooting),
             SafeSaver::Result::SavedClean);

    // PNG 无法嵌入 EXIF：退化为全擦除，像素无损往返。
    const QImage back(target);
    QCOMPARE(back.size(), QSize(64, 48));
    QCOMPARE(back.pixelColor(5, 5), QColor(10, 200, 30));
    QVERIFY(!readImageMetadata(target).hasExif);
}

void SafeSaverTest::keepShootingWithoutSourceExifDegrades() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());

    // 源图不带任何 EXIF：keepShooting 没东西可保留，必须如实报告 SavedClean。
    const QString src = dir.absoluteFilePath(QStringLiteral("plain.jpg"));
    {
        QImage im(64, 48, QImage::Format_RGB32);
        im.fill(QColor(80, 80, 80));
        QVERIFY(im.save(src, "JPEG"));
    }
    QVERIFY(!readImageMetadata(src).hasExif);

    QImage img(64, 48, QImage::Format_RGB32);
    img.fill(QColor(80, 80, 80));
    const QString target = dir.absoluteFilePath(QStringLiteral("out.jpg"));
    QCOMPARE(SafeSaver::save(img, src, target, SafeSaver::Strategy::KeepShooting),
             SafeSaver::Result::SavedClean);
    QVERIFY(!readImageMetadata(target).hasExif);
}

void SafeSaverTest::failureKeepsExistingTarget() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());

    // 目标已存在且后缀无法编码（xyz 不是图像格式）→ save 必须失败且不碰原文件。
    const QString target = dir.absoluteFilePath(QStringLiteral("keep.xyz"));
    {
        QFile f(target);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("SENTINEL");
    }
    QImage img(64, 48, QImage::Format_RGB32);
    img.fill(Qt::red);
    QCOMPARE(SafeSaver::save(img, QString(), target, SafeSaver::Strategy::EraseAll),
             SafeSaver::Result::Failed);

    QFile f(target);
    QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), QByteArrayLiteral("SENTINEL"));
}

void SafeSaverTest::overwritesExistingTargetAtomically() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());

    const QString target = dir.absoluteFilePath(QStringLiteral("out.jpg"));
    {
        QFile f(target);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("not a jpeg");
    }
    QImage img(64, 48, QImage::Format_RGB32);
    img.fill(QColor(120, 40, 220));
    QCOMPARE(SafeSaver::save(img, QString(), target, SafeSaver::Strategy::EraseAll),
             SafeSaver::Result::SavedClean);
    QCOMPARE(QImage(target).size(), QSize(64, 48));
}

void SafeSaverTest::nullImageFails() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString target = QDir(tmp.path()).absoluteFilePath(QStringLiteral("out.jpg"));
    QCOMPARE(SafeSaver::save(QImage(), QString(), target, SafeSaver::Strategy::EraseAll),
             SafeSaver::Result::Failed);
    QVERIFY(!QFile::exists(target));
}

void SafeSaverTest::transparentImageRejectsJpegAndBmpWithoutTouchingTargets() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QImage image = makeTransparentImage();
    const QStringList suffixes{QStringLiteral("jpg"), QStringLiteral("jpeg"),
                               QStringLiteral("bmp")};
    for (const QString& suffix : suffixes) {
        const QString target = dir.absoluteFilePath(
            QStringLiteral("existing.") + suffix);
        {
            QFile file(target);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write("SENTINEL"), qint64(8));
        }

        QCOMPARE(SafeSaver::save(image, QString(), target,
                                 SafeSaver::Strategy::EraseAll),
                 SafeSaver::Result::Failed);
        QFile file(target);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArrayLiteral("SENTINEL"));
    }
}

void SafeSaverTest::transparentImagePreservesAlphaFormats() {
    QVERIFY(QImageWriter::supportedImageFormats().contains(QByteArrayLiteral("webp")));
    QVERIFY(QImageWriter::supportedImageFormats().contains(QByteArrayLiteral("tiff")));
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QImage image = makeTransparentImage();
    QStringList suffixes{QStringLiteral("png"), QStringLiteral("webp"),
                         QStringLiteral("tif")};
    if (QImageWriter::supportedImageFormats().contains(QByteArrayLiteral("avif")))
        suffixes.append(QStringLiteral("avif"));
    for (const QString& suffix : suffixes) {
        const QString target = dir.absoluteFilePath(
            QStringLiteral("transparent.") + suffix);
        QCOMPARE(SafeSaver::save(image, QString(), target,
                                 SafeSaver::Strategy::EraseAll),
                 SafeSaver::Result::SavedClean);
        const QImage roundTrip(target);
        QVERIFY2(!roundTrip.isNull(), qPrintable(suffix));
        QVERIFY2(roundTrip.pixelColor(0, 0).alpha() < 255, qPrintable(suffix));
    }
}

void SafeSaverTest::opaqueArgbCanSaveJpegAndBmp() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    QImage opaque(32, 24, QImage::Format_ARGB32);
    opaque.fill(QColor(10, 80, 170, 255));
    QVERIFY(opaque.hasAlphaChannel());

    for (const QString& suffix : {QStringLiteral("jpg"), QStringLiteral("bmp")}) {
        const QString target = dir.absoluteFilePath(QStringLiteral("opaque.") + suffix);
        QCOMPARE(SafeSaver::save(opaque, QString(), target,
                                 SafeSaver::Strategy::EraseAll),
                 SafeSaver::Result::SavedClean);
        QVERIFY(!QImage(target).isNull());
    }
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(SafeSaver, SafeSaverTest)
#include "SafeSaverTest.moc"
