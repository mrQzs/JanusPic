#include "janus/core/DisplayColor.h"
#include "janus/core/DisplayColorLut3D.h"
#include "janus/core/CoreContext.h"
#include "janus/uikit/DisplayScreenBridge.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/ui/MainWindow.h"
#include <QHash>
#include "ImageView.h"

#include <QtTest>
#include <QCheckBox>
#include <QColorSpace>
#include <QComboBox>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QLabel>
#include <QRgb>
#include <QRgba64>
#include <QTemporaryDir>

#include <cmath>
#include <cstring>

using namespace janus;

namespace {

class MemoryConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& fallback = {}) const override {
        return values.value(key, fallback);
    }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

QString writeBytes(const QTemporaryDir& dir, const QString& name, const QByteArray& bytes) {
    const QString path = dir.filePath(name);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return {};
    if (f.write(bytes) != bytes.size()) return {};
    f.close();
    return path;
}

// Helper to write a minimal valid single-pixel uncompressed OpenEXR file.
QByteArray makeMinimalExr(float r, float g, float b) {
    QByteArray out;
    auto le32 = [&](quint32 v) {
        out.append(char(v & 0xFF)); out.append(char((v >> 8) & 0xFF));
        out.append(char((v >> 16) & 0xFF)); out.append(char((v >> 24) & 0xFF));
    };
    auto le64 = [&](quint64 v) {
        for (int s = 0; s < 64; s += 8) out.append(char((v >> s) & 0xFF));
    };
    auto attr = [&](const char* k, const char* t, const QByteArray& val) {
        out.append(k, qstrlen(k) + 1);
        out.append(t, qstrlen(t) + 1);
        le32(quint32(val.size()));
        out.append(val);
    };
    le32(0x01312F76U);
    le32(2U);
    QByteArray ch;
    for (const char* name : {"B", "G", "R"}) {
        ch.append(name, 2);
        ch.append(QByteArray("\x02\x00\x00\x00\x00\x00\x00\x00\x01\x00\x00\x00\x01\x00\x00\x00", 16));
    }
    ch.append('\0');
    attr("channels", "chlist", ch);
    attr("compression", "compression", QByteArray(1, '\0'));
    QByteArray box(16, '\0'); // 1x1 (0,0)-(0,0)
    attr("dataWindow", "box2i", box);
    attr("displayWindow", "box2i", box);
    out.append('\0');
    const quint64 chunkOffset = quint64(out.size()) + 8ULL;
    le64(chunkOffset);
    le32(0);  // y=0
    le32(12); // 3 floats
    auto putF = [&](float v) {
        quint32 bits = 0;
        std::memcpy(&bits, &v, 4);
        le32(bits);
    };
    putF(b); putF(g); putF(r);
    return out;
}

}  // namespace

class DisplayColorTest final : public QObject {
    Q_OBJECT
private slots:
    void hdrInspectionDistinguishesTrueHdrFrom16BitSdr();
    void monitorIccProfileValidationAndNegativeFallbacks();
    void singlePassDisplayTransformAndNoDoubleConversion();
    void pqAndHlgControlledSdrToneMapping();
    void mainWindowStatusBarAndSettingsIntegration();
    void displayProfileUpdateSharesZeroCopyBitsWhenIdentity();
    void crossPlatformHdrRejectionAndCowGuard();
    void lut3dMatchesCpuDisplayPipelineAndCaches();
};

void DisplayColorTest::hdrInspectionDistinguishesTrueHdrFrom16BitSdr() {
    // R29 invariant: plain 8-bit and 16-bit SDR containers MUST NOT be reported as HDR.
    QImage sdr8(4, 4, QImage::Format_ARGB32);
    sdr8.setColorSpace(QColorSpace::SRgb);
    QCOMPARE(core::inspectHdrImage(sdr8).transfer, core::HdrTransfer::Sdr);
    QVERIFY(!core::inspectHdrImage(sdr8).isHdr());

    QImage sdr16(4, 4, QImage::Format_RGBA64);
    sdr16.setColorSpace(QColorSpace::SRgb);
    QCOMPARE(core::inspectHdrImage(sdr16).transfer, core::HdrTransfer::Sdr);
    QVERIFY(!core::inspectHdrImage(sdr16).isHdr());

    QImage sdr16P3(4, 4, QImage::Format_RGBA64);
    sdr16P3.setColorSpace(QColorSpace::DisplayP3);
    QCOMPARE(core::inspectHdrImage(sdr16P3).transfer, core::HdrTransfer::Sdr);

    QImage gray16(4, 4, QImage::Format_Grayscale16);
    QCOMPARE(core::inspectHdrImage(gray16).transfer, core::HdrTransfer::Sdr);

    // True HDR formats: ST 2084 PQ, ARIB HLG, and linear floating-point.
    QImage pq16(4, 4, QImage::Format_RGBA64);
    pq16.setColorSpace(QColorSpace::Bt2100Pq);
    QCOMPARE(core::inspectHdrImage(pq16).transfer, core::HdrTransfer::Pq);
    QVERIFY(core::inspectHdrImage(pq16).isHdr());

    QImage hlg16(4, 4, QImage::Format_RGBA64);
    hlg16.setColorSpace(QColorSpace::Bt2100Hlg);
    QCOMPARE(core::inspectHdrImage(hlg16).transfer, core::HdrTransfer::Hlg);
    QVERIFY(core::inspectHdrImage(hlg16).isHdr());

    QImage floatHdr(4, 4, QImage::Format_RGBA32FPx4);
    QCOMPARE(core::inspectHdrImage(floatHdr).transfer, core::HdrTransfer::LinearFloat);
    QVERIFY(core::inspectHdrImage(floatHdr).isHdr());
}

void DisplayColorTest::monitorIccProfileValidationAndNegativeFallbacks() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());

    // Valid Display P3 ICC profile
    const QByteArray p3Bytes = QColorSpace(QColorSpace::DisplayP3).iccProfile();
    QVERIFY(!p3Bytes.isEmpty());
    const QString p3Path = writeBytes(temp, QStringLiteral("display-p3.icc"), p3Bytes);
    const auto p3Info = core::loadDisplayProfileFromFile(p3Path, QStringLiteral("DISPLAY1"));
    QVERIFY(p3Info.customIcc);
    QVERIFY(!p3Info.fallback);
    QVERIFY(p3Info.fallbackReason.isEmpty());
    QVERIFY(p3Info.colorSpace.isValid());
    QCOMPARE(p3Info.screenName, QStringLiteral("DISPLAY1"));

    // Valid sRGB ICC profile (not custom)
    const QString srgbPath = writeBytes(temp, QStringLiteral("srgb.icc"),
                                        QColorSpace(QColorSpace::SRgb).iccProfile());
    const auto srgbInfo = core::loadDisplayProfileFromFile(srgbPath);
    QVERIFY(!srgbInfo.customIcc);
    QVERIFY(!srgbInfo.fallback);

    // Negative 1: Missing ICC file -> explicit sRGB fallback
    const auto missingInfo = core::loadDisplayProfileFromFile(temp.filePath(QStringLiteral("nope.icc")));
    QVERIFY(missingInfo.fallback);
    QVERIFY(!missingInfo.customIcc);
    QVERIFY(!missingInfo.fallbackReason.isEmpty());
    QCOMPARE(missingInfo.colorSpace, QColorSpace(QColorSpace::SRgb));

    // Negative 2: Corrupt ICC file -> explicit sRGB fallback
    const QString badPath = writeBytes(temp, QStringLiteral("corrupt.icc"), QByteArray("not-an-icc-profile"));
    const auto badInfo = core::loadDisplayProfileFromFile(badPath);
    QVERIFY(badInfo.fallback);
    QVERIFY(!badInfo.fallbackReason.isEmpty());
    QCOMPARE(badInfo.colorSpace, QColorSpace(QColorSpace::SRgb));

    // Negative 3: Non-RGB (Grayscale) ICC profile -> rejected with explicit fallback
    QColorSpace grayCs(QPointF(0.3127, 0.3290), QColorSpace::TransferFunction::SRgb);
    const QByteArray grayIcc = grayCs.iccProfile();
    if (!grayIcc.isEmpty()) {
        const QString grayPath = writeBytes(temp, QStringLiteral("gray.icc"), grayIcc);
        const auto grayInfo = core::loadDisplayProfileFromFile(grayPath);
        QVERIFY(grayInfo.fallback);
        QVERIFY(!grayInfo.fallbackReason.isEmpty());
    }

    // Empty screen name returns clean default sRGB without fallback error.
    const auto emptyScreen = core::detectMonitorProfile(QString());
    QVERIFY(!emptyScreen.fallback);
    QVERIFY(!emptyScreen.customIcc);
    QCOMPARE(emptyScreen.description, QStringLiteral("sRGB"));
}

void DisplayColorTest::singlePassDisplayTransformAndNoDoubleConversion() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString p3Path = writeBytes(temp, QStringLiteral("p3.icc"),
                                      QColorSpace(QColorSpace::DisplayP3).iccProfile());
    const QString adobePath = writeBytes(temp, QStringLiteral("adobe.icc"),
                                         QColorSpace(QColorSpace::AdobeRgb).iccProfile());
    const auto p3Mon = core::loadDisplayProfileFromFile(p3Path);
    const auto adobeMon = core::loadDisplayProfileFromFile(adobePath);
    const auto srgbMon = core::detectMonitorProfile(QString());
    QVERIFY(p3Mon.customIcc && adobeMon.customIcc);

    QImage srgbRed(4, 4, QImage::Format_ARGB32);
    srgbRed.fill(QColor(255, 0, 0, 255));
    srgbRed.setColorSpace(QColorSpace::SRgb);

    // On a Display P3 monitor, sRGB primary red (255,0,0) maps to a smaller red & positive green inside P3 gamut.
    core::DisplayColorSettings onSettings{true, true, core::ToneMapMode::Aces};
    const QImage onP3 = core::convertImageForDisplay(srgbRed, p3Mon, onSettings);
    QVERIFY(qRed(onP3.pixel(0, 0)) < 250);
    QVERIFY(qGreen(onP3.pixel(0, 0)) > 20);
    // Source remains strictly untouched.
    QCOMPARE(srgbRed.pixelColor(0, 0), QColor(255, 0, 0, 255));

    // Disabling ICC management bypasses the monitor transform cleanly.
    core::DisplayColorSettings offSettings{false, true, core::ToneMapMode::Aces};
    const QImage bypassed = core::convertImageForDisplay(srgbRed, p3Mon, offSettings);
    QCOMPARE(bypassed.pixelColor(0, 0), QColor(255, 0, 0, 255));

    // Zero-copy COW invariant: untagged 8-bit SDR on an sRGB monitor must not detach storage
    // (PyramidRenderer relies on raw.constBits() == display.constBits() to stay within tile budget).
    QImage untaggedTile(16, 16, QImage::Format_ARGB32_Premultiplied);
    untaggedTile.fill(QColor(255, 0, 0, 255));
    const QImage srgbNoop = core::convertImageForDisplay(untaggedTile, srgbMon, onSettings);
    QCOMPARE(srgbNoop.constBits(), untaggedTile.constBits());
    const QImage untaggedOnP3 = core::convertImageForDisplay(untaggedTile, p3Mon, onSettings);
    QVERIFY(qRed(untaggedOnP3.pixel(0, 0)) < 250);
    QVERIFY(qGreen(untaggedOnP3.pixel(0, 0)) > 20);

    // ImageView multi-monitor switching never double-converts: sRGB -> P3 -> Adobe -> P3 == first P3.
    ui::ImageView view;
    view.setDisplayColorSettings(onSettings);
    view.setImage(srgbRed);
    view.setDisplayColorProfile(p3Mon);
    const QRgb firstP3 = view.displayedImageForTest().pixel(0, 0);
    QCOMPARE(firstP3, onP3.pixel(0, 0));

    view.setDisplayColorProfile(adobeMon);
    const QRgb onAdobe = view.displayedImageForTest().pixel(0, 0);
    QVERIFY(onAdobe != firstP3);

    view.setDisplayColorProfile(srgbMon);
    QCOMPARE(view.displayedImageForTest().pixel(0, 0), qRgba(255, 0, 0, 255));

    view.setDisplayColorProfile(p3Mon);
    QCOMPARE(view.displayedImageForTest().pixel(0, 0), firstP3);
    QCOMPARE(view.currentSourceImage().pixelColor(0, 0), QColor(255, 0, 0, 255));
}

void DisplayColorTest::pqAndHlgControlledSdrToneMapping() {
    const auto srgbMon = core::detectMonitorProfile(QString());

    // PQ (ST 2084): ~0.58 code ≈ 203 nits (SDR white), ~0.75 code ≈ 1000 nits, ~0.90 code ≈ 4000 nits.
    QImage pq(3, 1, QImage::Format_RGBA64);
    pq.setColorSpace(QColorSpace::Bt2100Pq);
    auto* prow = reinterpret_cast<QRgba64*>(pq.scanLine(0));
    prow[0] = qRgba64(quint16(0.58 * 65535), quint16(0.58 * 65535), quint16(0.58 * 65535), 65535);
    prow[1] = qRgba64(quint16(0.75 * 65535), quint16(0.75 * 65535), quint16(0.75 * 65535), 65535);
    prow[2] = qRgba64(quint16(0.90 * 65535), quint16(0.90 * 65535), quint16(0.90 * 65535), 65535);

    const QImage pqMapped = core::convertImageForDisplay(
        pq, srgbMon, {true, true, core::ToneMapMode::Reinhard});
    QVERIFY(qRed(pqMapped.pixel(1, 0)) > qRed(pqMapped.pixel(0, 0)));
    QVERIFY(qRed(pqMapped.pixel(2, 0)) > qRed(pqMapped.pixel(1, 0)));

    // Tone mapping OFF clips super-white highlights at 255.
    const QImage pqUnmapped = core::convertImageForDisplay(
        pq, srgbMon, {true, false, core::ToneMapMode::Reinhard});
    QCOMPARE(qRed(pqUnmapped.pixel(1, 0)), 255);
    QCOMPARE(qRed(pqUnmapped.pixel(2, 0)), 255);

    // HLG (ARIB STD-B67): 0.5, 0.75, 0.95 monotonically ordered under tone mapping.
    QImage hlg(3, 1, QImage::Format_RGBA64);
    hlg.setColorSpace(QColorSpace::Bt2100Hlg);
    auto* hrow = reinterpret_cast<QRgba64*>(hlg.scanLine(0));
    hrow[0] = qRgba64(quint16(0.50 * 65535), quint16(0.50 * 65535), quint16(0.50 * 65535), 65535);
    hrow[1] = qRgba64(quint16(0.75 * 65535), quint16(0.75 * 65535), quint16(0.75 * 65535), 65535);
    hrow[2] = qRgba64(quint16(0.95 * 65535), quint16(0.95 * 65535), quint16(0.95 * 65535), 65535);

    const QImage hlgMapped = core::convertImageForDisplay(
        hlg, srgbMon, {true, true, core::ToneMapMode::Aces});
    QVERIFY(qRed(hlgMapped.pixel(1, 0)) > qRed(hlgMapped.pixel(0, 0)));
    QVERIFY(qRed(hlgMapped.pixel(2, 0)) > qRed(hlgMapped.pixel(1, 0)));
}

void DisplayColorTest::mainWindowStatusBarAndSettingsIntegration() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());

    QImage sdr16(4, 4, QImage::Format_RGBA64);
    sdr16.fill(QColor(255, 0, 0));
    sdr16.setColorSpace(QColorSpace::SRgb);
    const QString sdr16Path = temp.filePath(QStringLiteral("sdr16.png"));
    QVERIFY(sdr16.save(sdr16Path));

    const QString exrPath = writeBytes(temp, QStringLiteral("hdr.exr"), makeMinimalExr(3.0f, 0.5f, 0.2f));
    const QString p3Path = writeBytes(temp, QStringLiteral("p3.icc"),
                                      QColorSpace(QColorSpace::DisplayP3).iccProfile());
    const auto p3Mon = core::loadDisplayProfileFromFile(p3Path);
    const auto badMon = core::loadDisplayProfileFromFile(temp.filePath(QStringLiteral("bad.icc")));
    const auto srgbMon = core::detectMonitorProfile(QString());

    MemoryConfig cfg;
    cfg.set(QStringLiteral("ui/usageModeOnboardingDone"), true);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.setDisplayProfileForTest(srgbMon);

    auto* sbColor = window.findChild<QLabel*>(QStringLiteral("sbColorInfo"));
    auto* view = window.findChild<ui::ImageView*>();
    QVERIFY(sbColor && view);

    // 1. 16-bit SDR PNG -> status bar shows sRGB, NEVER "HDR".
    window.openImage(sdr16Path);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), sdr16Path, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!sbColor->isHidden() && !sbColor->text().isEmpty(), 2000);
    QVERIFY(!sbColor->text().contains(QStringLiteral("HDR")));
    QCOMPARE(sbColor->text(), QStringLiteral("sRGB"));

    // 2. Switch to Display P3 monitor ICC -> status bar shows ICC badge & canvas pixels update.
    window.setDisplayProfileForTest(p3Mon);
    QVERIFY(sbColor->text().startsWith(QStringLiteral("ICC: ")));
    QVERIFY(qRed(view->displayedImageForTest().pixel(0, 0)) < 250);

    // 3. Invalid monitor ICC fallback -> status bar reports sRGB fallback.
    window.setDisplayProfileForTest(badMon);
    QVERIFY(sbColor->text().contains(QStringLiteral("回退")));
    QVERIFY(!sbColor->toolTip().isEmpty());
    QCOMPARE(view->displayedImageForTest().pixelColor(0, 0), QColor(255, 0, 0, 255));

    // 4. Open true HDR EXR -> status bar shows HDR -> SDR, toggling hdrToneMap updates both badge & pixels.
    window.setDisplayProfileForTest(srgbMon);
    window.openImage(exrPath);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), exrPath, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(sbColor->text().contains(QStringLiteral("HDR")), 2000);
    QVERIFY(sbColor->text().contains(QStringLiteral("SDR")));
    const int mappedR = qRed(view->displayedImageForTest().pixel(0, 0));

    cfg.set(QStringLiteral("ui/display/hdrToneMap"), false);
    window.applyDisplayColorConfigForTest();
    QVERIFY(sbColor->text().contains(QStringLiteral("HDR")));
    QVERIFY(!sbColor->text().contains(QStringLiteral("SDR")));
    QCOMPARE(qRed(view->displayedImageForTest().pixel(0, 0)), 255);
    QVERIFY(mappedR < 255);

    // 5. Regression: Display-P3 HLG preserves P3 primaries vs sRGB stamp (distinct color output).
    QImage p3Hlg(1, 1, QImage::Format_RGBA64);
    p3Hlg.setColorSpace(QColorSpace(QColorSpace::Primaries::DciP3D65, QColorSpace::TransferFunction::Hlg));
    reinterpret_cast<QRgba64*>(p3Hlg.scanLine(0))[0] = qRgba64(45000, 12000, 12000, 65535);
    QImage srgbHlg = p3Hlg;
    srgbHlg.setColorSpace(QColorSpace(QColorSpace::Primaries::SRgb, QColorSpace::TransferFunction::Hlg));
    const QImage p3Out = core::convertImageForDisplay(p3Hlg, srgbMon, {true, true, core::ToneMapMode::Aces});
    const QImage srgbOut = core::convertImageForDisplay(srgbHlg, srgbMon, {true, true, core::ToneMapMode::Aces});
    QVERIFY(p3Out.pixel(0, 0) != srgbOut.pixel(0, 0));

    // 6. Regression: pyramid-backed (>=16 MP) image must NOT allocate a full-size raster pixmap
    //    when switching display ICC profiles!
    QImage bigSdr(4096, 4096, QImage::Format_ARGB32);
    bigSdr.fill(QColor(255, 0, 0));
    bigSdr.setColorSpace(QColorSpace::SRgb);
    ui::ImageView pyrView;
    pyrView.setImage(bigSdr);
    QVERIFY(pyrView.hasPyramid());
    QVERIFY(!pyrView.rasterPixmapAllocatedForTest());
    pyrView.setDisplayColorProfile(p3Mon);
    QVERIFY(!pyrView.rasterPixmapAllocatedForTest());
    pyrView.setDisplayColorSettings({false, true, core::ToneMapMode::Aces});
    QVERIFY(!pyrView.rasterPixmapAllocatedForTest());

    // 7. Regression: QScreen* overload of detectMonitorProfile runs safely on primary screen.
    const auto primaryMon = core::detectMonitorProfile(
        uikit::DisplayScreenBridge::fromQScreen(QGuiApplication::primaryScreen()));
    QVERIFY(primaryMon.colorSpace.isValid());
}

void DisplayColorTest::displayProfileUpdateSharesZeroCopyBitsWhenIdentity() {
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString p3Path = writeBytes(temp, QStringLiteral("p3.icc"),
                                      QColorSpace(QColorSpace::DisplayP3).iccProfile());
    const auto p3Mon = core::loadDisplayProfileFromFile(p3Path);
    const auto srgbMon = core::detectMonitorProfile(QString());

    QImage src(64, 48, QImage::Format_ARGB32_Premultiplied);
    src.fill(QColor(220, 40, 40));
    src.setColorSpace(QColorSpace::SRgb);
    const uchar* const rawBits = src.constBits();

    const auto settings = core::DisplayColorSettings{true, true, core::ToneMapMode::Aces};
    const QImage passthrough = core::convertImageForDisplay(src, srgbMon, settings);
    QCOMPARE(passthrough.constBits(), rawBits);

    ui::ImageView view;
    view.setDisplayColorSettings(settings);
    view.setDisplayColorProfile(srgbMon);
    view.setImage(src);

    QCOMPARE(view.currentSourceImage().constBits(), rawBits);
    QCOMPARE(view.displayedImageForTest().pixelColor(0, 0), QColor(220, 40, 40));

    view.setDisplayColorProfile(p3Mon);
    QVERIFY(qRed(view.displayedImageForTest().pixel(0, 0)) < 220);

    view.setDisplayColorProfile(srgbMon);
    QCOMPARE(view.displayedImageForTest().pixelColor(0, 0), QColor(220, 40, 40));
    QCOMPARE(view.currentSourceImage().constBits(), rawBits);
}

void DisplayColorTest::crossPlatformHdrRejectionAndCowGuard() {
    // 1. Malformed, empty, and oversized ICC byte arrays are safely rejected.
    const auto emptyInfo = core::loadDisplayProfileFromBytes(QByteArray(), QStringLiteral("TEST"));
    QVERIFY(emptyInfo.fallback);
    QVERIFY(!emptyInfo.customIcc);
    QCOMPARE(emptyInfo.colorSpace, QColorSpace(QColorSpace::SRgb));

    const auto badInfo = core::loadDisplayProfileFromBytes(QByteArray("corrupt-icc-bytes"), QStringLiteral("TEST"));
    QVERIFY(badInfo.fallback);
    QVERIFY(!badInfo.customIcc);
    QCOMPARE(badInfo.colorSpace, QColorSpace(QColorSpace::SRgb));

    const QByteArray oversized(16 * 1024 * 1024 + 16, '\0');
    const auto oversizedInfo = core::loadDisplayProfileFromBytes(oversized, QStringLiteral("TEST"));
    QVERIFY(oversizedInfo.fallback);
    QVERIFY(!oversizedInfo.customIcc);
    QCOMPARE(oversizedInfo.colorSpace, QColorSpace(QColorSpace::SRgb));

    // 2. Untagged 8-bit image on clean sRGB monitor retains zero-copy COW storage.
    const auto srgbMon = core::detectMonitorProfile(QString());
    QImage untagged(32, 24, QImage::Format_ARGB32_Premultiplied);
    untagged.fill(QColor(64, 128, 192, 255));
    const uchar* const rawBits = untagged.constBits();
    const QImage outSdr = core::convertImageForDisplay(
        untagged, srgbMon, core::DisplayColorSettings{true, true, core::ToneMapMode::Aces});
    QCOMPARE(outSdr.constBits(), rawBits);

    // 3. Linear float EXR tone mapping works identically across platforms.
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QByteArray exrBytes = makeMinimalExr(2.0f, 0.5f, 0.25f);
    QImage floatImg(1, 1, QImage::Format_RGBA32FPx4);
    auto* px = reinterpret_cast<float*>(floatImg.scanLine(0));
    px[0] = 2.0f; px[1] = 0.5f; px[2] = 0.25f; px[3] = 1.0f;
    QCOMPARE(core::inspectHdrImage(floatImg).transfer, core::HdrTransfer::LinearFloat);
    for (const auto mode : {core::ToneMapMode::Aces, core::ToneMapMode::Reinhard, core::ToneMapMode::Linear}) {
        const QImage mapped = core::convertImageForDisplay(
            floatImg, srgbMon, core::DisplayColorSettings{true, true, mode});
        QCOMPARE(mapped.size(), QSize(1, 1));
        QCOMPARE(mapped.depth(), 32);
        const QRgb c = mapped.pixel(0, 0);
        QVERIFY(qRed(c) > qGreen(c));
        QVERIFY(qGreen(c) > qBlue(c));
    }
    Q_UNUSED(exrBytes);
}

void DisplayColorTest::lut3dMatchesCpuDisplayPipelineAndCaches() {
    const auto srgbMon = core::detectMonitorProfile(QString());
    const auto p3Mon = core::loadDisplayProfileFromBytes(
        QColorSpace(QColorSpace::DisplayP3).iccProfile(), QStringLiteral("P3"));
    QVERIFY(!p3Mon.fallback && p3Mon.customIcc);
    const core::DisplayColorSettings onSettings{true, true, core::ToneMapMode::Aces};

    // Identity sRGB -> sRGB allocates 0 bytes and marks isIdentity=true.
    const auto ident = core::bakeDisplayColorLut3D(
        QColorSpace(QColorSpace::SRgb), core::HdrTransfer::Sdr, onSettings, srgbMon);
    QVERIFY(ident.isIdentity);
    QVERIFY(ident.rgba16fBytes.isEmpty());

    // sRGB -> DisplayP3 monitor ICC bakes 1155x33 RGBA16F strip and caches deterministically.
    const auto p3Lut = core::bakeDisplayColorLut3D(
        QColorSpace(QColorSpace::SRgb), core::HdrTransfer::Sdr, onSettings, p3Mon);
    QVERIFY(!p3Lut.isIdentity);
    QCOMPARE(p3Lut.stripTextureSize(), QSize(1155, 33));
    QCOMPARE(p3Lut.rgba16fBytes.size(), 1155 * 33 * 8);
    const auto p3LutCached = core::bakeDisplayColorLut3D(
        QColorSpace(QColorSpace::SRgb), core::HdrTransfer::Sdr, onSettings, p3Mon);
    QCOMPARE(p3LutCached.cacheToken, p3Lut.cacheToken);
    QCOMPARE(p3LutCached.rgba16fBytes.constData(), p3Lut.rgba16fBytes.constData());

    // Trilinear evaluation agrees closely with CPU convertImageForDisplay across gamut samples.
    const QColor samples[] = {
        QColor(255, 0, 0), QColor(0, 230, 60), QColor(20, 80, 245),
        QColor(180, 110, 65), QColor(240, 240, 240)
    };
    for (const QColor& c : samples) {
        QImage px(1, 1, QImage::Format_RGBA64);
        px.setColorSpace(QColorSpace::SRgb);
        px.setPixelColor(0, 0, c);
        const QColor cpuCol = core::convertImageForDisplay(px, p3Mon, onSettings).pixelColor(0, 0);
        float lr = 0.0f, lg = 0.0f, lb = 0.0f;
        core::evalDisplayLut3DTrilinear(p3Lut, float(c.redF()), float(c.greenF()), float(c.blueF()),
                                        &lr, &lg, &lb);
        QVERIFY(std::abs(int(std::lround(lr * 255.0f)) - cpuCol.red()) <= 2);
        QVERIFY(std::abs(int(std::lround(lg * 255.0f)) - cpuCol.green()) <= 2);
        QVERIFY(std::abs(int(std::lround(lb * 255.0f)) - cpuCol.blue()) <= 2);
    }

    // HDR PQ -> sRGB 3D LUT matches CPU tone-mapped PQ monotonically.
    const auto pqLut = core::bakeDisplayColorLut3D(
        QColorSpace(QColorSpace::Bt2100Pq), core::HdrTransfer::Pq, onSettings, srgbMon);
    QVERIFY(!pqLut.isIdentity);
    float rLow = 0.0f, rMid = 0.0f, rHigh = 0.0f, dummy = 0.0f;
    core::evalDisplayLut3DTrilinear(pqLut, 0.55f, 0.55f, 0.55f, &rLow, &dummy, &dummy);
    core::evalDisplayLut3DTrilinear(pqLut, 0.72f, 0.72f, 0.72f, &rMid, &dummy, &dummy);
    core::evalDisplayLut3DTrilinear(pqLut, 0.90f, 0.90f, 0.90f, &rHigh, &dummy, &dummy);
    QVERIFY(rMid > rLow && rHigh > rMid);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(DisplayColor, DisplayColorTest)
#include "DisplayColorTest.moc"
