#include "RhiResidencyWidget.h"
#include "janus/ui/GpuProbe.h"

#include <QColorSpace>
#include <QDir>
#include <QEvent>
#include <QLabel>
#include <QScreen>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>
#include <qrhiwidget.h>
#include <limits>

using Widget = janus::ui::RhiResidencyWidget;
using Result = Widget::ReadbackResult;

namespace {
QImage pattern()
{
    QImage image(8, 8, QImage::Format_RGBA8888);
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            image.setPixelColor(x, y, y < 4 ? (x < 4 ? QColor(255, 0, 0) : QColor(0, 255, 0))
                                          : (x < 4 ? QColor(0, 0, 255) : QColor(240, 160, 80, 128)));
    image.setColorSpace(QColorSpace::DisplayP3);
    image.setDotsPerMeterX(3780);
    image.setDotsPerMeterY(4724);
    image.setDevicePixelRatio(1.5);
    return image;
}

Result resultFor(const QSignalSpy &spy, quint64 id)
{
    for (const auto &args : spy)
        if (args.at(0).toULongLong() == id)
            return qvariant_cast<Result>(args.at(2));
    return {};
}

int countFor(const QSignalSpy &spy, quint64 id)
{
    int count = 0;
    for (const auto &args : spy)
        count += args.at(0).toULongLong() == id;
    return count;
}

bool nativeEnabled()
{
#ifdef Q_OS_WIN
    return qEnvironmentVariableIntValue("JANUS_TEST_NATIVE_RHI") == 1
        && QGuiApplication::platformName() == QStringLiteral("windows");
#else
    return false;
#endif
}

QColor logicalPixel(const QImage &image, const QSize &logicalSize, const QPoint &point)
{
    return image.pixelColor(qRound(point.x() * image.width() / qreal(logicalSize.width())),
                            qRound(point.y() * image.height() / qreal(logicalSize.height())));
}
} // namespace

class RhiResidencyWidgetTest final : public QObject {
    Q_OBJECT
private slots:
    void sourceAdmissionAndTransformValidation()
    {
        if (QGuiApplication::platformName() != QStringLiteral("windows"))
            QVERIFY(!janus::ui::GpuProbe::d3d11Supported());
        Widget widget;
        QCOMPARE(Widget::maximumSourceBytes(), qint64(64 * 1024 * 1024));
        QCOMPARE(widget.maximumTextureDimension(), 8192);
        QVERIFY(widget.supportsSourceSize(QSize(4096, 4096)));
        QVERIFY(widget.supportsSourceSize(QSize(8192, 2048)));
        QVERIFY(!widget.supportsSourceSize(QSize(8193, 1)));
        QVERIFY(!widget.supportsSourceSize(QSize(4097, 4096)));
        QVERIFY(!widget.supportsSourceSize(QSize(0, 3)));
        QVERIFY(!widget.supportsSourceSize(QSize(INT_MAX, INT_MAX)));
        QTransform valid;
        valid.translate(11, -15);
        valid.rotate(90);
        valid.scale(2.5, -3);
        QVERIFY(widget.setSourceToViewportTransform(valid));
        const quint64 revision = widget.presentationRevision();
        QVERIFY(widget.setSourceToViewportTransform(valid));
        QCOMPARE(widget.presentationRevision(), revision);
        QVERIFY(!widget.setSourceToViewportTransform(QTransform::fromScale(0, 1)));
        QTransform perspective;
        perspective.setMatrix(1, 0, 0.1, 0, 1, 0, 0, 0, 1);
        QVERIFY(!widget.setSourceToViewportTransform(perspective));
        QVERIFY(!widget.setSourceToViewportTransform(
            QTransform::fromTranslate(std::numeric_limits<qreal>::infinity(), 0)));
        QCOMPARE(widget.presentationRevision(), revision);
        widget.resetSourceToViewportTransform();
        QCOMPARE(widget.presentationRevision(), revision + 1);
        QSignalSpy failed(&widget, &Widget::renderFailed);
        QImage oversized(8193, 1, QImage::Format_RGB32);
        oversized.fill(Qt::cyan);
        widget.setTile(oversized);
        QCOMPARE(widget.residencyState(), Widget::ResidencyState::CpuFallback);
        QCOMPARE(widget.cpuTile().format(), QImage::Format_RGB32);
        QCOMPARE(failed.count(), 0);
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(failed.first().first().toULongLong(), widget.generation());
        QVERIFY(!failed.first().at(1).toString().isEmpty());
        QVERIFY(widget.readbackTile().succeeded());
        widget.setTile(pattern());
        QCOMPARE(widget.residencyState(), Widget::ResidencyState::UploadPending);
        QVERIFY(widget.testAttribute(Qt::WA_TransparentForMouseEvents));
    }

    void cpuFallbackAndGenerationAreDeterministic()
    {
        Widget widget;
        QCOMPARE(widget.backend(), Widget::Backend::Null);
        QCOMPARE(widget.residencyState(), Widget::ResidencyState::CpuFallback);
        QVERIFY(!widget.hardwareAccelerated());
        QVERIFY(widget.activeBackendName().isEmpty());
        QVERIFY(!widget.readbackTile().succeeded());
        const QImage tile = pattern();
        widget.setTile(tile);
        QCOMPARE(widget.generation(), quint64(1));
        QCOMPARE(widget.residencyState(), Widget::ResidencyState::UploadPending);
        const auto fallback = widget.readbackTile();
        QCOMPARE(fallback.source, Widget::ReadbackSource::CpuFallback);
        QVERIFY(fallback.succeeded());
        QCOMPARE(fallback.image, tile);
        QCOMPARE(fallback.image.colorSpace(), tile.colorSpace());
        widget.setTile({});
        QCOMPARE(widget.generation(), quint64(2));
        QCOMPARE(widget.residencyState(), Widget::ResidencyState::CpuFallback);
        QVERIFY(!widget.readbackTile().succeeded());
    }

    void asynchronousFallbackAndEmptyFailure()
    {
        Widget widget;
        QSignalSpy completed(&widget, &Widget::readbackFinished);
        const quint64 empty = widget.requestReadback();
        QCOMPARE(completed.count(), 0);
        QTRY_COMPARE(completed.count(), 1);
        QCOMPARE(resultFor(completed, empty).status, Result::Status::Failed);
        QVERIFY(!resultFor(completed, empty).error.isEmpty());
        const QImage tile = pattern();
        widget.setTile(tile);
        const quint64 request = widget.requestReadback();
        QCOMPARE(completed.count(), 1);
        QTRY_COMPARE(completed.count(), 2);
        const auto result = resultFor(completed, request);
        QVERIFY(result.succeeded());
        QCOMPARE(result.source, Widget::ReadbackSource::CpuFallback);
        QCOMPARE(result.image, tile);
        QCOMPARE(result.image.dotsPerMeterX(), tile.dotsPerMeterX());
        QCOMPARE(result.image.dotsPerMeterY(), tile.dotsPerMeterY());
        QCOMPARE(result.image.devicePixelRatio(), tile.devicePixelRatio());
        QCOMPARE(widget.pendingReadbackCount(), 0);
    }

    void cancellationAndSourceChangesCompleteExactlyOnce()
    {
        Widget widget;
        widget.setTile(pattern());
        QSignalSpy completed(&widget, &Widget::readbackFinished);
        const quint64 canceled = widget.requestReadback();
        widget.cancelReadback(canceled);
        widget.cancelReadback(canceled);
        const quint64 changed = widget.requestReadback();
        widget.setTile(QImage(3, 7, QImage::Format_RGBA8888));
        const quint64 current = widget.requestReadback();
        QTRY_COMPARE(completed.count(), 3);
        QCOMPARE(resultFor(completed, canceled).status, Result::Status::Canceled);
        QCOMPARE(resultFor(completed, changed).status, Result::Status::Canceled);
        QCOMPARE(resultFor(completed, current).image.size(), QSize(3, 7));
        QCOMPARE(countFor(completed, canceled), 1);
        QCOMPARE(countFor(completed, changed), 1);
        for (const auto &args : completed) {
            const quint64 id = args.at(0).toULongLong();
            QCOMPARE(args.at(1).toULongLong(), id == current ? quint64(2) : quint64(1));
        }
        QCoreApplication::processEvents();
        QCOMPARE(completed.count(), 3);
    }

    void queueIsBoundedAndRecovers()
    {
        Widget widget;
        widget.setTile(pattern());
        QSignalSpy completed(&widget, &Widget::readbackFinished);
        QList<quint64> requests;
        for (int i = 0; i < 5; ++i)
            requests << widget.requestReadback();
        QCOMPARE(widget.pendingReadbackCount(), 4);
        QTRY_COMPARE(completed.count(), 5);
        for (int i = 0; i < 4; ++i)
            QVERIFY(resultFor(completed, requests[i]).succeeded());
        QCOMPARE(resultFor(completed, requests.last()).status, Result::Status::Failed);
        const quint64 retry = widget.requestReadback();
        QTRY_COMPARE(completed.count(), 6);
        QVERIFY(resultFor(completed, retry).succeeded());
    }

    void sourceChangeBeforeQueuedSignalCancelsSuccess()
    {
        Widget widget;
        widget.setTile(pattern());
        QSignalSpy completed(&widget, &Widget::readbackFinished);
        const quint64 request = widget.requestReadback();
        auto *renderer = widget.findChild<QRhiWidget *>();
        QVERIFY(renderer);
        QCoreApplication::sendPostedEvents(renderer, QEvent::MetaCall);
        QCOMPARE(completed.count(), 0);
        widget.setTile({});
        QTRY_COMPARE(completed.count(), 1);
        QCOMPARE(resultFor(completed, request).status, Result::Status::Canceled);
    }

    void destroyingQueuedRequestDoesNotDeliver()
    {
        int callbacks = 0;
        auto widget = std::make_unique<Widget>();
        widget->setTile(pattern());
        connect(widget.get(), &Widget::readbackFinished, this, [&] { ++callbacks; });
        widget->requestReadback();
        widget.reset();
        QCoreApplication::processEvents();
        QCOMPARE(callbacks, 0);
    }

    void nullResourceLifecycleLocksBackend()
    {
        Widget widget;
        QVERIFY(widget.setBackend(Widget::Backend::Null));
        widget.setTile(pattern());
        widget.resize(64, 64);
        QVERIFY(widget.grabRenderedImage().isNull());
        widget.show();
        QCoreApplication::processEvents();
        if (QGuiApplication::platformName() == QStringLiteral("offscreen")) {
            QVERIFY(widget.activeBackendName().isEmpty());
            QCOMPARE(widget.residencyState(), Widget::ResidencyState::CpuFallback);
            QVERIFY(widget.grabRenderedImage().isNull());
            QVERIFY(!widget.setBackend(Widget::Backend::Direct3D11));
            return;
        }
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        QTRY_COMPARE(widget.residencyState(), Widget::ResidencyState::TextureResident);
        QCOMPARE(widget.activeBackendName(), QStringLiteral("Null"));
        QCOMPARE(widget.residencyState(), Widget::ResidencyState::TextureResident);
        QVERIFY(!widget.hardwareAccelerated());
        QVERIFY(!widget.setBackend(Widget::Backend::Direct3D11));
        QCOMPARE(widget.backend(), Widget::Backend::Null);
        // Synchronous access never claims a hardware texture read.
        QCOMPARE(widget.readbackTile().source, Widget::ReadbackSource::CpuFallback);
        widget.setTile({});
        widget.grabRenderedImage();
        QCOMPARE(widget.residencyState(), Widget::ResidencyState::CpuFallback);
    }

    void d3d11RendersImageAndResizes()
    {
        if (!nativeEnabled())
            QSKIP("Set JANUS_TEST_NATIVE_RHI=1 and use -platform windows for native D3D11 validation.");
        QVERIFY(janus::ui::GpuProbe::d3d11Supported());
        Widget widget;
        QVERIFY(widget.setBackend(Widget::Backend::Direct3D11));
        widget.setTile(pattern());
        widget.resize(256, 128);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        QTRY_COMPARE(widget.residencyState(), Widget::ResidencyState::TextureResident);
        const QImage frame = widget.grabRenderedImage();
        QVERIFY(!frame.isNull());
        QCOMPARE(widget.activeBackendName(), QStringLiteral("D3D11"));
        qInfo() << "D3D11 adapter:" << widget.adapterName() << "hardware:" << widget.hardwareAccelerated();
        QVERIFY(!widget.adapterName().isEmpty());
        if (qEnvironmentVariableIntValue("QSG_RHI_PREFER_SOFTWARE_RENDERER") == 1)
            QVERIFY(!widget.hardwareAccelerated());
        QCOMPARE(frame.format(), QImage::Format_RGBA8888_Premultiplied);
        QCOMPARE(frame.pixelColor(frame.width() / 2 - frame.height() / 4, frame.height() / 4), QColor(Qt::red));
        QCOMPARE(frame.pixelColor(frame.width() / 2 + frame.height() / 4, frame.height() / 4), QColor(Qt::green));
        QCOMPARE(frame.pixelColor(frame.width() / 2 - frame.height() / 4, 3 * frame.height() / 4), QColor(Qt::blue));
        const QColor alpha = frame.pixelColor(frame.width() / 2 + frame.height() / 4, 3 * frame.height() / 4);
        QVERIFY(qAbs(alpha.red() - 240) <= 1);
        QVERIFY(qAbs(alpha.green() - 160) <= 1);
        QVERIFY(qAbs(alpha.blue() - 80) <= 1);
        QCOMPARE(alpha.alpha(), 128);
        QCOMPARE(frame.pixelColor(1, frame.height() / 2).alpha(), 0);
        const QString captureDir = qEnvironmentVariable("JANUS_RHI_CAPTURE_DIR");
        if (!captureDir.isEmpty()) {
            QVERIFY(QDir().mkpath(captureDir));
            QVERIFY(frame.save(QDir(captureDir).filePath(QStringLiteral("d3d11-landscape.png"))));
        }
        QVERIFY(!widget.setBackend(Widget::Backend::OpenGL));
        widget.resize(128, 256);
        const QImage portrait = widget.grabRenderedImage();
        QVERIFY(portrait.height() > portrait.width());
        QCOMPARE(portrait.pixelColor(portrait.width() / 2, 1).alpha(), 0);
        QCOMPARE(portrait.pixelColor(portrait.width() / 4, portrait.height() / 2 - portrait.width() / 4), QColor(Qt::red));
    }

    void d3d11TransparentEdgeHasNoHalo()
    {
        if (!nativeEnabled())
            QSKIP("Set JANUS_TEST_NATIVE_RHI=1 and use -platform windows for native D3D11 validation.");
        Widget widget;
        QVERIFY(widget.setBackend(Widget::Backend::Direct3D11));
        QImage source(2, 1, QImage::Format_RGBA8888);
        source.setPixelColor(0, 0, QColor(0, 0, 255, 255));
        source.setPixelColor(1, 0, QColor(255, 0, 0, 0));
        widget.setTile(source);
        widget.resize(128, 64);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        QTRY_COMPARE(widget.residencyState(), Widget::ResidencyState::TextureResident);
        const QImage frame = widget.grabRenderedImage();
        QVERIFY(!frame.isNull());
        const QColor edge = frame.pixelColor(frame.width() / 2, frame.height() / 2);
        QVERIFY(edge.alpha() > 80 && edge.alpha() < 180);
        QCOMPARE(edge.red(), 0);
        QCOMPARE(edge.green(), 0);
        QVERIFY(edge.blue() >= 254);
    }

    void d3d11SourceTransformAndFrames()
    {
        if (!nativeEnabled())
            QSKIP("Native D3D11 validation requires JANUS_TEST_NATIVE_RHI=1 and windows.");
        Widget widget;
        QVERIFY(widget.setBackend(Widget::Backend::Direct3D11));
        widget.resize(160, 128);
        const QImage source = pattern(); // DPR=1.5 must not shrink source coordinates.
        widget.setTile(source);
        QTransform transform;
        transform.translate(20, 16);
        transform.scale(10, 10);
        QVERIFY(widget.setSourceToViewportTransform(transform));
        QSignalSpy submitted(&widget, &Widget::frameSubmitted);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        QTRY_VERIFY(!submitted.isEmpty());
        QCOMPARE(submitted.last().at(0).toULongLong(), widget.generation());
        QCOMPARE(submitted.last().at(1).toULongLong(), widget.presentationRevision());
        QImage frame = widget.grabRenderedImage();
        QCOMPARE(logicalPixel(frame, widget.size(), {40, 36}), QColor(Qt::red));
        QCOMPARE(logicalPixel(frame, widget.size(), {80, 36}), QColor(Qt::green));
        QCOMPARE(logicalPixel(frame, widget.size(), {40, 76}), QColor(Qt::blue));
        QCOMPARE(logicalPixel(frame, widget.size(), {3, 3}).alpha(), 0);
        const quint64 generation = widget.generation();
        QTransform orientation;
        orientation.rotate(90);
        orientation.scale(-1, 1);
        orientation = QImage::trueMatrix(orientation, source.width(), source.height());
        QTransform display;
        display.translate(35, 24);
        display.scale(8, 8);
        submitted.clear();
        QVERIFY(widget.setSourceToViewportTransform(orientation * display));
        const quint64 revision = widget.presentationRevision();
        QTRY_VERIFY(!submitted.isEmpty());
        QCOMPARE(widget.generation(), generation);
        QCOMPARE(submitted.last().at(1).toULongLong(), revision);
        frame = widget.grabRenderedImage();
        for (const QPoint sourcePoint : {QPoint(2, 2), QPoint(6, 2), QPoint(2, 6)}) {
            const QPoint target = display.map(orientation.map(QPointF(sourcePoint))).toPoint();
            QCOMPARE(logicalPixel(frame, widget.size(), target), source.pixelColor(sourcePoint));
        }
        // Queued notifications for a discarded presentation/source must never
        // masquerade as the new one. The next real frame identifies both IDs.
        submitted.clear();
        widget.setTile(source);
        widget.setTile(source.flipped(Qt::Horizontal));
        QTRY_VERIFY(!submitted.isEmpty());
        for (const auto &args : submitted)
            QCOMPARE(args.first().toULongLong(), widget.generation());
    }

    void d3d11CanvasBackgroundAndOverlay()
    {
        if (!nativeEnabled())
            QSKIP("Native D3D11 validation requires JANUS_TEST_NATIVE_RHI=1 and windows.");
        QWidget parent;
        parent.setWindowFlag(Qt::WindowStaysOnTopHint);
        parent.resize(160, 128);
        const QRect available = parent.screen()->availableGeometry();
        parent.move(available.center() - QPoint(parent.width() / 2, parent.height() / 2));
        Widget widget(&parent);
        widget.setGeometry(parent.rect());
        QVERIFY(widget.setBackend(Widget::Backend::Direct3D11));
        QImage source(8, 8, QImage::Format_RGBA8888);
        source.fill(QColor(250, 0, 0, 0));
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x)
                source.setPixelColor(x, y, QColor(200, 0, 0, 128));
        widget.setTile(source);
        QTransform transform;
        transform.translate(32, 16);
        transform.scale(8, 8);
        QVERIFY(widget.setSourceToViewportTransform(transform));
        const QColor stage(20, 30, 40), checkerA(100, 120, 140), checkerB(180, 160, 140);
        widget.setCanvasBackground(stage, true, checkerA, checkerB, 8, QPointF(32, 16));
        QLabel overlay(&parent);
        overlay.setGeometry(48, 32, 20, 20);
        overlay.setStyleSheet(QStringLiteral("background: #00ff00;"));
        overlay.raise();
        QSignalSpy submitted(&widget, &Widget::frameSubmitted);
        parent.show();
        parent.raise(); parent.activateWindow();
        QVERIFY(QTest::qWaitForWindowExposed(&parent));
        QTRY_VERIFY(!submitted.isEmpty());
        const QImage frame = widget.grabRenderedImage();
        QCOMPARE(logicalPixel(frame, widget.size(), {3, 3}), stage);
        QCOMPARE(logicalPixel(frame, widget.size(), {68, 20}), checkerA);
        QCOMPARE(logicalPixel(frame, widget.size(), {76, 20}), checkerB);
        const QColor mixed = logicalPixel(frame, widget.size(), {36, 20});
        QVERIFY(qAbs(mixed.red() - 150) <= 1);
        QVERIFY(qAbs(mixed.green() - 60) <= 1);
        QVERIFY(qAbs(mixed.blue() - 70) <= 1);
        QCOMPARE(mixed.alpha(), 255);
        // GetDC(hwnd) can retain stale raster pixels over DXGI. Capture actual
        // screen composition using coordinates relative to this screen.
        const auto capture = [&] {
            const QPoint pos = parent.mapToGlobal(QPoint()) - parent.screen()->geometry().topLeft();
            return parent.screen()->grabWindow(0, pos.x(), pos.y(), parent.width(), parent.height()).toImage();
        };
        QTRY_COMPARE(logicalPixel(capture(), parent.size(), {56, 40}), QColor(Qt::green));
        const QImage composed = capture();
        QVERIFY(!composed.isNull());
        QCOMPARE(logicalPixel(composed, parent.size(), {56, 40}), QColor(Qt::green));
        QCOMPARE(logicalPixel(composed, parent.size(), {3, 3}), stage);
        const QString captureDir = qEnvironmentVariable("JANUS_RHI_CAPTURE_DIR");
        if (!captureDir.isEmpty()) {
            QVERIFY(QDir().mkpath(captureDir));
            QVERIFY(composed.save(QDir(captureDir).filePath(QStringLiteral("d3d11-canvas-overlay.png"))));
        }
        overlay.hide();
        QTRY_COMPARE(logicalPixel(capture(), parent.size(), {56, 40}),
                     logicalPixel(frame, widget.size(), {56, 40}));
        widget.setCanvasBackground(stage, false, checkerA, checkerB, 8);
        const QImage plain = widget.grabRenderedImage();
        QCOMPARE(logicalPixel(plain, widget.size(), {68, 20}), stage);
        widget.resetCanvasBackground();
        const QImage transparent = widget.grabRenderedImage();
        QCOMPARE(logicalPixel(transparent, widget.size(), {68, 20}).alpha(), 0);
    }

    void d3d11AsyncReadbackPreservesSource()
    {
        if (!nativeEnabled())
            QSKIP("Set JANUS_TEST_NATIVE_RHI=1 and use -platform windows for native D3D11 validation.");
        Widget widget;
        QVERIFY(widget.setBackend(Widget::Backend::Direct3D11));
        QImage tile = pattern();
        // Invisible RGB under alpha zero must survive source readback too.
        tile.setPixelColor(0, 0, QColor(21, 43, 65, 0));
        widget.setTile(tile);
        widget.resize(96, 96);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        QTRY_COMPARE(widget.residencyState(), Widget::ResidencyState::TextureResident);
        QSignalSpy completed(&widget, &Widget::readbackFinished);
        const quint64 request = widget.requestReadback();
        QCOMPARE(completed.count(), 0);
        // No grabFramebuffer or finish: normal render frames must drive this.
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 4000);
        const auto result = resultFor(completed, request);
        QVERIFY2(result.succeeded(), qPrintable(result.error));
        QCOMPARE(result.source, Widget::ReadbackSource::RhiTexture);
        QCOMPARE(result.image, tile);
        QCOMPARE(result.image.colorSpace(), tile.colorSpace());
        QCOMPARE(result.image.dotsPerMeterX(), tile.dotsPerMeterX());
        QCOMPARE(result.image.dotsPerMeterY(), tile.dotsPerMeterY());
        QCOMPARE(result.image.devicePixelRatio(), tile.devicePixelRatio());
        QCOMPARE(widget.pendingReadbackCount(), 0);
        widget.hide();
        const quint64 hidden = widget.requestReadback();
        QTRY_COMPARE(completed.count(), 2);
        QCOMPARE(resultFor(completed, hidden).source, Widget::ReadbackSource::CpuFallback);
    }

    void d3d11CancelReplaceAndDestroy()
    {
        if (!nativeEnabled())
            QSKIP("Set JANUS_TEST_NATIVE_RHI=1 and use -platform windows for native D3D11 validation.");
        auto widget = std::make_unique<Widget>();
        QVERIFY(widget->setBackend(Widget::Backend::Direct3D11));
        widget->setTile(pattern());
        widget->resize(96, 96);
        widget->show();
        QVERIFY(QTest::qWaitForWindowExposed(widget.get()));
        QTRY_COMPARE(widget->residencyState(), Widget::ResidencyState::TextureResident);
        QSignalSpy completed(widget.get(), &Widget::readbackFinished);
        auto *renderer = widget->findChild<QRhiWidget *>();
        QVERIFY(renderer);
        bool submittedFrame = false;
        QImage next(15, 7, QImage::Format_RGBA8888);
        next.fill(Qt::cyan);
        const quint64 canceled = widget->requestReadback();
        const quint64 stale = widget->requestReadback();
        const auto cancelConnection = connect(renderer, &QRhiWidget::frameSubmitted,
            widget.get(), [&] {
                if (submittedFrame)
                    return;
                submittedFrame = true;
                widget->cancelReadback(canceled);
                widget->setTile(next);
            });
        QTRY_VERIFY_WITH_TIMEOUT(submittedFrame, 4000);
        disconnect(cancelConnection);
        QTRY_COMPARE(completed.count(), 2);
        const quint64 fresh = widget->requestReadback();
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 3, 4000);
        QCOMPARE(resultFor(completed, canceled).status, Result::Status::Canceled);
        QCOMPARE(resultFor(completed, stale).status, Result::Status::Canceled);
        QCOMPARE(resultFor(completed, fresh).source, Widget::ReadbackSource::RhiTexture);
        QCOMPARE(resultFor(completed, fresh).image, next);
        QCOMPARE(countFor(completed, canceled), 1);
        QCOMPARE(countFor(completed, stale), 1);
        bool destroyFrame = false;
        connect(renderer, &QRhiWidget::frameSubmitted, widget.get(), [&] {
            if (!destroyFrame) {
                destroyFrame = true;
                // Never destroy a QWidget inside Qt's composition stack.
                QTimer::singleShot(0, this, [&] { widget.reset(); });
            }
        });
        widget->requestReadback();
        QTRY_VERIFY(!widget);
        QVERIFY(destroyFrame);
        QCoreApplication::processEvents();
    }

    void d3d11HiddenRequestTimesOut()
    {
        if (!nativeEnabled())
            QSKIP("Set JANUS_TEST_NATIVE_RHI=1 and use -platform windows for native D3D11 validation.");
        Widget widget;
        QVERIFY(widget.setBackend(Widget::Backend::Direct3D11));
        widget.setTile(pattern());
        widget.resize(64, 64);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        QTRY_COMPARE(widget.residencyState(), Widget::ResidencyState::TextureResident);
        QSignalSpy completed(&widget, &Widget::readbackFinished);
        const quint64 pending = widget.requestReadback();
        widget.hide();
        QTRY_COMPARE_WITH_TIMEOUT(completed.count(), 1, 7000);
        QCOMPARE(resultFor(completed, pending).status, Result::Status::Failed);
        QCOMPARE(countFor(completed, pending), 1);
        QCOMPARE(widget.pendingReadbackCount(), 0);
        const quint64 retry = widget.requestReadback();
        QTRY_COMPARE(completed.count(), 2);
        QVERIFY(resultFor(completed, retry).succeeded());
        QCOMPARE(resultFor(completed, retry).source, Widget::ReadbackSource::CpuFallback);
        widget.show();
        const quint64 visibleRetry = widget.requestReadback();
        QTRY_COMPARE(completed.count(), 3);
        QCOMPARE(resultFor(completed, visibleRetry).source, Widget::ReadbackSource::CpuFallback);
    }
};

QTEST_MAIN(RhiResidencyWidgetTest)
#include "RhiResidencyWidgetTest.moc"
