#include "janus/base/PathSemantics.h"
#include "janus/core/ImageAttributes.h"
#include "janus/core/ImageMetadata.h"

#include <QDir>
#include <QSet>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace janus::core;

class ImageAttributesTest final : public QObject {
    Q_OBJECT

private slots:
    void canonicalRawExtensionListsIncludePefAndSrw() {
        const QStringList& raws = rawExtensions();
        QCOMPARE(raws.size(), 29);
        const QSet<QString> unique(raws.cbegin(), raws.cend());
        QCOMPARE(unique.size(), 29);

        QVERIFY(isRawExtension(QStringLiteral("pef")));
        QVERIFY(isRawExtension(QStringLiteral("PEF")));
        QVERIFY(isRawExtension(QStringLiteral(".srw")));
        QVERIFY(isRawExtension(QStringLiteral(" SRW ")));
        QVERIFY(isRawExtension(QStringLiteral("cr3")));
        QVERIFY(!isRawExtension(QStringLiteral("png")));
        QVERIFY(!isRawExtension(QStringLiteral(".")));
        QVERIFY(!isRawExtension(QString()));

        QVERIFY(defaultImageExtensionsUpper().contains(QStringLiteral("PEF")));
        QVERIFY(defaultImageExtensionsUpper().contains(QStringLiteral("SRW")));
        QVERIFY(commonBrowseImageExtensionsUpper().contains(QStringLiteral("JPG")));
        QVERIFY(defaultFallbackExtensionsLower().contains(QStringLiteral("pef")));
        QVERIFY(defaultFallbackExtensionsLower().contains(QStringLiteral("srw")));
    }

    void normalizePathKeyGuardsEmptyAndCaseFoldsOnWindows() {
        QCOMPARE(normalizePathKey(QString()), QString());
        QCOMPARE(normalizePathKey(QStringLiteral("   ")), QString());

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString p1 = QDir(tmp.path()).filePath(QStringLiteral("Sub/../Photo.PNG"));
        const QString p2 = QDir(tmp.path()).filePath(QStringLiteral("photo.png"));
#ifdef Q_OS_WIN
        QCOMPARE(normalizePathKey(p1), normalizePathKey(p2));
        QCOMPARE(normalizePathKey(QDir::toNativeSeparators(p1)), normalizePathKey(p2));
#else
        QVERIFY(!normalizePathKey(p1).isEmpty());
        if (!janus::base::PathSemantics::isCaseSensitiveAt(tmp.path())) {
            QCOMPARE(normalizePathKey(p1), normalizePathKey(p2));
        } else {
            QVERIFY(normalizePathKey(p1) != normalizePathKey(p2));
        }
#endif
    }

    void exifCaptionAndFrameCaptionsFormatExpectedLines() {
        ImageMetadata meta;
        QVERIFY(formatExifCaption(meta).isEmpty());
        const FrameExifCaptions emptyFrame = formatFrameExifCaptions(meta);
        QVERIFY(emptyFrame.line1.isEmpty());
        QVERIFY(emptyFrame.line2.isEmpty());

        meta.hasExif = true;
        meta.cameraMake = QStringLiteral("Fujifilm");
        meta.fNumber = QStringLiteral("f/2.0");
        meta.exposureTime = QStringLiteral("1/250 s");
        meta.isoSpeed = QStringLiteral("400");
        meta.focalLength = QStringLiteral("35 mm");
        meta.lens = QStringLiteral("XF 35mm F2");

        const FrameExifCaptions makeFallback = formatFrameExifCaptions(meta);
        QCOMPARE(makeFallback.line1,
                 QStringLiteral("Fujifilm  ·  f/2.0  ·  1/250 s  ·  ISO 400"));
        QCOMPARE(makeFallback.line2,
                 QStringLiteral("35 mm  ·  XF 35mm F2"));

        meta.cameraModel = QStringLiteral("X-T5");
        const FrameExifCaptions modelFrame = formatFrameExifCaptions(meta);
        QCOMPARE(modelFrame.line1,
                 QStringLiteral("X-T5  ·  f/2.0  ·  1/250 s  ·  ISO 400"));

        ExifCaptionOptions batchOpts;
        batchOpts.requireHasExif = false;
        batchOpts.requireCameraModel = true;
        batchOpts.fallbackCameraMake = false;
        batchOpts.includeFocalLength = true;
        QCOMPARE(formatExifCaption(meta, batchOpts),
                 QStringLiteral("X-T5 · 35 mm · f/2.0 · 1/250 s · ISO 400"));

        meta.cameraModel.clear();
        QVERIFY(formatExifCaption(meta, batchOpts).isEmpty());
    }
};

#include "SuiteRunner.h"
JANUS_TEST_APPLESS_MAIN(ImageAttributes, ImageAttributesTest)
#include "ImageAttributesTest.moc"
