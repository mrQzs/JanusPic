#include "janus/core/MetadataPrivacy.h"
#include "janus/core/ImageMetadata.h"

#include <QtTest>
#include <QBuffer>
#include <QColorSpace>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QTemporaryDir>

#include <array>
#include <cstring>

using namespace janus::core;

namespace {

void appendU16(QByteArray& out, quint16 v, bool le) {
    if (le) {
        out.append(static_cast<char>(quint8(v & 0xFFU)));
        out.append(static_cast<char>(quint8((v >> 8) & 0xFFU)));
    } else {
        out.append(static_cast<char>(quint8((v >> 8) & 0xFFU)));
        out.append(static_cast<char>(quint8(v & 0xFFU)));
    }
}

void appendU32(QByteArray& out, quint32 v, bool le) {
    if (le) {
        out.append(static_cast<char>(quint8(v & 0xFFU)));
        out.append(static_cast<char>(quint8((v >> 8) & 0xFFU)));
        out.append(static_cast<char>(quint8((v >> 16) & 0xFFU)));
        out.append(static_cast<char>(quint8((v >> 24) & 0xFFU)));
    } else {
        out.append(static_cast<char>(quint8((v >> 24) & 0xFFU)));
        out.append(static_cast<char>(quint8((v >> 16) & 0xFFU)));
        out.append(static_cast<char>(quint8((v >> 8) & 0xFFU)));
        out.append(static_cast<char>(quint8(v & 0xFFU)));
    }
}

quint32 pngCrc32(const QByteArray& typeAndData) {
    static const std::array<quint32, 256> kTable = [] {
        std::array<quint32, 256> t{};
        for (quint32 i = 0; i < 256; ++i) {
            quint32 c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1U) ? (0xEDB88320U ^ (c >> 1)) : (c >> 1);
            t[i] = c;
        }
        return t;
    }();
    quint32 c = 0xFFFFFFFFU;
    for (unsigned char b : typeAndData) c = kTable[(c ^ b) & 0xFFU] ^ (c >> 8);
    return c ^ 0xFFFFFFFFU;
}

// Synthesizes a valid TIFF/EXIF block with Make, Model, Orientation, Artist,
// DateTimeOriginal, and GPS (Lat/Lon 39°54'15"N, 116°24'27"E) in either LE or BE.
QByteArray buildSampleExifTiff(bool le, quint16 orientation = 6) {
    QByteArray tiff;
    tiff.append(le ? "II" : "MM", 2);
    appendU16(tiff, 0x002AU, le);
    appendU32(tiff, 8U, le);  // IFD0 at 8

    // IFD0: 6 entries (Make, Model, Orientation, Artist, ExifIFD, GPSIFD)
    // IFD0 occupies bytes 8 .. 8 + 2 + 6*12 + 4 = 86
    const quint32 makeOff   = 86;
    const QByteArray makeStr("JanusCam\0", 9);   // 9 bytes (+1 pad = 10 -> 96)
    const quint32 modelOff  = 96;
    const QByteArray modelStr("JX-900\0", 7);    // 7 bytes (+1 pad = 8 -> 104)
    const quint32 artistOff = 104;
    const QByteArray artistStr("Alice\0", 6);    // 6 bytes -> 110
    const quint32 exifOff   = 110;
    // ExifIFD: 1 entry (DateTimeOriginal) -> 2 + 12 + 4 = 18 -> 128
    const quint32 dtOff     = 128;
    const QByteArray dtStr("2025:06:15 09:30:00\0", 20);  // 20 bytes -> 148
    const quint32 gpsOff    = 148;
    // GPSIFD: 4 entries (LatRef, Lat, LonRef, Lon) -> 2 + 4*12 + 4 = 54 -> 202
    const quint32 latOff    = 202;  // 24 bytes -> 226
    const quint32 lonOff    = 226;  // 24 bytes -> 250

    appendU16(tiff, 6, le);
    // 0x010F Make
    appendU16(tiff, 0x010F, le); appendU16(tiff, 2, le); appendU32(tiff, quint32(makeStr.size()), le); appendU32(tiff, makeOff, le);
    // 0x0110 Model
    appendU16(tiff, 0x0110, le); appendU16(tiff, 2, le); appendU32(tiff, quint32(modelStr.size()), le); appendU32(tiff, modelOff, le);
    // 0x0112 Orientation (inline 2 bytes + 2 pad)
    appendU16(tiff, 0x0112, le); appendU16(tiff, 3, le); appendU32(tiff, 1, le); appendU16(tiff, orientation, le); appendU16(tiff, 0, le);
    // 0x013B Artist
    appendU16(tiff, 0x013B, le); appendU16(tiff, 2, le); appendU32(tiff, quint32(artistStr.size()), le); appendU32(tiff, artistOff, le);
    // 0x8769 ExifIFD
    appendU16(tiff, 0x8769, le); appendU16(tiff, 4, le); appendU32(tiff, 1, le); appendU32(tiff, exifOff, le);
    // 0x8825 GPSIFD
    appendU16(tiff, 0x8825, le); appendU16(tiff, 4, le); appendU32(tiff, 1, le); appendU32(tiff, gpsOff, le);
    appendU32(tiff, 0, le);  // next IFD

    tiff.append(makeStr);   tiff.append('\0');
    tiff.append(modelStr);  tiff.append('\0');
    tiff.append(artistStr);

    // ExifIFD @ 110
    appendU16(tiff, 1, le);
    appendU16(tiff, 0x9003, le); appendU16(tiff, 2, le); appendU32(tiff, quint32(dtStr.size()), le); appendU32(tiff, dtOff, le);
    appendU32(tiff, 0, le);
    tiff.append(dtStr);

    // GPSIFD @ 148
    appendU16(tiff, 4, le);
    // 0x0001 GPSLatitudeRef "N\0"
    appendU16(tiff, 0x0001, le); appendU16(tiff, 2, le); appendU32(tiff, 2, le); tiff.append("N\0\0\0", 4);
    // 0x0002 GPSLatitude (3 rationals)
    appendU16(tiff, 0x0002, le); appendU16(tiff, 5, le); appendU32(tiff, 3, le); appendU32(tiff, latOff, le);
    // 0x0003 GPSLongitudeRef "E\0"
    appendU16(tiff, 0x0003, le); appendU16(tiff, 2, le); appendU32(tiff, 2, le); tiff.append("E\0\0\0", 4);
    // 0x0004 GPSLongitude (3 rationals)
    appendU16(tiff, 0x0004, le); appendU16(tiff, 5, le); appendU32(tiff, 3, le); appendU32(tiff, lonOff, le);
    appendU32(tiff, 0, le);

    // Latitude 39/1, 54/1, 15/1
    appendU32(tiff, 39, le); appendU32(tiff, 1, le);
    appendU32(tiff, 54, le); appendU32(tiff, 1, le);
    appendU32(tiff, 15, le); appendU32(tiff, 1, le);
    // Longitude 116/1, 24/1, 27/1
    appendU32(tiff, 116, le); appendU32(tiff, 1, le);
    appendU32(tiff, 24, le);  appendU32(tiff, 1, le);
    appendU32(tiff, 27, le);  appendU32(tiff, 1, le);
    return tiff;
}

QByteArray makeJpegSegment(quint8 marker, const QByteArray& payload) {
    QByteArray seg;
    seg.append(static_cast<char>(0xFFU));
    seg.append(static_cast<char>(marker));
    appendU16(seg, quint16(payload.size() + 2), false);
    seg.append(payload);
    return seg;
}

QByteArray extractJpegSosTail(const QByteArray& jpeg) {
    for (int i = 2; i + 1 < jpeg.size(); ++i) {
        if (static_cast<unsigned char>(jpeg[i]) == 0xFFU
            && static_cast<unsigned char>(jpeg[i + 1]) == 0xDAU) {
            return jpeg.mid(i);
        }
    }
    return {};
}

QByteArray buildRichJpeg(bool littleEndian, quint16 orientation) {
    QImage img(48, 32, QImage::Format_RGB32);
    img.fill(QColor(80, 140, 200));
    img.setColorSpace(QColorSpace::DisplayP3);
    QByteArray baseJpeg;
    QBuffer buf(&baseJpeg);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "JPEG", 90);

    QByteArray app1Exif;
    app1Exif.append("Exif\0\0", 6);
    app1Exif.append(buildSampleExifTiff(littleEndian, orientation));

    QByteArray app1Xmp;
    app1Xmp.append("http://ns.adobe.com/xap/1.0/\0", 29);
    app1Xmp.append(
        "<x:xmpmeta><rdf:RDF><rdf:Description exif:GPSLatitude=\"39,54.25N\" xmp:Rating=\"5\">"
        "<exif:GPSLongitude>116,24.45E</exif:GPSLongitude></rdf:Description></rdf:RDF></x:xmpmeta>");

    QByteArray out;
    out.append(baseJpeg.left(2));  // SOI
    out.append(makeJpegSegment(0xE1U, app1Exif));
    out.append(makeJpegSegment(0xE1U, app1Xmp));
    out.append(makeJpegSegment(0xFEU, QByteArray("Secret camera comment")));
    out.append(baseJpeg.mid(2));
    return out;
}

QByteArray makePngChunk(const char type[4], const QByteArray& data) {
    QByteArray c;
    appendU32(c, quint32(data.size()), false);
    QByteArray body;
    body.append(type, 4);
    body.append(data);
    c.append(body);
    appendU32(c, pngCrc32(body), false);
    return c;
}

bool writeBytes(const QString& path, const QByteArray& bytes) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
}

QByteArray readBytes(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
}

}  // namespace

class MetadataPrivacyTest : public QObject {
    Q_OBJECT

private slots:
    void jpegLosslessStripGpsAndStripAllPreserveScanAndOrientation() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        for (bool le : {true, false}) {
            const QString srcPath = tmp.filePath(le ? QStringLiteral("le.jpg") : QStringLiteral("be.jpg"));
            const QByteArray orig = buildRichJpeg(le, 6);
            QVERIFY(writeBytes(srcPath, orig));
            const QByteArray origSos = extractJpegSosTail(orig);
            QVERIFY(!origSos.isEmpty());

            const auto before = readEditableExif(srcPath);
            QVERIFY(before.supported);
            QVERIFY(before.hasGps);
            QCOMPARE(before.orientation, 6);
            QCOMPARE(before.dateTimeOriginal, QStringLiteral("2025:06:15 09:30:00"));
            QCOMPARE(before.artist, QStringLiteral("Alice"));

            // 1) StripGpsOnly: GPS gone from EXIF + XMP, shooting EXIF & SOS scan preserved losslessly.
            const QString noGpsPath = tmp.filePath(le ? QStringLiteral("le_nogps.jpg") : QStringLiteral("be_nogps.jpg"));
            const auto rGps = stripPrivacyMetadata(srcPath, noGpsPath, PrivacyStripMode::StripGpsOnly);
            QVERIFY2(rGps.ok, qPrintable(rGps.error));
            QVERIFY(rGps.lossless);
            QVERIFY(rGps.modified);
            QVERIFY(rGps.removedGps);

            const QByteArray noGpsBytes = readBytes(noGpsPath);
            QCOMPARE(extractJpegSosTail(noGpsBytes), origSos);  // bit-exact lossless DCT stream
            QVERIFY(!noGpsBytes.contains("exif:GPSLatitude"));
            QVERIFY(!noGpsBytes.contains("exif:GPSLongitude"));
            QVERIFY(noGpsBytes.contains("xmp:Rating=\"5\""));   // non-GPS XMP preserved

            const auto afterGps = readEditableExif(noGpsPath);
            QVERIFY(!afterGps.hasGps);
            QCOMPARE(afterGps.orientation, 6);
            QCOMPARE(afterGps.dateTimeOriginal, QStringLiteral("2025:06:15 09:30:00"));
            QCOMPARE(afterGps.artist, QStringLiteral("Alice"));
            const auto metaGps = readImageMetadata(noGpsPath);
            QVERIFY(metaGps.gpsLatitude.isEmpty());
            QVERIFY(metaGps.gpsLongitude.isEmpty());
            QCOMPARE(metaGps.cameraMake, QStringLiteral("JanusCam"));

            // 2) StripAllPrivacy: EXIF/XMP/COM removed, DisplayP3 ICC + Orientation=6 + SOS scan preserved!
            const QString cleanPath = tmp.filePath(le ? QStringLiteral("le_clean.jpg") : QStringLiteral("be_clean.jpg"));
            const auto rAll = stripPrivacyMetadata(srcPath, cleanPath, PrivacyStripMode::StripAllPrivacy);
            QVERIFY2(rAll.ok, qPrintable(rAll.error));
            QVERIFY(rAll.lossless);
            QVERIFY(rAll.removedGps);
            QVERIFY(rAll.removedSegments >= 3);

            const QByteArray cleanBytes = readBytes(cleanPath);
            QCOMPARE(extractJpegSosTail(cleanBytes), origSos);
            QVERIFY(!cleanBytes.contains("JanusCam"));
            QVERIFY(!cleanBytes.contains("Secret camera comment"));
            QVERIFY(!cleanBytes.contains("Alice"));
            const auto afterAll = readEditableExif(cleanPath);
            QVERIFY(!afterAll.hasGps);
            QVERIFY(afterAll.dateTimeOriginal.isEmpty());
            QVERIFY(afterAll.artist.isEmpty());
            QCOMPARE(afterAll.orientation, 6);  // non-1 orientation preserved so photo never rotates sideways

            QImageReader reader(cleanPath);
            reader.setAutoTransform(true);
            const QImage decoded = reader.read();
            QVERIFY(!decoded.isNull());
            QCOMPARE(decoded.size(), QSize(32, 48));  // 48x32 rotated 90° by preserved Orientation=6
            QCOMPARE(decoded.colorSpace(), QColorSpace(QColorSpace::DisplayP3));
        }

        // Orientation=1 JPEG under StripAllPrivacy leaves ZERO EXIF APP1.
        const QString pNormal = tmp.filePath(QStringLiteral("orient1.jpg"));
        QVERIFY(writeBytes(pNormal, buildRichJpeg(true, 1)));
        const QString pNormalClean = tmp.filePath(QStringLiteral("orient1_clean.jpg"));
        QVERIFY(stripPrivacyMetadata(pNormal, pNormalClean, PrivacyStripMode::StripAllPrivacy).ok);
        const auto mNorm = readImageMetadata(pNormalClean);
        QVERIFY(!mNorm.hasExif);
    }

    void jpegEditExifPreservesPixelsAndUpdatesFields() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString srcPath = tmp.filePath(QStringLiteral("edit.jpg"));
        const QByteArray orig = buildRichJpeg(true, 1);
        QVERIFY(writeBytes(srcPath, orig));
        const QByteArray origSos = extractJpegSosTail(orig);

        ExifEditRequest req;
        req.dateTimeOriginal = QStringLiteral("2026:01:02 12:34:56");
        req.orientation      = 8;
        req.artist           = QStringLiteral("Bob Studio");
        req.copyright        = QStringLiteral("Copyright 2026 Bob");
        req.description      = QStringLiteral("Sunset over harbor");
        req.removeGps        = true;

        // Test in-place atomic rewrite (sourcePath == targetPath)
        const auto res = editExifMetadata(srcPath, srcPath, req);
        QVERIFY2(res.ok, qPrintable(res.error));
        QVERIFY(res.lossless);
        QVERIFY(res.removedGps);
        QCOMPARE(extractJpegSosTail(readBytes(srcPath)), origSos);

        const auto got = readEditableExif(srcPath);
        QVERIFY(!got.hasGps);
        QCOMPARE(got.dateTimeOriginal, QStringLiteral("2026:01:02 12:34:56"));
        QCOMPARE(got.orientation, 8);
        QCOMPARE(got.artist, QStringLiteral("Bob Studio"));
        QCOMPARE(got.copyright, QStringLiteral("Copyright 2026 Bob"));
        QCOMPARE(got.description, QStringLiteral("Sunset over harbor"));

        const auto meta = readImageMetadata(srcPath);
        QCOMPARE(meta.cameraMake, QStringLiteral("JanusCam"));
        QCOMPARE(meta.dateTimeOriginal, QStringLiteral("2026:01:02 12:34:56"));
        QCOMPARE(meta.orientation, 8);
        QVERIFY(meta.gpsLatitude.isEmpty());
    }

    void pngAndWebpLosslessStripAndEditRoundTrip() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        // --- PNG ---
        QImage srcImg(24, 16, QImage::Format_ARGB32);
        srcImg.fill(QColor(20, 180, 90, 200));
        srcImg.setColorSpace(QColorSpace::DisplayP3);
        srcImg.setText(QStringLiteral("Author"), QStringLiteral("PrivateName"));
        QByteArray basePng;
        {
            QBuffer b(&basePng);
            b.open(QIODevice::WriteOnly);
            QVERIFY(srcImg.save(&b, "PNG"));
        }
        // Splice eXIf chunk with GPS right before IEND (12 bytes at tail).
        QByteArray pngWithExif = basePng.left(basePng.size() - 12);
        pngWithExif.append(makePngChunk("eXIf", buildSampleExifTiff(true, 1)));
        pngWithExif.append(basePng.right(12));

        const QString pngPath = tmp.filePath(QStringLiteral("photo.png"));
        QVERIFY(writeBytes(pngPath, pngWithExif));
        QVERIFY(readEditableExif(pngPath).hasGps);

        const QString pngNoGps = tmp.filePath(QStringLiteral("photo_nogps.png"));
        QVERIFY(stripPrivacyMetadata(pngPath, pngNoGps, PrivacyStripMode::StripGpsOnly).ok);
        QVERIFY(!readEditableExif(pngNoGps).hasGps);
        QCOMPARE(readContainerImageMetadata(pngNoGps).cameraMake, QStringLiteral("JanusCam"));
        QImage decPng(pngNoGps);
        QCOMPARE(decPng.size(), QSize(24, 16));
        QCOMPARE(decPng.colorSpace(), QColorSpace(QColorSpace::DisplayP3));

        const QString pngClean = tmp.filePath(QStringLiteral("photo_clean.png"));
        QVERIFY(stripPrivacyMetadata(pngPath, pngClean, PrivacyStripMode::StripAllPrivacy).ok);
        const QByteArray pngCleanBytes = readBytes(pngClean);
        QVERIFY(!pngCleanBytes.contains("PrivateName"));
        QVERIFY(!pngCleanBytes.contains("JanusCam"));
        QImage decClean(pngClean);
        QCOMPARE(decClean.pixelColor(5, 5), QColor(20, 180, 90, 200));
        QCOMPARE(decClean.colorSpace(), QColorSpace(QColorSpace::DisplayP3));

        ExifEditRequest pngReq;
        pngReq.dateTimeOriginal = QStringLiteral("2025:12:01 08:00:00");
        pngReq.artist = QStringLiteral("PngArtist");
        const QString pngEdited = tmp.filePath(QStringLiteral("photo_edited.png"));
        QVERIFY(editExifMetadata(pngClean, pngEdited, pngReq).ok);
        const auto pngFields = readEditableExif(pngEdited);
        QCOMPARE(pngFields.dateTimeOriginal, QStringLiteral("2025:12:01 08:00:00"));
        QCOMPARE(pngFields.artist, QStringLiteral("PngArtist"));
        QVERIFY(!QImage(pngEdited).isNull());

        // --- WebP ---
        if (!QImageWriter::supportedImageFormats().contains("webp")) return;
        const QString webpPath = tmp.filePath(QStringLiteral("photo.webp"));
        QVERIFY(srcImg.save(webpPath, "WEBP", 90));
        QVERIFY(isLosslessMetadataFormat(webpPath));

        ExifEditRequest webpReq;
        webpReq.dateTimeOriginal = QStringLiteral("2026:03:04 11:22:33");
        webpReq.orientation = 3;
        webpReq.copyright = QStringLiteral("WebP Copyright");
        const QString webpEdited = tmp.filePath(QStringLiteral("photo_edited.webp"));
        const auto rWebpEdit = editExifMetadata(webpPath, webpEdited, webpReq);
        QVERIFY2(rWebpEdit.ok, qPrintable(rWebpEdit.error));
        const auto webpFields = readEditableExif(webpEdited);
        QCOMPARE(webpFields.dateTimeOriginal, QStringLiteral("2026:03:04 11:22:33"));
        QCOMPARE(webpFields.orientation, 3);
        QCOMPARE(webpFields.copyright, QStringLiteral("WebP Copyright"));
        QVERIFY(!QImage(webpEdited).isNull());

        const QString webpClean = tmp.filePath(QStringLiteral("photo_clean.webp"));
        const auto rWebpStrip = stripPrivacyMetadata(webpEdited, webpClean, PrivacyStripMode::StripAllPrivacy);
        QVERIFY2(rWebpStrip.ok, qPrintable(rWebpStrip.error));
        QVERIFY(!readBytes(webpClean).contains("WebP Copyright"));
        QVERIFY(!QImage(webpClean).isNull());
    }

    void negativeInputsCorruptContainersAndInvalidFieldsRejected() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        // 1) DateTime validation boundaries
        QVERIFY(isValidExifDateTime(QStringLiteral("2025:05:01 10:20:30")));
        QVERIFY(!isValidExifDateTime(QStringLiteral("2025-05-01 10:20:30")));
        QVERIFY(!isValidExifDateTime(QStringLiteral("2025:13:40 25:00:00")));
        QVERIFY(!isValidExifDateTime(QStringLiteral("not-a-date")));

        // 2) Nonexistent source
        const QString missing = tmp.filePath(QStringLiteral("missing.jpg"));
        const QString outPath = tmp.filePath(QStringLiteral("out.jpg"));
        const auto rMissing = stripPrivacyMetadata(missing, outPath, PrivacyStripMode::StripAllPrivacy);
        QVERIFY(!rMissing.ok);
        QVERIFY(!rMissing.error.isEmpty());
        QVERIFY(!QFile::exists(outPath));

        // 3) Unsupported format (BMP)
        const QString bmpPath = tmp.filePath(QStringLiteral("plain.bmp"));
        QImage bmp(8, 8, QImage::Format_RGB32);
        bmp.fill(Qt::red);
        QVERIFY(bmp.save(bmpPath, "BMP"));
        QVERIFY(!isLosslessMetadataFormat(bmpPath));
        QVERIFY(!stripPrivacyMetadata(bmpPath, outPath, PrivacyStripMode::StripAllPrivacy).ok);
        QVERIFY(!QFile::exists(outPath));

        // 4) Truncated/corrupt JPEG, PNG, WebP
        const QString badJpg = tmp.filePath(QStringLiteral("bad.jpg"));
        QVERIFY(writeBytes(badJpg, QByteArray("\xFF\xD8\xFF\xE1\x00\x50" "short", 11)));
        QVERIFY(!stripPrivacyMetadata(badJpg, outPath, PrivacyStripMode::StripAllPrivacy).ok);

        const QString badPng = tmp.filePath(QStringLiteral("bad.png"));
        QVERIFY(writeBytes(badPng, QByteArray("\x89PNG\r\n\x1a\n\x00\x00\x00\x0D" "IHDR", 16)));
        QVERIFY(!stripPrivacyMetadata(badPng, outPath, PrivacyStripMode::StripAllPrivacy).ok);

        const QString badWebp = tmp.filePath(QStringLiteral("bad.webp"));
        QVERIFY(writeBytes(badWebp, QByteArray("RIFF\xFF\x00\x00\x00WEBP", 12)));
        QVERIFY(!stripPrivacyMetadata(badWebp, outPath, PrivacyStripMode::StripAllPrivacy).ok);

        // 5) Invalid EditRequest fields rejected at boundary
        const QString goodJpg = tmp.filePath(QStringLiteral("good.jpg"));
        QVERIFY(writeBytes(goodJpg, buildRichJpeg(true, 1)));

        ExifEditRequest badDt;
        badDt.dateTimeOriginal = QStringLiteral("2025-99-99 99:99:99");
        QVERIFY(!editExifMetadata(goodJpg, outPath, badDt).ok);
        QVERIFY(!QFile::exists(outPath));

        ExifEditRequest badOrient;
        badOrient.orientation = 9;
        QVERIFY(!editExifMetadata(goodJpg, outPath, badOrient).ok);
        QVERIFY(!QFile::exists(outPath));

        // 6) Unwritable target (directory path) fails cleanly without altering source
        const QByteArray beforeGood = readBytes(goodJpg);
        QVERIFY(!stripPrivacyMetadata(goodJpg, tmp.path(), PrivacyStripMode::StripAllPrivacy).ok);
        QCOMPARE(readBytes(goodJpg), beforeGood);

        // 7) Streaming seek-based readContainerImageMetadata / readEditableExif handles
        //    multi-MB PNG payloads and rejects truncated/malformed containers cleanly.
        QImage bigImg(512, 512, QImage::Format_ARGB32);
        for (int y = 0; y < bigImg.height(); ++y) {
            for (int x = 0; x < bigImg.width(); ++x) {
                bigImg.setPixel(x, y, qRgba((x * 37 + y * 13) & 0xFF, (y * 53) & 0xFF, (x ^ y) & 0xFF, 255));
            }
        }
        QByteArray bigPng;
        {
            QBuffer b(&bigPng);
            b.open(QIODevice::WriteOnly);
            QVERIFY(bigImg.save(&b, "PNG", 0));
        }
        QByteArray bigPngExif = bigPng.left(bigPng.size() - 12);
        bigPngExif.append(makePngChunk("eXIf", buildSampleExifTiff(true, 6)));
        bigPngExif.append(bigPng.right(12));
        const QString bigPngPath = tmp.filePath(QStringLiteral("big_exif.png"));
        QVERIFY(writeBytes(bigPngPath, bigPngExif));
        const auto bigMeta = readImageMetadata(bigPngPath);
        QVERIFY(bigMeta.hasExif);
        QCOMPARE(bigMeta.cameraMake, QStringLiteral("JanusCam"));
        QCOMPARE(bigMeta.orientation, 6);
        QVERIFY(readEditableExif(bigPngPath).hasGps);

        // Corrupt/truncated containers return empty metadata and supported=false
        QVERIFY(!readContainerImageMetadata(missing).hasExif);
        QVERIFY(!readEditableExif(missing).supported);
        QVERIFY(!readContainerImageMetadata(badJpg).hasExif);
        QVERIFY(!readEditableExif(badJpg).supported);
        QVERIFY(!readContainerImageMetadata(badPng).hasExif);
        QVERIFY(!readEditableExif(badPng).supported);
        QVERIFY(!readContainerImageMetadata(badWebp).hasExif);
        QVERIFY(!readEditableExif(badWebp).supported);

        // JPEG truncated right at SOS (no entropy scan bytes) must also be rejected
        const QString sosTruncJpg = tmp.filePath(QStringLiteral("sos_trunc.jpg"));
        QVERIFY(writeBytes(sosTruncJpg, QByteArray("\xFF\xD8\xFF\xDA", 4)));
        QVERIFY(!readContainerImageMetadata(sosTruncJpg).hasExif);
        QVERIFY(!readEditableExif(sosTruncJpg).supported);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(MetadataPrivacy, MetadataPrivacyTest)
#include "MetadataPrivacyTest.moc"
