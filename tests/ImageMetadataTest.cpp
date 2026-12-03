#include "janus/core/ImageMetadata.h"

#include "ExifTestSupport.h"

#include <libexif/exif-data.h>
#include <libexif/exif-entry.h>
#include <libexif/exif-ifd.h>
#include <libexif/exif-mem.h>
#include <libexif/exif-tag.h>

#include <QByteArray>
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>
#include <QtTest>

#include <cstring>

using janus::core::ImageMetadata;
using janus::core::readImageMetadata;

// 不依赖二进制 fixture：用 libexif 自身 API 合成一段 EXIF 块，注入到一张最小
// JPEG 的 APP1 段，写临时文件，再用 readImageMetadata 读回断言。
class ImageMetadataTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { janus::test::failFastOnCrtReports(); }
    void readsInjectedExif();
    void degradesOnImageWithoutExif();

    // 曝光摘要:快门 · 光圈 · ISO 三段按存在性拼接(HUD/幻灯片共用)。
    void exposureSummaryJoinsParts() {
        ImageMetadata meta;
        QVERIFY(janus::core::exposureSummary(meta).isEmpty());   // 全空 → 空串

        meta.exposureTime = QStringLiteral("1/200 sec");
        meta.fNumber      = QStringLiteral("f/2.8");
        meta.isoSpeed     = QStringLiteral("100");
        QCOMPARE(janus::core::exposureSummary(meta),
                 QStringLiteral("1/200 sec · f/2.8 · ISO 100"));

        meta.exposureTime.clear();                               // 缺快门 → 两段
        QCOMPARE(janus::core::exposureSummary(meta),
                 QStringLiteral("f/2.8 · ISO 100"));

        meta.fNumber.clear();                                    // 仅 ISO
        QCOMPARE(janus::core::exposureSummary(meta),
                 QStringLiteral("ISO 100"));
    }

    void formatsFrameAndBatchExifCaptions() {
        ImageMetadata meta;
        meta.hasExif = true;
        meta.cameraModel = QStringLiteral("JX-100");
        meta.fNumber = QStringLiteral("f/2.8");
        meta.exposureTime = QStringLiteral("1/200 sec");
        meta.isoSpeed = QStringLiteral("100");
        meta.focalLength = QStringLiteral("50 mm");
        meta.lens = QStringLiteral("50mm F2.8");

        const auto frame = janus::core::formatFrameExifCaptions(meta);
        QCOMPARE(frame.line1,
                 QStringLiteral("JX-100  ·  f/2.8  ·  1/200 sec  ·  ISO 100"));
        QCOMPARE(frame.line2,
                 QStringLiteral("50 mm  ·  50mm F2.8"));
    }

private:
    // 写一张带指定 MAKE/MODEL/ORIENTATION 的 JPEG，返回路径；失败返回空串。
    static QString writeJpegWithExif(const QDir& dir, const QString& name,
                                     const char* make, const char* model,
                                     int orientation);
};

namespace {

// 按 libexif 官方 write-exif.c 的稳妥模式创建条目：用 exif_entry_new_mem 分配，
// 在 add_entry 之前设好 tag/format/components/data，再 unref（content 持有引用）。
void setStringEntry(ExifData* exif, ExifIfd ifd, ExifTag tag, const char* value) {
    const size_t len = std::strlen(value) + 1;   // 含结尾 NUL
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

void setShortEntry(ExifData* exif, ExifIfd ifd, ExifTag tag, ExifShort value) {
    ExifMem* mem = exif_mem_new_default();
    ExifEntry* entry = exif_entry_new_mem(mem);
    void* buf = exif_mem_alloc(mem, sizeof(ExifShort));
    entry->data       = static_cast<unsigned char*>(buf);
    entry->size       = sizeof(ExifShort);
    entry->tag        = tag;
    entry->components = 1;
    entry->format     = EXIF_FORMAT_SHORT;
    exif_set_short(entry->data, EXIF_BYTE_ORDER_INTEL, value);
    exif_content_add_entry(exif->ifd[ifd], entry);
    exif_mem_unref(mem);
    exif_entry_unref(entry);
}

}  // namespace

QString ImageMetadataTest::writeJpegWithExif(const QDir& dir, const QString& name,
                                             const char* make, const char* model,
                                             int orientation) {
    // 1) 构造 EXIF 数据块
    ExifData* exif = exif_data_new();
    exif_data_set_option(exif, EXIF_DATA_OPTION_FOLLOW_SPECIFICATION);
    exif_data_set_data_type(exif, EXIF_DATA_TYPE_COMPRESSED);
    exif_data_set_byte_order(exif, EXIF_BYTE_ORDER_INTEL);
    exif_data_fix(exif);

    setStringEntry(exif, EXIF_IFD_0, EXIF_TAG_MAKE, make);
    setStringEntry(exif, EXIF_IFD_0, EXIF_TAG_MODEL, model);
    setShortEntry(exif, EXIF_IFD_0, EXIF_TAG_ORIENTATION,
                  static_cast<ExifShort>(orientation));

    unsigned char* exifData = nullptr;
    unsigned int exifLen = 0;
    exif_data_save_data(exif, &exifData, &exifLen);
    exif_data_unref(exif);
    if (!exifData || exifLen == 0) { janus::test::exifFree(exifData); return {}; }

    // 2) 用 Qt 生成一张最小 JPEG（不带 EXIF），随后手工拼 APP1 段
    QByteArray jpeg;
    {
        QImage img(8, 8, QImage::Format_RGB32);
        img.fill(Qt::gray);
        QBuffer buf(&jpeg);
        buf.open(QIODevice::WriteOnly);
        if (!img.save(&buf, "JPEG")) { janus::test::exifFree(exifData); return {}; }
    }
    // JPEG 以 FFD8 开头；在其后插入 APP1(FFE1) + 长度 + exif 块。
    // 注意：exif_data_save_data 产出的 blob 已自带 "Exif\0\0" 前缀，切勿重复添加。
    if (jpeg.size() < 2 || static_cast<unsigned char>(jpeg[0]) != 0xFF
        || static_cast<unsigned char>(jpeg[1]) != 0xD8) {
        janus::test::exifFree(exifData);
        return {};
    }
    QByteArray app1;
    const int segLen = static_cast<int>(exifLen) + 2;        // 长度字段含自身 2 字节
    auto u8 = [](int v) { return static_cast<char>(static_cast<unsigned char>(v & 0xFF)); };
    app1.append(u8(0xFF));
    app1.append(u8(0xE1));
    app1.append(u8(segLen >> 8));
    app1.append(u8(segLen));
    app1.append(reinterpret_cast<const char*>(exifData), static_cast<int>(exifLen));
    janus::test::exifFree(exifData);

    QByteArray out;
    out.append(jpeg.constData(), 2);          // FFD8
    out.append(app1);                          // APP1(EXIF)
    out.append(jpeg.constData() + 2, jpeg.size() - 2);

    const QString path = dir.absoluteFilePath(name);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return {};
    f.write(out);
    f.close();
    return path;
}

void ImageMetadataTest::readsInjectedExif() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = writeJpegWithExif(QDir(tmp.path()), QStringLiteral("exif.jpg"),
                                           "JanusCam", "JX-100", 6);
    QVERIFY2(!path.isEmpty(), "failed to synthesize EXIF JPEG");

    const ImageMetadata meta = readImageMetadata(path);
    qDebug() << "DEBUG hasExif=" << meta.hasExif << "make=" << meta.cameraMake
             << "model=" << meta.cameraModel << "orient=" << meta.orientation;
    QVERIFY(meta.hasExif);
    QCOMPARE(meta.cameraMake, QStringLiteral("JanusCam"));
    QCOMPARE(meta.cameraModel, QStringLiteral("JX-100"));
    QCOMPARE(meta.orientation, 6);
    QVERIFY(!meta.all.isEmpty());

    // P07 分组：IFD0 条目（Make）应归"基本"组，且携带原始 tag 号。
    bool foundMake = false;
    for (const auto& e : meta.all) {
        if (e.key == QStringLiteral("Make")) {
            foundMake = true;
            QCOMPARE(e.group, janus::core::ExifGroup::Basic);
            QCOMPARE(e.tag, static_cast<quint16>(EXIF_TAG_MAKE));
            QCOMPARE(e.value, QStringLiteral("JanusCam"));
        }
    }
    QVERIFY2(foundMake, "meta.all 中未找到 Make 条目");
}

void ImageMetadataTest::degradesOnImageWithoutExif() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = QDir(tmp.path()).absoluteFilePath(QStringLiteral("plain.png"));
    QImage img(16, 16, QImage::Format_RGB32);
    img.fill(Qt::white);
    QVERIFY(img.save(path, "PNG"));

    const ImageMetadata meta = readImageMetadata(path);
    QVERIFY(!meta.hasExif);          // 无 EXIF，优雅降级
    QVERIFY(meta.cameraMake.isEmpty());
    QCOMPARE(meta.orientation, 0);

    // 空路径不崩溃
    const ImageMetadata none = readImageMetadata(QString());
    QVERIFY(!none.hasExif);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ImageMetadata, ImageMetadataTest)
#include "ImageMetadataTest.moc"
