#include "ScreenshotCapture.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/JxlLosslessCodec.h"
#include "janus/core/ScreenshotLibraryStore.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/MainWindow.h"
#include "janus/ui/ScreenshotLibraryWindow.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/InlineAnnotationBar.h"
#include "janus/uikit/PinWindow.h"
#include "janus/uikit/PinWindowManager.h"
#include "janus/uikit/PngClipboardExporter.h"
#include "janus/uikit/ScreenshotPostPipeline.h"
#include "janus/uikit/UiKitPlatformRegistry.h"
#include "janus/uikit/VectorAnnotationDoc.h"

#include <QApplication>
#include <QClipboard>
#include <QColorSpace>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QPaintEvent>
#include <QPushButton>
#include <QScopeGuard>
#include <QScopedValueRollback>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QtTest>

#include <cstring>

using namespace janus;

namespace {

class MemoryConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& def = {}) const override {
        return data.value(key, def);
    }
    void set(const QString& key, const QVariant& val) override { data.insert(key, val); }
    void remove(const QString& key) override { data.remove(key); }
    void sync() override {}

    QHash<QString, QVariant> data;
};

// Builds a challenging 8-bit straight RGBA8888 test screenshot containing:
// 1) Rounded-corner A==0 transparent pixels with non-zero RGB payload (must survive KEEP_INVISIBLE=1)
// 2) Semi-transparent soft drop-shadow ring (0 < A < 255)
// 3) High-frequency opaque UI checker/gradient interior
QImage makeRgba8ShadowAndInvisibleCornerImage(int w = 128, int h = 96) {
    QImage img(w, h, QImage::Format_RGBA8888);
    for (int y = 0; y < h; ++y) {
        uchar* row = img.scanLine(y);
        for (int x = 0; x < w; ++x) {
            uchar* px = row + x * 4;
            if ((x < 10 && y < 10) || (x >= w - 10 && y >= h - 10)) {
                // Invisible A==0 pixel carrying deterministic non-zero RGB
                px[0] = static_cast<uchar>((x * 37 + 113) & 0xFF);
                px[1] = static_cast<uchar>((y * 53 + 71) & 0xFF);
                px[2] = static_cast<uchar>(((x + y) * 29 + 199) & 0xFF);
                px[3] = 0;
            } else if (x < 16 || y < 16 || x >= w - 16 || y >= h - 16) {
                // Soft translucent window shadow
                px[0] = 18;
                px[1] = 24;
                px[2] = 34;
                px[3] = static_cast<uchar>(64 + ((x + y) % 96));
            } else {
                // Opaque high-frequency UI interior
                const bool checker = (((x / 4) + (y / 4)) & 1) != 0;
                px[0] = static_cast<uchar>(checker ? 242 : 36);
                px[1] = static_cast<uchar>(checker ? 245 : (80 + (x % 120)));
                px[2] = static_cast<uchar>(checker ? 250 : (140 + (y % 100)));
                px[3] = 255;
            }
        }
    }
    return img;
}

QImage makeRgba64DeepShadowImage(int w = 96, int h = 72) {
    QImage img(w, h, QImage::Format_RGBA64);
    for (int y = 0; y < h; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < w; ++x) {
            if (x < 8 && y < 8) {
                row[x] = QRgba64::fromRgba64(
                    static_cast<quint16>(12345 + x * 777),
                    static_cast<quint16>(54321 - y * 555),
                    static_cast<quint16>(33333),
                    0);
            } else if (x < 14 || y < 14) {
                row[x] = QRgba64::fromRgba64(4200, 6100, 9300, 28500);
            } else {
                row[x] = QRgba64::fromRgba64(
                    static_cast<quint16>((x * 611 + 4096) & 0xFFFF),
                    static_cast<quint16>((y * 829 + 8192) & 0xFFFF),
                    static_cast<quint16>(((x + y) * 503 + 12000) & 0xFFFF),
                    65535);
            }
        }
    }
    return img;
}

void assertImagesBitExact(const QImage& expected, const QImage& actual) {
    QCOMPARE(actual.size(), expected.size());
    QCOMPARE(actual.format(), expected.format());
    const size_t rowBytes = static_cast<size_t>(expected.width())
                          * (expected.format() == QImage::Format_RGBA64 ? 8u : 4u);
    for (int y = 0; y < expected.height(); ++y) {
        QVERIFY2(std::memcmp(expected.constScanLine(y), actual.constScanLine(y), rowBytes) == 0,
                 qPrintable(QStringLiteral("Scanline mismatch at row %1").arg(y)));
    }
}

QWidget* findVisibleCaptureOverlay() {
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (w && w->isVisible() && w->objectName() == QStringLiteral("screenshotCaptureOverlay"))
            return w;
    }
    return nullptr;
}

}  // namespace

class VectorAnnotationJsonTest final : public QObject {
    Q_OBJECT
private slots:
    void allElevenVectorToolsSerializeRoundtripAndFlatten();
    void catmullRomSmoothingAndSimdGaussianBlurAndMosaicPreserveTransparentAlpha();
    void undoStackCoalescesMovesAndRestoresExactZOrderAndStyleMemoryPersists();
    void malformedAndOutOfBoundsJsonRejectedWithoutMutatingDoc();
    void nonDestructiveReEditAndClearRestoresBitExactRgbaAndIccMatrix();
    void captureOverlayInlineAnnotationAndLibraryWorkbenchSecondaryReEditE2E();
    void liveOverlayPaintInvalidationTwoPointHighlightStrokeAndInPlaceTextReEdit();
    void overThousandRecordsWorkbenchTextReEditCleanSessionAndRetentionExemption();
    void hiDpiCaptureOverlayCropPinAndFlattenAlignPhysicalCoordinates();
    void overlayInlineAnnotationToWorkbenchEnterRestoresLayersSyncsLibraryBothTimingsAndCleansTemp();
    void fractionalHiDpiAndCustomPhysTextCalloutHighlightAlignAndHitTest();
    void timingBLibraryCrossSyncSubtleOneLsbEditEvictionProtectionAndTempCleanupOnNav();
};

void VectorAnnotationJsonTest::allElevenVectorToolsSerializeRoundtripAndFlatten() {
    using namespace uikit;
    VectorAnnotationDoc doc;

    auto add = [&](VectorAnnotationType t, QVector<QPoint> pts) -> int {
        VectorAnnotationItem it;
        it.type = t;
        it.points = std::move(pts);
        it.color = QColor(0xE8, 0x48, 0x3C);
        it.lineWidth = 3;
        return doc.addItem(it);
    };

    const int idRect = add(VectorAnnotationType::Rect, {{18, 18}, {46, 38}});
    {
        VectorAnnotationItem upd = *doc.item(idRect);
        upd.fillMode = VectorFillMode::Translucent;
        QVERIFY(doc.updateItem(idRect, upd));
    }
    add(VectorAnnotationType::Ellipse, {{52, 18}, {82, 40}});
    {
        VectorAnnotationItem arr;
        arr.type = VectorAnnotationType::Arrow;
        arr.points = {{20, 50}, {75, 65}};
        arr.arrowCap = VectorArrowCap::Both;
        arr.color = QColor(0x2E, 0xA8, 0xD8);
        doc.addItem(arr);
    }
    add(VectorAnnotationType::Line, {{85, 20}, {110, 45}});
    add(VectorAnnotationType::Freehand, {{20, 72}, {35, 68}, {52, 78}, {70, 74}});
    {
        VectorAnnotationItem hi;
        hi.type = VectorAnnotationType::Highlight;
        hi.points = {{22, 82}, {60, 84}, {95, 82}};
        hi.color = QColor(0xF2, 0xC3, 0x4A);
        hi.highlightStroke = true;
        doc.addItem(hi);
    }
    {
        VectorAnnotationItem txt;
        txt.type = VectorAnnotationType::Text;
        txt.points = {{22, 32}};
        txt.text = QStringLiteral("M2 Vector\nLine 2");
        txt.fontPointSize = 14;
        txt.textBackplate = true;
        doc.addItem(txt);
    }
    {
        VectorAnnotationItem step;
        step.type = VectorAnnotationType::StepNumber;
        step.points = {{96, 66}};
        step.number = doc.nextStepNumber();
        QCOMPARE(step.number, 1);
        doc.addItem(step);
        QCOMPARE(doc.nextStepNumber(), 2);
    }
    {
        VectorAnnotationItem mos;
        mos.type = VectorAnnotationType::Mosaic;
        mos.points = {{20, 20}, {44, 42}};
        mos.blurStrength = 8;
        doc.addItem(mos);
    }
    {
        VectorAnnotationItem gblur;
        gblur.type = VectorAnnotationType::GaussianBlur;
        gblur.points = {{54, 44}, {84, 68}};
        gblur.blurStrength = 10;
        doc.addItem(gblur);
    }
    {
        VectorAnnotationItem callout;
        callout.type = VectorAnnotationType::Callout;
        callout.points = {{64, 16}, {88, 52}};
        callout.text = QStringLiteral("HDR Peak");
        callout.text2 = QStringLiteral("800 nits");
        callout.fontPointSize = 11;
        doc.addItem(callout);
    }

    QCOMPARE(doc.count(), 11);

    const QString json = doc.toJson(false);
    QVERIFY(json.contains(QStringLiteral("\"schemaVersion\": 1")));

    VectorAnnotationDoc restored;
    QString parseErr;
    QVERIFY2(restored.fromJson(json, &parseErr), qPrintable(parseErr));
    QCOMPARE(restored.count(), 11);
    QCOMPARE(restored.idsByZ(), doc.idsByZ());

    for (const int id : doc.idsByZ()) {
        const auto* a = doc.item(id);
        const auto* b = restored.item(id);
        QVERIFY(a != nullptr && b != nullptr);
        QCOMPARE(*b, *a);
    }

    const QImage base = makeRgba8ShadowAndInvisibleCornerImage(140, 104);
    const QImage flatA = doc.flatten(base);
    const QImage flatB = restored.flatten(base);
    assertImagesBitExact(flatA, flatB);
}

void VectorAnnotationJsonTest::catmullRomSmoothingAndSimdGaussianBlurAndMosaicPreserveTransparentAlpha() {
    using namespace uikit;

    const QPainterPath emptyPath = VectorAnnotationDoc::buildCatmullRomPath({});
    QVERIFY(emptyPath.isEmpty());

    const QPainterPath curve = VectorAnnotationDoc::buildCatmullRomPath(
        {{10, 20}, {30, 5}, {55, 35}, {80, 15}});
    QVERIFY(curve.elementCount() > 4);

    // Blur & Mosaic crossing into A==0 transparent corners MUST NOT turn A==0 pixels opaque
    // and MUST preserve invisible RGB on untouched A==0 corners!
    const QImage base = makeRgba8ShadowAndInvisibleCornerImage(128, 96);

    VectorAnnotationDoc doc;
    VectorAnnotationItem blurOverCorner;
    blurOverCorner.type = VectorAnnotationType::GaussianBlur;
    blurOverCorner.points = {{0, 0}, {48, 48}};
    blurOverCorner.blurStrength = 10;
    doc.addItem(blurOverCorner);

    VectorAnnotationItem mosaicOverCorner;
    mosaicOverCorner.type = VectorAnnotationType::Mosaic;
    mosaicOverCorner.points = {{80, 52}, {127, 95}};
    mosaicOverCorner.blurStrength = 8;
    doc.addItem(mosaicOverCorner);

    const QImage out = doc.flatten(base);
    QCOMPARE(out.format(), QImage::Format_RGBA8888);

    // Top-left (2,2) and bottom-right (125,93) were A==0 with non-zero RGB: must stay A==0 with original RGB!
    QCOMPARE(out.constScanLine(2)[2 * 4 + 3], uchar(0));
    QCOMPARE(std::memcmp(out.constScanLine(2) + 2 * 4, base.constScanLine(2) + 2 * 4, 4), 0);
    QCOMPARE(out.constScanLine(93)[125 * 4 + 3], uchar(0));
    QCOMPARE(std::memcmp(out.constScanLine(93) + 125 * 4, base.constScanLine(93) + 125 * 4, 4), 0);

    // Interior checker inside GaussianBlur (28, 28) vs (32, 28) must be genuinely smoothed!
    const int origContrast = std::abs(base.pixelColor(28, 28).red() - base.pixelColor(32, 28).red());
    const int blurContrast = std::abs(out.pixelColor(28, 28).red() - out.pixelColor(32, 28).red());
    QVERIFY(origContrast > 180);
    QVERIFY(blurContrast < 60);
}

void VectorAnnotationJsonTest::undoStackCoalescesMovesAndRestoresExactZOrderAndStyleMemoryPersists() {
    using namespace uikit;

    VectorAnnotationDoc doc;
    VectorAnnotationItem bottom;
    bottom.type = VectorAnnotationType::Rect;
    bottom.fillMode = VectorFillMode::Solid;
    bottom.color = Qt::red;
    bottom.points = {{10, 10}, {40, 40}};
    const int id1 = doc.addItem(bottom);

    VectorAnnotationItem middle = bottom;
    middle.color = Qt::green;
    middle.points = {{20, 20}, {50, 50}};
    const int id2 = doc.addItem(middle);

    VectorAnnotationItem top = bottom;
    top.color = Qt::blue;
    top.points = {{30, 30}, {60, 60}};
    const int id3 = doc.addItem(top);

    QCOMPARE(doc.idsByZ(), (QList<int>{id1, id2, id3}));

    // Coalesced drag move (3 incremental steps with mergeGroupId=7 -> 1 single Ctrl+Z step!)
    QVERIFY(doc.moveItem(id2, QPoint(3, 2), 7));
    QVERIFY(doc.moveItem(id2, QPoint(4, 5), 7));
    QVERIFY(doc.moveItem(id2, QPoint(3, 3), 7));
    QCOMPARE(doc.item(id2)->points.first(), QPoint(30, 30));
    doc.undo();
    QCOMPARE(doc.item(id2)->points.first(), QPoint(20, 20));
    doc.redo();
    QCOMPARE(doc.item(id2)->points.first(), QPoint(30, 30));

    // Removing middle item and undoing must restore it at exact z-index 1 (between id1 and id3)
    QVERIFY(doc.removeItem(id2));
    QCOMPARE(doc.idsByZ(), (QList<int>{id1, id3}));
    doc.undo();
    QCOMPARE(doc.idsByZ(), (QList<int>{id1, id2, id3}));

    // clearAll() is also undoable
    doc.clearAll();
    QCOMPARE(doc.count(), 0);
    doc.undo();
    QCOMPARE(doc.count(), 3);

    // IConfigStore per-tool style persistence & out-of-bounds clamping
    MemoryConfig cfg;
    VectorToolStyle arrowStyle = VectorToolStyle::defaultForTool(VectorAnnotationType::Arrow);
    arrowStyle.color = QColor(0x36, 0xB3, 0x7E);
    arrowStyle.lineWidth = 7;
    arrowStyle.arrowCap = VectorArrowCap::Both;
    VectorToolStyle::saveForTool(&cfg, VectorAnnotationType::Arrow, arrowStyle);

    const VectorToolStyle loadedArrow = VectorToolStyle::loadForTool(&cfg, VectorAnnotationType::Arrow);
    QCOMPARE(loadedArrow.color, QColor(0x36, 0xB3, 0x7E));
    QCOMPARE(loadedArrow.lineWidth, 7);
    QCOMPARE(loadedArrow.arrowCap, VectorArrowCap::Both);

    // Rect tool keeps its own independent style memory
    const VectorToolStyle loadedRect = VectorToolStyle::loadForTool(&cfg, VectorAnnotationType::Rect);
    QCOMPARE(loadedRect.lineWidth, 3);
}

// FM-M2-01 1:1 Negative Test: Every malformed, corrupt, unsupported-schema, or out-of-bounds JSON
// payload MUST fail explicitly and leave an existing VectorAnnotationDoc 100% unmodified.
void VectorAnnotationJsonTest::malformedAndOutOfBoundsJsonRejectedWithoutMutatingDoc() {
    using namespace uikit;

    VectorAnnotationDoc doc;
    VectorAnnotationItem sentinel;
    sentinel.type = VectorAnnotationType::Arrow;
    sentinel.points = {{12, 14}, {48, 52}};
    sentinel.color = QColor(0x2E, 0xA8, 0xD8);
    const int sentinelId = doc.addItem(sentinel);
    const QString baselineJson = doc.toJson();

    const QStringList invalidPayloads = {
        QString(),
        QStringLiteral("   "),
        QStringLiteral("{not valid json"),
        QStringLiteral("[1, 2, 3]"),
        QStringLiteral("{\"items\":[]}"),
        QStringLiteral("{\"schemaVersion\":0,\"items\":[]}"),
        QStringLiteral("{\"schemaVersion\":99,\"items\":[]}"),
        QStringLiteral("{\"schemaVersion\":1,\"items\":\"not_array\"}"),
        QStringLiteral("{\"schemaVersion\":1,\"items\":[{\"type\":\"unknown_shape\",\"points\":[[1,2]]}]}"),
        QStringLiteral("{\"schemaVersion\":1,\"items\":[{\"type\":\"rect\",\"points\":[]}]}"),
        QStringLiteral("{\"schemaVersion\":1,\"items\":[{\"type\":\"rect\",\"points\":[[1]]}]}"),
        QStringLiteral("{\"schemaVersion\":1,\"items\":[{\"type\":\"rect\",\"points\":[[9999999,10],[20,30]]}]}"),
        QStringLiteral("{\"schemaVersion\":1,\"items\":[{\"type\":\"rect\",\"points\":[[10,10],[20,20]],\"color\":\"not_a_color\"}]}"),
        QStringLiteral("{\"schemaVersion\":1,\"items\":[{\"type\":\"rect\",\"points\":[[10,10],[20,20]],\"fillMode\":\"bogus\"}]}"),
    };

    for (const QString& bad : invalidPayloads) {
        QString err;
        QVERIFY2(!doc.fromJson(bad, &err), qPrintable(QStringLiteral("Unexpectedly accepted: ") + bad));
        QVERIFY(!err.isEmpty());
        QCOMPARE(doc.count(), 1);
        QVERIFY(doc.item(sentinelId) != nullptr);
        QCOMPARE(doc.toJson(), baselineJson);
    }

    // PngClipboardExporter built-in compositor gracefully returns clean base image on corrupt JSON
    const QImage base = makeRgba8ShadowAndInvisibleCornerImage(64, 48);
    const QImage fallback = VectorAnnotationDoc::compositeBaseWithJson(base, QStringLiteral("{broken"));
    assertImagesBitExact(base, fallback);
}

// FM-04 + FM-M2-02 Limit Matrix:
// 1) 8-bit RGBA8888 with A==0 non-zero RGB + soft shadow (sRGB)
// 2) 8-bit RGBA8888 with Display P3 ICC profile
// 3) 16-bit RGBA64 with A==0 non-zero RGB + deep shadow
// Archiving with vector annotations keeps orig_path lossless; adding/modifying annotations updates
// all exits; clearing all annotations restores 100% bit-exact (memcmp == 0) original pixels & ICC!
void VectorAnnotationJsonTest::nonDestructiveReEditAndClearRestoresBitExactRgbaAndIccMatrix() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    QImage srgb8 = makeRgba8ShadowAndInvisibleCornerImage(112, 84);
    QImage p3Img = makeRgba8ShadowAndInvisibleCornerImage(104, 80);
    p3Img.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
    const QByteArray expectedP3Icc = p3Img.colorSpace().iccProfile();
    QVERIFY(!expectedP3Icc.isEmpty());
    QImage deep16 = makeRgba64DeepShadowImage(96, 72);

    struct MatrixCase {
        QString name;
        QImage  rawOrig;
    };
    const QVector<MatrixCase> cases = {
        {QStringLiteral("rgba8_invisible_shadow_srgb"), srgb8},
        {QStringLiteral("rgba8_display_p3_icc"),        p3Img},
        {QStringLiteral("rgba64_16bit_deep_shadow"),    deep16},
    };

    for (const MatrixCase& tc : cases) {
        const QString libDir = tempDir.filePath(tc.name);
        MemoryConfig cfg;
        cfg.set(QStringLiteral("screenshot/library/dir"), libDir);
        core::CoreContext ctx(&base::Logger::instance(), &cfg);

        uikit::VectorAnnotationDoc annDoc;
        uikit::VectorAnnotationItem redRect;
        redRect.type = uikit::VectorAnnotationType::Rect;
        redRect.fillMode = uikit::VectorFillMode::Solid;
        redRect.color = QColor(255, 0, 0, 255);
        redRect.points = {{24, 24}, {56, 48}};
        const int rectId = annDoc.addItem(redRect);

        uikit::ScreenshotArchiveMetadata meta;
        meta.sourceApp = QStringLiteral("MatrixTest.exe");
        meta.windowTitle = tc.name;
        meta.annotationJson = annDoc.toJson();

        const QImage displayWithRed = annDoc.flatten(tc.rawOrig);
        uikit::ScreenshotPostPipeline pipeline(&ctx);
        pipeline.submit(tc.rawOrig, displayWithRed, meta,
                        /*copyToClipboard=*/false, /*archiveToLibrary=*/true);
        pipeline.waitForIdle();

        ui::ScreenshotLibraryWindow libWin(&ctx);
        QCOMPARE(libWin.visibleRecordCount(), 1);
        const qint64 recId = libWin.visibleRecords().first().id;

        // 1. While annotated, export produces the red annotation at (32, 32)
        const QString annotatedExportPath = tempDir.filePath(tc.name + QStringLiteral("_annotated.png"));
        QString err;
        QVERIFY2(libWin.exportSingleRecordToFile(recId, annotatedExportPath, &err), qPrintable(err));
        QFile annFile(annotatedExportPath);
        QVERIFY(annFile.open(QIODevice::ReadOnly));
        QImage annDecoded;
        QCOMPARE(core::JxlLosslessCodec::decodePngToRgba(annFile.readAll(), annDecoded),
                 core::JxlCodecStatus::Ok);
        QCOMPARE(annDecoded.pixelColor(32, 32), QColor(255, 0, 0, 255));

        // 2. Non-destructive secondary edit: change color to pure green and shift +20px X
        uikit::VectorAnnotationItem greenRect = *annDoc.item(rectId);
        greenRect.color = QColor(0, 255, 0, 255);
        QVERIFY(annDoc.updateItem(rectId, greenRect));
        QVERIFY(annDoc.moveItem(rectId, QPoint(20, 0)));
        QVERIFY2(libWin.applyVectorAnnotationToRecord(recId, annDoc, &err), qPrintable(err));

        const QString movedExportPath = tempDir.filePath(tc.name + QStringLiteral("_moved.png"));
        QVERIFY2(libWin.exportSingleRecordToFile(recId, movedExportPath, &err), qPrintable(err));
        QFile movedFile(movedExportPath);
        QVERIFY(movedFile.open(QIODevice::ReadOnly));
        QImage movedDecoded;
        QCOMPARE(core::JxlLosslessCodec::decodePngToRgba(movedFile.readAll(), movedDecoded),
                 core::JxlCodecStatus::Ok);
        // Old position (30, 32) is restored to original UI pixels; new position (52, 32) is pure green!
        QCOMPARE(movedDecoded.pixelColor(30, 32), tc.rawOrig.pixelColor(30, 32));
        QCOMPARE(movedDecoded.pixelColor(52, 32), QColor(0, 255, 0, 255));

        // 3. Clear all annotations -> exported PNG MUST be 100% bit-exact (memcmp == 0) with tc.rawOrig!
        annDoc.clearAll();
        QCOMPARE(annDoc.count(), 0);
        QVERIFY2(libWin.applyVectorAnnotationToRecord(recId, annDoc, &err), qPrintable(err));
        QVERIFY(libWin.visibleRecords().first().annotationJson.isEmpty());

        const QString cleanExportPath = tempDir.filePath(tc.name + QStringLiteral("_restored.png"));
        QVERIFY2(libWin.exportSingleRecordToFile(recId, cleanExportPath, &err), qPrintable(err));
        QFile cleanFile(cleanExportPath);
        QVERIFY(cleanFile.open(QIODevice::ReadOnly));
        QImage cleanDecoded;
        QCOMPARE(core::JxlLosslessCodec::decodePngToRgba(cleanFile.readAll(), cleanDecoded),
                 core::JxlCodecStatus::Ok);
        assertImagesBitExact(tc.rawOrig, cleanDecoded);
        if (tc.rawOrig.colorSpace().isValid() && !tc.rawOrig.colorSpace().iccProfile().isEmpty()) {
            QCOMPARE(cleanDecoded.colorSpace().iccProfile(), expectedP3Icc);
        }
    }
}

void VectorAnnotationJsonTest::captureOverlayInlineAnnotationAndLibraryWorkbenchSecondaryReEditE2E() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString libDir = tempDir.filePath(QStringLiteral("OverlayAndWorkbenchLib"));

    MemoryConfig cfg;
    cfg.set(QStringLiteral("screenshot/library/dir"), libDir);
    cfg.set(QStringLiteral("plugins/favorites/dbPath"), tempDir.filePath(QStringLiteral("fav.db")));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    // 1. Drive real ScreenshotCapture + InlineAnnotationBar inline drawing
    QWidget dummyOwner;
    uikit::ScreenshotCapture capture(&dummyOwner);
    capture.setCaptureDelayForTest(0);
    capture.setGrabberForTest([] {
        uikit::ScreenshotDesktop desktop;
        desktop.geometry = QRect(0, 0, 200, 150);
        QImage frame(200, 150, QImage::Format_RGBA8888);
        frame.fill(QColor(245, 247, 250, 255));
        desktop.frames.push_back({desktop.geometry, frame, 1.0, QStringLiteral("primary")});
        return desktop;
    });

    QSignalSpy completedSpy(&capture, &uikit::ScreenshotCapture::captureCompleted);
    uikit::ScreenshotCaptureOptions capOpts;
    capOpts.mode = uikit::ScreenshotMode::Region;
    capOpts.hideOwnerWindow = false;
    capOpts.configStore = &cfg;
    QVERIFY(capture.beginWithOptions(capOpts));

    QWidget* overlay = nullptr;
    QTRY_VERIFY((overlay = findVisibleCaptureOverlay()) != nullptr);

    // Drag selection (20, 20) -> (140, 110) => 120x90 region
    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(20, 20));
    QTest::mouseMove(overlay, QPoint(140, 110));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(140, 110));

    auto* inlineBar = overlay->findChild<uikit::InlineAnnotationBar*>(QStringLiteral("inlineAnnotationBar"));
    QVERIFY(inlineBar != nullptr);
    QVERIFY(inlineBar->isVisible());

    // Select Rect tool + Solid fill + Red swatch via InlineAnnotationBar controls
    auto* rectBtn = inlineBar->findChild<QToolButton*>(QStringLiteral("inlineToolRect"));
    QVERIFY(rectBtn != nullptr);
    rectBtn->click();
    QVERIFY(inlineBar->activeTool().has_value());
    QCOMPARE(*inlineBar->activeTool(), uikit::VectorAnnotationType::Rect);

    auto* optBtn = inlineBar->findChild<QPushButton*>(QStringLiteral("inlineOptionToggle"));
    QVERIFY(optBtn != nullptr && optBtn->isVisible());
    optBtn->click(); // Translucent
    optBtn->click(); // Solid
    QCOMPARE(inlineBar->currentStyle().fillMode, uikit::VectorFillMode::Solid);

    // Draw solid red rect inside selection at overlay (40,40)->(90,80) [crop-local (20,20)->(70,60)]
    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(40, 40));
    QTest::mouseMove(overlay, QPoint(90, 80));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(90, 80));

    // Verify inline Undo / Redo works right inside CaptureOverlay
    auto* undoBtn = inlineBar->findChild<QToolButton*>(QStringLiteral("inlineUndoBtn"));
    auto* redoBtn = inlineBar->findChild<QToolButton*>(QStringLiteral("inlineRedoBtn"));
    QVERIFY(undoBtn && redoBtn);
    QVERIFY(undoBtn->isEnabled());
    undoBtn->click();
    QVERIFY(redoBtn->isEnabled());
    redoBtn->click();

    // Finish via CopyDone button
    auto* copyDoneBtn = inlineBar->findChild<QToolButton*>(QStringLiteral("inlineCopyBtn"));
    QVERIFY(copyDoneBtn != nullptr);
    copyDoneBtn->click();

    QTRY_COMPARE(completedSpy.count(), 1);
    const auto& outcome = capture.lastOutcome();
    QCOMPARE(outcome.action, uikit::ScreenshotAction::Copy);
    QCOMPARE(outcome.rawBaseImage.size(), QSize(120, 90));
    QCOMPARE(outcome.image.size(), QSize(120, 90));
    QVERIFY(!outcome.annotationJson.isEmpty());
    // rawBaseImage stays clean un-burned light gray, while outcome.image has the red annotation!
    QCOMPARE(outcome.rawBaseImage.pixelColor(45, 40), QColor(245, 247, 250, 255));
    QCOMPARE(outcome.image.pixelColor(45, 40), QColor(0xE8, 0x48, 0x3C));

    // 2. Archive via ScreenshotPostPipeline & open in MainWindow -> AnnotationPlugin workbench re-edit!
    uikit::ScreenshotPostPipeline pipeline(&ctx);
    uikit::ScreenshotArchiveMetadata meta;
    meta.sourceApp = QStringLiteral("InlineTest.exe");
    meta.windowTitle = QStringLiteral("Inline Overlay Shot");
    meta.annotationJson = outcome.annotationJson;
    pipeline.submit(outcome.rawBaseImage, outcome.image, meta,
                    /*copyToClipboard=*/true, /*archiveToLibrary=*/true);
    pipeline.waitForIdle();

    ui::MainWindow mainWin(&ctx);
    mainWin.resize(960, 640);
    mainWin.show();
    QVERIFY(QTest::qWaitForWindowExposed(&mainWin));

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);

    ui::ScreenshotLibraryWindow libWin(&ctx);
    QCOMPARE(libWin.visibleRecordCount(), 1);
    const qint64 recId = libWin.visibleRecords().first().id;
    QVERIFY(libWin.selectRecordById(recId));

    connect(&libWin, &ui::ScreenshotLibraryWindow::openImageRequested,
            &mainWin, &ui::MainWindow::openImage);
    libWin.openSelectedInViewer();

    auto* editSvc = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(editSvc != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(!editSvc->currentImage().isNull(), 5000);
    // Viewer displays the composited red annotation
    QCOMPARE(editSvc->currentImage().pixelColor(45, 40), QColor(0xE8, 0x48, 0x3C));

    // Trigger com.janus.annotation.workbench: must restore the 1 existing vector layer from annotation_json,
    // allow clearing all layers back to the clean un-burned .jxl base, and write "" back to SQLite!
    bool workbenchRestoredOneLayer = false;
    QTimer modalDriver;
    modalDriver.setInterval(15);
    connect(&modalDriver, &QTimer::timeout, &mainWin, [&] {
        auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dlg || dlg->objectName() != QStringLiteral("annotationDialog"))
            return;
        modalDriver.stop();
        auto* layerList = dlg->findChild<QListWidget*>(QStringLiteral("anLayerList"));
        if (layerList && layerList->count() == 1)
            workbenchRestoredOneLayer = true;
        if (auto* clearBtn = dlg->findChild<QPushButton*>(QStringLiteral("anClearAll")))
            clearBtn->click();
        if (auto* applyBtn = dlg->findChild<QPushButton*>(QStringLiteral("anApply")))
            applyBtn->click();
        else
            dlg->accept();
    });
    modalDriver.start();
    QVERIFY(ctx.commands()->trigger(QStringLiteral("com.janus.annotation.workbench")));
    modalDriver.stop();

    QVERIFY2(workbenchRestoredOneLayer,
             "AnnotationDialog did not restore existing vector layer from ScreenshotLibraryStore!");
    // Viewer pixel at (45, 40) is now restored to clean un-burned background!
    QTRY_COMPARE_WITH_TIMEOUT(editSvc->currentImage().pixelColor(45, 40),
                              QColor(245, 247, 250, 255), 5000);

    // SQLite record's annotation_json was updated non-destructively to empty
    core::ScreenshotLibraryStore verifyStore(libWin.databasePath());
    QVERIFY(verifyStore.open());
    const auto updatedRec = verifyStore.recordById(recId);
    QVERIFY(updatedRec.has_value());
    QVERIFY(updatedRec->annotationJson.isEmpty());
}

void VectorAnnotationJsonTest::liveOverlayPaintInvalidationTwoPointHighlightStrokeAndInPlaceTextReEdit() {
    MemoryConfig cfg;
    QWidget dummyOwner;
    uikit::ScreenshotCapture capture(&dummyOwner);
    capture.setCaptureDelayForTest(0);
    capture.setGrabberForTest([] {
        uikit::ScreenshotDesktop desktop;
        desktop.geometry = QRect(0, 0, 800, 600);
        QImage frame(800, 600, QImage::Format_RGBA8888);
        frame.fill(QColor(255, 255, 255, 255));
        desktop.frames.push_back({desktop.geometry, frame, 1.0, QStringLiteral("primary")});
        return desktop;
    });

    QSignalSpy completedSpy(&capture, &uikit::ScreenshotCapture::captureCompleted);
    uikit::ScreenshotCaptureOptions capOpts;
    capOpts.mode = uikit::ScreenshotMode::Region;
    capOpts.hideOwnerWindow = false;
    capOpts.configStore = &cfg;
    QVERIFY(capture.beginWithOptions(capOpts));

    QWidget* overlay = nullptr;
    QTRY_VERIFY((overlay = findVisibleCaptureOverlay()) != nullptr);
    QVERIFY(QTest::qWaitForWindowExposed(overlay));

    // Drag selection (20, 20) -> (180, 130) => 160x110 region
    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(20, 20));
    QTest::mouseMove(overlay, QPoint(180, 130));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(180, 130));
    QCoreApplication::processEvents();

    auto* inlineBar = overlay->findChild<uikit::InlineAnnotationBar*>(QStringLiteral("inlineAnnotationBar"));
    QVERIFY(inlineBar != nullptr && inlineBar->isVisible());

    // Spy on QEvent::Paint intersecting the selection interior (40, 40, 120, 70)
    struct InteriorPaintFilter final : QObject {
        QRect targetInterior{40, 40, 120, 70};
        int   paintEventsOnInterior = 0;
        bool eventFilter(QObject*, QEvent* ev) override {
            if (ev->type() == QEvent::Paint) {
                auto* pe = static_cast<QPaintEvent*>(ev);
                if (pe->region().intersects(targetInterior))
                    ++paintEventsOnInterior;
            }
            return false;
        }
    } paintFilter;
    overlay->installEventFilter(&paintFilter);

    // 1. Select Highlight tool ('H') and swipe a pure horizontal 2-point stroke (40, 65) -> (150, 65)
    QTest::keyClick(overlay, Qt::Key_H);
    QVERIFY(inlineBar->activeTool().has_value());
    QCOMPARE(*inlineBar->activeTool(), uikit::VectorAnnotationType::Highlight);
    QCoreApplication::processEvents();
    paintFilter.paintEventsOnInterior = 0;

    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(40, 65));
    QTest::mouseMove(overlay, QPoint(150, 65));
    QCoreApplication::processEvents();
    QVERIFY2(paintFilter.paintEventsOnInterior > 0,
             "Live Drag::AnnotateDraw failed to invalidate and repaint selection interior!");

    paintFilter.paintEventsOnInterior = 0;
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(150, 65));
    QCoreApplication::processEvents();
    QVERIFY2(paintFilter.paintEventsOnInterior > 0,
             "Committing inline annotation on mouseRelease failed to repaint selection interior!");

    // Undo / Redo MUST also repaint selection interior
    paintFilter.paintEventsOnInterior = 0;
    QTest::keyClick(overlay, Qt::Key_Z, Qt::ControlModifier);
    QCoreApplication::processEvents();
    QVERIFY(paintFilter.paintEventsOnInterior > 0);
    paintFilter.paintEventsOnInterior = 0;
    QTest::keyClick(overlay, Qt::Key_Y, Qt::ControlModifier);
    QCoreApplication::processEvents();
    QVERIFY(paintFilter.paintEventsOnInterior > 0);

    // 2. Place a Text item ("Draft v1"), verify Enter commits text WITHOUT prematurely closing overlay,
    // verify Escape inside inline text edit cancels text input WITHOUT closing overlay,
    // then switch to Select ('V') and double-click to edit text in-place -> "Final v2"
    QTest::keyClick(overlay, Qt::Key_T);
    QCOMPARE(*inlineBar->activeTool(), uikit::VectorAnnotationType::Text);
    QTest::mouseClick(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(50, 95));
    auto* textEdit = overlay->findChild<QLineEdit*>(QStringLiteral("overlayInlineTextEdit"));
    QVERIFY(textEdit != nullptr && textEdit->isVisible());
    textEdit->setText(QStringLiteral("Aborted text"));
    QTest::keyClick(textEdit, Qt::Key_Escape);
    QVERIFY2(overlay->isVisible(), "Pressing Escape inside inline text editor prematurely closed ScreenshotOverlay!");
    QVERIFY(!textEdit->isVisible());

    QTest::mouseClick(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(50, 95));
    QVERIFY(textEdit->isVisible());
    textEdit->setText(QStringLiteral("Draft v1"));
    QTest::keyClick(textEdit, Qt::Key_Return);
    QVERIFY2(overlay->isVisible(), "Pressing Enter inside inline text editor prematurely closed ScreenshotOverlay!");
    QVERIFY(!textEdit->isVisible());

    QTest::keyClick(overlay, Qt::Key_V);
    QVERIFY(!inlineBar->activeTool().has_value());
    QTest::mouseDClick(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(58, 90));
    QVERIFY2(textEdit->isVisible(), "Double-clicking existing Text item on overlay did not enter edit mode!");
    QCOMPARE(textEdit->text(), QStringLiteral("Draft v1"));
    textEdit->setText(QStringLiteral("Final v2"));
    QTest::keyClick(textEdit, Qt::Key_Return);
    QVERIFY(!textEdit->isVisible());

    inlineBar->findChild<QToolButton*>(QStringLiteral("inlineCopyBtn"))->click();
    QTRY_COMPARE(completedSpy.count(), 1);

    const auto& outcome = capture.lastOutcome();
    // 2-point horizontal Highlight at overlay y=65 => crop-local y=45, x in [20..130].
    // Must be a thick highlighter stroke (>= 12px tall), darkening y=41 AND y=49, NOT a 1px hairline!
    QVERIFY(outcome.image.pixelColor(70, 41).blue() < 245);
    QVERIFY(outcome.image.pixelColor(70, 45).blue() < 245);
    QVERIFY(outcome.image.pixelColor(70, 49).blue() < 245);

    uikit::VectorAnnotationDoc parsed;
    QVERIFY(parsed.fromJson(outcome.annotationJson));
    QCOMPARE(parsed.count(), 2); // 1 Highlight + 1 edited Text (not duplicated!)
    const auto* editedTextItem = parsed.item(parsed.idsByZ().at(1));
    QVERIFY(editedTextItem != nullptr);
    QCOMPARE(editedTextItem->type, uikit::VectorAnnotationType::Text);
    QCOMPARE(editedTextItem->text, QStringLiteral("Final v2"));
}

void VectorAnnotationJsonTest::overThousandRecordsWorkbenchTextReEditCleanSessionAndRetentionExemption() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString libDir = tempDir.filePath(QStringLiteral("LargeLib1050"));

    MemoryConfig cfg;
    cfg.set(QStringLiteral("screenshot/library/dir"), libDir);
    cfg.set(QStringLiteral("plugins/favorites/dbPath"), tempDir.filePath(QStringLiteral("fav.db")));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    // 1. Archive annotated Record #1 ("Draft v1" Text + multi-point Highlight stroke)
    const QImage baseImg = makeRgba8ShadowAndInvisibleCornerImage(120, 90);
    uikit::VectorAnnotationDoc initDoc;
    uikit::VectorAnnotationItem txtItem;
    txtItem.type = uikit::VectorAnnotationType::Text;
    txtItem.points = {{24, 42}};
    txtItem.text = QStringLiteral("Draft v1");
    txtItem.fontPointSize = 16;
    initDoc.addItem(txtItem);

    uikit::VectorAnnotationItem strokeHi;
    strokeHi.type = uikit::VectorAnnotationType::Highlight;
    strokeHi.highlightStroke = true;
    strokeHi.points = {{22, 68}, {55, 70}, {88, 68}, {104, 70}};
    initDoc.addItem(strokeHi);

    uikit::ScreenshotPostPipeline pipeline(&ctx);
    uikit::ScreenshotArchiveMetadata meta;
    meta.sourceApp = QStringLiteral("OldestRecord.exe");
    meta.windowTitle = QStringLiteral("Record #1 Before 1050 Newer Shots");
    meta.annotationJson = initDoc.toJson();
    pipeline.submit(baseImg, initDoc.flatten(baseImg), meta,
                    /*copyToClipboard=*/false, /*archiveToLibrary=*/true);
    pipeline.waitForIdle();

    const QString dbPath = core::ScreenshotLibraryStore::defaultDatabasePath(libDir);
    core::ScreenshotLibraryStore store(dbPath);
    QVERIFY(store.open());
    const auto initialRecs = store.queryRecords();
    QCOMPARE(initialRecs.size(), 1);
    const qint64 oldestId = initialRecs.first().id;
    const QString oldestOrigPath = initialRecs.first().origPath;

    // 2. Bulk-insert 1,050 newer records so Record #1 sits well past the old 1,000-record scan limit!
    const QString dummyDir = QDir(libDir).absoluteFilePath(QStringLiteral("2026-12"));
    QDir().mkpath(dummyDir);
    QByteArray tinyPng;
    {
        QImage onePx(4, 4, QImage::Format_RGBA8888);
        onePx.fill(QColor(80, 90, 100, 255));
        QCOMPARE(core::JxlLosslessCodec::encodeLosslessPng(onePx, tinyPng, 60),
                 core::JxlCodecStatus::Ok);
    }
    const qint64 baseTs = initialRecs.first().createdAt + 1000;
    for (int i = 1; i <= 1050; ++i) {
        const QString p = QDir(dummyDir).absoluteFilePath(
            QStringLiteral("shot_bulk_%1.png").arg(i, 4, 10, QLatin1Char('0')));
        if (i == 1 || i == 1050) {
            QFile f(p);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(tinyPng);
            f.close();
        }
        core::ScreenshotRecord r;
        r.createdAt   = baseTs + i;
        r.width       = 4;
        r.height      = 4;
        r.format      = QStringLiteral("PNG");
        r.fileSize    = tinyPng.size();
        r.sha256      = QStringLiteral("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
        r.origPath    = p;
        r.sourceApp   = QStringLiteral("Bulk.exe");
        r.windowTitle = QStringLiteral("Bulk #%1").arg(i);
        QVERIFY(store.insertRecord(r) > 0);
    }
    QCOMPARE(store.storageSummary(nullptr, false).totalCount, 1051);

    // 3. Open oldest Record #1 via its staged drag PNG in MainWindow
    const auto oldestRec = store.recordById(oldestId);
    QVERIFY(oldestRec.has_value());
    const QString stagedPng = uikit::PngClipboardExporter::materializePngForExternalDrag(
        oldestRec->origPath, oldestRec->sha256, oldestRec->annotationJson);
    QVERIFY(!stagedPng.isEmpty() && QFileInfo::exists(stagedPng));
    QVERIFY(stagedPng != oldestOrigPath);

    ui::MainWindow mainWin(&ctx);
    mainWin.resize(960, 640);
    mainWin.show();
    QVERIFY(QTest::qWaitForWindowExposed(&mainWin));

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);

    mainWin.openImage(stagedPng);
    auto* editSvc = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(editSvc != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(!editSvc->currentImage().isNull(), 5000);

    // 4. FM-08: Enforcing a 1-byte retention quota MUST exempt Record #1 even though viewer's
    // currentPath() is the staged PNG (%TEMP%/JanusPic/screenshot-drag/<stem>_<hash16>.png)!
    core::ScreenshotRetentionPolicy tightPolicy;
    tightPolicy.maxTotalBytes = 1;
    const auto cleanupRes = store.enforceRetentionPolicy(tightPolicy, ctx.document()->currentPath());
    QCOMPARE(cleanupRes.removedCount, 1050);
    QVERIFY2(store.recordById(oldestId).has_value(),
             "FM-08 violation: Retention cleanup deleted the annotated screenshot currently open via staged PNG!");
    QVERIFY(QFileInfo::exists(oldestOrigPath));

    // Re-add 1,020 newer records again to prove >1,000-record lookup in AnnotationPlugin::onWorkbench()!
    for (int i = 2001; i <= 3020; ++i) {
        core::ScreenshotRecord r;
        r.createdAt   = baseTs + i;
        r.width       = 4;
        r.height      = 4;
        r.format      = QStringLiteral("PNG");
        r.fileSize    = tinyPng.size();
        r.sha256      = QStringLiteral("fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210");
        r.origPath    = QDir(dummyDir).absoluteFilePath(QStringLiteral("shot_bulk2_%1.png").arg(i));
        r.sourceApp   = QStringLiteral("Bulk2.exe");
        QVERIFY(store.insertRecord(r) > 0);
    }
    QVERIFY(store.storageSummary(nullptr, false).totalCount > 1000);

    // 5. Trigger com.janus.annotation.workbench on Record #1:
    // - Must restore both layers (Text "Draft v1" + Highlight stroke) across >1,000 records
    // - Double-click the Text layer row to edit text ("Draft v1" -> "Edited v2")
    // - Apply -> updates SQLite annotation_json AND leaves MainWindow unmodified (zero unsaved-changes modal!)
    int restoredLayerCount = -1;
    bool editedTextDialogPopped = false;
    bool driverBusy = false;
    int driverPhase = 0; // 0 = inspect & open text edit, 1 = fill QInputDialog, 2 = click Apply
    QTimer modalDriver;
    modalDriver.setInterval(15);
    connect(&modalDriver, &QTimer::timeout, &mainWin, [&] {
        if (driverBusy)
            return;
        const QScopedValueRollback busyGuard(driverBusy, true);

        QWidget* modal = QApplication::activeModalWidget();
        if (!modal)
            return;
        if (driverPhase == 1 && modal->objectName() != QStringLiteral("annotationDialog")) {
            if (auto* le = modal->findChild<QLineEdit*>()) {
                if (le->text() == QStringLiteral("Draft v1")) {
                    editedTextDialogPopped = true;
                    driverPhase = 2;
                    le->setText(QStringLiteral("Edited v2"));
                    QTest::keyClick(le, Qt::Key_Return);
                    return;
                }
            }
            return;
        }
        if (modal->objectName() != QStringLiteral("annotationDialog"))
            return;

        auto* dlg = qobject_cast<QDialog*>(modal);
        auto* layerList = dlg->findChild<QListWidget*>(QStringLiteral("anLayerList"));
        if (!layerList)
            return;
        if (driverPhase == 0) {
            restoredLayerCount = layerList->count();
            // Verify multi-point Highlight stroke hit-testing near its tail (x=88, y=68) on AnnotationCanvas!
            if (auto* canvas = dlg->findChild<QWidget*>(QStringLiteral("annotationCanvas"))) {
                if (auto* selBtn = dlg->findChild<QToolButton*>(QStringLiteral("anToolSelect")))
                    selBtn->click();
                const int aw = canvas->width() - 48;
                const int ah = canvas->height() - 48;
                const double s = std::min(double(aw) / 120.0, double(ah) / 90.0);
                const int dw = int(std::lround(120.0 * s));
                const int dh = int(std::lround(90.0 * s));
                const QPoint tailWidgetPos((canvas->width() - dw) / 2 + int(std::lround(88.0 * s)),
                                           (canvas->height() - dh) / 2 + int(std::lround(68.0 * s)));
                QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, tailWidgetPos);
                QCOMPARE(layerList->currentRow(), 0); // Topmost layer (Highlight stroke) selected by tail hit!
            }
            driverPhase = 1;
            if (layerList->count() >= 2) {
                QTimer::singleShot(0, layerList, [layerList] {
                    if (layerList->count() >= 2)
                        emit layerList->itemDoubleClicked(layerList->item(1));
                });
                return;
            }
            driverPhase = 2;
        }
        if (driverPhase == 2) {
            modalDriver.stop();
            if (auto* applyBtn = dlg->findChild<QPushButton*>(QStringLiteral("anApply")))
                applyBtn->click();
            else
                dlg->accept();
        }
    });
    modalDriver.start();
    QVERIFY(ctx.commands()->trigger(QStringLiteral("com.janus.annotation.workbench")));
    modalDriver.stop();

    QCOMPARE(restoredLayerCount, 2);
    QVERIFY2(editedTextDialogPopped, "Double-clicking Text layer in AnnotationDialog did not open text editor!");

    const auto afterEditRec = store.recordById(oldestId);
    QVERIFY(afterEditRec.has_value());
    QVERIFY(afterEditRec->annotationJson.contains(QStringLiteral("Edited v2")));
    QVERIFY(!afterEditRec->annotationJson.contains(QStringLiteral("Draft v1")));

    // Wait for MainWindow to finish opening the newly materialized staged PNG, then switch to another
    // image: if EditorSession were left dirty, a modal unsaved-changes ConfirmDialog would block!
    const QString expectedNewStaged = uikit::PngClipboardExporter::materializePngForExternalDrag(
        afterEditRec->origPath, afterEditRec->sha256, afterEditRec->annotationJson);
    QTRY_COMPARE_WITH_TIMEOUT(QDir::cleanPath(ctx.document()->currentPath()),
                              QDir::cleanPath(expectedNewStaged), 5000);

    const QString otherPng = tempDir.filePath(QStringLiteral("other_clean.png"));
    {
        QFile f(otherPng);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(tinyPng);
        f.close();
    }
    bool unexpectedUnsavedModal = false;
    QTimer unsavedWatchdog;
    unsavedWatchdog.setSingleShot(true);
    connect(&unsavedWatchdog, &QTimer::timeout, &mainWin, [&] {
        if (QWidget* m = QApplication::activeModalWidget()) {
            unexpectedUnsavedModal = true;
            m->close();
        }
    });
    unsavedWatchdog.start(150);
    mainWin.openImage(otherPng);
    unsavedWatchdog.stop();
    QVERIFY2(!unexpectedUnsavedModal,
             "MainWindow popped up a bogus 'Unsaved changes' modal after non-destructive library workbench edit!");
    QTRY_COMPARE_WITH_TIMEOUT(QDir::cleanPath(ctx.document()->currentPath()),
                              QDir::cleanPath(otherPng), 5000);
}

void VectorAnnotationJsonTest::hiDpiCaptureOverlayCropPinAndFlattenAlignPhysicalCoordinates() {
    const auto cleanupPins = qScopeGuard([] {
        uikit::PinWindowManager::instance().closeAllPins();
    });

    MemoryConfig cfg;
    QWidget dummyOwner;
    uikit::ScreenshotCapture capture(&dummyOwner);
    capture.setCaptureDelayForTest(0);
    capture.setGrabberForTest([] {
        uikit::ScreenshotDesktop desktop;
        desktop.geometry = QRect(0, 0, 200, 150); // logical DIPs
        QImage frame(400, 300, QImage::Format_RGBA8888); // 2.0x Retina physical pixels
        for (int y = 0; y < 300; ++y) {
            for (int x = 0; x < 400; ++x) {
                if (x >= 220) {
                    const bool odd = (((x / 4) + (y / 4)) & 1) != 0;
                    frame.setPixelColor(x, y, odd ? QColor(248, 250, 252, 255) : QColor(24, 30, 40, 255));
                } else {
                    frame.setPixelColor(x, y, QColor(242, 245, 250, 255));
                }
            }
        }
        desktop.frames.push_back({desktop.geometry, frame, 2.0, QStringLiteral("retina_2x")});
        return desktop;
    });

    QSignalSpy completedSpy(&capture, &uikit::ScreenshotCapture::captureCompleted);
    uikit::ScreenshotCaptureOptions capOpts;
    capOpts.mode = uikit::ScreenshotMode::Region;
    capOpts.hideOwnerWindow = false;
    capOpts.configStore = &cfg;
    QVERIFY(capture.beginWithOptions(capOpts));

    QWidget* overlay = nullptr;
    QTRY_VERIFY((overlay = findVisibleCaptureOverlay()) != nullptr);

    // Drag logical selection (20, 20) -> (140, 110) => 120x90 logical => 240x180 physical @ DPR=2.0
    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(20, 20));
    QTest::mouseMove(overlay, QPoint(140, 110));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(140, 110));

    auto* inlineBar = overlay->findChild<uikit::InlineAnnotationBar*>(QStringLiteral("inlineAnnotationBar"));
    QVERIFY(inlineBar != nullptr && inlineBar->isVisible());

    // 1. Draw solid Red Rect at overlay logical (35, 35) -> (75, 65)
    //    Selection-local logical: (15, 15) -> (55, 45) => physical [30..110, 30..90]
    inlineBar->findChild<QToolButton*>(QStringLiteral("inlineToolRect"))->click();
    auto* optBtn = inlineBar->findChild<QPushButton*>(QStringLiteral("inlineOptionToggle"));
    QVERIFY(optBtn != nullptr);
    optBtn->click(); // Translucent
    optBtn->click(); // Solid
    QCOMPARE(inlineBar->currentStyle().fillMode, uikit::VectorFillMode::Solid);

    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(35, 35));
    QTest::mouseMove(overlay, QPoint(75, 65));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(75, 65));

    // 2. Draw GaussianBlur at overlay logical (115, 45) -> (135, 95)
    //    Selection-local logical: (95, 25) -> (115, 75) => physical [190..230, 50..150] over right-half checker
    inlineBar->findChild<QToolButton*>(QStringLiteral("inlineToolBlur"))->click();
    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(115, 45));
    QTest::mouseMove(overlay, QPoint(135, 95));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(135, 95));

    inlineBar->findChild<QToolButton*>(QStringLiteral("inlinePinBtn"))->click();
    QTRY_COMPARE(completedSpy.count(), 1);

    const auto& outcome = capture.lastOutcome();
    QCOMPARE(outcome.action, uikit::ScreenshotAction::Pin);
    QCOMPARE(outcome.rawBaseImage.size(), QSize(240, 180));
    QCOMPARE(outcome.rawBaseImage.devicePixelRatio(), 2.0);
    QCOMPARE(outcome.image.size(), QSize(240, 180));
    QCOMPARE(outcome.image.devicePixelRatio(), 2.0);

    // Physical (45, 45) MUST be solid red (if QPainter double-scaled by DPR=2.0, [30..110, 30..90]
    // would shift to [60..220, 60..180], leaving (45, 45) uncolored and painting (130, 120) red!)
    QCOMPARE(outcome.image.pixelColor(45, 45), QColor(0xE8, 0x48, 0x3C));
    QCOMPARE(outcome.image.pixelColor(95, 75), QColor(0xE8, 0x48, 0x3C));
    QCOMPARE(outcome.image.pixelColor(130, 120), QColor(242, 245, 250, 255));

    // Checker inside blur at physical (206, 90) vs (210, 90) is smoothed, while (206, 16) vs (210, 16) stays sharp
    QVERIFY(std::abs(outcome.image.pixelColor(206, 90).red() - outcome.image.pixelColor(210, 90).red()) < 80);
    QVERIFY(std::abs(outcome.image.pixelColor(206, 16).red() - outcome.image.pixelColor(210, 16).red()) > 160);

    // 3. PinWindow end-to-end HiDPI logical size, composited DPR, hitTest, and drag alignment
    uikit::VectorAnnotationDoc pinDoc;
    QVERIFY(pinDoc.fromJson(outcome.annotationJson));
    uikit::PinWindow* pin = uikit::PinWindowManager::instance().pinImage(
        outcome.rawBaseImage, pinDoc, QPoint(200, 200), &cfg);
    QVERIFY(pin != nullptr);
    QVERIFY(QTest::qWaitForWindowExposed(pin));
    QCOMPARE(pin->contentRect().size(), QSize(120, 90)); // 240x180 @ DPR=2.0 => 120x90 logical DIPs
    QCOMPARE(pin->compositedImage().size(), QSize(240, 180));
    QCOMPARE(pin->compositedImage().devicePixelRatio(), 2.0);
    QCOMPARE(pin->compositedImage().pixelColor(45, 45), QColor(0xE8, 0x48, 0x3C));

    // Switch PinWindow to Select ('V') and drag the Red Rect from logical (25, 25) -> (45, 25) (+20 DIP = +40 px)
    pin->setAnnotating(true);
    QTest::keyClick(pin, Qt::Key_V);
    const QPoint dragFrom = pin->contentRect().topLeft() + QPoint(25, 25);
    const QPoint dragTo   = pin->contentRect().topLeft() + QPoint(45, 25);
    QTest::mousePress(pin, Qt::LeftButton, Qt::NoModifier, dragFrom);
    QTest::mouseMove(pin, dragTo);
    QTest::mouseRelease(pin, Qt::LeftButton, Qt::NoModifier, dragTo);

    QCOMPARE(pin->compositedImage().pixelColor(45, 45), QColor(242, 245, 250, 255));
    QCOMPARE(pin->compositedImage().pixelColor(85, 45), QColor(0xE8, 0x48, 0x3C));
}

void VectorAnnotationJsonTest::overlayInlineAnnotationToWorkbenchEnterRestoresLayersSyncsLibraryBothTimingsAndCleansTemp() {
    QTemporaryDir tempRoot;
    QVERIFY(tempRoot.isValid());

    // Isolate TEMP/TMP so %TEMP%/JanusPic/screenshots cleanup can be verified deterministically
    const QByteArray oldTemp = qgetenv("TEMP");
    const QByteArray oldTmp = qgetenv("TMP");
    const bool hadTemp = qEnvironmentVariableIsSet("TEMP");
    const bool hadTmp = qEnvironmentVariableIsSet("TMP");
    const QByteArray isolatedTempBytes = QDir::toNativeSeparators(tempRoot.path()).toLocal8Bit();
    qputenv("TEMP", isolatedTempBytes);
    qputenv("TMP", isolatedTempBytes);
#ifndef Q_OS_WIN
    const QByteArray oldTmpDir = qgetenv("TMPDIR");
    const bool hadTmpDir = qEnvironmentVariableIsSet("TMPDIR");
    qputenv("TMPDIR", isolatedTempBytes);
#endif
    const auto restoreEnvAndHook = qScopeGuard([&] {
        uikit::ScreenshotPostPipeline::setArchiveWorkerHookForTest({});
        if (hadTemp) qputenv("TEMP", oldTemp);
        else qunsetenv("TEMP");
        if (hadTmp) qputenv("TMP", oldTmp);
        else qunsetenv("TMP");
#ifndef Q_OS_WIN
        if (hadTmpDir) qputenv("TMPDIR", oldTmpDir);
        else qunsetenv("TMPDIR");
#endif
    });

    // Install deterministic synthetic display backend for real ScreenshotPlugin capture
    class SyntheticScreenBackend final : public spi::IScreenCaptureBackend {
    public:
        bool requiresUserPermissionGrant() const noexcept override { return false; }
        bool hasCapturePermission() const override { return true; }
        std::vector<spi::WindowHitRect> enumerateVisibleWindows(const spi::NativeWindowHandle&) const override {
            return {};
        }
        spi::PixelBuffer captureDisplayOrPortal(bool) override { return {}; }
        std::vector<spi::CapturedDisplayFrame> captureAllDisplays() override {
            spi::CapturedDisplayFrame frame;
            frame.x = 0;
            frame.y = 0;
            frame.w = 220;
            frame.h = 160;
            frame.dpr = 1.0;
            frame.name = "synthetic";
            frame.pixels.width = 220;
            frame.pixels.height = 160;
            frame.pixels.strideBytes = 220 * 4;
            frame.pixels.format = spi::PixelFormat::Rgba8888;
            frame.pixels.bytes.resize(static_cast<size_t>(220 * 160 * 4));
            for (size_t i = 0; i < 220 * 160; ++i) {
                frame.pixels.bytes[i * 4 + 0] = 240;
                frame.pixels.bytes[i * 4 + 1] = 244;
                frame.pixels.bytes[i * 4 + 2] = 248;
                frame.pixels.bytes[i * 4 + 3] = 255;
            }
            return {std::move(frame)};
        }
    };

    const auto prevBackend = uikit::UiKitPlatformRegistry::screenCaptureBackend();
    uikit::UiKitPlatformRegistry::setScreenCaptureBackend(std::make_shared<SyntheticScreenBackend>());
    const auto restoreBackend = qScopeGuard([&] {
        uikit::UiKitPlatformRegistry::setScreenCaptureBackend(prevBackend);
    });

    const QString libDir = tempRoot.filePath(QStringLiteral("InlineToWorkbenchLib"));
    MemoryConfig cfg;
    cfg.set(QStringLiteral("screenshot/library/dir"), libDir);
    cfg.set(QStringLiteral("plugins/favorites/dbPath"), tempRoot.filePath(QStringLiteral("fav.db")));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow mainWin(&ctx);
    mainWin.resize(960, 640);
    mainWin.show();
    QVERIFY(QTest::qWaitForWindowExposed(&mainWin));

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 2);
    const auto unloadPlugins = qScopeGuard([&] { plugins.unloadAll(); });

    auto* editSvc = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(editSvc != nullptr);

    const QString dbPath = core::ScreenshotLibraryStore::defaultDatabasePath(libDir);
    const QString tempShotsDir = QDir::cleanPath(tempRoot.path() + QStringLiteral("/JanusPic/screenshots"));

    // =========================================================================
    // Subtest A (Timing A: archive finishes BEFORE AnnotationDialog accepts):
    // Draw inline Red Rect + Text ("Overlay v1") in ScreenshotOverlay -> press Enter ->
    // AnnotationDialog opens with 2 restored layers on clean un-burned base ->
    // edit Text to "Workbench v2" and delete Red Rect -> Apply -> updates SQLite & deletes temp PNG!
    // =========================================================================
    QVERIFY(ctx.commands()->trigger(QStringLiteral("com.janus.screenshot.capture-region-instant")));

    QWidget* overlay = nullptr;
    QTRY_VERIFY((overlay = findVisibleCaptureOverlay()) != nullptr);

    // Drag selection (20, 20) -> (160, 120) => 140x100 region
    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(20, 20));
    QTest::mouseMove(overlay, QPoint(160, 120));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(160, 120));

    auto* inlineBar = overlay->findChild<uikit::InlineAnnotationBar*>(QStringLiteral("inlineAnnotationBar"));
    QVERIFY(inlineBar != nullptr && inlineBar->isVisible());

    // Add solid Red Rect at overlay (40, 40) -> (90, 80) [crop-local (20, 20) -> (70, 60)]
    inlineBar->findChild<QToolButton*>(QStringLiteral("inlineToolRect"))->click();
    auto* optBtn = inlineBar->findChild<QPushButton*>(QStringLiteral("inlineOptionToggle"));
    QVERIFY(optBtn != nullptr);
    optBtn->click();
    optBtn->click();
    QCOMPARE(inlineBar->currentStyle().fillMode, uikit::VectorFillMode::Solid);
    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(40, 40));
    QTest::mouseMove(overlay, QPoint(90, 80));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(90, 80));

    // Add inline Text ("Overlay v1") at overlay (45, 105) [crop-local (25, 85)]
    QTest::keyClick(overlay, Qt::Key_T);
    QTest::mouseClick(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(45, 105));
    auto* ovTextEdit = overlay->findChild<QLineEdit*>(QStringLiteral("overlayInlineTextEdit"));
    QVERIFY(ovTextEdit != nullptr && ovTextEdit->isVisible());
    ovTextEdit->setText(QStringLiteral("Overlay v1"));
    QTest::keyClick(ovTextEdit, Qt::Key_Return);
    QVERIFY(!ovTextEdit->isVisible());

    int restoredLayersA = -1;
    bool editedTextInWorkbenchA = false;
    bool driverBusyA = false;
    int phaseA = 0;
    QTimer modalDriverA;
    modalDriverA.setInterval(15);
    connect(&modalDriverA, &QTimer::timeout, &mainWin, [&] {
        if (driverBusyA)
            return;
        const QScopedValueRollback guard(driverBusyA, true);

        QWidget* modal = QApplication::activeModalWidget();
        if (!modal)
            return;
        if (phaseA == 1 && modal->objectName() != QStringLiteral("annotationDialog")) {
            if (auto* le = modal->findChild<QLineEdit*>()) {
                if (le->text() == QStringLiteral("Overlay v1")) {
                    editedTextInWorkbenchA = true;
                    phaseA = 2;
                    le->setText(QStringLiteral("Workbench v2"));
                    QTest::keyClick(le, Qt::Key_Return);
                    return;
                }
            }
            return;
        }
        if (modal->objectName() != QStringLiteral("annotationDialog"))
            return;

        // Ensure background archive has settled before applying so Subtest A deterministically exercises Timing A
        {
            core::ScreenshotLibraryStore pollStore(dbPath);
            if (!pollStore.open() || pollStore.queryRecords().isEmpty())
                return;
        }

        auto* dlg = qobject_cast<QDialog*>(modal);
        auto* layerList = dlg->findChild<QListWidget*>(QStringLiteral("anLayerList"));
        if (!layerList)
            return;

        if (phaseA == 0) {
            restoredLayersA = layerList->count();
            if (restoredLayersA == 2) {
                // Row 0 is topmost Text ("Overlay v1"), Row 1 is bottom Red Rect.
                // Select & delete Red Rect (Row 1), then double-click Text (now Row 0) to edit text!
                layerList->setCurrentRow(1);
                if (auto* delBtn = dlg->findChild<QPushButton*>(QStringLiteral("anDeleteSel")))
                    delBtn->click();
                phaseA = 1;
                QTimer::singleShot(0, layerList, [layerList] {
                    if (layerList->count() >= 1)
                        emit layerList->itemDoubleClicked(layerList->item(0));
                });
                return;
            }
            phaseA = 2;
        }
        if (phaseA == 2) {
            modalDriverA.stop();
            if (auto* applyBtn = dlg->findChild<QPushButton*>(QStringLiteral("anApply")))
                applyBtn->click();
            else
                dlg->accept();
        }
    });
    modalDriverA.start();

    // Press Enter on ScreenshotOverlay to enter AnnotationDialog!
    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(!modalDriverA.isActive(), 8000);

    QCOMPARE(restoredLayersA, 2);
    QVERIFY2(editedTextInWorkbenchA,
             "AnnotationDialog failed to restore editable Text layer from ScreenshotOverlay!");

    // Where the Red Rect used to be (crop-local 45, 40) MUST now be clean un-burned background (240, 244, 248)!
    QTRY_VERIFY_WITH_TIMEOUT(!editSvc->currentImage().isNull()
                                 && editSvc->currentImage().pixelColor(45, 40) == QColor(240, 244, 248, 255),
                             5000);
    QVERIFY(!mainWin.isWindowModified());

    // Library record in SQLite MUST contain updated "Workbench v2" and NO deleted "rect"
    {
        core::ScreenshotLibraryStore store(dbPath);
        QVERIFY(store.open());
        const auto recs = store.queryRecords();
        QCOMPARE(recs.size(), 1);
        QVERIFY(recs.first().annotationJson.contains(QStringLiteral("Workbench v2")));
        QVERIFY(!recs.first().annotationJson.contains(QStringLiteral("\"rect\"")));
    }
    // Superseded temporary capture PNG in %TEMP%/JanusPic/screenshots MUST be cleaned up!
    QVERIFY2(QDir(tempShotsDir).entryList(QDir::Files).isEmpty(),
             "Temporary screenshot_...png was not cleaned up after transitioning to archived record!");

    // =========================================================================
    // Subtest B (Timing B: archive STILL IN-FLIGHT when AnnotationDialog opens and accepts!):
    // Hold background archive worker via QSemaphore -> click inlineViewerBtn ("在看图器中打开") ->
    // AnnotationDialog opens with 1 restored layer while SQLite still only has 1 old record ->
    // click Clear All + Apply -> viewer immediately shows un-burned background ->
    // release QSemaphore -> newly archived record #2 in SQLite reconciles to empty annotation_json!
    // =========================================================================
    QSemaphore workerEntered;
    QSemaphore allowWorkerFinish;
    uikit::ScreenshotPostPipeline::setArchiveWorkerHookForTest([&] {
        workerEntered.release(1);
        allowWorkerFinish.acquire(1);
    });

    QVERIFY(ctx.commands()->trigger(QStringLiteral("com.janus.screenshot.capture-region-instant")));
    overlay = nullptr;
    QTRY_VERIFY((overlay = findVisibleCaptureOverlay()) != nullptr);

    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(20, 20));
    QTest::mouseMove(overlay, QPoint(160, 120));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(160, 120));

    inlineBar = overlay->findChild<uikit::InlineAnnotationBar*>(QStringLiteral("inlineAnnotationBar"));
    QVERIFY(inlineBar != nullptr && inlineBar->isVisible());

    inlineBar->findChild<QToolButton*>(QStringLiteral("inlineToolRect"))->click();
    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(40, 40));
    QTest::mouseMove(overlay, QPoint(90, 80));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(90, 80));

    int restoredLayersB = -1;
    int recordCountDuringWorkbenchB = -1;
    QTimer modalDriverB;
    modalDriverB.setInterval(15);
    connect(&modalDriverB, &QTimer::timeout, &mainWin, [&] {
        auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dlg || dlg->objectName() != QStringLiteral("annotationDialog"))
            return;
        modalDriverB.stop();
        {
            core::ScreenshotLibraryStore pollStore(dbPath);
            if (pollStore.open())
                recordCountDuringWorkbenchB = pollStore.queryRecords().size();
        }
        if (auto* layerList = dlg->findChild<QListWidget*>(QStringLiteral("anLayerList")))
            restoredLayersB = layerList->count();
        if (auto* clearBtn = dlg->findChild<QPushButton*>(QStringLiteral("anClearAll")))
            clearBtn->click();
        if (auto* applyBtn = dlg->findChild<QPushButton*>(QStringLiteral("anApply")))
            applyBtn->click();
        else
            dlg->accept();
    });
    modalDriverB.start();

    // Click "在看图器中打开" (inlineViewerBtn) on InlineAnnotationBar!
    auto* viewerBtn = inlineBar->findChild<QToolButton*>(QStringLiteral("inlineViewerBtn"));
    QVERIFY(viewerBtn != nullptr && viewerBtn->isVisible());
    viewerBtn->click();

    // Confirm background archive worker is genuinely paused in-flight while AnnotationDialog runs & accepts!
    QVERIFY(workerEntered.tryAcquire(1, 5000));
    QTRY_VERIFY_WITH_TIMEOUT(!modalDriverB.isActive(), 8000);

    QCOMPARE(recordCountDuringWorkbenchB, 1); // Shot #2 had NOT been inserted into SQLite yet!
    QCOMPARE(restoredLayersB, 1);             // Yet AnnotationDialog STILL restored Shot #2's inline Rect layer!

    // Viewer immediately reflects clean un-burned background at (45, 40) with zero unsaved-changes dirty state!
    QTRY_VERIFY_WITH_TIMEOUT(!editSvc->currentImage().isNull()
                                 && editSvc->currentImage().pixelColor(45, 40) == QColor(240, 244, 248, 255),
                             5000);
    QVERIFY(!mainWin.isWindowModified());

    // Now release the background archive worker and verify deferred reconciliation updates Shot #2 in SQLite!
    uikit::ScreenshotPostPipeline::setArchiveWorkerHookForTest({});
    allowWorkerFinish.release(1);

    QTRY_VERIFY_WITH_TIMEOUT([&] {
        core::ScreenshotLibraryStore store(dbPath);
        return store.open() && store.queryRecords().size() == 2;
    }(), 5000);

    {
        core::ScreenshotLibraryStore store(dbPath);
        QVERIFY(store.open());
        const auto recs = store.queryRecords(); // newest first
        QCOMPARE(recs.size(), 2);
        QVERIFY2(recs.first().annotationJson.isEmpty(),
                 "Deferred Clear-All applied before archive finished was NOT reconciled onto archived record!");
        const QImage compositedOrig = uikit::PngClipboardExporter::loadCompositedRgba(
            recs.first().origPath, recs.first().annotationJson);
        QCOMPARE(compositedOrig.pixelColor(45, 40), QColor(240, 244, 248, 255));
        const QImage thumbImg(recs.first().thumbPath);
        QVERIFY(!thumbImg.isNull());
        const QColor thumbPx = thumbImg.pixelColor(45, 40);
        // .thumbs/*.webp uses lossy quality=82 YUV420 (+/-2 LSB tolerance vs deleted red #E8483C)
        QVERIFY(std::abs(thumbPx.red() - 240) <= 4
                && std::abs(thumbPx.green() - 244) <= 4
                && std::abs(thumbPx.blue() - 248) <= 4);
    }

    // =========================================================================
    // Subtest C (Edge cases: Library archiving DISABLED + Cancel then Reopen AnnotationDialog):
    // Even with screenshot/library/enabled = false, inline vector layers drawn on ScreenshotOverlay
    // MUST survive Cancel + second workbench open and un-burn cleanly when cleared!
    // =========================================================================
    cfg.set(QStringLiteral("screenshot/library/enabled"), false);

    QVERIFY(ctx.commands()->trigger(QStringLiteral("com.janus.screenshot.capture-region-instant")));
    overlay = nullptr;
    QTRY_VERIFY((overlay = findVisibleCaptureOverlay()) != nullptr);

    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(20, 20));
    QTest::mouseMove(overlay, QPoint(160, 120));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(160, 120));

    inlineBar = overlay->findChild<uikit::InlineAnnotationBar*>(QStringLiteral("inlineAnnotationBar"));
    QVERIFY(inlineBar != nullptr && inlineBar->isVisible());
    inlineBar->findChild<QToolButton*>(QStringLiteral("inlineToolRect"))->click();
    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(40, 40));
    QTest::mouseMove(overlay, QPoint(90, 80));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(90, 80));

    // 1st auto-opened AnnotationDialog: verify 1 restored layer, then click Cancel!
    int restoredLayersC1 = -1;
    QTimer cancelDriverC;
    cancelDriverC.setInterval(15);
    connect(&cancelDriverC, &QTimer::timeout, &mainWin, [&] {
        auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dlg || dlg->objectName() != QStringLiteral("annotationDialog"))
            return;
        cancelDriverC.stop();
        if (auto* layerList = dlg->findChild<QListWidget*>(QStringLiteral("anLayerList")))
            restoredLayersC1 = layerList->count();
        dlg->reject();
    });
    cancelDriverC.start();
    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(!cancelDriverC.isActive(), 8000);
    QCOMPARE(restoredLayersC1, 1);

    // After Cancel, viewer still displays the inline Red Rect at (45, 40)
    QTRY_VERIFY_WITH_TIMEOUT(!editSvc->currentImage().isNull()
                                 && editSvc->currentImage().pixelColor(45, 40) == QColor(0xE8, 0x48, 0x3C),
                             5000);

    // 2nd manual AnnotationDialog reopen on the same temp screenshot: must STILL restore the 1 layer
    // on clean base and clear back to un-burned background!
    int restoredLayersC2 = -1;
    QTimer applyDriverC;
    applyDriverC.setInterval(15);
    connect(&applyDriverC, &QTimer::timeout, &mainWin, [&] {
        auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dlg || dlg->objectName() != QStringLiteral("annotationDialog"))
            return;
        applyDriverC.stop();
        if (auto* layerList = dlg->findChild<QListWidget*>(QStringLiteral("anLayerList")))
            restoredLayersC2 = layerList->count();
        if (auto* clearBtn = dlg->findChild<QPushButton*>(QStringLiteral("anClearAll")))
            clearBtn->click();
        if (auto* applyBtn = dlg->findChild<QPushButton*>(QStringLiteral("anApply")))
            applyBtn->click();
        else
            dlg->accept();
    });
    applyDriverC.start();
    QVERIFY(ctx.commands()->trigger(QStringLiteral("com.janus.annotation.workbench")));
    applyDriverC.stop();
    QCOMPARE(restoredLayersC2, 1);

    QTRY_VERIFY_WITH_TIMEOUT(!editSvc->currentImage().isNull()
                                 && editSvc->currentImage().pixelColor(45, 40) == QColor(240, 244, 248, 255),
                             5000);
    QVERIFY(!mainWin.isWindowModified());
    {
        core::ScreenshotLibraryStore store(dbPath);
        QVERIFY(store.open());
        QCOMPARE(store.queryRecords().size(), 2); // No 3rd record archived while disabled
    }
}

void VectorAnnotationJsonTest::fractionalHiDpiAndCustomPhysTextCalloutHighlightAlignAndHitTest() {
    const auto cleanupPins = qScopeGuard([] {
        uikit::PinWindowManager::instance().closeAllPins();
    });

    // 1. Fractional HiDPI (DPR = 1.5) ScreenshotOverlay inline Text + Highlight -> PinWindow hitTest alignment
    MemoryConfig cfg;
    QWidget dummyOwner;
    uikit::ScreenshotCapture capture(&dummyOwner);
    capture.setCaptureDelayForTest(0);
    capture.setGrabberForTest([] {
        uikit::ScreenshotDesktop desktop;
        desktop.geometry = QRect(0, 0, 200, 150); // 200x150 DIPs
        QImage frame(300, 225, QImage::Format_RGBA8888); // 1.5x physical pixels
        frame.fill(QColor(250, 252, 255, 255));
        desktop.frames.push_back({desktop.geometry, frame, 1.5, QStringLiteral("frac_150pct")});
        return desktop;
    });

    QSignalSpy completedSpy(&capture, &uikit::ScreenshotCapture::captureCompleted);
    uikit::ScreenshotCaptureOptions capOpts;
    capOpts.mode = uikit::ScreenshotMode::Region;
    capOpts.hideOwnerWindow = false;
    capOpts.configStore = &cfg;
    QVERIFY(capture.beginWithOptions(capOpts));

    QWidget* overlay = nullptr;
    QTRY_VERIFY((overlay = findVisibleCaptureOverlay()) != nullptr);

    // Drag logical selection (20, 20) -> (140, 110) => 120x90 DIPs => 180x135 physical @ DPR = 1.5
    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(20, 20));
    QTest::mouseMove(overlay, QPoint(140, 110));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(140, 110));

    auto* inlineBar = overlay->findChild<uikit::InlineAnnotationBar*>(QStringLiteral("inlineAnnotationBar"));
    QVERIFY(inlineBar != nullptr && inlineBar->isVisible());

    // Inline Highlight stroke across selection-local DIP (15, 20) -> (75, 20) => physical (22, 30) -> (112, 30)
    inlineBar->findChild<QToolButton*>(QStringLiteral("inlineToolHighlight"))->click();
    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(35, 40));
    QTest::mouseMove(overlay, QPoint(65, 40));
    QTest::mouseMove(overlay, QPoint(95, 40));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(95, 40));

    // Inline Text at selection-local DIP (20, 60) => physical ~(30, 90)
    QTest::keyClick(overlay, Qt::Key_T);
    QTest::mouseClick(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(40, 80));
    auto* ovEdit = overlay->findChild<QLineEdit*>(QStringLiteral("overlayInlineTextEdit"));
    QVERIFY(ovEdit != nullptr && ovEdit->isVisible());
    ovEdit->setText(QStringLiteral("Frac150"));
    QTest::keyClick(ovEdit, Qt::Key_Return);

    inlineBar->findChild<QToolButton*>(QStringLiteral("inlinePinBtn"))->click();
    QTRY_COMPARE(completedSpy.count(), 1);

    const auto& outcome = capture.lastOutcome();
    QCOMPARE(outcome.rawBaseImage.size(), QSize(180, 135));
    QCOMPARE(outcome.rawBaseImage.devicePixelRatio(), 1.5);
    QCOMPARE(outcome.image.size(), QSize(180, 135));
    QCOMPARE(outcome.image.devicePixelRatio(), 1.5);
    // Physical (65, 30) along Highlight stroke MUST be tinted yellow (not shifted 1.5x to y=45)
    QVERIFY(outcome.image.pixelColor(65, 30).blue() < 200);
    QCOMPARE(outcome.image.pixelColor(65, 62), QColor(250, 252, 255, 255));

    uikit::VectorAnnotationDoc fracDoc;
    QVERIFY(fracDoc.fromJson(outcome.annotationJson));
    QCOMPARE(fracDoc.count(), 2);
    uikit::PinWindow* pin = uikit::PinWindowManager::instance().pinImage(
        outcome.rawBaseImage, fracDoc, QPoint(180, 180), &cfg);
    QVERIFY(pin != nullptr);
    QCOMPARE(pin->contentRect().size(), QSize(120, 90));
    // Hit-test Text at widget logical (24, 56) inside 120x90 contentRect -> maps to physical ~(36, 84)
    const QPoint mappedTextPt = pin->widgetToImagePos(pin->contentRect().topLeft() + QPoint(24, 56));
    const int hitTextId = fracDoc.hitTest(mappedTextPt);
    QVERIFY(hitTextId > 0);
    QCOMPARE(fracDoc.item(hitTextId)->type, uikit::VectorAnnotationType::Text);

    // 2. Custom 300-DPI pHYs (dotsPerMeter = 11811) + DPR = 1.5 base image with Text + Callout:
    //    Text MUST NOT overflow outside itemBoundingRect(id) and output MUST preserve DPR & dotsPerMeter!
    QImage hiPhysBase(360, 220, QImage::Format_RGBA8888);
    hiPhysBase.fill(QColor(255, 255, 255, 255));
    hiPhysBase.setDevicePixelRatio(1.5);
    hiPhysBase.setDotsPerMeterX(11811);
    hiPhysBase.setDotsPerMeterY(11811);

    uikit::VectorAnnotationDoc textOnlyDoc;
    uikit::VectorAnnotationItem txtIt;
    txtIt.type = uikit::VectorAnnotationType::Text;
    txtIt.points = {QPoint(24, 54)};
    txtIt.text = QStringLiteral("300dpi Guard\nSecond Row");
    txtIt.fontPointSize = 18;
    txtIt.textBackplate = true;
    txtIt.color = QColor(0xE8, 0x48, 0x3C);
    const int tId = textOnlyDoc.addItem(txtIt);
    const QRect tBox = textOnlyDoc.itemBoundingRect(tId).adjusted(-2, -2, 2, 2);

    const QImage outText = textOnlyDoc.flatten(hiPhysBase);
    QCOMPARE(outText.devicePixelRatio(), 1.5);
    QCOMPARE(outText.dotsPerMeterX(), 11811);
    QCOMPARE(outText.dotsPerMeterY(), 11811);
    for (int y = 0; y < outText.height(); ++y) {
        for (int x = 0; x < outText.width(); ++x) {
            if (outText.pixelColor(x, y) != QColor(255, 255, 255, 255)) {
                QVERIFY2(tBox.contains(QPoint(x, y)),
                         qPrintable(QStringLiteral("300-DPI pHYs caused text pixel (%1,%2) to spill outside bounding box!")
                                        .arg(x).arg(y)));
            }
        }
    }

    uikit::VectorAnnotationItem calloutIt;
    calloutIt.type = uikit::VectorAnnotationType::Callout;
    calloutIt.points = {QPoint(40, 110), QPoint(90, 195)};
    calloutIt.text = QStringLiteral("Callout Head");
    calloutIt.text2 = QStringLiteral("Detail subline");
    calloutIt.fontPointSize = 16;
    const int cId = textOnlyDoc.addItem(calloutIt);
    QCOMPARE(textOnlyDoc.hitTest(QPoint(65, 130)), cId);
    const QImage outBoth = textOnlyDoc.flatten(hiPhysBase);
    QCOMPARE(outBoth.devicePixelRatio(), 1.5);
    QCOMPARE(outBoth.dotsPerMeterX(), 11811);
}

void VectorAnnotationJsonTest::timingBLibraryCrossSyncSubtleOneLsbEditEvictionProtectionAndTempCleanupOnNav() {
    QTemporaryDir tempRoot;
    QVERIFY(tempRoot.isValid());

    const QByteArray oldTemp = qgetenv("TEMP");
    const QByteArray oldTmp = qgetenv("TMP");
    const bool hadTemp = qEnvironmentVariableIsSet("TEMP");
    const bool hadTmp = qEnvironmentVariableIsSet("TMP");
    const QByteArray isolatedTempBytes = QDir::toNativeSeparators(tempRoot.path()).toLocal8Bit();
    qputenv("TEMP", isolatedTempBytes);
    qputenv("TMP", isolatedTempBytes);
#ifndef Q_OS_WIN
    const QByteArray oldTmpDir = qgetenv("TMPDIR");
    const bool hadTmpDir = qEnvironmentVariableIsSet("TMPDIR");
    qputenv("TMPDIR", isolatedTempBytes);
#endif
    const auto restoreEnvAndHook = qScopeGuard([&] {
        uikit::ScreenshotPostPipeline::setArchiveWorkerHookForTest({});
        if (hadTemp) qputenv("TEMP", oldTemp);
        else qunsetenv("TEMP");
        if (hadTmp) qputenv("TMP", oldTmp);
        else qunsetenv("TMP");
#ifndef Q_OS_WIN
        if (hadTmpDir) qputenv("TMPDIR", oldTmpDir);
        else qunsetenv("TMPDIR");
#endif
    });

    // Dark #1D2330 (29, 35, 48) display frame so Cover #1C2430 (28, 36, 48) differs by at most 1 LSB!
    class DarkScreenBackend final : public spi::IScreenCaptureBackend {
    public:
        bool requiresUserPermissionGrant() const noexcept override { return false; }
        bool hasCapturePermission() const override { return true; }
        std::vector<spi::WindowHitRect> enumerateVisibleWindows(const spi::NativeWindowHandle&) const override {
            return {};
        }
        spi::PixelBuffer captureDisplayOrPortal(bool) override { return {}; }
        std::vector<spi::CapturedDisplayFrame> captureAllDisplays() override {
            spi::CapturedDisplayFrame frame;
            frame.x = 0;
            frame.y = 0;
            frame.w = 320;
            frame.h = 260;
            frame.dpr = 1.0;
            frame.name = "dark_ide";
            frame.pixels.width = 320;
            frame.pixels.height = 260;
            frame.pixels.strideBytes = 320 * 4;
            frame.pixels.format = spi::PixelFormat::Rgba8888;
            frame.pixels.bytes.resize(static_cast<size_t>(320 * 260 * 4));
            for (size_t i = 0; i < 320 * 260; ++i) {
                frame.pixels.bytes[i * 4 + 0] = 0x1D; // 29
                frame.pixels.bytes[i * 4 + 1] = 0x23; // 35
                frame.pixels.bytes[i * 4 + 2] = 0x30; // 48
                frame.pixels.bytes[i * 4 + 3] = 255;
            }
            return {std::move(frame)};
        }
    };

    const auto prevBackend = uikit::UiKitPlatformRegistry::screenCaptureBackend();
    uikit::UiKitPlatformRegistry::setScreenCaptureBackend(std::make_shared<DarkScreenBackend>());
    const auto restoreBackend = qScopeGuard([&] {
        uikit::UiKitPlatformRegistry::setScreenCaptureBackend(prevBackend);
    });

    const QString libDir = tempRoot.filePath(QStringLiteral("TimingBCrossSyncLib"));
    MemoryConfig cfg;
    cfg.set(QStringLiteral("screenshot/library/dir"), libDir);
    cfg.set(QStringLiteral("plugins/favorites/dbPath"), tempRoot.filePath(QStringLiteral("fav.db")));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow mainWin(&ctx);
    mainWin.resize(960, 640);
    mainWin.show();
    QVERIFY(QTest::qWaitForWindowExposed(&mainWin));

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 2);
    const auto unloadPlugins = qScopeGuard([&] { plugins.unloadAll(); });

    auto* editSvc = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(editSvc != nullptr);

    const QString dbPath = core::ScreenshotLibraryStore::defaultDatabasePath(libDir);
    const QString tempShotsDir = QDir::cleanPath(tempRoot.path() + QStringLiteral("/JanusPic/screenshots"));

    // =========================================================================
    // 1. Timing B + >16 rapid handoff eviction protection + ScreenshotLibraryWindow cross-sync
    //    + automatic temp screenshot_...png cleanup when MainWindow navigates away!
    // =========================================================================
    QSemaphore workerEntered;
    QSemaphore allowWorkerFinish;
    uikit::ScreenshotPostPipeline::setArchiveWorkerHookForTest([&] {
        workerEntered.release(1);
        allowWorkerFinish.acquire(1);
    });

    QVERIFY(ctx.commands()->trigger(QStringLiteral("com.janus.screenshot.capture-region-instant")));
    QWidget* overlay = nullptr;
    QTRY_VERIFY((overlay = findVisibleCaptureOverlay()) != nullptr);

    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(20, 20));
    QTest::mouseMove(overlay, QPoint(160, 120));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(160, 120));

    auto* inlineBar = overlay->findChild<uikit::InlineAnnotationBar*>(QStringLiteral("inlineAnnotationBar"));
    QVERIFY(inlineBar != nullptr && inlineBar->isVisible());
    inlineBar->findChild<QToolButton*>(QStringLiteral("inlineToolStep"))->click();
    QTest::mouseClick(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(60, 60));

    // In Timing B AnnotationDialog: add a 2nd StepNumber via canvas click and click Apply
    bool timingBDriverBusy = false;
    QTimer applyTimingBDriver;
    applyTimingBDriver.setInterval(15);
    connect(&applyTimingBDriver, &QTimer::timeout, &mainWin, [&] {
        if (timingBDriverBusy)
            return;
        const QScopedValueRollback busyGuard(timingBDriverBusy, true);
        auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dlg || dlg->objectName() != QStringLiteral("annotationDialog"))
            return;
        auto* cv = dlg->findChild<QWidget*>(QStringLiteral("annotationCanvas"));
        if (!cv || cv->width() < 360)
            return;
        applyTimingBDriver.stop();
        if (auto* stepTool = dlg->findChild<QToolButton*>(QStringLiteral("anToolNumber")))
            stepTool->click();
        const QPoint pt = cv->rect().center();
        QMouseEvent pressEv(QEvent::MouseButtonPress, QPointF(pt), QPointF(pt),
                            QPointF(cv->mapToGlobal(pt)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent relEv(QEvent::MouseButtonRelease, QPointF(pt), QPointF(pt),
                          QPointF(cv->mapToGlobal(pt)), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(cv, &pressEv);
        QCoreApplication::sendEvent(cv, &relEv);
        if (auto* applyBtn = dlg->findChild<QPushButton*>(QStringLiteral("anApply")))
            applyBtn->click();
        else
            dlg->accept();
    });
    applyTimingBDriver.start();
    QTest::keyClick(overlay, Qt::Key_Return);

    QVERIFY(workerEntered.tryAcquire(1, 5000));
    QTRY_VERIFY_WITH_TIMEOUT(!applyTimingBDriver.isActive(), 8000);

    // Attack >16 LRU boundary with 20 UNSETTLED handoffs while archive worker #1 STILL holds
    // hasDeferredUpdate = true in-flight! Prior attempt's removeAt(0) fallback evicted worker #1!
    QImage dummyImg(16, 16, QImage::Format_RGBA8888);
    dummyImg.fill(Qt::black);
    QVector<quint64> dummyHandoffIds;
    for (int i = 0; i < 20; ++i) {
        const quint64 hid = uikit::ScreenshotPostPipeline::createWorkbenchHandoff(
            dummyImg, dummyImg, QStringLiteral("{}"), /*archiveJobId=*/900000ULL + quint64(i));
        dummyHandoffIds.push_back(hid);
        uikit::ScreenshotPostPipeline::bindWorkbenchHandoffPath(
            hid, tempRoot.filePath(QStringLiteral("dummy_evict_%1.png").arg(i)));
    }

    // Release archive worker #1: its 2-layer deferred update MUST NOT have been evicted!
    uikit::ScreenshotPostPipeline::setArchiveWorkerHookForTest({});
    allowWorkerFinish.release(1);
    for (const quint64 hid : dummyHandoffIds)
        uikit::ScreenshotPostPipeline::discardWorkbenchHandoff(hid);

    qint64 archivedId = 0;
    QTRY_VERIFY_WITH_TIMEOUT([&] {
        core::ScreenshotLibraryStore store(dbPath);
        if (!store.open()) return false;
        const auto recs = store.queryRecords();
        if (recs.isEmpty()) return false;
        archivedId = recs.first().id;
        return true;
    }(), 5000);

    {
        core::ScreenshotLibraryStore store(dbPath);
        QVERIFY(store.open());
        const auto rec = store.recordById(archivedId);
        QVERIFY(rec.has_value());
        uikit::VectorAnnotationDoc checkDoc;
        QVERIFY(checkDoc.fromJson(rec->annotationJson));
        QCOMPARE(checkDoc.count(), 2); // Deferred 2nd StepNumber survived >16 eviction!
    }

    // Now modify this record externally in ScreenshotLibraryWindow (add a 3rd Text layer "FromLibrary")
    // while MainWindow is STILL viewing the Timing-B temp screenshot_...png!
    ui::ScreenshotLibraryWindow libWin(&ctx, libDir);
    uikit::VectorAnnotationDoc threeLayerDoc;
    {
        core::ScreenshotLibraryStore store(dbPath);
        QVERIFY(store.open());
        QVERIFY(threeLayerDoc.fromJson(store.recordById(archivedId)->annotationJson));
        uikit::VectorAnnotationItem libTxt;
        libTxt.type = uikit::VectorAnnotationType::Text;
        libTxt.points = {QPoint(20, 80)};
        libTxt.text = QStringLiteral("FromLibrary");
        threeLayerDoc.addItem(libTxt);
    }
    QVERIFY(libWin.applyVectorAnnotationToRecord(archivedId, threeLayerDoc));

    // Wait for MainWindow's queued DocumentSession reload from Timing B Apply to settle before reopening workbench
    QTRY_VERIFY_WITH_TIMEOUT(editSvc->captureSnapshot().isValid(), 5000);

    // Reopen AnnotationDialog on MainWindow: MUST see all 3 layers (including "FromLibrary")!
    int layersAfterLibSync = -1;
    QTimer checkThreeDriver;
    checkThreeDriver.setInterval(15);
    connect(&checkThreeDriver, &QTimer::timeout, &mainWin, [&] {
        auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dlg || dlg->objectName() != QStringLiteral("annotationDialog"))
            return;
        checkThreeDriver.stop();
        if (auto* layerList = dlg->findChild<QListWidget*>(QStringLiteral("anLayerList")))
            layersAfterLibSync = layerList->count();
        dlg->reject(); // Cancel! Temp file is STILL open in MainWindow until navigation.
    });
    checkThreeDriver.start();
    QVERIFY(ctx.commands()->trigger(QStringLiteral("com.janus.annotation.workbench")));
    checkThreeDriver.stop();
    QCOMPARE(layersAfterLibSync, 3);

    // Navigate MainWindow to a different image -> superseded Timing-B temp PNG MUST be reaped!
    const QString otherPng = tempRoot.filePath(QStringLiteral("other_photo.png"));
    QVERIFY(makeRgba8ShadowAndInvisibleCornerImage(64, 48).save(otherPng, "PNG"));
    mainWin.openImage(otherPng);
    QTRY_COMPARE_WITH_TIMEOUT(QDir::cleanPath(ctx.document()->currentPath()),
                              QDir::cleanPath(otherPng), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(QDir(tempShotsDir).entryList(QDir::Files).isEmpty(), 5000);

    // =========================================================================
    // 2. 1-LSB dark-on-dark edit (#1C2430 Cover over #1D2330 dark capture, max delta = 1 LSB)
    //    in UpdatedLocalOnly mode MUST update MainWindow immediately instead of being dropped!
    // =========================================================================
    cfg.set(QStringLiteral("screenshot/library/enabled"), false);

    QVERIFY(ctx.commands()->trigger(QStringLiteral("com.janus.screenshot.capture-region-instant")));
    overlay = nullptr;
    QTRY_VERIFY((overlay = findVisibleCaptureOverlay()) != nullptr);

    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(20, 20));
    QTest::mouseMove(overlay, QPoint(140, 110));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(140, 110));

    // Draw an initial StepNumber at corner (110, 95) [crop-local (90, 75)] so handoff is active,
    // leaving center crop-local (40, 35) untouched dark #1D2330!
    inlineBar = overlay->findChild<uikit::InlineAnnotationBar*>(QStringLiteral("inlineAnnotationBar"));
    QVERIFY(inlineBar != nullptr);
    inlineBar->findChild<QToolButton*>(QStringLiteral("inlineToolStep"))->click();
    QTest::mouseClick(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(110, 95));

    bool oneLsbDriverBusy = false;
    QTimer oneLsbCoverDriver;
    oneLsbCoverDriver.setInterval(15);
    connect(&oneLsbCoverDriver, &QTimer::timeout, &mainWin, [&] {
        if (oneLsbDriverBusy)
            return;
        const QScopedValueRollback busyGuard(oneLsbDriverBusy, true);
        auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dlg || dlg->objectName() != QStringLiteral("annotationDialog"))
            return;
        auto* cv = dlg->findChild<QWidget*>(QStringLiteral("annotationCanvas"));
        if (!cv || cv->width() < 360)
            return;
        oneLsbCoverDriver.stop();
        if (auto* blurTool = dlg->findChild<QToolButton*>(QStringLiteral("anToolBlur")))
            blurTool->click();
        if (auto* coverSeg = dlg->findChild<QPushButton*>(QStringLiteral("anBlurModeCover")))
            coverSeg->click();
        const QPoint a = cv->rect().center() - QPoint(60, 45);
        const QPoint b = cv->rect().center() + QPoint(60, 45);
        const auto sendMouse = [cv](QEvent::Type t, QPoint p, Qt::MouseButton btn, Qt::MouseButtons btns) {
            QMouseEvent ev(t, QPointF(p), QPointF(p), QPointF(cv->mapToGlobal(p)), btn, btns, Qt::NoModifier);
            QCoreApplication::sendEvent(cv, &ev);
        };
        sendMouse(QEvent::MouseButtonPress, a, Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, b, Qt::NoButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, b, Qt::LeftButton, Qt::NoButton);
        if (auto* applyBtn = dlg->findChild<QPushButton*>(QStringLiteral("anApply")))
            applyBtn->click();
        else
            dlg->accept();
    });
    oneLsbCoverDriver.start();
    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(!oneLsbCoverDriver.isActive(), 8000);

    // Center pixel (60, 45) MUST reflect #1C2430 (28, 36, 48), NOT stale #1D2330 (29, 35, 48)!
    QTRY_VERIFY_WITH_TIMEOUT(!editSvc->currentImage().isNull()
                                 && editSvc->currentImage().pixelColor(60, 45) == QColor(0x1C, 0x24, 0x30),
                             5000);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(VectorAnnotationJson, VectorAnnotationJsonTest)
#include "VectorAnnotationJsonTest.moc"
