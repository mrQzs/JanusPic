#include "janus/ui/MainWindow.h"
#include "janus/ui/ScreenshotLibraryWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/JxlLosslessCodec.h"
#include "janus/core/ScreenshotLibraryStore.h"
#include "janus/plugin/EventBus.h"
#include "janus/uikit/PngClipboardExporter.h"
#include "janus/uikit/ScreenshotPostPipeline.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QPainter>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QToolButton>
#include <QUrl>
#include <QtTest>

#include <cstring>
#include <memory>

using namespace janus;

namespace {

class IsolatedConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& def = {}) const override { return m.value(k, def); }
    void set(const QString& k, const QVariant& v) override { m.insert(k, v); }
    void remove(const QString& k) override { m.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> m;
};

QImage makeAlphaTestImage(int w, int h, const QColor& mainColor) {
    QImage img(w, h, QImage::Format_RGBA8888);
    for (int y = 0; y < h; ++y) {
        uchar* row = img.scanLine(y);
        for (int x = 0; x < w; ++x) {
            uchar* px = row + x * 4;
            if (x < 6 && y < 6) {
                px[0] = 199;
                px[1] = 88;
                px[2] = 231;
                px[3] = 0;
            } else if (x < 12) {
                px[0] = static_cast<uchar>(mainColor.red());
                px[1] = static_cast<uchar>(mainColor.green());
                px[2] = static_cast<uchar>(mainColor.blue());
                px[3] = 128;
            } else {
                px[0] = static_cast<uchar>(mainColor.red());
                px[1] = static_cast<uchar>(mainColor.green());
                px[2] = static_cast<uchar>(mainColor.blue());
                px[3] = 255;
            }
        }
    }
    return img;
}

}  // namespace

class ScreenshotLibraryWindowTest final : public QObject {
    Q_OBJECT
private slots:
    void postPipelineArchivesAndAutoRefreshesWindowLive();
    void externalDragMaterializesBitExactPngFileUri();
    void corruptDbSelfHealsAndMainWindowEntryPointsOpenViewer();
    void annotationCompositorInvalidatesDragCacheAndThousandRecordRefreshIsFast();
};

void ScreenshotLibraryWindowTest::postPipelineArchivesAndAutoRefreshesWindowLive() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString libDir = tempDir.filePath(QStringLiteral("Library"));
    IsolatedConfig cfg;
    cfg.set(QStringLiteral("screenshot/library/dir"), libDir);
    cfg.set(QStringLiteral("screenshot/library/retentionDays"), 90);
    cfg.set(QStringLiteral("screenshot/library/maxSpaceGB"), 5);

    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::ScreenshotLibraryWindow win(&ctx);
    win.setSkipConfirmForTest(true);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));
    QCOMPARE(win.visibleRecordCount(), 0);

    uikit::ScreenshotPostPipeline pipeline(&ctx);
    QSignalSpy archivedSpy(&pipeline, &uikit::ScreenshotPostPipeline::archived);

    const QImage shot1 = makeAlphaTestImage(120, 80, QColor(45, 130, 220));
    uikit::ScreenshotArchiveMetadata meta1;
    meta1.sourceApp = QStringLiteral("Code.exe");
    meta1.windowTitle = QStringLiteral("JxlLosslessCodec.cpp - Visual Studio Code");
    meta1.tags = QStringLiteral("codec,jxl");
    meta1.captureLatencyMs = 24;
    pipeline.submit(shot1, shot1, meta1, /*copyToClipboard=*/true, /*archiveToLibrary=*/true);

    // Hot exit: clipboard immediately holds both QImage and image/png MIME
    const QMimeData* clipMime = QGuiApplication::clipboard()->mimeData();
    QVERIFY(clipMime != nullptr);
    QVERIFY(clipMime->hasImage());
    QVERIFY(!clipMime->data(QStringLiteral("image/png")).isEmpty());

    QTRY_COMPARE_WITH_TIMEOUT(archivedSpy.count(), 1, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(win.visibleRecordCount(), 1, 5000);

    const QImage shot2 = makeAlphaTestImage(140, 90, QColor(210, 85, 65));
    uikit::ScreenshotArchiveMetadata meta2;
    meta2.sourceApp = QStringLiteral("chrome.exe");
    meta2.windowTitle = QStringLiteral("JanusPic Architecture Docs");
    pipeline.submit(shot2, shot2, meta2, /*copyToClipboard=*/false, /*archiveToLibrary=*/true);

    QTRY_COMPARE_WITH_TIMEOUT(archivedSpy.count(), 2, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(win.visibleRecordCount(), 2, 5000);

    // Live search filter by window title token
    win.searchEdit()->setText(QStringLiteral("JxlLosslessCodec"));
    emit win.searchEdit()->returnPressed();
    QCOMPARE(win.visibleRecordCount(), 1);
    const qint64 id1 = win.visibleRecords().first().id;

    // Pin toggle & export as lossless PNG with scanline memcmp == 0 verification
    QVERIFY(win.selectRecordById(id1));
    QVERIFY(win.togglePinSelected());
    QVERIFY(win.visibleRecords().first().isPinned);

    const QString exportDir = tempDir.filePath(QStringLiteral("ExportedPng"));
    QVERIFY(win.selectRecordById(id1));
    QString exportErr;
    QCOMPARE(win.exportSelectedAsPngToDir(exportDir, &exportErr), 1);
    QVERIFY2(exportErr.isEmpty(), qPrintable(exportErr));

    const QStringList exportedFiles = QDir(exportDir).entryList({QStringLiteral("*.png")}, QDir::Files);
    QCOMPARE(exportedFiles.size(), 1);
    QFile expFile(QDir(exportDir).absoluteFilePath(exportedFiles.first()));
    QVERIFY(expFile.open(QIODevice::ReadOnly));
    QImage exportedImg;
    QCOMPARE(core::JxlLosslessCodec::decodePngToRgba(expFile.readAll(), exportedImg),
             core::JxlCodecStatus::Ok);
    QCOMPARE(exportedImg.size(), shot1.size());
    for (int y = 0; y < shot1.height(); ++y) {
        QCOMPARE(std::memcmp(shot1.constScanLine(y),
                             exportedImg.constScanLine(y),
                             static_cast<size_t>(shot1.width() * 4)),
                 0);
    }

    // Clear filter and delete non-pinned shot2
    win.searchEdit()->clear();
    emit win.searchEdit()->returnPressed();
    QCOMPARE(win.visibleRecordCount(), 2);
    for (const auto& rec : win.visibleRecords()) {
        if (!rec.isPinned) {
            QVERIFY(win.selectRecordById(rec.id));
            break;
        }
    }
    QCOMPARE(win.deleteSelectedRecords(true), 1);
    QCOMPARE(win.visibleRecordCount(), 1);
    pipeline.waitForIdle();
}

void ScreenshotLibraryWindowTest::externalDragMaterializesBitExactPngFileUri() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString libDir = tempDir.filePath(QStringLiteral("DragLib"));
    IsolatedConfig cfg;
    cfg.set(QStringLiteral("screenshot/library/dir"), libDir);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);

    uikit::ScreenshotPostPipeline pipeline(&ctx);
    const QImage shot = makeAlphaTestImage(100, 76, QColor(90, 180, 120));
    uikit::ScreenshotArchiveMetadata meta;
    meta.sourceApp = QStringLiteral("Figma.exe");
    meta.windowTitle = QStringLiteral("Design Mockup");
    pipeline.submit(shot, shot, meta, /*copyToClipboard=*/false, /*archiveToLibrary=*/true);
    pipeline.waitForIdle();

    ui::ScreenshotLibraryWindow win(&ctx);
    QTRY_COMPARE_WITH_TIMEOUT(win.visibleRecordCount(), 1, 5000);
    win.selectAllRecords();

    // FM-10: Dragging out an archived .jxl screenshot materializes a standard .png file:// URI
    std::unique_ptr<QMimeData> dragMime = win.buildSelectionDragMimeData();
    QVERIFY(dragMime != nullptr);
    QVERIFY(dragMime->hasUrls());
    QCOMPARE(dragMime->urls().size(), 1);
    const QString draggedPath = dragMime->urls().first().toLocalFile();
    QVERIFY2(QFileInfo::exists(draggedPath), qPrintable(draggedPath));
    QCOMPARE(QFileInfo(draggedPath).suffix().toLower(), QStringLiteral("png"));
    QVERIFY(!dragMime->data(QStringLiteral("image/png")).isEmpty());

    QFile draggedFile(draggedPath);
    QVERIFY(draggedFile.open(QIODevice::ReadOnly));
    QImage draggedImg;
    QCOMPARE(core::JxlLosslessCodec::decodePngToRgba(draggedFile.readAll(), draggedImg),
             core::JxlCodecStatus::Ok);
    QCOMPARE(draggedImg.size(), shot.size());
    for (int y = 0; y < shot.height(); ++y) {
        QCOMPARE(std::memcmp(shot.constScanLine(y),
                             draggedImg.constScanLine(y),
                             static_cast<size_t>(shot.width() * 4)),
                 0);
    }
    QFile::remove(draggedPath);
}

void ScreenshotLibraryWindowTest::corruptDbSelfHealsAndMainWindowEntryPointsOpenViewer() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString libDir = tempDir.filePath(QStringLiteral("HealLib"));
    const QImage shot = makeAlphaTestImage(128, 96, QColor(70, 140, 210));
    const auto diskWrite = core::JxlLosslessCodec::writeArchiveAtomically(
        shot, libDir + QStringLiteral("/2026-12/shot_heal"));
    QVERIFY(diskWrite.ok());

    const QString dbPath = core::ScreenshotLibraryStore::defaultDatabasePath(libDir);
    QDir().mkpath(QFileInfo(dbPath).absolutePath());
    {
        QFile badDb(dbPath);
        QVERIFY(badDb.open(QIODevice::WriteOnly | QIODevice::Truncate));
        badDb.write("CORRUPTED_DB_PAYLOAD_FOR_WINDOW_SELF_HEAL_TEST");
    }

    IsolatedConfig cfg;
    cfg.set(QStringLiteral("screenshot/library/dir"), libDir);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow mainWin(&ctx);
    mainWin.show();
    QVERIFY(QTest::qWaitForWindowExposed(&mainWin));

    QAction* menuAct = mainWin.findChild<QAction*>(QStringLiteral("actScreenshotLibrary"));
    QVERIFY(menuAct != nullptr);
    QCOMPARE(menuAct->shortcut(), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L));

    // Open via EventBus topic (used by FileBrowserWindow sidebar & ScreenshotPlugin command)
    ctx.eventBus()->publish(
        QString::fromUtf8(uikit::screenshot_topics::kScreenshotLibraryOpen), {});

    ui::ScreenshotLibraryWindow* libWin = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (libWin = mainWin.findChild<ui::ScreenshotLibraryWindow*>(
             QStringLiteral("screenshotLibraryWindow"))) != nullptr,
        5000);
    QVERIFY(libWin->isVisible());
    QVERIFY(libWin->recoveredFromCorruption());
    QCOMPARE(libWin->visibleRecordCount(), 1);

    // Opening the archived .jxl (or .png) item loads it directly into MainWindow viewer
    libWin->selectAllRecords();
    libWin->openSelectedInViewer();
    QTRY_COMPARE_WITH_TIMEOUT(
        QDir::cleanPath(mainWin.shownPathForTest()),
        QDir::cleanPath(diskWrite.finalPath),
        5000);
    libWin->close();
}

// Probe P7 + F-C3:
// 1) Non-destructive vector annotation compositor hook renders annotations across drag-out,
//    clipboard copy, and PNG export while invalidating pre-annotation drag cache via composite SHA-256.
// 2) Refreshing 1,000 records (even with missing .thumbs directory) completes rapidly on the GUI thread.
void ScreenshotLibraryWindowTest::annotationCompositorInvalidatesDragCacheAndThousandRecordRefreshIsFast() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const auto resetCompositor = qScopeGuard([] {
        uikit::PngClipboardExporter::setAnnotationCompositor(nullptr);
    });

    const QString libDir = tempDir.filePath(QStringLiteral("CompositeAndScaleLib"));
    IsolatedConfig cfg;
    cfg.set(QStringLiteral("screenshot/library/dir"), libDir);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);

    // 1. F-C3 Multi-exit non-destructive annotation composition & drag-cache invalidation
    uikit::ScreenshotPostPipeline pipeline(&ctx);
    const QImage rawShot = makeAlphaTestImage(96, 72, QColor(40, 120, 200));
    uikit::ScreenshotArchiveMetadata meta;
    meta.sourceApp = QStringLiteral("SnipTarget.exe");
    meta.windowTitle = QStringLiteral("Composite Contract Check");
    pipeline.submit(rawShot, rawShot, meta, /*copyToClipboard=*/false, /*archiveToLibrary=*/true);
    pipeline.waitForIdle();

    ui::ScreenshotLibraryWindow win(&ctx);
    QTRY_COMPARE_WITH_TIMEOUT(win.visibleRecordCount(), 1, 5000);
    const qint64 recId = win.visibleRecords().first().id;
    QVERIFY(win.selectRecordById(recId));

    auto dragBefore = win.buildSelectionDragMimeData();
    QVERIFY(dragBefore && !dragBefore->urls().isEmpty());
    const QString stagedBefore = dragBefore->urls().first().toLocalFile();
    QVERIFY(QFileInfo::exists(stagedBefore));

    // Register M2-style non-destructive annotation compositor stamping a solid red marker at (12..24, 12..24)
    uikit::PngClipboardExporter::setAnnotationCompositor(
        [](const QImage& base, const QString& annJson) -> QImage {
            if (!annJson.contains(QStringLiteral("red_marker")))
                return base;
            QImage out = base.convertToFormat(QImage::Format_RGBA8888);
            QPainter p(&out);
            p.setCompositionMode(QPainter::CompositionMode_Source);
            p.fillRect(QRect(12, 12, 12, 12), QColor(255, 0, 0, 255));
            return out;
        });

    {
        core::ScreenshotLibraryStore store(win.databasePath());
        QVERIFY(store.open());
        QVERIFY(store.updateAnnotation(recId, QStringLiteral("{\"op\":\"red_marker\",\"v\":1}")));
    }
    win.refreshLibrary();
    QVERIFY(win.selectRecordById(recId));

    // Drag-out must bust old staged PNG cache and contain the red annotation marker
    auto dragAfter = win.buildSelectionDragMimeData();
    QVERIFY(dragAfter && !dragAfter->urls().isEmpty());
    const QString stagedAfter = dragAfter->urls().first().toLocalFile();
    QVERIFY(stagedAfter != stagedBefore);
    QImage draggedImg(stagedAfter);
    QVERIFY(!draggedImg.isNull());
    QCOMPARE(draggedImg.pixelColor(16, 16), QColor(255, 0, 0, 255));

    // Copy PNG & Export PNG exits must also include the composited annotation
    QVERIFY(win.copySelectedToClipboard());
    QCOMPARE(QGuiApplication::clipboard()->image().pixelColor(16, 16), QColor(255, 0, 0, 255));

    const QString expDir = tempDir.filePath(QStringLiteral("CompExport"));
    QCOMPARE(win.exportSelectedAsPngToDir(expDir), 1);
    const QStringList expList = QDir(expDir).entryList({QStringLiteral("*.png")}, QDir::Files);
    QCOMPARE(expList.size(), 1);
    QImage exportedImg(QDir(expDir).absoluteFilePath(expList.first()));
    QCOMPARE(exportedImg.pixelColor(16, 16), QColor(255, 0, 0, 255));

    QFile::remove(stagedBefore);
    QFile::remove(stagedAfter);

    // 2. Probe P7 (F-C4): 1,000-record refresh with missing .thumbs must not stall GUI thread
    {
        core::ScreenshotLibraryStore store(win.databasePath());
        QVERIFY(store.open());
        const QString sharedOrig = win.visibleRecords().first().origPath;
        const QString sharedSha = win.visibleRecords().first().sha256;
        const qint64 baseTs = QDateTime::currentDateTimeUtc().toMSecsSinceEpoch();
        for (int i = 0; i < 999; ++i) {
            core::ScreenshotRecord r;
            r.createdAt = baseTs + i;
            r.width = 1920;
            r.height = 1080;
            r.hasAlpha = (i % 2 == 0);
            r.format = (i % 3 == 0) ? QStringLiteral("PNG") : QStringLiteral("JXL");
            r.fileSize = 32768;
            r.sha256 = sharedSha;
            r.origPath = libDir + QStringLiteral("/2026-12/virtual_%1.jxl").arg(i);
            r.sourceApp = (i % 2 == 0) ? QStringLiteral("Code.exe") : QStringLiteral("chrome.exe");
            r.windowTitle = QStringLiteral("Scale Window #%1").arg(i);
            r.isPinned = (i < 5);
            QVERIFY(store.insertRecord(r) > 0);
        }
        Q_UNUSED(sharedOrig);
    }

    win.setDisplayLimitForTest(1000);
    QElapsedTimer refreshTimer;
    refreshTimer.start();
    win.refreshLibrary();
    const double guiRefreshMs = refreshTimer.nsecsElapsed() / 1.0e6;
    qInfo().noquote() << QStringLiteral("[LibraryWindowScaleProbe P7] 1000-item GUI refreshLibrary() = %1 ms")
                             .arg(guiRefreshMs, 0, 'f', 2);
    QCOMPARE(win.visibleRecordCount(), 1000);
    QVERIFY2(guiRefreshMs < 250.0,
             qPrintable(QStringLiteral("1000-item GUI refresh took %1 ms (budget < 250 ms)").arg(guiRefreshMs)));
    win.close();
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ScreenshotLibraryWindow, ScreenshotLibraryWindowTest)
#include "ScreenshotLibraryWindowTest.moc"
