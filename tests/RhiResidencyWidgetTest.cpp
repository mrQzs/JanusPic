#include "RhiResidencyWidget.h"

#include <QColorSpace>
#include <QDir>
#include <QEvent>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>
#include <qrhiwidget.h>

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
} // namespace

class RhiResidencyWidgetTest final : public QObject {
    Q_OBJECT
private slots:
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
