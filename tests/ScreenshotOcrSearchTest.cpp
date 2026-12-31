#include "QrCodeEngine.h"
#include "ScreenshotCapture.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/ScopedContextFactory.h"
#include "janus/core/ScreenshotLibraryStore.h"
#include "janus/plugin/IOcrService.h"
#include "janus/plugin/IQrCodeService.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/MainWindow.h"
#include "janus/ui/ScreenshotLibraryWindow.h"
#include "janus/uikit/InlineAnnotationBar.h"
#include "janus/uikit/ScreenshotPostPipeline.h"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFont>
#include <QImage>
#include <QLineEdit>
#include <QPainter>
#include <QPolygonF>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <QToolButton>
#include <QWidget>
#include <QtTest>

#include <atomic>

using namespace janus;

namespace {

// Deterministic offline IOcrService fake for cross-platform CI (where Windows OCR language packs
// may not be installed on headless runners) while testing the exact real IOcrService contract.
class DeterministicOcrService final : public plugin::IOcrService {
public:
    QVector<plugin::OcrRecognizedLine> configuredLines;
    QString                            configuredText;
    QString                            simulatedError;
    mutable std::atomic<int>           recognizeCalls{0};

    QVector<plugin::OcrLanguageInfo> availableLanguages() const override {
        return {{QStringLiteral("zh-Hans"), QStringLiteral("Chinese (Simplified)")},
                {QStringLiteral("en-US"),   QStringLiteral("English")}};
    }

    plugin::OcrServiceResult recognize(const QImage& image,
                                       const QString& /*languageTag*/,
                                       const std::atomic_bool* cancel) const override {
        recognizeCalls.fetch_add(1, std::memory_order_relaxed);
        plugin::OcrServiceResult res;
        if (cancel && cancel->load(std::memory_order_acquire)) {
            res.cancelled = true;
            return res;
        }
        if (image.isNull()) {
            res.error = QStringLiteral("Input image is empty.");
            return res;
        }
        if (!simulatedError.isEmpty()) {
            res.error = simulatedError;
            return res;
        }
        res.lines = configuredLines;
        res.text  = configuredText;
        return res;
    }
};

QWidget* findVisibleScreenshotOverlay() {
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (w && w->isVisible() && w->objectName() == QStringLiteral("screenshotCaptureOverlay"))
            return w;
    }
    return nullptr;
}

}  // namespace

class ScreenshotOcrSearchTest final : public QObject {
    Q_OBJECT

private slots:
    void lazyServiceMaterializationDefersDllUntilFirstServiceRequest();
    void endToEndAsyncOcrAndQrFts5SearchCjkEnglishAndSpecialChars();
    void overlayInstantOcrBoxSelectAndQrClickCopiesToClipboard();
    void ocrServiceFailureIsolatesCleanlyWithoutBreakingArchival();
    void multiTileTallScrollOcrAndQrPartitionWithoutDuplicateSeamLinesAndShutdownSafe();
};

void ScreenshotOcrSearchTest::lazyServiceMaterializationDefersDllUntilFirstServiceRequest() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("ScreenshotLazyOcrQr"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"), tempDir.filePath(QStringLiteral("fav.db")));
    cfg.set(QStringLiteral("screenshot/library/dir"), tempDir.filePath(QStringLiteral("shots")));
    cfg.sync();

    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    core::ScopedContextFactory scopedFactory;

    // MainWindow registers IImageEditUiService required by ocr / qrcode manifests.
    ui::MainWindow window(&ctx);

    plugin::PluginManager plugins(&ctx, &cfg);
    plugins.setScopedContextFactory(&scopedFactory);
    const QString pluginsDir = QDir(QCoreApplication::applicationDirPath())
                                   .absoluteFilePath(QStringLiteral("plugins"));
    plugins.scan(pluginsDir);
    QVERIFY(plugins.loadAll() >= 2);

    // Cold-startup redline: neither com.janus.ocr nor com.janus.qrcode is loaded at startup!
    QVERIFY(!plugins.isPluginMaterialized(QStringLiteral("com.janus.ocr")));
    QVERIFY(!plugins.isPluginMaterialized(QStringLiteral("com.janus.qrcode")));

    // 1. Requesting IQrCodeService materializes ONLY com.janus.qrcode (com.janus.ocr stays unloaded!)
    auto* qrSvc = ctx.services()->get<plugin::IQrCodeService>();
    QVERIFY(qrSvc != nullptr);
    QVERIFY(plugins.isPluginMaterialized(QStringLiteral("com.janus.qrcode")));
    QVERIFY(!plugins.isPluginMaterialized(QStringLiteral("com.janus.ocr")));

    // Verify real quirc decoding + negative boundary / cooperative cancel through IQrCodeService
    const QString qrUrl = QStringLiteral("https://januspic.com/m3/lazy-qr-service");
    const QImage qrImg = qrcode::QrCodeEngine::generate(qrUrl, qrcode::ErrorCorrection::Medium, 240);
    QVERIFY(!qrImg.isNull());

    const auto qrDecoded = qrSvc->decode(qrImg);
    QVERIFY(qrDecoded.ok());
    QCOMPARE(qrDecoded.codes.size(), 1);
    QCOMPARE(qrDecoded.codes.first().text, qrUrl);

    QVERIFY(!qrSvc->decode(QImage{}).ok());
    std::atomic_bool cancelledFlag{true};
    QVERIFY(qrSvc->decode(qrImg, &cancelledFlag).codes.isEmpty());

    // 2. Requesting IOcrService materializes com.janus.ocr on demand
    auto* ocrSvc = ctx.services()->get<plugin::IOcrService>();
    QVERIFY(ocrSvc != nullptr);
    QVERIFY(plugins.isPluginMaterialized(QStringLiteral("com.janus.ocr")));

    // Negative boundary & cooperative cancel contract on real IOcrService
    const auto nullOcr = ocrSvc->recognize(QImage{});
    QVERIFY(!nullOcr.ok());
    const auto cancelledOcr = ocrSvc->recognize(qrImg, {}, &cancelledFlag);
    QVERIFY(cancelledOcr.cancelled);
    QVERIFY(!cancelledOcr.ok());

    plugins.unloadAll();
}

void ScreenshotOcrSearchTest::endToEndAsyncOcrAndQrFts5SearchCjkEnglishAndSpecialChars() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString libRoot = tempDir.filePath(QStringLiteral("Library"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("ScreenshotOcrFts5"));
    cfg.set(QStringLiteral("screenshot/library/dir"), libRoot);
    cfg.set(QStringLiteral("screenshot/library/enabled"), true);
    cfg.set(QStringLiteral("screenshot/library/autoOcrIndex"), true);
    cfg.sync();

    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    core::ScopedContextFactory scopedFactory;
    ui::MainWindow hostWin(&ctx);

    plugin::PluginManager plugins(&ctx, &cfg);
    plugins.setScopedContextFactory(&scopedFactory);
    plugins.scan(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);

    // Override IOcrService with deterministic bilingual output while letting real lazy IQrCodeService run!
    DeterministicOcrService deterministicOcr;
    ctx.services()->registerService<plugin::IOcrService>(&deterministicOcr);

    ui::ScreenshotLibraryWindow libWin(&ctx, libRoot);
    libWin.setSkipConfirmForTest(true);
    libWin.show();
    QVERIFY(QTest::qWaitForWindowExposed(&libWin));

    uikit::ScreenshotPostPipeline pipeline(&ctx);
    QSignalSpy ocrSpy(&pipeline, &uikit::ScreenshotPostPipeline::ocrIndexed);

    // Shot #1: Bilingual CJK + English gateway error + embedded real QR code
    const QString shot1OcrText = QString::fromUtf8("支付网关超时异常 ERR_GATEWAY_504 订单号 #20261230");
    const QString shot1QrUrl   = QStringLiteral("https://januspic.com/trace/tx-9981");
    deterministicOcr.configuredText = shot1OcrText;
    deterministicOcr.configuredLines = {
        {shot1OcrText, QRectF(12, 16, 260, 28), {{shot1OcrText, QRectF(12, 16, 260, 28)}}}
    };

    QImage shot1Canvas(360, 320, QImage::Format_RGBA8888);
    shot1Canvas.fill(Qt::white);
    {
        const QImage qr = qrcode::QrCodeEngine::generate(shot1QrUrl, qrcode::ErrorCorrection::Medium, 220);
        QPainter p(&shot1Canvas);
        p.drawImage(QPoint(70, 80), qr);
    }

    uikit::ScreenshotArchiveMetadata meta1;
    meta1.sourceApp   = QStringLiteral("Chrome");
    meta1.windowTitle = QString::fromUtf8("结算中心控制台");
    QVERIFY(pipeline.submit(shot1Canvas, shot1Canvas, meta1, /*copyToClipboard=*/false, /*archiveToLibrary=*/true) > 0);
    pipeline.waitForIdle();
    QTRY_COMPARE_WITH_TIMEOUT(ocrSpy.count(), 1, 5000);

    // Shot #2: Distinct content to verify selective precision (zero false positives)
    const QString shot2OcrText = QString::fromUtf8("编译构建完成 All 350 CTest suites green");
    deterministicOcr.configuredText = shot2OcrText;
    deterministicOcr.configuredLines = {
        {shot2OcrText, QRectF(10, 10, 240, 24), {{shot2OcrText, QRectF(10, 10, 240, 24)}}}
    };

    QImage shot2Canvas(320, 200, QImage::Format_RGBA8888);
    shot2Canvas.fill(QColor(24, 28, 34, 255));
    uikit::ScreenshotArchiveMetadata meta2;
    meta2.sourceApp   = QStringLiteral("Code.exe");
    meta2.windowTitle = QStringLiteral("CMake Build Output");
    QVERIFY(pipeline.submit(shot2Canvas, shot2Canvas, meta2, /*copyToClipboard=*/false, /*archiveToLibrary=*/true) > 0);
    pipeline.waitForIdle();
    QTRY_COMPARE_WITH_TIMEOUT(ocrSpy.count(), 2, 5000);

    // Verify lazy IQrCodeService was materialized automatically by background post-pipeline!
    QVERIFY(plugins.isPluginMaterialized(QStringLiteral("com.janus.qrcode")));

    // Verify SQLite + FTS5 query precision across CJK, English, cross-field tokens, QR URL, and special syntax chars
    const QString dbPath = core::ScreenshotLibraryStore::defaultDatabasePath(libRoot);
    core::ScreenshotLibraryStore store(dbPath);
    QVERIFY(store.open());

    {
        core::ScreenshotQueryFilter f;
        f.queryText = QString::fromUtf8("Chrome 网关超时 ERR_GATEWAY_504");
        const auto hits = store.queryRecords(f);
        QCOMPARE(hits.size(), 1);
        QVERIFY(hits.first().ocrText.contains(QStringLiteral("ERR_GATEWAY_504")));
        QVERIFY(hits.first().ocrText.contains(shot1QrUrl));
    }
    {
        core::ScreenshotQueryFilter f;
        f.queryText = QStringLiteral("tx-9981");
        const auto hits = store.queryRecords(f);
        QCOMPARE(hits.size(), 1);
        QCOMPARE(hits.first().sourceApp, QStringLiteral("Chrome"));
    }
    {
        // Special FTS5 / SQL LIKE metacharacters must never cause SQL syntax errors
        core::ScreenshotQueryFilter f;
        f.queryText = QStringLiteral("\"ERR_GATEWAY_504\"* '%_'");
        QString sqlErr;
        (void)store.queryRecords(f, &sqlErr);
        QVERIFY2(sqlErr.isEmpty(), qPrintable(sqlErr));
    }

    // Verify ScreenshotLibraryWindow live search bar hits the async-indexed OCR record
    QTRY_COMPARE(libWin.visibleRecordCount(), 2);
    libWin.searchEdit()->setText(QString::fromUtf8("订单号 #20261230"));
    libWin.refreshLibrary();
    QCOMPARE(libWin.visibleRecordCount(), 1);
    QCOMPARE(libWin.visibleRecords().first().sourceApp, QStringLiteral("Chrome"));

    ctx.services()->unregisterService<plugin::IOcrService>();
    plugins.unloadAll();
}

void ScreenshotOcrSearchTest::overlayInstantOcrBoxSelectAndQrClickCopiesToClipboard() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString libRoot = tempDir.filePath(QStringLiteral("OverlayLib"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("OverlayInstantOcrQr"));
    cfg.set(QStringLiteral("screenshot/library/dir"), libRoot);
    cfg.set(QStringLiteral("screenshot/library/autoOcrIndex"), true);
    cfg.sync();

    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    DeterministicOcrService ocrSvc;
    const QString line1 = QString::fromUtf8("第一行：离线识别标题 JanusPic M3");
    const QString line2 = QString::fromUtf8("第二行：框选即可复制 Serial-8848");
    ocrSvc.configuredText = line1 + QLatin1Char('\n') + line2;
    ocrSvc.configuredLines = {
        {line1, QRectF(16, 18, 220, 24), {{line1, QRectF(16, 18, 220, 24)}}},
        {line2, QRectF(16, 56, 220, 24), {{line2, QRectF(16, 56, 220, 24)}}},
    };
    ctx.services()->registerService<plugin::IOcrService>(&ocrSvc);

    class InlineQrService final : public plugin::IQrCodeService {
    public:
        plugin::QrDecodeServiceResult decode(const QImage& image,
                                             const std::atomic_bool*) const override {
            plugin::QrDecodeServiceResult out;
            const auto r = qrcode::QrCodeEngine::decode(image);
            out.error = r.error;
            for (const auto& c : r.codes)
                out.codes.push_back({c.payload, c.text, c.corners, c.validUtf8});
            return out;
        }
    } qrSvc;
    ctx.services()->registerService<plugin::IQrCodeService>(&qrSvc);

    const QString qrPayload = QStringLiteral("https://januspic.com/instant-overlay-qr");
    QImage desktopImg(420, 360, QImage::Format_RGBA8888);
    desktopImg.fill(Qt::white);
    {
        const QImage qr = qrcode::QrCodeEngine::generate(qrPayload, qrcode::ErrorCorrection::Medium, 180);
        QPainter p(&desktopImg);
        p.drawImage(QPoint(180, 130), qr);
    }

    QWidget owner;
    uikit::ScreenshotCapture capture(&owner);
    capture.setCaptureDelayForTest(0);
    capture.setGrabberForTest([desktopImg] {
        uikit::ScreenshotDesktop d;
        d.geometry = QRect(0, 0, desktopImg.width(), desktopImg.height());
        d.frames.push_back({d.geometry, desktopImg, 1.0, QStringLiteral("primary")});
        return d;
    });

    QSignalSpy completedSpy(&capture, &uikit::ScreenshotCapture::captureCompleted);
    uikit::ScreenshotCaptureOptions opts;
    opts.mode            = uikit::ScreenshotMode::Region;
    opts.hideOwnerWindow = false;
    opts.configStore     = &cfg;
    opts.services        = ctx.services();
    QVERIFY(capture.beginWithOptions(opts));

    QWidget* overlay = nullptr;
    QTRY_VERIFY((overlay = findVisibleScreenshotOverlay()) != nullptr);

    // Select region (10, 10) -> (390, 340) covering both text lines and the QR code
    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(10, 10));
    QTest::mouseMove(overlay, QPoint(390, 340));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(390, 340));

    auto* bar = overlay->findChild<uikit::InlineAnnotationBar*>(QStringLiteral("inlineAnnotationBar"));
    QVERIFY(bar != nullptr && bar->isVisible());
    auto* ocrBtn = bar->findChild<QToolButton*>(QStringLiteral("inlineOcrBtn"));
    QVERIFY(ocrBtn != nullptr && ocrBtn->isVisible());

    QApplication::clipboard()->clear();
    ocrBtn->click();
    QVERIFY(bar->isRecognizeOcrChecked());
    QTRY_COMPARE_WITH_TIMEOUT(ocrSvc.recognizeCalls.load(), 1, 4000);
    QTest::qWait(60);

    // 1) Click directly on the QR code center (overlay pos ~(270, 220)) -> copies QR URL to clipboard!
    QTest::mouseClick(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(270, 220));
    QCOMPARE(QApplication::clipboard()->text(), qrPayload);

    // 2) Rubber-band box-select across line 1 & line 2 (overlay (20, 22) -> (220, 95)) -> copies both lines!
    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(20, 22));
    QTest::mouseMove(overlay, QPoint(220, 95));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(220, 95));
    QCOMPARE(QApplication::clipboard()->text(), line1 + QLatin1Char('\n') + line2);

    // 3) Finish capture -> pre-recognized ocrText is saved straight into SQLite without re-invoking OCR!
    auto* copyBtn = bar->findChild<QToolButton*>(QStringLiteral("inlineCopyBtn"));
    QVERIFY(copyBtn != nullptr);
    copyBtn->click();
    QTRY_COMPARE(completedSpy.count(), 1);
    QVERIFY(capture.lastOutcome().ocrText.contains(QStringLiteral("Serial-8848")));
    QVERIFY(capture.lastOutcome().ocrText.contains(qrPayload));

    uikit::ScreenshotPostPipeline pipeline(&ctx);
    uikit::ScreenshotArchiveMetadata meta;
    meta.ocrText = capture.lastOutcome().ocrText;
    QVERIFY(pipeline.submit(capture.lastOutcome().rawBaseImage,
                            capture.lastOutcome().image,
                            meta,
                            /*copyToClipboard=*/false,
                            /*archiveToLibrary=*/true) > 0);
    pipeline.waitForIdle();
    // OCR service was NOT called a second time because pre-recognized text was forwarded!
    QCOMPARE(ocrSvc.recognizeCalls.load(), 1);

    core::ScreenshotLibraryStore store(core::ScreenshotLibraryStore::defaultDatabasePath(libRoot));
    QVERIFY(store.open());
    core::ScreenshotQueryFilter qf;
    qf.queryText = QStringLiteral("Serial-8848");
    QCOMPARE(store.queryRecords(qf).size(), 1);

    ctx.services()->unregisterService<plugin::IOcrService>();
    ctx.services()->unregisterService<plugin::IQrCodeService>();
}

void ScreenshotOcrSearchTest::ocrServiceFailureIsolatesCleanlyWithoutBreakingArchival() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString libRoot = tempDir.filePath(QStringLiteral("FailIsoLib"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("OcrFailureIsolation"));
    cfg.set(QStringLiteral("screenshot/library/dir"), libRoot);
    cfg.set(QStringLiteral("screenshot/library/autoOcrIndex"), true);
    cfg.sync();

    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    DeterministicOcrService failingOcr;
    failingOcr.simulatedError = QStringLiteral("Simulated offline OCR engine failure");
    ctx.services()->registerService<plugin::IOcrService>(&failingOcr);

    uikit::ScreenshotPostPipeline pipeline(&ctx);
    QSignalSpy archivedSpy(&pipeline, &uikit::ScreenshotPostPipeline::archived);

    QImage img(120, 90, QImage::Format_RGBA8888);
    img.fill(QColor(40, 120, 200, 255));
    QVERIFY(pipeline.submit(img, img, {}, /*copyToClipboard=*/false, /*archiveToLibrary=*/true) > 0);
    pipeline.waitForIdle();

    QCOMPARE(archivedSpy.count(), 1);
    QCOMPARE(failingOcr.recognizeCalls.load(), 1);

    core::ScreenshotLibraryStore store(core::ScreenshotLibraryStore::defaultDatabasePath(libRoot));
    QVERIFY(store.open());
    const auto all = store.queryRecords();
    QCOMPARE(all.size(), 1);
    QVERIFY(QFileInfo::exists(all.first().origPath));

    ctx.services()->unregisterService<plugin::IOcrService>();
}

void ScreenshotOcrSearchTest::multiTileTallScrollOcrAndQrPartitionWithoutDuplicateSeamLinesAndShutdownSafe() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString libRoot = tempDir.filePath(QStringLiteral("TallSeamLib"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("ScreenshotTallSeamOcrQr"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"), tempDir.filePath(QStringLiteral("fav.db")));
    cfg.set(QStringLiteral("screenshot/library/dir"), libRoot);
    cfg.set(QStringLiteral("screenshot/library/autoOcrIndex"), true);
    cfg.sync();

    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    core::ScopedContextFactory scopedFactory;
    ui::MainWindow hostWin(&ctx);

    plugin::PluginManager plugins(&ctx, &cfg);
    plugins.setScopedContextFactory(&scopedFactory);
    plugins.scan(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 2);

    // 1) Synthesize a 3000 x 5400 px 4K-wide tall scrolling screenshot (height <= width * 2,
    //    proving 4K-wide scroll captures ARE tiled!) with text lines and QR codes placed right inside
    //    the [2352, 2400) and [4656, 4704) tile overlap zones.
    QImage tallShot(3000, 5400, QImage::Format_RGBA8888);
    tallShot.fill(Qt::white);

    const QString seamQrUrl   = QStringLiteral("https://januspic.com/m3/tile-seam-qr");
    const QString bottomQrUrl = QStringLiteral("https://januspic.com/m3/tile-bottom-qr");
    {
        QPainter p(&tallShot);
        p.setRenderHint(QPainter::TextAntialiasing, true);
        QFont font(QStringLiteral("Arial"));
        font.setPixelSize(36);
        font.setBold(true);
        p.setFont(font);
        p.setPen(Qt::black);

        // y = 420 (Tile 0 interior), y = 2376 (Tile 0 / Tile 1 lower overlap band [2352, 2400)),
        // y = 4680 (Tile 1 / Tile 2 lower overlap band [4656, 4704)), y = 5150 (Tile 2 interior).
        p.drawText(QPoint(80, 420),  QStringLiteral("HEADER_TOKEN_420"));
        p.drawText(QPoint(80, 2382), QStringLiteral("SEAM_TOKEN_2376"));
        p.drawText(QPoint(80, 4686), QStringLiteral("SEAM_TOKEN_4680"));
        p.drawText(QPoint(80, 5150), QStringLiteral("FOOTER_TOKEN_5150"));

        const QImage qr1 = qrcode::QrCodeEngine::generate(seamQrUrl, qrcode::ErrorCorrection::Medium, 220);
        const QImage qr2 = qrcode::QrCodeEngine::generate(bottomQrUrl, qrcode::ErrorCorrection::Medium, 220);
        // Place qr1 at y = 2160..2380 (inside BOTH Tile 0 [0..2400) and Tile 1 [2040..4440) QR overlap!)
        p.drawImage(QPoint(900, 2160), qr1);
        p.drawImage(QPoint(900, 4960), qr2);
        p.end();
    }

    auto* qrSvc = ctx.services()->get<plugin::IQrCodeService>();
    QVERIFY(qrSvc != nullptr);
    const auto qrRes = qrSvc->decode(tallShot);
    QVERIFY2(qrRes.ok(), qPrintable(qrRes.error));
    int seamQrHits = 0;
    int bottomQrHits = 0;
    for (const auto& c : qrRes.codes) {
        if (c.text == seamQrUrl) {
            ++seamQrHits;
            QVERIFY(std::abs(c.corners.boundingRect().center().y() - 2270.0) < 60.0);
        } else if (c.text == bottomQrUrl) {
            ++bottomQrHits;
            QVERIFY(std::abs(c.corners.boundingRect().center().y() - 5070.0) < 60.0);
        }
    }
    QCOMPARE(seamQrHits, 1);
    QCOMPARE(bottomQrHits, 1);

    auto* ocrSvc = ctx.services()->get<plugin::IOcrService>();
    QVERIFY(ocrSvc != nullptr);
    if (!ocrSvc->availableLanguages().isEmpty()) {
        const auto ocrRes = ocrSvc->recognize(tallShot);
        QVERIFY2(ocrRes.ok(), qPrintable(ocrRes.error));

        auto countLinesContaining = [&](const QString& needle) {
            int hits = 0;
            for (const auto& ln : ocrRes.lines) {
                if (ln.text.contains(needle, Qt::CaseInsensitive))
                    ++hits;
            }
            return hits;
        };
        QCOMPARE(countLinesContaining(QStringLiteral("420")), 1);
        QCOMPARE(countLinesContaining(QStringLiteral("2376")), 1);
        QCOMPARE(countLinesContaining(QStringLiteral("4680")), 1);
        QCOMPARE(countLinesContaining(QStringLiteral("5150")), 1);
    }

    // 2) Concurrent fast-shutdown race safety (cancelBackgroundWork + PluginManager::unloadAll):
    //    Slow cooperative IOcrService honors cancel token immediately on pipeline shutdown.
    class CooperativeSlowOcr final : public plugin::IOcrService {
    public:
        mutable std::atomic<bool> entered{false};
        mutable std::atomic<bool> observedCancel{false};

        QVector<plugin::OcrLanguageInfo> availableLanguages() const override {
            return {{QStringLiteral("en-US"), QStringLiteral("English")}};
        }

        plugin::OcrServiceResult recognize(const QImage&,
                                           const QString&,
                                           const std::atomic_bool* cancel) const override {
            entered.store(true, std::memory_order_release);
            plugin::OcrServiceResult out;
            for (int i = 0; i < 100; ++i) {
                if (cancel && cancel->load(std::memory_order_acquire)) {
                    observedCancel.store(true, std::memory_order_release);
                    out.cancelled = true;
                    return out;
                }
                QThread::msleep(10);
            }
            out.text = QStringLiteral("UNCANCELLED");
            return out;
        }
    } slowOcr;
    ctx.services()->registerService<plugin::IOcrService>(&slowOcr);

    {
        uikit::ScreenshotPostPipeline pipeline(&ctx);
        QImage small(120, 90, QImage::Format_RGBA8888);
        small.fill(Qt::white);
        QVERIFY(pipeline.submit(small, small, {}, /*copyToClipboard=*/false, /*archiveToLibrary=*/true) > 0);
        QTRY_VERIFY_WITH_TIMEOUT(slowOcr.entered.load(std::memory_order_acquire), 4000);
        pipeline.cancelBackgroundWork();
        pipeline.waitForIdle();
        QVERIFY(slowOcr.observedCancel.load(std::memory_order_acquire));
    }

    ctx.services()->unregisterService<plugin::IOcrService>();
    plugins.unloadAll();
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ScreenshotOcrSearch, ScreenshotOcrSearchTest)
#include "ScreenshotOcrSearchTest.moc"
