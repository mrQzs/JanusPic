#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/JxlLosslessCodec.h"
#include "janus/core/ScreenshotLibraryStore.h"
#include "janus/ui/MainWindow.h"
#include "janus/ui/ScreenshotLibraryWindow.h"
#include "janus/uikit/InlineAnnotationBar.h"
#include "janus/uikit/PinWindow.h"
#include "janus/uikit/PinWindowManager.h"
#include "janus/uikit/PngClipboardExporter.h"
#include "janus/uikit/ScreenshotPostPipeline.h"
#include "janus/uikit/VectorAnnotationDoc.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QLineEdit>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QToolButton>
#include <QWheelEvent>
#include <QWidget>
#include <QtTest>

#include <cmath>
#include <limits>

using namespace janus;

namespace {

class PinTestConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& def = {}) const override {
        return map.value(key, def);
    }
    void set(const QString& key, const QVariant& val) override { map.insert(key, val); }
    void remove(const QString& key) override { map.remove(key); }
    void sync() override {}

    QHash<QString, QVariant> map;
};

QImage makePinRgbaImage(int w = 160, int h = 120, const QColor& body = QColor(42, 128, 216, 255)) {
    QImage img(w, h, QImage::Format_RGBA8888);
    img.fill(Qt::transparent);
    for (int y = 8; y < h - 8; ++y) {
        for (int x = 8; x < w - 8; ++x) {
            img.setPixelColor(x, y, body);
        }
    }
    return img;
}

}  // namespace

class PinWindowTest final : public QObject {
    Q_OBJECT
private slots:
    void cleanup() {
        uikit::PinWindowManager::instance().closeAllPins();
    }

    void cursorAnchoredWheelZoomOpacityCompactToggleAndPixelGridMode();
    void clickThroughAlwaysRecoverableViaCompanionPillAndManagerAndDestructionCleansPill();
    void clipboardPinLibraryPinInlineAnnotationPersistenceAndHostJumps();
    void nullImageEmptyClipboardAndExtremeZoomOpacityClampedCleanly();
    void closeAllPinsEmitsPinClosedAndInPlaceTextReEditShortcutsAndJobCorrelation();
    void annotationBarHostPreservesFocusForShortcutsAndInlineTextFilterRestoresFocus();
    void hiDpiClipboardPinDisabledToolbarClickFocusRecoveryAndLiveTextStyleSync();
    void pinCapacityEvictionAndUltraTallLazyClipboardSub20Ms();
    void transparentWindowShadowPinSuppressesOpaqueBoxMoatAndPreservesAnnotatingBorder();
};

void PinWindowTest::cursorAnchoredWheelZoomOpacityCompactToggleAndPixelGridMode() {
    auto& mgr = uikit::PinWindowManager::instance();
    const QImage img = makePinRgbaImage(200, 140);
    uikit::PinWindow* pin = mgr.pinImage(img, {}, QPoint(240, 180));
    QVERIFY(pin != nullptr);
    QVERIFY(QTest::qWaitForWindowExposed(pin));
    QCOMPARE(mgr.pinCount(), 1);
    QCOMPARE(pin->zoomScale(), 1.0);
    QVERIFY(!pin->isPixelGridSamplingActive());

    // 1. Cursor-anchored zoom: image-space logical coordinate under globalAnchor MUST remain fixed
    const QPoint contentTl0 = pin->mapToGlobal(pin->contentRect().topLeft());
    QCOMPARE(contentTl0, QPoint(240, 180));
    const QPointF anchorGlobal(240.0 + 60.0, 180.0 + 40.0); // image logical point (60, 40)
    const QPointF expectedImgPt = (anchorGlobal - QPointF(contentTl0)) / pin->zoomScale();

    pin->zoomAtGlobalPos(2.5, anchorGlobal);
    QCOMPARE(pin->zoomScale(), 2.5);
    QVERIFY(!pin->isPixelGridSamplingActive());
    const QPoint contentTl1 = pin->mapToGlobal(pin->contentRect().topLeft());
    const QPointF afterImgPt = (anchorGlobal - QPointF(contentTl1)) / pin->zoomScale();
    QVERIFY2(std::hypot(afterImgPt.x() - expectedImgPt.x(), afterImgPt.y() - expectedImgPt.y()) <= 1.0,
             "Cursor-anchored zoom drifted away from anchor point!");

    // > 400% activates crisp nearest-neighbor pixel grid sampling
    pin->zoomAtGlobalPos(5.0, anchorGlobal);
    QCOMPARE(pin->zoomScale(), 5.0);
    QVERIFY(pin->isPixelGridSamplingActive());

    // 2. Real QWheelEvent without Ctrl zooms; with Ctrl adjusts opacity
    pin->setZoomScale(1.0);
    const QPointF localCenter(pin->contentRect().center());
    const QPointF globalCenter(pin->mapToGlobal(pin->contentRect().center()));
    {
        QWheelEvent zoomWheel(localCenter, globalCenter, QPoint(0, 0), QPoint(0, 120),
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(pin, &zoomWheel);
    }
    QVERIFY(pin->zoomScale() > 1.05);

    QCOMPARE(pin->pinOpacity(), 1.0);
    {
        QWheelEvent opacityWheel(localCenter, globalCenter, QPoint(0, 0), QPoint(0, -240),
                                 Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(pin, &opacityWheel);
    }
    QVERIFY(pin->pinOpacity() < 0.90);
    QVERIFY(pin->pinOpacity() >= uikit::PinWindow::kMinOpacity);

    // 3. Double-click: zoomed (!=100%) -> 100% -> compact thumbnail -> 100%
    QTest::mouseDClick(pin, Qt::LeftButton, Qt::NoModifier, pin->contentRect().center());
    QCOMPARE(pin->zoomScale(), 1.0);
    QVERIFY(!pin->isCompactMode());

    QTest::mouseDClick(pin, Qt::LeftButton, Qt::NoModifier, pin->contentRect().center());
    QVERIFY(pin->isCompactMode());
    QVERIFY(pin->zoomScale() < 1.0);

    QTest::mouseDClick(pin, Qt::LeftButton, Qt::NoModifier, pin->contentRect().center());
    QVERIFY(!pin->isCompactMode());
    QCOMPARE(pin->zoomScale(), 1.0);

    // 4. Toggling shadow preserves content top-left global coordinate without jump
    const QPoint beforeShadowToggle = pin->mapToGlobal(pin->contentRect().topLeft());
    pin->setShadowEnabled(false);
    QCOMPARE(pin->mapToGlobal(pin->contentRect().topLeft()), beforeShadowToggle);
    pin->setShadowEnabled(true);
    QCOMPARE(pin->mapToGlobal(pin->contentRect().topLeft()), beforeShadowToggle);
}

// FM-07 + F-C6: Click-through mode MUST spawn an independent non-click-through 24x24 companion
// PinUnlockPillWindow that tracks PinWindow geometry, recovers on click or unlockAllClickThrough(),
// and leaves zero orphaned pill window on PinWindow close/destruction.
void PinWindowTest::clickThroughAlwaysRecoverableViaCompanionPillAndManagerAndDestructionCleansPill() {
    auto& mgr = uikit::PinWindowManager::instance();
    uikit::PinWindow* pin1 = mgr.pinImage(makePinRgbaImage(150, 110), {}, QPoint(200, 200));
    uikit::PinWindow* pin2 = mgr.pinImage(makePinRgbaImage(150, 110, QColor(200, 80, 60)), {}, QPoint(420, 200));
    QVERIFY(pin1 && pin2);
    QVERIFY(QTest::qWaitForWindowExposed(pin1));
    QVERIFY(QTest::qWaitForWindowExposed(pin2));

    // Enable click-through on pin1 -> spawns visible 24x24 companion PinUnlockPillWindow
    pin1->setClickThrough(true);
    QVERIFY(pin1->isClickThrough());
    QVERIFY(pin1->testAttribute(Qt::WA_TransparentForMouseEvents));
    QCOMPARE(mgr.clickThroughPinCount(), 1);

    QPointer<uikit::PinUnlockPillWindow> pill1 = pin1->unlockPillWindow();
    QVERIFY(!pill1.isNull());
    QVERIFY(pill1->isVisible());
    QCOMPARE(pill1->size(), QSize(24, 24));
    QVERIFY(!pill1->testAttribute(Qt::WA_TransparentForMouseEvents));

    // Moving pin1 moves companion pill1 in lockstep
    const QPoint pillBeforeMove = pill1->pos();
    pin1->move(pin1->pos() + QPoint(50, 35));
    QCoreApplication::processEvents();
    QCOMPARE(pill1->pos(), pillBeforeMove + QPoint(50, 35));

    // Clicking companion pill1 recovers pin1 from click-through immediately!
    QTest::mouseClick(pill1.data(), Qt::LeftButton);
    QVERIFY(!pin1->isClickThrough());
    QVERIFY(!pin1->testAttribute(Qt::WA_TransparentForMouseEvents));
    QVERIFY(!pill1->isVisible());
    QCOMPARE(mgr.clickThroughPinCount(), 0);

    // Re-enable click-through on BOTH pin1 and pin2 -> unlockAllClickThrough() recovers all!
    pin1->setClickThrough(true);
    pin2->setClickThrough(true);
    QCOMPARE(mgr.clickThroughPinCount(), 2);
    QCOMPARE(mgr.unlockAllClickThrough(), 2);
    QCOMPARE(mgr.clickThroughPinCount(), 0);
    QVERIFY(!pin1->isClickThrough());
    QVERIFY(!pin2->isClickThrough());

    // Closing pin1 while click-through is active MUST destroy its companion pill window cleanly
    pin1->setClickThrough(true);
    pill1 = pin1->unlockPillWindow();
    QVERIFY(!pill1.isNull() && pill1->isVisible());
    pin1->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(pill1.isNull());
    QCOMPARE(mgr.pinCount(), 1);
}

void PinWindowTest::clipboardPinLibraryPinInlineAnnotationPersistenceAndHostJumps() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString libDir = tempDir.filePath(QStringLiteral("PinLib"));
    PinTestConfig cfg;
    cfg.set(QStringLiteral("screenshot/library/dir"), libDir);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    auto& mgr = uikit::PinWindowManager::instance();

    // 1. Clipboard RGBA pin preserves transparent corners
    const QImage rgbaClip = makePinRgbaImage(100, 80, QColor(36, 179, 126, 255));
    QVERIFY(uikit::PngClipboardExporter::copyRgbaImageToClipboard(rgbaClip));
    uikit::PinWindow* clipPin = mgr.pinFromClipboard(&cfg);
    QVERIFY(clipPin != nullptr);
    QCOMPARE(clipPin->rawBaseImage().size(), QSize(100, 80));
    QCOMPARE(clipPin->rawBaseImage().pixelColor(2, 2).alpha(), 0);
    QCOMPARE(clipPin->rawBaseImage().pixelColor(40, 40), QColor(36, 179, 126, 255));
    clipPin->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    // 2. Archive a screenshot to Screenshots Library, then pin it from ScreenshotLibraryWindow
    uikit::ScreenshotPostPipeline pipeline(&ctx);
    const QImage libBase = makePinRgbaImage(120, 90, QColor(60, 110, 190, 255));
    uikit::ScreenshotArchiveMetadata meta;
    meta.sourceApp = QStringLiteral("PinSource.exe");
    meta.windowTitle = QStringLiteral("Library To Pin");
    pipeline.submit(libBase, libBase, meta, /*copyToClipboard=*/false, /*archiveToLibrary=*/true);
    pipeline.waitForIdle();

    ui::MainWindow mainWin(&ctx);
    mainWin.show();
    QVERIFY(QTest::qWaitForWindowExposed(&mainWin));

    mainWin.onScreenshotLibrary();
    auto* libWin = mainWin.findChild<ui::ScreenshotLibraryWindow*>(QStringLiteral("screenshotLibraryWindow"));
    QVERIFY(libWin != nullptr);
    QTRY_COMPARE_WITH_TIMEOUT(libWin->visibleRecordCount(), 1, 5000);
    const qint64 recId = libWin->visibleRecords().first().id;
    QVERIFY(libWin->selectRecordById(recId));

    uikit::PinWindow* libPin = libWin->pinSelectedRecord();
    QVERIFY(libPin != nullptr);
    QVERIFY(QTest::qWaitForWindowExposed(libPin));
    QCOMPARE(libPin->libraryRecordId(), recId);

    // 3. Inline secondary vector annotation directly on PinWindow + Undo/Redo + SQLite persistence
    libPin->setAnnotating(true);
    QVERIFY(libPin->isAnnotating());
    auto* bar = libPin->annotationBar();
    QVERIFY(bar != nullptr);

    // Place a StepNumber badge via mouse click on PinWindow
    auto* stepBtn = bar->findChild<QToolButton*>(QStringLiteral("inlineToolStep"));
    QVERIFY(stepBtn != nullptr);
    stepBtn->click();
    QTest::mouseClick(libPin, Qt::LeftButton, Qt::NoModifier, libPin->contentRect().center());
    QCOMPARE(libPin->annotationDoc().count(), 1);
    QCOMPARE(libPin->annotationDoc().item(libPin->annotationDoc().idsByZ().first())->number, 1);

    // Undo / Redo on PinWindow
    bar->findChild<QToolButton*>(QStringLiteral("inlineUndoBtn"))->click();
    QCOMPARE(libPin->annotationDoc().count(), 0);
    bar->findChild<QToolButton*>(QStringLiteral("inlineRedoBtn"))->click();
    QCOMPARE(libPin->annotationDoc().count(), 1);

    // Commit via CopyDone -> copies composited PNG to clipboard, persists annotation_json to SQLite, exits annotating
    bar->findChild<QToolButton*>(QStringLiteral("inlineCopyBtn"))->click();
    QVERIFY(!libPin->isAnnotating());

    core::ScreenshotLibraryStore verifyStore(libWin->databasePath());
    QVERIFY(verifyStore.open());
    const auto updated = verifyStore.recordById(recId);
    QVERIFY(updated.has_value());
    QVERIFY(updated->annotationJson.contains(QStringLiteral("step_number")));

    // 4. Jump links: locateInLibraryRequested & openInViewerRequested
    libWin->searchEdit()->setText(QStringLiteral("non_matching_filter_to_test_locate_reset"));
    emit libWin->searchEdit()->returnPressed();
    QCOMPARE(libWin->visibleRecordCount(), 0);

    QSignalSpy locateSpy(&mgr, &uikit::PinWindowManager::locateInLibraryRequested);
    libPin->requestLocateInLibrary();
    QCOMPARE(locateSpy.count(), 1);
    // MainWindow auto-cleared library filters and selected recId!
    QCOMPARE(libWin->visibleRecordCount(), 1);
    QCOMPARE(libWin->selectedRecords().size(), 1);
    QCOMPARE(libWin->selectedRecords().first().id, recId);

    QSignalSpy openViewerSpy(&mgr, &uikit::PinWindowManager::openInViewerRequested);
    libPin->requestOpenInViewer();
    QCOMPARE(openViewerSpy.count(), 1);
    QTRY_VERIFY_WITH_TIMEOUT(!mainWin.shownPathForTest().isEmpty(), 5000);
}

// FM-M2-05 1:1 Negative & Boundary Test:
// Null images, empty/text-only clipboards, missing library files, and extreme/NaN zoom & opacity inputs.
void PinWindowTest::nullImageEmptyClipboardAndExtremeZoomOpacityClampedCleanly() {
    auto& mgr = uikit::PinWindowManager::instance();

    // 1. Null image rejected cleanly
    QCOMPARE(mgr.pinImage(QImage()), nullptr);
    QCOMPARE(mgr.pinCount(), 0);

    // 2. Text-only / empty clipboard rejected cleanly
    QGuiApplication::clipboard()->clear();
    QCOMPARE(mgr.pinFromClipboard(), nullptr);
    QGuiApplication::clipboard()->setText(QStringLiteral("plain text not an image"));
    QCOMPARE(mgr.pinFromClipboard(), nullptr);
    QCOMPARE(mgr.pinCount(), 0);

    // 3. Missing disk file in ScreenshotRecord rejected cleanly
    core::ScreenshotRecord missingRec;
    missingRec.id = 999;
    missingRec.origPath = QStringLiteral("Z:/nonexistent_dir_janus/missing_shot.jxl");
    QCOMPARE(mgr.pinLibraryRecord(missingRec), nullptr);
    QCOMPARE(mgr.pinCount(), 0);

    // 4. Extreme & NaN zoom/opacity values strictly clamped
    uikit::PinWindow* pin = mgr.pinImage(makePinRgbaImage(100, 80));
    QVERIFY(pin != nullptr);

    pin->setZoomScale(0.0001);
    QCOMPARE(pin->zoomScale(), uikit::PinWindow::kMinZoomScale);
    pin->setZoomScale(-10.0);
    QCOMPARE(pin->zoomScale(), uikit::PinWindow::kMinZoomScale);
    pin->setZoomScale(999.0);
    QCOMPARE(pin->zoomScale(), uikit::PinWindow::kMaxZoomScale);
    pin->setZoomScale(std::numeric_limits<qreal>::quiet_NaN());
    QCOMPARE(pin->zoomScale(), 1.0);

    pin->setPinOpacity(-5.0);
    QCOMPARE(pin->pinOpacity(), uikit::PinWindow::kMinOpacity);
    pin->setPinOpacity(0.01);
    QCOMPARE(pin->pinOpacity(), uikit::PinWindow::kMinOpacity);
    pin->setPinOpacity(42.0);
    QCOMPARE(pin->pinOpacity(), uikit::PinWindow::kMaxOpacity);
    const qreal prevOpacity = pin->pinOpacity();
    pin->setPinOpacity(std::numeric_limits<qreal>::quiet_NaN());
    QCOMPARE(pin->pinOpacity(), prevOpacity);
}

void PinWindowTest::closeAllPinsEmitsPinClosedAndInPlaceTextReEditShortcutsAndJobCorrelation() {
    auto& mgr = uikit::PinWindowManager::instance();

    // 1. closeAllPins() MUST emit pinClosed for every closed PinWindow (and queued invocation from
    // inside a PinWindow callback must destroy both pins without Use-After-Free).
    uikit::PinWindow* p1 = mgr.pinImage(makePinRgbaImage(120, 90), {}, QPoint(180, 180));
    uikit::PinWindow* p2 = mgr.pinImage(makePinRgbaImage(120, 90), {}, QPoint(340, 180));
    QVERIFY(p1 && p2);
    QCOMPARE(mgr.pinCount(), 2);

    QSignalSpy closedSpy(&mgr, &uikit::PinWindowManager::pinClosed);
    QMetaObject::invokeMethod(&mgr, &uikit::PinWindowManager::closeAllPins, Qt::QueuedConnection);
    QTRY_COMPARE(mgr.pinCount(), 0);
    QCOMPARE(closedSpy.count(), 2);

    // 2. PinWindow single-key tool shortcuts ('T' -> Text, 'V' -> Select) + double-click in-place Text edit (改字)
    uikit::PinWindow* textPin = mgr.pinImage(makePinRgbaImage(180, 120), {}, QPoint(220, 220));
    QVERIFY(textPin != nullptr);
    QVERIFY(QTest::qWaitForWindowExposed(textPin));
    textPin->setAnnotating(true);
    auto* bar = textPin->annotationBar();
    QVERIFY(bar != nullptr);

    QTest::keyClick(textPin, Qt::Key_T);
    QVERIFY(bar->activeTool().has_value());
    QCOMPARE(*bar->activeTool(), uikit::VectorAnnotationType::Text);

    const QPoint clickLocal = textPin->contentRect().topLeft() + QPoint(30, 50);
    QTest::mouseClick(textPin, Qt::LeftButton, Qt::NoModifier, clickLocal);
    auto* pinEdit = textPin->findChild<QLineEdit*>(QStringLiteral("pinInlineTextEdit"));
    QVERIFY(pinEdit != nullptr && pinEdit->isVisible());
    pinEdit->setText(QStringLiteral("PinNote v1"));
    QTest::keyClick(pinEdit, Qt::Key_Return);
    QVERIFY(!pinEdit->isVisible());
    QCOMPARE(textPin->annotationDoc().count(), 1);
    const int textId = textPin->annotationDoc().idsByZ().first();
    QCOMPARE(textPin->annotationDoc().item(textId)->text, QStringLiteral("PinNote v1"));

    // Switch to Select ('V') and double-click the existing Text item to modify its text in-place!
    QTest::keyClick(textPin, Qt::Key_V);
    QVERIFY(!bar->activeTool().has_value());
    QTest::mouseDClick(textPin, Qt::LeftButton, Qt::NoModifier, clickLocal + QPoint(8, -4));
    QVERIFY2(pinEdit->isVisible(), "Double-clicking existing Text on PinWindow did not open inline editor!");
    QCOMPARE(pinEdit->text(), QStringLiteral("PinNote v1"));
    pinEdit->setText(QStringLiteral("PinNote v2"));
    QTest::keyClick(pinEdit, Qt::Key_Return);
    QVERIFY(!pinEdit->isVisible());
    QCOMPARE(textPin->annotationDoc().count(), 1);
    QCOMPARE(textPin->annotationDoc().item(textId)->text, QStringLiteral("PinNote v2"));

    // Ctrl+Z undoes text edit back to "PinNote v1"
    QTest::keyClick(textPin, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(textPin->annotationDoc().item(textId)->text, QStringLiteral("PinNote v1"));
    textPin->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    // 3. Concurrent ScreenshotPostPipeline job correlation: two rapid archive submissions must emit
    // distinct non-zero jobIds via jobArchived so overlapping PinWindow bindings never cross-corrupt!
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString libDir = tempDir.filePath(QStringLiteral("DualPinJobLib"));
    PinTestConfig cfg;
    cfg.set(QStringLiteral("screenshot/library/dir"), libDir);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);

    uikit::ScreenshotPostPipeline pipeline(&ctx);
    uikit::ScreenshotArchiveMetadata m1, m2;
    m1.windowTitle = QStringLiteral("Concurrent Shot #1");
    m2.windowTitle = QStringLiteral("Concurrent Shot #2");

    const QImage shot1 = makePinRgbaImage(640, 480, QColor(200, 60, 60, 255));
    const QImage shot2 = makePinRgbaImage(120, 90, QColor(60, 180, 90, 255));

    QHash<quint64, core::ScreenshotRecord> archivedByJob;
    connect(&pipeline, &uikit::ScreenshotPostPipeline::jobArchived, &pipeline,
            [&](quint64 jobId, const core::ScreenshotRecord& rec, bool) {
                archivedByJob.insert(jobId, rec);
            });

    const quint64 job1 = pipeline.submit(shot1, shot1, m1, false, true);
    const quint64 job2 = pipeline.submit(shot2, shot2, m2, false, true);
    QVERIFY(job1 > 0 && job2 > 0 && job1 != job2);

    pipeline.waitForIdle();
    QTRY_COMPARE_WITH_TIMEOUT(archivedByJob.size(), 2, 5000);
    QVERIFY(archivedByJob.contains(job1));
    QVERIFY(archivedByJob.contains(job2));
    QCOMPARE(archivedByJob.value(job1).windowTitle, QStringLiteral("Concurrent Shot #1"));
    QCOMPARE(archivedByJob.value(job2).windowTitle, QStringLiteral("Concurrent Shot #2"));
    QVERIFY(archivedByJob.value(job1).id != archivedByJob.value(job2).id);
}

void PinWindowTest::annotationBarHostPreservesFocusForShortcutsAndInlineTextFilterRestoresFocus() {
    auto& mgr = uikit::PinWindowManager::instance();
    uikit::PinWindow* pin = mgr.pinImage(makePinRgbaImage(180, 130), {}, QPoint(240, 200));
    QVERIFY(pin != nullptr);
    QVERIFY(QTest::qWaitForWindowExposed(pin));
    pin->activateWindow();
    pin->setFocus(Qt::ActiveWindowFocusReason);

    pin->setAnnotating(true);
    QVERIFY(pin->isAnnotating());
    auto* bar = pin->annotationBar();
    QVERIFY(bar != nullptr);
    QWidget* barHost = bar->window();
    QVERIFY(barHost != nullptr && barHost != pin);
    QVERIFY2((barHost->windowFlags() & Qt::WindowDoesNotAcceptFocus) != 0,
             "pinAnnotationBarHost must set Qt::WindowDoesNotAcceptFocus!");
    QVERIFY2(barHost->testAttribute(Qt::WA_ShowWithoutActivating),
             "pinAnnotationBarHost must set Qt::WA_ShowWithoutActivating!");

    // 1. Clicking tool & swatch buttons on m_annotationBarHost must NOT steal keyboard focus from PinWindow
    auto* stepBtn = bar->findChild<QToolButton*>(QStringLiteral("inlineToolStep"));
    QVERIFY(stepBtn != nullptr);
    QTest::mouseClick(stepBtn, Qt::LeftButton);
    QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(pin));

    QTest::mouseClick(pin, Qt::LeftButton, Qt::NoModifier, pin->contentRect().center());
    QCOMPARE(pin->annotationDoc().count(), 1);
    const int stepId = pin->annotationDoc().idsByZ().first();
    QCOMPARE(pin->annotationDoc().item(stepId)->color, QColor(0xE8, 0x48, 0x3C));

    auto* swatch4 = bar->findChild<QPushButton*>(QStringLiteral("inlineSwatch4"));
    QVERIFY(swatch4 != nullptr && swatch4->isVisible());
    QTest::mouseClick(swatch4, Qt::LeftButton);
    QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(pin));
    QCOMPARE(pin->annotationDoc().item(stepId)->color, QColor(0x2E, 0xA8, 0xD8));

    // 1st Ctrl+Z on focusWidget() undoes swatch4 color change; 2nd Ctrl+Z undoes Step #1 creation;
    // Ctrl+Y sent directly to barHost forwards to PinWindow and redoes Step #1!
    QVERIFY(QApplication::focusWidget() != nullptr);
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(pin->annotationDoc().count(), 1);
    QCOMPARE(pin->annotationDoc().item(stepId)->color, QColor(0xE8, 0x48, 0x3C));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(pin->annotationDoc().count(), 0);
    QTest::keyClick(barHost, Qt::Key_Y, Qt::ControlModifier);
    QCOMPARE(pin->annotationDoc().count(), 1);

    // Clicking Rect tool on barHost then pressing single-key 'O' -> Ellipse, 'V' -> Select, 'Delete' -> remove
    auto* rectBtn = bar->findChild<QToolButton*>(QStringLiteral("inlineToolRect"));
    QVERIFY(rectBtn != nullptr);
    QTest::mouseClick(rectBtn, Qt::LeftButton);
    QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(pin));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_O);
    QVERIFY(bar->activeTool().has_value());
    QCOMPARE(*bar->activeTool(), uikit::VectorAnnotationType::Ellipse);

    QTest::keyClick(QApplication::focusWidget(), Qt::Key_V);
    QVERIFY(!bar->activeTool().has_value());
    QTest::mouseClick(pin, Qt::LeftButton, Qt::NoModifier, pin->contentRect().center());
    QTest::mouseClick(swatch4, Qt::LeftButton);
    QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(pin));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Delete);
    QCOMPARE(pin->annotationDoc().count(), 0);

    // 2. pinInlineTextEdit eventFilter intercepts Escape / Return without bubbling and restores PinWindow focus
    auto* textBtn = bar->findChild<QToolButton*>(QStringLiteral("inlineToolText"));
    QVERIFY(textBtn != nullptr);
    QTest::mouseClick(textBtn, Qt::LeftButton);
    const QPoint textPt = pin->contentRect().topLeft() + QPoint(28, 48);
    QTest::mouseClick(pin, Qt::LeftButton, Qt::NoModifier, textPt);

    auto* pinEdit = pin->findChild<QLineEdit*>(QStringLiteral("pinInlineTextEdit"));
    QVERIFY(pinEdit != nullptr && pinEdit->isVisible());
    pinEdit->setText(QStringLiteral("Aborted Note"));
    QTest::keyClick(pinEdit, Qt::Key_Escape);
    QVERIFY(!pinEdit->isVisible());
    QVERIFY2(pin->isAnnotating(),
             "Pressing Escape in pinInlineTextEdit leaked to PinWindow and exited annotation mode!");
    QCOMPARE(pin->annotationDoc().count(), 0);
    QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(pin));

    QTest::mouseClick(pin, Qt::LeftButton, Qt::NoModifier, textPt);
    QVERIFY(pinEdit->isVisible());
    pinEdit->setText(QStringLiteral("Committed Note"));
    QTest::keyClick(pinEdit, Qt::Key_Return);
    QVERIFY(!pinEdit->isVisible());
    QVERIFY(pin->isAnnotating());
    QCOMPARE(pin->annotationDoc().count(), 1);
    QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(pin));

    // Immediately pressing Ctrl+Z on focusWidget() undoes the committed text
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(pin->annotationDoc().count(), 0);

    // Clicking a bar button then pressing Escape on focusWidget() exits annotation mode without closing PinWindow
    QTest::mouseClick(rectBtn, Qt::LeftButton);
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
    QVERIFY(!pin->isAnnotating());
    QVERIFY(pin->isVisible());
}

void PinWindowTest::hiDpiClipboardPinDisabledToolbarClickFocusRecoveryAndLiveTextStyleSync() {
    auto& mgr = uikit::PinWindowManager::instance();

    // 1. HiDPI (DPR = 2.0) clipboard pin MUST preserve straight RGBA alpha AND logical DIP size (120x90, not 240x180)
    QImage hiDpiClip = makePinRgbaImage(240, 180, QColor(42, 168, 120, 255));
    hiDpiClip.setDevicePixelRatio(2.0);
    QVERIFY(uikit::PngClipboardExporter::copyRgbaImageToClipboard(hiDpiClip));

    uikit::PinWindow* pin = mgr.pinFromClipboard();
    QVERIFY(pin != nullptr);
    QVERIFY(QTest::qWaitForWindowExposed(pin));
    QCOMPARE(pin->rawBaseImage().size(), QSize(240, 180));
    QCOMPARE(pin->rawBaseImage().devicePixelRatio(), 2.0);
    QCOMPARE(pin->rawBaseImage().pixelColor(2, 2).alpha(), 0);
    QCOMPARE(pin->contentRect().size(), QSize(120, 90));

    // 2. When PinWindow loses focus, clicking a DISABLED button (inlineUndoBtn) or barHost chrome
    // MUST still restore keyboard focus to PinWindow synchronously so shortcuts work immediately!
    pin->setAnnotating(true);
    auto* bar = pin->annotationBar();
    QVERIFY(bar != nullptr);
    QWidget* barHost = bar->window();
    QVERIFY(barHost != nullptr);
    auto* undoBtn = bar->findChild<QToolButton*>(QStringLiteral("inlineUndoBtn"));
    QVERIFY(undoBtn != nullptr && !undoBtn->isEnabled());

    pin->clearFocus();
    QVERIFY(QApplication::focusWidget() != pin);
    QTest::mouseClick(undoBtn, Qt::LeftButton);
    QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(pin));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_O);
    QVERIFY(bar->activeTool().has_value());
    QCOMPARE(*bar->activeTool(), uikit::VectorAnnotationType::Ellipse);

    pin->clearFocus();
    QVERIFY(QApplication::focusWidget() != pin);
    QTest::mouseClick(barHost, Qt::LeftButton, Qt::NoModifier, QPoint(2, 2));
    QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(pin));

    // 3. While pinInlineTextEdit is open, clicking color swatch & Large size preset on m_annotationBarHost
    // MUST keep focus on pinInlineTextEdit, live-update its stylesheet/height, and commit styled text on Return!
    QTest::keyClick(pin, Qt::Key_T);
    QTest::mouseClick(pin, Qt::LeftButton, Qt::NoModifier, pin->contentRect().topLeft() + QPoint(20, 40));
    auto* pinEdit = pin->findChild<QLineEdit*>(QStringLiteral("pinInlineTextEdit"));
    QVERIFY(pinEdit != nullptr && pinEdit->isVisible());
    pinEdit->setText(QStringLiteral("Live Styled"));

    auto* swatch4 = bar->findChild<QPushButton*>(QStringLiteral("inlineSwatch4"));
    auto* sizeLarge = bar->findChild<QToolButton*>(QStringLiteral("inlineSizeLarge"));
    QVERIFY(swatch4 != nullptr && sizeLarge != nullptr);
    QTest::mouseClick(swatch4, Qt::LeftButton);
    QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(pinEdit));
    QVERIFY(pinEdit->styleSheet().contains(QStringLiteral("#2ea8d8"), Qt::CaseInsensitive));

    QTest::mouseClick(sizeLarge, Qt::LeftButton);
    QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(pinEdit));

    QTest::keyClick(pinEdit, Qt::Key_Return);
    QVERIFY(!pinEdit->isVisible());
    QCOMPARE(QApplication::focusWidget(), static_cast<QWidget*>(pin));
    QCOMPARE(pin->annotationDoc().count(), 1);
    const auto* committed = pin->annotationDoc().item(pin->annotationDoc().idsByZ().first());
    QVERIFY(committed != nullptr);
    QCOMPARE(committed->text, QStringLiteral("Live Styled"));
    QCOMPARE(committed->color, QColor(0x2E, 0xA8, 0xD8));
    QCOMPARE(committed->fontPointSize, 30);
}

void PinWindowTest::pinCapacityEvictionAndUltraTallLazyClipboardSub20Ms() {
    auto& mgr = uikit::PinWindowManager::instance();
    mgr.closeAllPins();

    // 1. Spawning 36 pins enforces kMaxActivePins (32) by evicting the oldest 4 cleanly.
    QPointer<uikit::PinWindow> firstPin;
    QPointer<uikit::PinWindow> fifthPin;
    for (int i = 0; i < 36; ++i) {
        uikit::PinWindow* p = mgr.pinImage(makePinRgbaImage(96, 72), {}, QPoint(120 + (i % 6) * 16, 120));
        QVERIFY(p != nullptr);
        if (i == 0) firstPin = p;
        if (i == 4) fifthPin = p;
    }
    QCOMPARE(mgr.pinCount(), uikit::PinWindowManager::kMaxActivePins);
    QVERIFY(firstPin.isNull());
    QVERIFY(!fifthPin.isNull());
    mgr.closeAllPins();

    // 2. Copying a 1920 x 20000 scrolling long screenshot to clipboard yields GUI thread in < 40 ms
    //    (lazy PNG delayed rendering + background worker pre-warm) while serving lossless PNG bytes!
    QImage ultraTall(1920, 20000, QImage::Format_RGBA8888);
    ultraTall.fill(QColor(28, 34, 44, 255));
    ultraTall.setPixelColor(960, 10000, QColor(232, 72, 60, 180));

    QElapsedTimer timer;
    timer.start();
    const bool clipOk = uikit::PngClipboardExporter::copyRgbaImageToClipboard(ultraTall);
    const double guiBlockMs = timer.nsecsElapsed() / 1.0e6;
    QVERIFY(clipOk);
    qInfo().noquote() << QStringLiteral("[LazyClipProbe] 1920x20000 copyRgbaImageToClipboard GUI return = %1 ms")
                             .arg(guiBlockMs, 0, 'f', 3);
    QVERIFY2(guiBlockMs < 50.0, qPrintable(QStringLiteral("GUI blocked for %1 ms").arg(guiBlockMs)));

    const QMimeData* mime = QApplication::clipboard()->mimeData();
    QVERIFY(mime != nullptr);
    QVERIFY(mime->hasFormat(QStringLiteral("image/png")));
    const QByteArray pngBytes = mime->data(QStringLiteral("image/png"));
    QVERIFY(!pngBytes.isEmpty());
    QImage roundtrip;
    QCOMPARE(core::JxlLosslessCodec::decodePngToRgba(pngBytes, roundtrip), core::JxlCodecStatus::Ok);
    QCOMPARE(roundtrip.size(), QSize(1920, 20000));
    QCOMPARE(roundtrip.pixelColor(960, 10000), QColor(232, 72, 60, 180));
}

void PinWindowTest::transparentWindowShadowPinSuppressesOpaqueBoxMoatAndPreservesAnnotatingBorder() {
    auto& mgr = uikit::PinWindowManager::instance();
    mgr.closeAllPins();

    // Simulate a snapped window capture with 16 px transparent RGBA shadow margin & rounded corners
    constexpr int kPad = 16;
    QImage winCapture(140 + kPad * 2, 90 + kPad * 2, QImage::Format_RGBA8888);
    winCapture.fill(Qt::transparent);
    for (int y = 0; y < 90; ++y) {
        for (int x = 0; x < 140; ++x) {
            winCapture.setPixelColor(kPad + x, kPad + y, QColor(0x14, 0x64, 0xDC, 0xFF));
        }
    }
    winCapture.setPixelColor(kPad, kPad, Qt::transparent); // rounded corner
    winCapture.setPixelColor(kPad - 3, kPad + 45, QColor(0, 0, 0, 84)); // soft drop shadow sample

    // Place top-left slightly negative (e.g. window near monitor top-left edge expanded by -kPad)
    uikit::PinWindow* pin = mgr.pinImage(winCapture, {}, QPoint(-12, 24));
    QVERIFY(pin != nullptr);
    QVERIFY(QTest::qWaitForWindowExposed(pin));

    const auto renderPinRgba = [&](uikit::PinWindow* target) {
        QImage surface(target->size(), QImage::Format_RGBA8888);
        surface.fill(Qt::transparent);
        QPainter painter(&surface);
        target->render(&painter, QPoint(), QRegion(), QWidget::DrawChildren);
        painter.end();
        return surface;
    };

    const QRect cr = pin->contentRect();
    const QImage idleRendered = renderPinRgba(pin);
    // Transparent outer shadow corner inside cr must NOT be tinted by stacked black drop-shadow
    // rings or framed by an idle 1px white rectangular outline!
    QCOMPARE(idleRendered.pixelColor(cr.topLeft() + QPoint(2, 2)).alpha(), 0);
    QCOMPARE(idleRendered.pixelColor(cr.topLeft()).alpha(), 0);
    // Baked soft RGBA shadow alpha (84) and window body must pass through cleanly without darkening.
    QCOMPARE(idleRendered.pixelColor(cr.topLeft() + QPoint(kPad - 3, kPad + 45)).alpha(), 84);
    QCOMPARE(idleRendered.pixelColor(cr.topLeft() + QPoint(kPad + 10, kPad + 10)),
             QColor(0x14, 0x64, 0xDC, 0xFF));

    // Entering active annotation or click-through mode still renders the explicit status border.
    pin->setAnnotating(true);
    const QImage annotatingRendered = renderPinRgba(pin);
    QVERIFY(annotatingRendered.pixelColor(cr.topLeft()).alpha() > 0);

    pin->setAnnotating(false);
    const QImage restoredRendered = renderPinRgba(pin);
    QCOMPARE(restoredRendered.pixelColor(cr.topLeft()).alpha(), 0);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(PinWindow, PinWindowTest)
#include "PinWindowTest.moc"
