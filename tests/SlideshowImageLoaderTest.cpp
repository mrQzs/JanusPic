#include "SlideshowImageLoader.h"
#include "ImageLoadCoordinator.h"
#include "TracedImageWorkPermit.h"
#include "janus/base/PerfTrace.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/IImageSource.h"

#include <QElapsedTimer>
#include <QColor>
#include <QHash>
#include <QMutex>
#include <QPointer>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QThread>
#include <QColorSpace>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>
#include <atomic>
#include <chrono>
#include <memory>
#include <stdexcept>

using janus::ui::SlideshowImageLoader;

namespace {
qint64 monotonicNanoseconds() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
struct ReadState {
    std::atomic_int calls{0}, opens{0}, fullCalls{0}, width{0}, height{0}, liveBuffers{0};
    std::atomic<qint64> startedAt{0};
    std::atomic_bool release{true}, timedOut{false}, fail{false}, throws{false};
    QColor color;
    QString appendDuringFullRead;
};
struct TrackedPixels {
    std::shared_ptr<ReadState> state;
    uchar* pixels;
};
class ControlledStream final : public janus::core::IImageStream {
public:
    explicit ControlledStream(std::shared_ptr<ReadState> state) : m_state(std::move(state)) {}
    QSize size() const noexcept override { return {48000, 32000}; }
    QImage readFrame(int = 0) override {
        ++m_state->fullCalls;
        if (m_state->fail.load()) return {};
        if (!m_state->appendDuringFullRead.isEmpty()) {
            QFile file(m_state->appendDuringFullRead);
            if (file.open(QIODevice::Append)) file.write("changed during decode");
        }
        QImage image(16, 12, QImage::Format_RGB32);
        image.fill(m_state->color);
        return image;
    }
    QImage readFrameScaled(int, const QSize& target) override {
        m_state->startedAt.store(monotonicNanoseconds());
        m_state->width.store(target.width());
        m_state->height.store(target.height());
        ++m_state->calls;
        QElapsedTimer elapsed; elapsed.start();
        while (!m_state->release.load()) {
            // Hosted Windows CI can pause a test process for several seconds
            // while the full Release suite is cold-starting. This is a test
            // fixture guard, not a product timeout; keep it above that
            // scheduler noise so promotion assertions observe one decode.
            if (elapsed.elapsed() > 30000) { m_state->timedOut.store(true); return {}; }
            QThread::msleep(1);
        }
        if (m_state->throws.load()) throw std::runtime_error("controlled codec failure");
        if (m_state->fail.load()) return {};
        auto* allocation = new TrackedPixels{m_state, new uchar[16 * 12 * 4]};
        ++m_state->liveBuffers;
        QImage image(allocation->pixels, 16, 12, 16 * 4, QImage::Format_RGB32,
            [](void* context) {
                auto* allocation = static_cast<TrackedPixels*>(context);
                --allocation->state->liveBuffers;
                delete[] allocation->pixels;
                delete allocation;
            }, allocation);
        image.fill(m_state->color);
        return image;
    }
private:
    std::shared_ptr<ReadState> m_state;
};
class ControlledRegistry final : public janus::core::IImageSourceRegistry {
public:
    std::shared_ptr<ReadState> state(const QString& path) {
        QMutexLocker lock(&m_mutex);
        auto& value = m_states[path];
        if (!value) {
            value = std::make_shared<ReadState>();
            value->color = QColor::fromRgb(quint32(qHash(path)) | 0xff000000U);
        }
        return value;
    }
    void registerSource(std::shared_ptr<janus::core::IImageSource>) override {}
    std::unique_ptr<janus::core::IImageStream> open(const QString& path) override {
        const auto current = state(path);
        ++current->opens;
        return std::make_unique<ControlledStream>(current);
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("png")}; }
    QStringList sourceNames() const override { return {QStringLiteral("controlled-slideshow")}; }
private:
    QMutex m_mutex;
    QHash<QString, std::shared_ptr<ReadState>> m_states;
};
QString deliveredPath(const QSignalSpy& spy, int index = -1) {
    return spy.at(index < 0 ? spy.size() - 1 : index).at(0).toString();
}
class MetaCallCounter final : public QObject {
public:
    int calls = 0;
protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::MetaCall) ++calls;
        return QObject::eventFilter(watched, event);
    }
};

QList<QJsonObject> traceRecords(const janus::base::PerfReport& report) {
    QList<QJsonObject> result;
    QFile trace(report.tracePath);
    if (!trace.open(QIODevice::ReadOnly)) return result;
    const auto events = QJsonDocument::fromJson(trace.readAll()).object().value("traceEvents").toArray();
    for (const auto& value : events) {
        const auto event = value.toObject();
        if (event.value("ph") != QLatin1String("X")) continue;
        QJsonObject normalized;
        normalized.insert("name", event.value("name"));
        normalized.insert("outcome", event.value("args").toObject().value("outcome"));
        normalized.insert("timestampNs", qRound64(event.value("ts").toDouble() * 1000.0));
        normalized.insert("durationNs", qRound64(event.value("dur").toDouble() * 1000.0));
        normalized.insert("kind", QStringLiteral("scope"));
        result.append(normalized);
    }
    return result;
}
QList<QJsonObject> traceScopes(const janus::base::PerfReport& report, const char* name) {
    QList<QJsonObject> result;
    for (const auto& record : traceRecords(report))
        if (record.value("kind") == "scope" && record.value("name") == QLatin1String(name))
            result.append(record);
    return result;
}
janus::base::PerfOptions traceOptions(const QString& output) {
    janus::base::PerfOptions options;
    options.outputDirectory = output;
    options.role = QStringLiteral("slideshow-permit-test");
    options.sampleProcess = false;
    options.sampleIntervalMs = 10;
    return options;
}
} // namespace

class SlideshowImageLoaderTest : public QObject {
    Q_OBJECT
private slots:
    void permitTraceSeparatesWaitAndOwnedHold() {
        janus::base::perfStop();
        QTemporaryDir output;
        QVERIFY(output.isValid());
        janus::base::PerfSession session(traceOptions(output.path()));
        QVERIFY(session.started());
        std::atomic_bool cancelled{false};
        {
            janus::ui::TracedImageWorkPermit permit(
                &cancelled, QByteArrayView("ui.trace"), janus::base::perfNewContext());
            QVERIFY(permit.acquired());
            QThread::msleep(10);
        }
        const auto report = session.stop();
        const auto waits = traceScopes(report, "ui.trace.permit_wait");
        const auto holds = traceScopes(report, "ui.trace.permit_hold");
        QCOMPARE(waits.size(), 1);
        QCOMPARE(holds.size(), 1);
        QCOMPARE(waits.first().value("outcome").toString(), QStringLiteral("ok"));
        QCOMPARE(holds.first().value("outcome").toString(), QStringLiteral("ok"));
        QVERIFY(waits.first().value("timestampNs").toInteger()
                + waits.first().value("durationNs").toInteger()
                <= holds.first().value("timestampNs").toInteger() + 2'000);
        QVERIFY(holds.first().value("durationNs").toInteger() >= 5'000'000);
    }

    void permitTraceMarksCancellationWithoutFalseHold() {
        janus::base::perfStop();
        QTemporaryDir output;
        QVERIFY(output.isValid());
        janus::base::PerfSession session(traceOptions(output.path()));
        QVERIFY(session.started());
        std::atomic_bool cancelled{true};
        {
            janus::ui::TracedImageWorkPermit permit(
                &cancelled, QByteArrayView("ui.cancel"), janus::base::perfNewContext());
            QVERIFY(!permit.acquired());
        }
        cancelled.store(false);
        {
            janus::ui::TracedImageWorkPermit permit(
                &cancelled, QByteArrayView("ui.cancel"), janus::base::perfNewContext());
            QVERIFY(permit.acquired());
            cancelled.store(true);
        }
        const auto report = session.stop();
        const auto waits = traceScopes(report, "ui.cancel.permit_wait");
        const auto holds = traceScopes(report, "ui.cancel.permit_hold");
        QCOMPARE(waits.size(), 2);
        QCOMPARE(holds.size(), 1);
        QCOMPARE(waits.at(0).value("outcome").toString(), QStringLiteral("cancelled"));
        QCOMPARE(waits.at(1).value("outcome").toString(), QStringLiteral("ok"));
        QCOMPARE(holds.first().value("outcome").toString(), QStringLiteral("cancelled"));
    }

    void permitTraceIsInertWhenDisabled() {
        janus::base::perfStop();
        QTemporaryDir output;
        QVERIFY(output.isValid());
        std::atomic_bool cancelled{false};
        {
            janus::ui::TracedImageWorkPermit permit(
                &cancelled, QByteArrayView("ui.disabled"), janus::base::perfNewContext());
            QVERIFY(permit.acquired());
        }
        QVERIFY(!janus::base::perfEnabled());
        QCOMPARE(janus::base::perfSessionId(), quint64(0));
        QCOMPARE(QDir(output.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot), QStringList{});
    }

    void slideshowRunningCurrentImmediatelyAdmitsNeighborAndCloseDrains() {
        ControlledRegistry registry;
        const auto current = registry.state("current");
        const auto neighbor = registry.state("neighbor");
        current->release.store(false); neighbor->release.store(false);
        SlideshowImageLoader loader(&registry);
        const auto cleanup = qScopeGuard([&] {
            current->release.store(true); neighbor->release.store(true);
        });
        auto* coordinator = loader.findChild<janus::ui::ImageLoadCoordinator*>();
        QVERIFY(coordinator);
        QSignalSpy ready(&loader, &SlideshowImageLoader::imageReady);
        QSignalSpy drained(&loader, &SlideshowImageLoader::drained);
        loader.request("current", {}, QSize(640, 480));
        QCOMPARE(coordinator->activeCount(), 1); // Missing primary is admitted now.
        QTRY_COMPARE(current->calls.load(), 1);
        loader.request("current", {"neighbor"}, QSize(640, 480));
        QVERIFY(loader.busy());
        // Reusing a still-running primary must not delay parallel prefetch.
        // No GUI dispatch occurred between request() and this admission check.
        QCOMPARE(coordinator->activeCount(), 2);
        QCOMPARE(coordinator->queuedCount(), 0);
        QCOMPARE(current->opens.load(), 1);
        loader.shutdown();
        QVERIFY(loader.busy()); // Already-entered codec still needs to return.
        QCOMPARE(drained.size(), 0);
        loader.request("late", {}, QSize(640, 480));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
        current->release.store(true); neighbor->release.store(true);
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(ready.size(), 0);
        QCOMPARE(drained.size(), 1);
        QCOMPARE(current->opens.load(), 1);
        // Shutdown cancels admission already made; a codec may have entered.
        QVERIFY(neighbor->opens.load() <= 1);
        QCOMPARE(registry.state("late")->opens.load(), 0);
        QCOMPARE(current->liveBuffers.load(), 0);
        QCOMPARE(neighbor->liveBuffers.load(), 0);
        QVERIFY(!current->timedOut.load() && !neighbor->timedOut.load());
    }

    void slideshowFinishedUndeliveredCurrentDefersNeighborAndCloseCancels() {
        ControlledRegistry registry;
        const auto current = registry.state("current");
        const auto neighbor = registry.state("never-opened");
        current->release.store(false);
        SlideshowImageLoader loader(&registry);
        const auto cleanup = qScopeGuard([&] { current->release.store(true); });
        auto* coordinator = loader.findChild<janus::ui::ImageLoadCoordinator*>();
        QVERIFY(coordinator);
        QSignalSpy ready(&loader, &SlideshowImageLoader::imageReady);
        QSignalSpy drained(&loader, &SlideshowImageLoader::drained);
        loader.request("current", {}, QSize(640, 480));
        QTRY_COMPARE(current->calls.load(), 1);
        const auto watchers = coordinator->findChildren<QFutureWatcherBase*>();
        QCOMPARE(watchers.size(), 1);
        QVERIFY(!watchers.first()->isFinished());
        current->release.store(true);
        // Wait on the actual future boundary without processing GUI events.
        // Codec return alone would not prove the queued watcher is finished.
        QElapsedTimer elapsed; elapsed.start();
        while (!watchers.first()->isFinished() && elapsed.elapsed() < 5000)
            QThread::msleep(1);
        QVERIFY(watchers.first()->isFinished());
        QCOMPARE(ready.size(), 0);
        QCOMPARE(coordinator->cacheBytes(), qint64(0));
        QCOMPARE(coordinator->activeCount(), 1);
        QVERIFY(coordinator->pendingBytes() > 0);
        loader.request("current", {"never-opened"}, QSize(640, 480));
        QCOMPARE(coordinator->activeCount(), 1);
        QCOMPARE(coordinator->queuedCount(), 1);
        QCOMPARE(neighbor->opens.load(), 0);
        loader.shutdown();
        QVERIFY(loader.busy()); // Pending GUI delivery still owns its result.
        QCOMPARE(drained.size(), 0);
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(ready.size(), 0);
        QCOMPARE(drained.size(), 1);
        QCOMPARE(neighbor->opens.load(), 0);
        QCOMPARE(current->calls.load(), 1);
        QCOMPARE(current->liveBuffers.load(), 0);
        QCOMPARE(neighbor->liveBuffers.load(), 0);
        QCOMPARE(coordinator->pendingBytes(), qint64(0));
        QVERIFY(!current->timedOut.load());
    }

    void slideshowMissingForegroundBypassesPendingNeighborDispatch() {
        ControlledRegistry registry;
        const auto current = registry.state("current");
        const auto latest = registry.state("latest");
        const auto obsoleteNeighbor = registry.state("old-neighbor");
        latest->release.store(false);
        SlideshowImageLoader loader(&registry);
        const auto cleanup = qScopeGuard([&] { latest->release.store(true); });
        auto* coordinator = loader.findChild<janus::ui::ImageLoadCoordinator*>();
        QVERIFY(coordinator);
        QSignalSpy ready(&loader, &SlideshowImageLoader::imageReady);
        loader.request("current", {}, QSize(640, 480));
        QTRY_COMPARE(ready.size(), 1);
        QTRY_VERIFY(!loader.busy());
        ready.clear();
        MetaCallCounter queuedCalls;
        coordinator->installEventFilter(&queuedCalls);
        loader.request("current", {"old-neighbor"}, QSize(640, 480));
        QCOMPARE(ready.size(), 1); // Current cache hit remains synchronous.
        QCOMPARE(coordinator->activeCount(), 0);
        QCOMPARE(coordinator->queuedCount(), 1);
        loader.request("latest", {}, QSize(640, 480));
        QCOMPARE(coordinator->activeCount(), 1); // No GUI turn for a new foreground.
        // The existing MetaCall remains the sole pending callback even after
        // immediate foreground admission followed by more in-flight requests.
        for (int i = 0; i < 5; ++i) loader.request("latest", {}, QSize(640, 480));
        QCoreApplication::sendPostedEvents(coordinator, QEvent::MetaCall);
        QCOMPARE(queuedCalls.calls, 1);
        QCOMPARE(obsoleteNeighbor->opens.load(), 0);
        latest->release.store(true);
        QTRY_COMPARE(ready.size(), 2);
        QCOMPARE(deliveredPath(ready), QStringLiteral("latest"));
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(latest->calls.load(), 1);
        QCOMPARE(current->calls.load(), 1);
        QCOMPARE(obsoleteNeighbor->opens.load(), 0);
        ready.clear(); // The spy owns images too.
        loader.shutdown();
        QCOMPARE(current->liveBuffers.load(), 0);
        QCOMPARE(latest->liveBuffers.load(), 0);
        QVERIFY(!latest->timedOut.load());
    }

    void slideshowMissingForegroundImmediatelyAdmitsParallelPrefetch() {
        ControlledRegistry registry;
        const auto current = registry.state("current");
        const auto neighbor = registry.state("neighbor");
        current->release.store(false); neighbor->release.store(false);
        SlideshowImageLoader loader(&registry);
        const auto cleanup = qScopeGuard([&] {
            current->release.store(true); neighbor->release.store(true);
        });
        auto* coordinator = loader.findChild<janus::ui::ImageLoadCoordinator*>();
        QVERIFY(coordinator);
        loader.request("current", {"neighbor"}, QSize(640, 480));
        // Both workers are admitted in request(), before any GUI event turn or
        // primary delivery. A small host may allow only one codec to enter.
        QCOMPARE(coordinator->activeCount(), 2);
        current->release.store(true); neighbor->release.store(true);
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(current->calls.load(), 1);
        QCOMPARE(neighbor->calls.load(), 1);
        loader.shutdown();
        QCOMPARE(current->liveBuffers.load(), 0);
        QCOMPARE(neighbor->liveBuffers.load(), 0);
        QVERIFY(!current->timedOut.load() && !neighbor->timedOut.load());
    }

    void slideshowPromotedRunningNeighborImmediatelyPrefetchesNext() {
        ControlledRegistry registry;
        const auto previous = registry.state("previous");
        const auto current = registry.state("current");
        const auto next = registry.state("next");
        current->release.store(false); next->release.store(false);
        SlideshowImageLoader loader(&registry);
        const auto cleanup = qScopeGuard([&] {
            current->release.store(true); next->release.store(true);
        });
        auto* coordinator = loader.findChild<janus::ui::ImageLoadCoordinator*>();
        QVERIFY(coordinator);
        QSignalSpy ready(&loader, &SlideshowImageLoader::imageReady);
        loader.request("previous", {"current"}, QSize(640, 480));
        QTRY_COMPARE(ready.size(), 1);
        QTRY_COMPARE(current->calls.load(), 1);
        ready.clear();
        loader.request("current", {"next", "previous"}, QSize(640, 480));
        QCOMPARE(coordinator->activeCount(), 2); // Reused current plus new neighbor, no GUI turn.
        QCOMPARE(coordinator->queuedCount(), 0);
        QCOMPARE(ready.size(), 0);
        current->release.store(true); next->release.store(true);
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(deliveredPath(ready), QStringLiteral("current"));
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(previous->calls.load(), 1);
        QCOMPARE(current->calls.load(), 1); // Promotion does not start a duplicate read.
        QCOMPARE(next->calls.load(), 1);
        ready.clear();
        loader.shutdown();
        QCOMPARE(previous->liveBuffers.load(), 0);
        QCOMPARE(current->liveBuffers.load(), 0);
        QCOMPARE(next->liveBuffers.load(), 0);
        QVERIFY(!current->timedOut.load() && !next->timedOut.load());
    }

    void slideshowCachedDeliveryIsSynchronousAndCloseReleasesBeforeDrained() {
        ControlledRegistry registry;
        const auto current = registry.state("current");
        const auto neighbor = registry.state("neighbor");
        SlideshowImageLoader loader(&registry);
        int readyCount = 0, drainCount = 0;
        bool closeOnReady = false, busyInsideDelivery = false, drainedWithPixels = false;
        connect(&loader, &SlideshowImageLoader::imageReady, this,
            [&](const QString&, const QImage&, const QString&) {
                ++readyCount;
                if (!closeOnReady) return;
                loader.shutdown();
                busyInsideDelivery = loader.busy() && drainCount == 0;
            });
        connect(&loader, &SlideshowImageLoader::drained, this, [&] {
            ++drainCount;
            drainedWithPixels = current->liveBuffers.load() != 0 || neighbor->liveBuffers.load() != 0;
        });
        loader.request("current", {}, QSize(640, 480));
        QTRY_COMPARE(readyCount, 1);
        QTRY_VERIFY(!loader.busy());
        closeOnReady = true;
        loader.request("current", {"neighbor"}, QSize(640, 480));
        QCOMPARE(readyCount, 2); // Cache hits do not wait for the queued pump.
        QCOMPARE(drainCount, 1);
        QVERIFY(busyInsideDelivery);
        QVERIFY(!drainedWithPixels);
        QVERIFY(!loader.busy());
        QCOMPARE(current->calls.load(), 1);
        QCOMPARE(neighbor->opens.load(), 0);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
        QCOMPARE(neighbor->opens.load(), 0);
        QCOMPARE(drainCount, 1);
    }

    void slideshowDeleteWithCachedCurrentDropsQueuedNeighborCallback() {
        ControlledRegistry registry;
        const auto current = registry.state("current");
        const auto neighbor = registry.state("never-opened");
        auto loader = std::make_unique<SlideshowImageLoader>(&registry);
        loader->request("current", {}, QSize(640, 480));
        QTRY_VERIFY(!loader->busy());
        QCOMPARE(current->liveBuffers.load(), 1);
        loader->request("current", {"never-opened"}, QSize(640, 480));
        QVERIFY(loader->busy());
        QCOMPARE(neighbor->opens.load(), 0);
        QPointer<SlideshowImageLoader> guard(loader.get());
        loader.reset();
        QVERIFY(guard.isNull());
        QCOMPARE(current->liveBuffers.load(), 0);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
        QCOMPARE(current->calls.load(), 1);
        QCOMPARE(neighbor->opens.load(), 0);
        QCOMPARE(neighbor->liveBuffers.load(), 0);
    }

    void inventoryReplacementRetainingOldPrimaryAsNeighborOnlyPublishesCurrent() {
        ControlledRegistry registry;
        const auto previous = registry.state("previous");
        const auto current = registry.state("current");
        current->release.store(false);
        SlideshowImageLoader loader(&registry);
        const auto cleanup = qScopeGuard([&] { current->release.store(true); });
        auto* coordinator = loader.findChild<janus::ui::ImageLoadCoordinator*>();
        QVERIFY(coordinator);
        QSignalSpy ready(&loader, &SlideshowImageLoader::imageReady);
        QSignalSpy drained(&loader, &SlideshowImageLoader::drained);
        bool replaced = false;
        connect(coordinator, &janus::ui::ImageLoadCoordinator::inventoryChanged, &loader, [&] {
            if (replaced || coordinator->cacheBytes() == 0) return;
            // The completed previous frame is already cached, but its original
            // imageReady has not been emitted. Retain it only as a neighbor.
            replaced = true;
            loader.request("current", {"previous"}, QSize(640, 480));
        });
        loader.request("previous", {}, QSize(640, 480));
        QTRY_VERIFY(replaced);
        QCOMPARE(ready.size(), 0); // The old primary cannot cross this reentry.
        QCOMPARE(previous->calls.load(), 1);
        QCOMPARE(previous->liveBuffers.load(), 1); // Its useful cache is retained.
        current->release.store(true);
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(deliveredPath(ready), QStringLiteral("current"));
        QTRY_VERIFY(!loader.busy());
        loader.request("previous", {"current"}, QSize(640, 480));
        QCOMPARE(ready.size(), 2); // Promoting it again reuses the cache immediately.
        QCOMPARE(deliveredPath(ready), QStringLiteral("previous"));
        QCOMPARE(previous->calls.load(), 1);
        QCOMPARE(current->calls.load(), 1);
        ready.clear();
        loader.shutdown();
        QCOMPARE(drained.size(), 1);
        QVERIFY(!loader.busy());
        QCOMPARE(previous->liveBuffers.load(), 0);
        QCOMPARE(current->liveBuffers.load(), 0);
        QVERIFY(!current->timedOut.load());
    }

    void fullFrameCompatibilityDoesNotCachePixelsUnderChangedFileVersion() {
        QTemporaryDir dir; QVERIFY(dir.isValid());
        QFile file(dir.filePath("page.png"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("original"); file.close();
        ControlledRegistry registry;
        const auto state = registry.state(file.fileName());
        state->appendDuringFullRead = file.fileName();
        janus::ui::ImageLoadCoordinator::Options options;
        options.resolution = janus::ui::ImageLoadCoordinator::Resolution::FullResolution;
        options.readMetadata = false;
        janus::ui::ImageLoadCoordinator loader(&registry, options);
        QVERIFY(!loader.decodeFullFrame(file.fileName()).isNull());
        QVERIFY(QFileInfo(file.fileName()).size() > 8);
        QVERIFY(!loader.containsFullFrame(file.fileName()));
        QVERIFY(loader.cachedFullFrame(file.fileName()).isNull());
        state->appendDuringFullRead.clear();
        QVERIFY(!loader.decodeFullFrame(file.fileName()).isNull());
        QVERIFY(loader.containsFullFrame(file.fileName()));
        QCOMPARE(state->fullCalls.load(), 2);
        QVERIFY(!loader.decodeFullFrame(file.fileName()).isNull());
        QCOMPARE(state->fullCalls.load(), 2);
    }

    void asyncFullFrameRejectsFileChangedDuringReadWithoutMetadata() {
        QTemporaryDir dir; QVERIFY(dir.isValid());
        QFile file(dir.filePath("changing-page.png"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("original"); file.close();
        ControlledRegistry registry;
        const auto state = registry.state(file.fileName());
        state->appendDuringFullRead = file.fileName();
        janus::ui::ImageLoadCoordinator::Options options;
        options.resolution = janus::ui::ImageLoadCoordinator::Resolution::FullResolution;
        options.readMetadata = false;
        janus::ui::ImageLoadCoordinator loader(&registry, options);
        QSignalSpy ready(&loader, &janus::ui::ImageLoadCoordinator::imageReady);
        loader.request({file.fileName()}, {});
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(state->fullCalls.load(), 1);
        QCOMPARE(ready.size(), 0);
        QCOMPARE(loader.cacheBytes(), 0);
        QCOMPARE(loader.pendingBytes(), 0);
        // The next explicit request reads the new version and can be cached.
        state->appendDuringFullRead.clear();
        loader.request({file.fileName()}, {});
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(ready.size(), 1);
        QCOMPARE(state->fullCalls.load(), 2);
        QVERIFY(loader.containsFullFrame(file.fileName()));
        QCOMPARE(loader.pendingBytes(), 0);
        ready.clear();
        loader.shutdown();
        QCOMPARE(loader.cacheBytes(), 0);
        QVERIFY(!loader.busy());
    }

    void fullFrameCacheCountCanBeDisabledWithoutDisablingByteBudget() {
        ControlledRegistry registry;
        janus::ui::ImageLoadCoordinator::Options options;
        options.resolution = janus::ui::ImageLoadCoordinator::Resolution::FullResolution;
        options.cacheEntries = 0;
        options.cacheBytes = 10 * 16 * 12 * 4;
        options.readMetadata = false;
        janus::ui::ImageLoadCoordinator loader(&registry, options);
        for (int i = 0; i < 10; ++i) QVERIFY(!loader.decodeFullFrame(QString::number(i)).isNull());
        QCOMPARE(loader.cacheBytes(), options.cacheBytes);
        for (int i = 0; i < 10; ++i) QVERIFY(loader.containsFullFrame(QString::number(i)));
        // Reading moves 0 to MRU; a contains-only probe must not protect 1.
        QVERIFY(!loader.cachedFullFrame("0").isNull());
        QVERIFY(loader.containsFullFrame("1"));
        QVERIFY(!loader.decodeFullFrame("10").isNull());
        QVERIFY(loader.containsFullFrame("0"));
        QVERIFY(!loader.containsFullFrame("1"));
        QCOMPARE(loader.cacheBytes(), options.cacheBytes);
        registry.state("empty")->fail.store(true);
        QVERIFY(loader.decodeFullFrame("empty").isNull());
        QVERIFY(!loader.containsFullFrame("empty"));
        loader.shutdown();
        QCOMPARE(loader.cacheBytes(), 0);
        QVERIFY(loader.decodeFullFrame("late").isNull());
        QVERIFY(loader.cachedFullFrame("late").isNull());
    }

    void synchronousCompatibilityHonorsShutdownDuringInventory() {
        ControlledRegistry registry;
        janus::ui::ImageLoadCoordinator::Options options;
        options.resolution = janus::ui::ImageLoadCoordinator::Resolution::FullResolution;
        options.readMetadata = false;
        janus::ui::ImageLoadCoordinator loader(&registry, options);
        int drains = 0;
        bool stopping = false;
        connect(&loader, &janus::ui::ImageLoadCoordinator::drained, &loader, [&] { ++drains; });
        connect(&loader, &janus::ui::ImageLoadCoordinator::inventoryChanged, &loader, [&] {
            if (stopping || loader.cacheBytes() == 0) return;
            stopping = true;
            loader.shutdown();
            QVERIFY(loader.busy());
            QCOMPARE(drains, 0);
        });
        QVERIFY(loader.decodeFullFrame("synchronous").isNull());
        QCOMPARE(drains, 1);
        QVERIFY(!loader.busy());
        QCOMPARE(loader.cacheBytes(), 0);
    }

    void inventoryShutdownDuringWorkerDeliveryReleasesBeforeDrained() {
        ControlledRegistry registry;
        const QString path = QStringLiteral("worker-inventory");
        const auto state = registry.state(path);
        janus::ui::ImageLoadCoordinator loader(&registry, {});
        int readyCount = 0;
        int drainedCount = 0;
        bool requestedShutdown = false;
        bool releasedAtDrain = false;
        // Do not retain images in QSignalSpy: the assertion must observe only
        // the coordinator's cache/future/local-delivery ownership.
        connect(&loader, &janus::ui::ImageLoadCoordinator::imageReady, &loader,
            [&](const QString&, const QImage&, const QString&) { ++readyCount; });
        connect(&loader, &janus::ui::ImageLoadCoordinator::drained, &loader, [&] {
            ++drainedCount;
            releasedAtDrain = state->liveBuffers.load() == 0;
        });
        connect(&loader, &janus::ui::ImageLoadCoordinator::inventoryChanged, &loader, [&] {
            if (requestedShutdown || loader.cacheBytes() == 0) return;
            requestedShutdown = true;
            QCOMPARE(state->liveBuffers.load(), 1);
            loader.shutdown();
            // Clearing the cache leaves the signal-delivery frame alive until
            // this callback unwinds; drain must wait for that final holder.
            QCOMPARE(state->liveBuffers.load(), 1);
            QVERIFY(loader.busy());
            QCOMPARE(drainedCount, 0);
        });

        loader.request({path}, {}, QSize(640, 480));
        QTRY_COMPARE(drainedCount, 1);
        QVERIFY(requestedShutdown);
        QVERIFY(releasedAtDrain);
        QCOMPARE(readyCount, 0);
        QCOMPARE(state->calls.load(), 1);
        QCOMPARE(state->liveBuffers.load(), 0);
        QCOMPARE(loader.cacheBytes(), 0);
        QCOMPARE(loader.pendingBytes(), 0);
        QVERIFY(!loader.busy());
    }

    void inventoryShutdownDuringCacheHitSuppressesReadyAndReleasesBeforeDrained() {
        ControlledRegistry registry;
        const QString path = QStringLiteral("cached-inventory");
        const auto state = registry.state(path);
        janus::ui::ImageLoadCoordinator loader(&registry, {});
        int readyCount = 0;
        int drainedCount = 0;
        bool requestedShutdown = false;
        bool releasedAtDrain = false;
        connect(&loader, &janus::ui::ImageLoadCoordinator::imageReady, &loader,
            [&](const QString&, const QImage&, const QString&) { ++readyCount; });
        loader.request({path}, {}, QSize(640, 480));
        QTRY_COMPARE(readyCount, 1);
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(state->calls.load(), 1);
        QCOMPARE(state->liveBuffers.load(), 1);
        QVERIFY(loader.cacheBytes() > 0);

        connect(&loader, &janus::ui::ImageLoadCoordinator::drained, &loader, [&] {
            ++drainedCount;
            releasedAtDrain = state->liveBuffers.load() == 0;
        });
        connect(&loader, &janus::ui::ImageLoadCoordinator::inventoryChanged, &loader, [&] {
            if (requestedShutdown || loader.cacheBytes() == 0) return;
            requestedShutdown = true;
            loader.shutdown();
            // request() copied the hit before reporting inventory. That local
            // holder must keep busy true until it is released without delivery.
            QCOMPARE(state->liveBuffers.load(), 1);
            QVERIFY(loader.busy());
            QCOMPARE(drainedCount, 0);
        });

        loader.request({path}, {}, QSize(640, 480));
        QTRY_COMPARE(drainedCount, 1);
        QVERIFY(requestedShutdown);
        QVERIFY(releasedAtDrain);
        QCOMPARE(readyCount, 1); // The cache hit must not publish after shutdown.
        QCOMPARE(state->calls.load(), 1); // Proves this was a cache-hit delivery.
        QCOMPARE(state->liveBuffers.load(), 0);
        QCOMPARE(loader.cacheBytes(), 0);
        QCOMPARE(loader.pendingBytes(), 0);
        QVERIFY(!loader.busy());
    }

    void shutdownDuringDeliveryWaitsForSignalFrameRelease() {
        ControlledRegistry registry;
        janus::ui::ImageLoadCoordinator loader(&registry, {});
        QSignalSpy drained(&loader, &janus::ui::ImageLoadCoordinator::drained);
        bool delivered = false;
        connect(&loader, &janus::ui::ImageLoadCoordinator::imageReady, &loader,
            [&](const QString&, const QImage& image, const QString&) {
                delivered = true;
                QVERIFY(!image.isNull());
                loader.shutdown();
                QVERIFY(loader.busy());
                QCOMPARE(drained.size(), 0);
            });
        loader.request({"delivery"}, {}, QSize(640, 480));
        QTRY_COMPARE(drained.size(), 1);
        QVERIFY(delivered);
        QVERIFY(!loader.busy());
        QCOMPARE(loader.cacheBytes(), 0);
        QCOMPARE(loader.pendingBytes(), 0);
    }

    void targetSizeAndFileIdentityInvalidateCachedFrames() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto path = temp.filePath(QStringLiteral("changing.bin"));
        QFile file(path); QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("a"); file.close();
        ControlledRegistry registry;
        SlideshowImageLoader loader(&registry);
        QSignalSpy ready(&loader, &SlideshowImageLoader::imageReady);
        loader.request(path, {}, QSize(640, 480));
        QTRY_COMPARE(ready.size(), 1);
        loader.request(path, {}, QSize(640, 480));
        QCOMPARE(ready.size(), 2);
        QCOMPARE(registry.state(path)->calls.load(), 1);
        loader.request(path, {}, QSize(1280, 960));
        QTRY_COMPARE(ready.size(), 3);
        QCOMPARE(registry.state(path)->width.load(), 1280);
        QVERIFY(file.open(QIODevice::WriteOnly)); file.write("changed-length"); file.close();
        loader.request(path, {}, QSize(1280, 960));
        QTRY_COMPARE(ready.size(), 4);
        QCOMPARE(registry.state(path)->calls.load(), 3);
    }

    void sharedCoordinatorBoundsQueueCacheAndReleasesBeforeDrained() {
        ControlledRegistry registry;
        const auto blocked = registry.state(QStringLiteral("blocked"));
        blocked->release.store(false);
        janus::ui::ImageLoadCoordinator::Options options;
        options.cacheBytes = 2 * 16 * 12 * 4;
        options.maxActive = 1; options.maxWanted = 4;
        janus::ui::ImageLoadCoordinator loader(&registry, options);
        const auto cleanup = qScopeGuard([&] { blocked->release.store(true); });
        QSignalSpy ready(&loader, &janus::ui::ImageLoadCoordinator::imageReady);
        QSignalSpy drained(&loader, &janus::ui::ImageLoadCoordinator::drained);
        loader.request({QStringLiteral("blocked")}, {}, QSize(640, 480));
        QTRY_COMPARE(blocked->calls.load(), 1);
        for (int i = 0; i < 1000; ++i) {
            loader.request({QStringLiteral("p%1").arg(i)}, {"n1", "n2", "n3", "n4"}, QSize(640, 480));
            QVERIFY(loader.activeCount() <= 1);
            QVERIFY(loader.queuedCount() <= 4);
        }
        blocked->release.store(true);
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(ready.size(), 1);
        QCOMPARE(deliveredPath(ready), QStringLiteral("p999"));
        QCOMPARE(registry.state(QStringLiteral("p0"))->calls.load(), 0);
        QVERIFY(loader.cacheBytes() <= options.cacheBytes);
        QCOMPARE(loader.pendingBytes(), 0);
        loader.shutdown();
        QCOMPARE(drained.size(), 1);
        QCOMPARE(loader.cacheBytes(), 0);
        QCOMPARE(loader.activeCount(), 0);
        QCOMPARE(loader.queuedCount(), 0);
        QCOMPARE(loader.pendingBytes(), 0);
    }

    void thrownCodecCanRetrySamePath() {
        ControlledRegistry registry;
        const auto failed = registry.state(QStringLiteral("throw.png"));
        failed->throws.store(true);
        SlideshowImageLoader loader(&registry);
        QSignalSpy ready(&loader, &SlideshowImageLoader::imageReady);
        loader.request(QStringLiteral("throw.png"), {}, QSize(640, 480));
        QTRY_VERIFY(!loader.busy());
        QVERIFY(ready.isEmpty());
        failed->throws.store(false);
        loader.request(QStringLiteral("throw.png"), {}, QSize(640, 480));
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(failed->calls.load(), 2);
    }

    void latestPathWinsAndObsoleteFrameIsNotCached() {
        ControlledRegistry registry;
        const auto first = registry.state(QStringLiteral("first.png"));
        const auto next = registry.state(QStringLiteral("next.png"));
        first->release.store(false);
        SlideshowImageLoader loader(&registry);
        const auto cleanup = qScopeGuard([&] { first->release.store(true); });
        QSignalSpy ready(&loader, &SlideshowImageLoader::imageReady);
        loader.request(QStringLiteral("first.png"), {}, QSize(10000, 6000));
        QTRY_COMPARE(first->calls.load(), 1);
        QCOMPARE(first->width.load(), 4096);
        loader.request(QStringLiteral("next.png"), {}, QSize(10000, 6000));
        // One-core hosts have only one heavy-work permit. On other hosts make
        // the older result finish last, reproducing the stale-presentation race.
        if (janus::base::heavyWorkLimit() == 1) first->release.store(true);
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(deliveredPath(ready), QStringLiteral("next.png"));
        first->release.store(true);
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(ready.size(), 1);
        loader.request(QStringLiteral("first.png"), {}, QSize(640, 480));
        QTRY_COMPARE(ready.size(), 2); // Cancelled path/old size must be decoded again.
        QCOMPARE(deliveredPath(ready), QStringLiteral("first.png"));
        QCOMPARE(ready.last().at(1).value<QImage>().pixelColor(0, 0), first->color);
        QCOMPARE(first->calls.load(), 2);
        QCOMPARE(first->fullCalls.load(), 0);
        QCOMPARE(next->fullCalls.load(), 0);
        QCOMPARE(first->width.load(), 640);
        QVERIFY(first->height.load() > 0 && first->height.load() <= 4096);
        QVERIFY(!first->timedOut.load());
    }

    void runningPrefetchBecomesCurrentWithoutDuplicateDecode() {
        ControlledRegistry registry;
        const auto prefetched = registry.state(QStringLiteral("neighbor.png"));
        prefetched->release.store(false);
        SlideshowImageLoader loader(&registry);
        const auto cleanup = qScopeGuard([&] { prefetched->release.store(true); });
        QSignalSpy ready(&loader, &SlideshowImageLoader::imageReady);
        loader.request(QStringLiteral("first.png"), {QStringLiteral("neighbor.png")}, QSize(640, 480));
        QTRY_COMPARE(prefetched->calls.load(), 1);
        loader.request(QStringLiteral("neighbor.png"), {}, QSize(640, 480));
        prefetched->release.store(true);
        QTRY_VERIFY(!loader.busy());
        QVERIFY(!ready.isEmpty());
        QCOMPARE(deliveredPath(ready), QStringLiteral("neighbor.png"));
        QCOMPARE(prefetched->calls.load(), 1);
        QVERIFY(!prefetched->timedOut.load());
    }

    void prefetchQuietPeriodStartsAfterLastPrimaryDeliveryReturns() {
        using janus::ui::ImageLoadCoordinator;
        ControlledRegistry registry;
        const auto first = registry.state("first");
        const auto second = registry.state("second");
        const auto neighbor = registry.state("neighbor");
        first->release.store(false); second->release.store(false);
        ImageLoadCoordinator::Options options;
        options.readMetadata = false; options.maxActive = 1;
        options.prefetchDelayMs = 80;
        ImageLoadCoordinator loader(&registry, options);
        const auto cleanup = qScopeGuard([&] {
            first->release.store(true); second->release.store(true);
        });
        qint64 lastDeliveryReturned = 0;
        bool neighborReadInsideDelivery = false;
        connect(&loader, &ImageLoadCoordinator::imageReady, this,
            [&](const QString& path, const QImage&, const QString&) {
                if (path != "second") return;
                // Even a nested event loop longer than the quiet period must
                // not open a neighbor before the last primary receiver returns.
                QTest::qWait(options.prefetchDelayMs + 20);
                neighborReadInsideDelivery = neighbor->calls.load() != 0;
                lastDeliveryReturned = monotonicNanoseconds();
            });
        loader.request({"first", "second"}, {"neighbor"}, {640, 480});
        QCOMPARE(loader.activeCount(), 1); // Primary submission is synchronous.
        QCOMPARE(loader.queuedCount(), 2);
        QTRY_COMPARE(first->calls.load(), 1);
        QCOMPARE(neighbor->calls.load(), 0);
        first->release.store(true);
        QTRY_COMPARE(second->calls.load(), 1);
        QCOMPARE(neighbor->calls.load(), 0);
        second->release.store(true);
        QTRY_VERIFY(lastDeliveryReturned != 0);
        QVERIFY(!neighborReadInsideDelivery);
        QTRY_COMPARE(neighbor->calls.load(), 1);
        QVERIFY(neighbor->startedAt.load() - lastDeliveryReturned
            >= qint64(options.prefetchDelayMs) * 1000000);
        QTRY_VERIFY(!loader.busy());
        QVERIFY(!first->timedOut.load() && !second->timedOut.load());
    }

    void initialPrefetchDelayAppliesOnlyToFirstRequest() {
        using janus::ui::ImageLoadCoordinator;
        ControlledRegistry registry;
        ImageLoadCoordinator::Options options;
        options.readMetadata = false;
        options.maxActive = 1;
        options.prefetchDelayMs = 80;
        options.initialPrefetchDelayMs = 0;
        ImageLoadCoordinator loader(&registry, options);
        qint64 secondDeliveredAt = 0;
        connect(&loader, &ImageLoadCoordinator::imageReady, this,
            [&](const QString& path, const QImage&, const QString&) {
                if (path == QStringLiteral("second")) secondDeliveredAt = monotonicNanoseconds();
            });

        loader.request({QStringLiteral("first")}, {QStringLiteral("neighbor")}, {640, 480});
        QTRY_COMPARE(registry.state(QStringLiteral("first"))->calls.load(), 1);
        // The first request has no quiet period, so its neighbor is admitted
        // as soon as the single primary slot is released.
        QTRY_COMPARE(registry.state(QStringLiteral("neighbor"))->calls.load(), 1);
        QTRY_VERIFY(!loader.busy());

        loader.request({QStringLiteral("second")}, {QStringLiteral("neighbor2")}, {640, 480});
        QTRY_COMPARE(registry.state(QStringLiteral("second"))->calls.load(), 1);
        QCOMPARE(registry.state(QStringLiteral("neighbor2"))->calls.load(), 0);
        QTRY_COMPARE(registry.state(QStringLiteral("neighbor2"))->calls.load(), 1);
        QVERIFY(secondDeliveredAt != 0);
        QVERIFY(registry.state(QStringLiteral("neighbor2"))->startedAt.load() - secondDeliveredAt
            >= qint64(options.prefetchDelayMs) * 1000000);
        QTRY_VERIFY(!loader.busy());
    }

    void initialPrefetchDoesNotStartNeighborBeforePrimaryDeliveryClose() {
        using janus::ui::ImageLoadCoordinator;
        ControlledRegistry registry;
        const auto primary = registry.state("primary");
        const auto neighbor = registry.state("neighbor");
        primary->release.store(false);
        neighbor->release.store(false);
        ImageLoadCoordinator::Options options;
        options.readMetadata = false;
        options.maxActive = 2;
        options.prefetchDelayMs = 25;
        options.initialPrefetchDelayMs = 0;
        ImageLoadCoordinator loader(&registry, options);
        QSignalSpy ready(&loader, &ImageLoadCoordinator::imageReady);
        QSignalSpy drained(&loader, &ImageLoadCoordinator::drained);
        connect(&loader, &ImageLoadCoordinator::imageReady, &loader,
                [&] { loader.shutdown(); });

        loader.request({QStringLiteral("primary")}, {QStringLiteral("neighbor")}, {640, 480});
        QTRY_COMPARE(primary->calls.load(), 1);
        QCOMPARE(neighbor->opens.load(), 0);
        primary->release.store(true);
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(neighbor->opens.load(), 0);
        ready.clear(); // The spy owns the delivered primary image.
        neighbor->release.store(true);
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(drained.size(), 1);
        QCOMPARE(neighbor->opens.load(), 0);
        QCOMPARE(primary->liveBuffers.load(), 0);
        QCOMPARE(neighbor->liveBuffers.load(), 0);
        QVERIFY(!primary->timedOut.load() && !neighbor->timedOut.load());
    }

    void replacedQuietPeriodNeighborsNeverOpenAndRemainQueued() {
        using janus::ui::ImageLoadCoordinator;
        ControlledRegistry registry;
        ImageLoadCoordinator::Options options;
        options.readMetadata = false; options.prefetchDelayMs = 80;
        ImageLoadCoordinator loader(&registry, options);
        loader.request({"primary"}, {}, {640, 480});
        QTRY_VERIFY(!loader.busy());
        for (int i = 0; i < 100; ++i) {
            loader.request({"primary"}, {QString::number(i)}, {640, 480});
            QCOMPARE(loader.activeCount(), 0);
            QCOMPARE(loader.queuedCount(), 1);
            QVERIFY(loader.busy());
        }
        // Let the old deadline pass without dispatching GUI events, then
        // replace the request. Even an overdue old timer cannot start work.
        QThread::msleep(options.prefetchDelayMs + 10);
        const auto quietPeriodStarted = monotonicNanoseconds();
        loader.request({"primary"}, {"99"}, {640, 480});
        const auto latest = registry.state("99");
        QTRY_VERIFY(!loader.busy()); // Waiting prefetch must participate in busy.
        QCOMPARE(latest->calls.load(), 1);
        QVERIFY(latest->startedAt.load() - quietPeriodStarted
            >= qint64(options.prefetchDelayMs) * 1000000);
        for (int i = 0; i < 99; ++i) QCOMPARE(registry.state(QString::number(i))->calls.load(), 0);
        QCOMPARE(registry.state("primary")->calls.load(), 1);
        QCOMPARE(loader.queuedCount(), 0);
    }

    void shutdownDiscardsWaitingPrefetchWithoutLateWorkOrRetainedPixels() {
        using janus::ui::ImageLoadCoordinator;
        ControlledRegistry registry;
        const auto primary = registry.state("primary");
        const auto neighbor = registry.state("neighbor");
        ImageLoadCoordinator::Options options;
        options.readMetadata = false; options.prefetchDelayMs = 25;
        ImageLoadCoordinator loader(&registry, options);
        QSignalSpy drained(&loader, &ImageLoadCoordinator::drained);
        loader.request({"primary"}, {}, {640, 480});
        QTRY_VERIFY(!loader.busy());
        loader.request({"primary"}, {"neighbor"}, {640, 480});
        QCOMPARE(loader.queuedCount(), 1);
        QCOMPARE(loader.activeCount(), 0);
        QVERIFY(loader.busy());
        loader.shutdown();
        QCOMPARE(drained.size(), 1);
        QVERIFY(!loader.busy());
        QCOMPARE(loader.queuedCount(), 0);
        QCOMPARE(loader.cacheBytes(), 0);
        QCOMPARE(loader.pendingBytes(), 0);
        QCOMPARE(primary->liveBuffers.load(), 0);
        bool deadlinePassed = false;
        QTimer::singleShot(options.prefetchDelayMs * 2, &loader, [&] { deadlinePassed = true; });
        QTRY_VERIFY(deadlinePassed);
        QCOMPARE(neighbor->calls.load(), 0);
        QCOMPARE(neighbor->liveBuffers.load(), 0);
        QCOMPARE(drained.size(), 1);
    }

    void delayedRunningPrefetchPromotesWithoutRestartingDecode() {
        using janus::ui::ImageLoadCoordinator;
        ControlledRegistry registry;
        const auto neighbor = registry.state("neighbor");
        neighbor->release.store(false);
        ImageLoadCoordinator::Options options;
        options.readMetadata = false; options.prefetchDelayMs = 25;
        ImageLoadCoordinator loader(&registry, options);
        const auto cleanup = qScopeGuard([&] { neighbor->release.store(true); });
        QSignalSpy ready(&loader, &ImageLoadCoordinator::imageReady);
        loader.request({"first"}, {"neighbor"}, {640, 480});
        QTRY_COMPARE(neighbor->calls.load(), 1);
        loader.request({"neighbor"}, {}, {640, 480});
        QCOMPARE(loader.activeCount(), 1);
        QCOMPARE(loader.queuedCount(), 0);
        neighbor->release.store(true);
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(ready.size(), 2);
        QCOMPARE(deliveredPath(ready), QStringLiteral("neighbor"));
        QCOMPARE(neighbor->calls.load(), 1);
        QVERIFY(!neighbor->timedOut.load());
    }

    void primaryRetryCompletesBeforePrefetchQuietPeriod() {
        using janus::ui::ImageLoadCoordinator;
        ControlledRegistry registry;
        const auto primary = registry.state("primary");
        const auto neighbor = registry.state("neighbor");
        primary->fail.store(true);
        ImageLoadCoordinator::Options options;
        options.readMetadata = false; options.prefetchDelayMs = 25;
        options.maxAttempts = 2; options.retryDelayMs = 100;
        ImageLoadCoordinator loader(&registry, options);
        bool waitingRetry = false;
        qint64 deliveredAt = 0;
        connect(&loader, &ImageLoadCoordinator::inventoryChanged, this, [&] {
            if (!waitingRetry && primary->calls.load() == 1
                && !loader.activeCount() && loader.queuedCount() == 2) {
                waitingRetry = true;
                primary->fail.store(false);
            }
        });
        connect(&loader, &ImageLoadCoordinator::imageReady, this,
            [&](const QString& path, const QImage&, const QString&) {
                if (path == "primary") deliveredAt = monotonicNanoseconds();
            });
        loader.request({"primary"}, {"neighbor"}, {640, 480});
        QTRY_VERIFY(!loader.busy());
        QVERIFY(waitingRetry);
        QCOMPARE(primary->calls.load(), 2);
        QVERIFY(deliveredAt != 0);
        QCOMPARE(neighbor->calls.load(), 1);
        QVERIFY(neighbor->startedAt.load() - deliveredAt
            >= qint64(options.prefetchDelayMs) * 1000000);
    }

    void reentrantDeliveryCannotStartObsoletePrefetch_data() {
        QTest::addColumn<bool>("shutdown");
        QTest::newRow("replacement") << false;
        QTest::newRow("shutdown") << true;
    }
    void reentrantDeliveryCannotStartObsoletePrefetch() {
        QFETCH(bool, shutdown);
        using janus::ui::ImageLoadCoordinator;
        ControlledRegistry registry;
        ImageLoadCoordinator::Options options;
        options.readMetadata = false; options.prefetchDelayMs = 25;
        ImageLoadCoordinator loader(&registry, options);
        QSignalSpy drained(&loader, &ImageLoadCoordinator::drained);
        QStringList delivered;
        connect(&loader, &ImageLoadCoordinator::imageReady, this,
            [&](const QString& path, const QImage&, const QString&) {
                delivered.append(path);
                if (path != "first") return;
                if (shutdown) loader.shutdown();
                else loader.request({"replacement"}, {"new-neighbor"}, {640, 480});
            });
        loader.request({"first"}, {"old-neighbor"}, {640, 480});
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(registry.state("old-neighbor")->calls.load(), 0);
        QCOMPARE(delivered, shutdown ? QStringList{"first"} : QStringList({"first", "replacement"}));
        QCOMPARE(registry.state("new-neighbor")->calls.load(), shutdown ? 0 : 1);
        QCOMPARE(drained.size(), shutdown ? 1 : 0);
    }

    void queuedPrefetchBecomesCurrentAfterItsGenerationExpires() {
        ControlledRegistry registry;
        const auto first = registry.state(QStringLiteral("first.png"));
        const auto neighbor = registry.state(QStringLiteral("neighbor.png"));
        const auto current = registry.state(QStringLiteral("queued.png"));
        first->release.store(false); neighbor->release.store(false);
        SlideshowImageLoader loader(&registry);
        const auto cleanup = qScopeGuard([&] {
            first->release.store(true); neighbor->release.store(true);
        });
        QSignalSpy ready(&loader, &SlideshowImageLoader::imageReady);
        loader.request(QStringLiteral("first.png"),
                       {QStringLiteral("neighbor.png"), QStringLiteral("queued.png")}, QSize(640, 480));
        QTRY_COMPARE(first->calls.load(), 1);
        // Two worker slots are occupied by the first frame and one neighbor.
        // A new request must promote the queued path with a fresh token.
        QCOMPARE(current->calls.load(), 0);
        loader.request(QStringLiteral("queued.png"), {}, QSize(640, 480));
        first->release.store(true); neighbor->release.store(true);
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(deliveredPath(ready), QStringLiteral("queued.png"));
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(current->calls.load(), 1);
        QVERIFY(!first->timedOut.load() && !neighbor->timedOut.load());
    }

    void cacheKeepsRecentlyUsedFramesWithinEightEntries() {
        ControlledRegistry registry;
        SlideshowImageLoader loader(&registry);
        QSignalSpy ready(&loader, &SlideshowImageLoader::imageReady);
        for (int i = 0; i < 8; ++i) {
            loader.request(QString::number(i), {}, QSize(640, 480));
            QTRY_COMPARE(ready.size(), i + 1);
        }
        loader.request(QStringLiteral("0"), {}, QSize(640, 480));
        QCOMPARE(ready.size(), 9);
        loader.request(QStringLiteral("8"), {}, QSize(640, 480));
        QTRY_COMPARE(ready.size(), 10);
        loader.request(QStringLiteral("0"), {}, QSize(640, 480));
        QCOMPARE(ready.size(), 11);
        loader.request(QStringLiteral("1"), {}, QSize(640, 480));
        QTRY_COMPARE(ready.size(), 12);
        QCOMPARE(registry.state(QStringLiteral("0"))->calls.load(), 1);
        QCOMPARE(registry.state(QStringLiteral("1"))->calls.load(), 2);
    }

    void shutdownSuppressesResultsDrainsOnceAndRejectsNewRequests() {
        ControlledRegistry registry;
        const auto reading = registry.state(QStringLiteral("slow.png"));
        reading->release.store(false);
        SlideshowImageLoader loader(&registry);
        const auto cleanup = qScopeGuard([&] { reading->release.store(true); });
        QSignalSpy ready(&loader, &SlideshowImageLoader::imageReady);
        QSignalSpy drained(&loader, &SlideshowImageLoader::drained);
        loader.request(QStringLiteral("slow.png"), {}, QSize(640, 480));
        QTRY_COMPARE(reading->calls.load(), 1);
        loader.shutdown(); loader.shutdown();
        QVERIFY(loader.busy()); QCOMPARE(drained.size(), 0);
        loader.request(QStringLiteral("rejected.png"), {}, QSize(640, 480));
        reading->release.store(true);
        QTRY_COMPARE(drained.size(), 1);
        QVERIFY(!loader.busy()); QCOMPARE(ready.size(), 0);
        loader.shutdown();
        QCOMPARE(drained.size(), 1);
        QCOMPARE(registry.state(QStringLiteral("rejected.png"))->calls.load(), 0);
        QVERIFY(!reading->timedOut.load());
    }

    void decodeFailureDoesNotPoisonRetryOrLaterSlides() {
        ControlledRegistry registry;
        const auto failed = registry.state(QStringLiteral("bad.png"));
        failed->fail.store(true);
        SlideshowImageLoader loader(&registry);
        QSignalSpy ready(&loader, &SlideshowImageLoader::imageReady);
        loader.request(QStringLiteral("bad.png"), {}, QSize(640, 480));
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(ready.size(), 0);
        loader.request(QStringLiteral("good.png"), {}, QSize(640, 480));
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(deliveredPath(ready), QStringLiteral("good.png"));
        failed->fail.store(false);
        loader.request(QStringLiteral("bad.png"), {}, QSize(640, 480));
        QTRY_COMPARE(ready.size(), 2);
        QCOMPARE(deliveredPath(ready), QStringLiteral("bad.png"));
        QCOMPARE(failed->calls.load(), 2);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(SlideshowImageLoader, SlideshowImageLoaderTest)
#include "SlideshowImageLoaderTest.moc"
