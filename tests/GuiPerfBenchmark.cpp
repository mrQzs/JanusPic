// Manual GUI baseline executable. Run one scenario per fresh process; fixtures
// are prepared separately and are never generated inside a measured scenario.
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/base/PerfTrace.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/EventBus.h"
#include "janus/ui/MainWindow.h"
#include <QHash>
#include "janus/ui/FileBrowserWindow.h"
#include "DocumentSession.h"
#include "ImageView.h"
#include <QtTest>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QCommandLineParser>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QMap>
#include <QSaveFile>
#include <QScrollBar>
#include <QScreen>
#include <QStyle>
#include <QTimer>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <functional>
#include <memory>
#include "BenchUtil.h"
#include "BrowseFailureSnapshot.h"
#include "CompareFailureSnapshot.h"
#include "GuiPerfWait.h"
#include "GuiPerfNaturalNavigation.h"
#ifdef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
#include "ComparePaintProbe.h"
#endif

// QtTest declares this exported function at block scope in qtestkeyboard.h.
// The natural-loop harness must attest that keyClick will not call qWait.
namespace QTest { int Q_TESTLIB_EXPORT defaultKeyDelay(); }

using namespace janus;
namespace {
qint64 steadyNowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
class Config final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& fallback = {}) const override { return values.value(key, fallback); }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};
bool writeJson(const QString& path, const QJsonObject& value) {
    QSaveFile file(path);
    const auto bytes = QJsonDocument(value).toJson();
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}
bool waitUntil(const std::function<bool()>& done, int timeout = 60000) {
    QElapsedTimer timer; timer.start();
    while (!done() && timer.elapsed() < timeout) QTest::qWait(1);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    return done();
}
bool observeRootWindow(QWidget* window, qint64 role) {
#ifdef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
    auto* app = static_cast<ComparePaintProbeApplication*>(qApp);
    return !app->guiWindowStateDiagnosticsActive()
        || app->registerGuiWindowStateRoot(window, role);
#else
    Q_UNUSED(window);
    Q_UNUSED(role);
    return true;
#endif
}
#ifdef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
QJsonObject closeIdentitySnapshot(QWidget* root) {
    // One bounded, read-only inventory before close timing. A later detached
    // widget can be absent from the root after close; addresses alone must not
    // be used to infer object lifetime or rule out reuse after this snapshot.
    constexpr size_t maximumNodes = 512;
    const qint64 started = steadyNowNs();
    if (!root || QThread::currentThread() != qApp->thread()
            || root->thread() != QThread::currentThread()) return {{"captureFailed", true}};
    try {
        std::array<QObject*, maximumNodes> pending{};
        size_t count = 1, visited = 0;
        pending[0] = root;
        bool truncated = false;
        int foreignSubtrees = 0;
        QJsonArray objects;
        while (count) {
            auto* object = pending[--count];
            ++visited;
            if (object->thread() != QThread::currentThread()) { ++foreignSubtrees; continue; }
            QJsonObject row{{"identity", gui_failure_snapshot::identity(object)},
                {"parentId", QString::number(quintptr(object->parent()))},
                {"objectName", object->objectName()}};
            if (auto* widget = qobject_cast<QWidget*>(object))
                row.insert("existingQWindow", gui_failure_snapshot::identity(widget->windowHandle()));
            objects.append(row);
            for (auto* child : object->children()) {
                if (visited + count == maximumNodes) { truncated = true; break; }
                pending[count++] = child;
            }
        }
        return {{"schema", 1}, {"captureFailed", false}, {"maximumNodes", qint64(maximumNodes)},
            {"visitedNodes", qint64(visited)}, {"truncated", truncated}, {"foreignSubtrees", foreignSubtrees},
            {"startedSteadyNs", QString::number(started)}, {"finishedSteadyNs", QString::number(steadyNowNs())},
            {"objects", objects}, {"semantics", "Sequential identities before close timing; later creation, detachment, destruction and address reuse are not resolved by this inventory."}};
    } catch (...) { return {{"captureFailed", true}}; }
}
#endif
QStringList imagesIn(const QString& directory) {
    QDir dir(directory);
    QStringList paths;
    for (const auto& file : dir.entryList({"*.jpg", "*.jpeg", "*.png", "*.tif", "*.tiff"}, QDir::Files, QDir::Name))
        paths << dir.absoluteFilePath(file);
    return paths;
}
bool prepare(const QString& root, QString& error) {
    QDir dir(root);
    if (!dir.mkpath(".")) { error = "cannot create fixture directory"; return false; }
    QImage thumbnail(256, 192, QImage::Format_RGB32);
    for (int y = 0; y < thumbnail.height(); ++y) for (int x = 0; x < thumbnail.width(); ++x)
        thumbnail.setPixel(x, y, qRgb((x * 19 + y * 3) & 255, (x + y * 17) & 255, (x * 3 + y * 7) & 255));
    const QString seed = dir.filePath("gui-thumbnail-seed.jpg");
    if (!thumbnail.save(seed, "JPEG", 88)) { error = "thumbnail fixture save failed"; return false; }
    QFile seedFile(seed);
    if (!seedFile.open(QIODevice::ReadOnly)) return false;
    const auto seedBytes = seedFile.readAll();
    const auto hash = QString::fromLatin1(QCryptographicHash::hash(seedBytes, QCryptographicHash::Sha256).toHex());
    QJsonArray entries;
    for (const int count : {1000, 10000}) {
        const QString folder = QStringLiteral("browse-%1").arg(count);
        if (!dir.mkpath(folder)) { error = "cannot create browse fixture directory"; return false; }
        for (int i = 0; i < count; ++i) {
            const QString relative = folder + QStringLiteral("/image-%1.jpg").arg(i, 5, 10, QLatin1Char('0'));
            const QString path = dir.filePath(relative);
            if (QFile::exists(path)) {
                QFile existing(path);
                if (!existing.open(QIODevice::ReadOnly) || existing.readAll() != seedBytes) {
                    error = "existing GUI fixture differs; use a fresh fixture directory"; return false;
                }
            } else if (!QFile::copy(seed, path)) { error = "browse fixture copy failed"; return false; }
            entries.append(QJsonObject{{"path", relative}, {"size", seedBytes.size()}, {"sha256", hash},
                {"width", 256}, {"height", 192}, {"channelBits", 8}});
        }
    }
    if (!dir.mkpath("pyramid")) return false;
    QImage large(4096, 4096, QImage::Format_RGB32);
    for (int y = 0; y < large.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(large.scanLine(y));
        for (int x = 0; x < large.width(); ++x)
            row[x] = qRgb((x / 8 + y / 31) & 255, (x / 23 + y / 5) & 255, (x / 13 + y / 17) & 255);
    }
    const QString pyramid = dir.filePath("pyramid/memory-4096.png");
    if (!large.save(pyramid, "PNG")) { error = "pyramid fixture save failed"; return false; }
    QFile file(pyramid); if (!file.open(QIODevice::ReadOnly)) return false;
    QCryptographicHash sha(QCryptographicHash::Sha256); sha.addData(&file);
    entries.append(QJsonObject{{"path", "pyramid/memory-4096.png"}, {"size", file.size()},
        {"sha256", QString::fromLatin1(sha.result().toHex())}, {"width", 4096}, {"height", 4096}, {"channelBits", 8}});
    return writeJson(dir.filePath("gui-fixture-manifest.json"), {{"schema", 1}, {"entries", entries},
        {"corpus", "Deterministic synthetic images; browse files share encoded content but have distinct paths."}});
}

class Harness {
public:
    explicit Harness(QString fixtures, gui_perf_wait::Mode dwellMode = gui_perf_wait::Mode::QWait,
                     bool captureDwell = false)
        : root(std::move(fixtures)), context(&base::Logger::instance(), &config),
          dwellWaitMode(dwellMode), captureDwellDiagnostics(captureDwell) {
        config.set("ui/perf/prefetchNeighbors", 1);
        config.set("ui/slideshow/musicEnabled", false);
        config.set("ui/slideshow/intervalSec", 30);
        context.registerBuiltinImageSources();
#ifdef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
        heartbeat.setObjectName(QStringLiteral("perfHeartbeat"));
#endif
        heartbeat.setInterval(16);
        clock.start(); previousBeat = clock.nsecsElapsed();
        // Subscribe before any MainWindow exists: this timestamp records the
        // decoded document becoming available, before presentation/upload in
        // the window's own opened handler. EventBus dispatches on the GUI thread.
        openedSubscription = context.eventBus()->subscribe(QString::fromUtf8(core::topics::kDocumentOpened),
            [this](const QVariantMap& payload) {
                const auto revision = payload.value("revision").toULongLong();
                if (!revision || revision != context.document()->stateRevision()) return;
                availablePath = payload.value("path").toString();
                availableAt = clock.nsecsElapsed();
                availableSteadyNs = steadyNowNs();
                ++availableEvent;
            });
        QObject::connect(&heartbeat, &QTimer::timeout, [&] {
            const qint64 now = clock.nsecsElapsed();
            const double elapsed = double(now - previousBeat) / 1e6;
            previousBeat = now; heartbeatIntervals << elapsed;
            base::perfCounter("gui.heartbeat_interval_us", qRound64(elapsed * 1000.0));
            if (captureDwellDiagnostics) {
                const qint64 observed = steadyNowNs();
                if (dwellHeartbeatSamples.size() < MaximumDwellHeartbeatSamples)
                    dwellHeartbeatSamples.append({previousDwellHeartbeatNs, observed, elapsed});
                else ++droppedDwellHeartbeatSamples;
                previousDwellHeartbeatNs = observed;
            }
        });
        previousDwellHeartbeatNs = steadyNowNs();
        heartbeat.start();
    }
    ~Harness() { context.eventBus()->unsubscribe(openedSubscription); }
    void metric(const QString& name, double value, const QString& unit = "ms") {
        measurements.append(QJsonObject{{"name", name}, {"value", value}, {"unit", unit}});
    }
    void memoryPoint(const QString& name) {
        const auto sample = bench::sampleMemory();
        if (!sample.supported) return;
        metric(name + "_private", sample.privateMB * 1024 * 1024, "bytes");
        metric(name + "_working_set", sample.workingSetMB * 1024 * 1024, "bytes");
    }
    void recordWindow(const QString& name, QWidget* window, QWidget* viewport = nullptr) {
        if (!window) return;
        if (!viewport) viewport = window;
        windows.insert(name, QJsonObject{{"width", window->width()}, {"height", window->height()},
            {"viewportWidth", viewport->width()}, {"viewportHeight", viewport->height()},
            {"devicePixelRatio", viewport->devicePixelRatioF()}});
    }
    bool require(bool condition, const QString& why) {
        if (!condition && error.isEmpty()) error = why;
        return condition;
    }
    bool drain() {
        auto* doc = dynamic_cast<core::DocumentSession*>(context.document());
        return require(doc && waitUntil([&] { return doc->idleForDiagnostics() && !context.navigator()->isScanning(); }),
                       "document or directory scan did not drain");
    }
    bool openPaint(ui::MainWindow& window, const QString& path, bool recordTargetTiming = false) {
        auto* view = window.findChild<ui::ImageView*>("imageCanvas");
        const auto previous = view ? view->property("perfOperationId").toULongLong() : 0;
        const auto previousAvailable = availableEvent;
        const auto start = clock.nsecsElapsed();
        const qint64 requestedAt = recordTargetTiming ? steadyNowNs() : 0;
        window.openImage(path);
        const bool painted = require(view && waitUntil([&] {
            const auto operation = view->property("perfOperationId").toULongLong();
            return window.shownPathForTest() == path && operation && operation != previous
                && availableEvent > previousAvailable && availablePath == path
                && view->property("perfPaintedOperationId").toULongLong() == operation;
        }), "target image did not paint");
        const qint64 observedAt = recordTargetTiming ? steadyNowNs() : 0;
        if (painted) metric("image_available", double(availableAt - start) / 1e6);
        if (painted && recordTargetTiming) {
            const auto paintedAt = view->property("perfTargetPaintSteadyNs").toLongLong();
            if (!require(paintedAt >= availableSteadyNs && availableSteadyNs >= requestedAt
                             && observedAt >= paintedAt,
                         "target paint timestamps are missing or inconsistent")) return false;
            // Keep the legacy polling duration separately: this endpoint is
            // captured by the target paint itself, before qWait observes it.
            metric("target_first_paint", double(paintedAt - requestedAt) / 1e6);
            metric("paint_observation_lag", double(observedAt - paintedAt) / 1e6);
        }
        return painted;
    }
    bool navigation(bool burst, int count = 50, qint64 entryClock = 0) {
        const auto paths = imagesIn(QDir(root).filePath("nav"));
        if (!require(paths.size() >= count, "nav fixture requires 50 prepared images")) return false;
        // This starts after QApplication/CoreContext/trace initialization. It
        // intentionally measures only MainWindow construction through exposure.
        QElapsedTimer startup; startup.start();
        ui::MainWindow window(&context);
        if (!require(observeRootWindow(&window, 1), "root window diagnostic registration failed")) return false;
        window.resize(1200, 800); window.show();
        if (!require(QTest::qWaitForWindowExposed(&window), "viewer was not exposed")) return false;
        metric("harness_window_startup", double(startup.nsecsElapsed()) / 1e6);
        if (entryClock) metric("startup_window_exposed", double(steadyNowNs() - entryClock) / 1e6);
        if (auto* view = window.findChild<ui::ImageView*>("imageCanvas"))
            recordWindow("viewer", &window, view->viewport());
        if (burst) {
            auto* view = window.findChild<ui::ImageView*>("imageCanvas");
            if (!require(view, "diagnostic image view missing")) return false;
            for (int batch = 0; batch < 50; ++batch) {
                const auto previous = view->property("perfOperationId").toULongLong();
                const auto previousAvailable = availableEvent;
                const auto startedAt = clock.nsecsElapsed();
                const QString target = paths[(count - 1 + batch) % count];
                QElapsedTimer timer; timer.start();
                // Rotate the endpoint: even before delivery, the previous
                // batch's path and operation can never satisfy this request.
                for (int i = 0; i < count; ++i) window.openImage(paths[(i + batch) % count]);
                if (!require(waitUntil([&] {
                    const auto id = view->property("perfOperationId").toULongLong();
                    return window.shownPathForTest() == target && id && id != previous
                        && availableEvent > previousAvailable && availablePath == target
                        && view->property("perfPaintedOperationId").toULongLong() == id;
                }), "burst final target did not paint")) return false;
                metric("burst_converge", double(timer.nsecsElapsed()) / 1e6);
                metric("burst_image_available", double(availableAt - startedAt) / 1e6);
                if (!drain()) return false;
            }
            metric("burst_request_count", 50 * count, "requests");
        } else for (int i = 0; i < count; ++i) {
            QElapsedTimer timer; timer.start();
            if (!openPaint(window, paths[i], true)) return false;
            metric("navigation_first_paint", double(timer.nsecsElapsed()) / 1e6);
            if (entryClock) {
                auto* view = window.findChild<ui::ImageView*>("imageCanvas");
                const auto paintedAt = view ? view->property("perfTargetPaintSteadyNs").toLongLong() : 0;
                if (!require(paintedAt >= availableSteadyNs && availableSteadyNs >= entryClock,
                             "startup target timestamps are missing or inconsistent")) return false;
                metric("startup_image_available", double(availableSteadyNs - entryClock) / 1e6);
                metric("startup_target_first_paint", double(paintedAt - entryClock) / 1e6);
            }
            if (auto* view = window.findChild<ui::ImageView*>("imageCanvas"); view && view->hasPyramid()) {
                auto* renderer = view->findChild<QObject*>("imagePyramidRenderer");
                if (!require(renderer && waitUntil([&] {
                    return renderer->property("perfVisibleComplete").toBool()
                        && renderer->property("perfInFlight").toInt() == 0;
                }), "navigation pyramid target did not become clear")) return false;
                metric("navigation_clear_paint", double(timer.nsecsElapsed()) / 1e6);
            }
        }
        return drain();
    }
    bool browse(int expected) {
        const QString directory = QDir(root).filePath(QStringLiteral("browse-%1").arg(expected));
        if (!require(imagesIn(directory).size() == expected, "browse fixture count mismatch")) return false;
        ui::FileBrowserWindow browser(&context);
        if (!require(observeRootWindow(&browser, 2), "browser root diagnostic registration failed")) return false;
        browser.resize(1200, 800); browser.show();
        QElapsedTimer timer; timer.start(); browser.setDirectory(directory);
        QObject* model = nullptr;
        auto* grid = browser.findChild<QAbstractScrollArea*>("perfThumbnailGrid");
        if (!require(grid, "diagnostic grid missing")) return false;
        if (!require(waitUntil([&] {
            for (auto* child : browser.findChildren<QObject*>())
                if (child->property("perfScanReady").toBool()) { model = child; return true; }
            return false;
        }, 180000), "browse scan did not finish")) return false;
        metric("browse_scan", double(timer.nsecsElapsed()) / 1e6);
        recordWindow("browser", &browser, grid->viewport());
        if (!require(model->property("perfScanEntries").toInt() == expected, "scan did not include expected images")) return false;
        const auto visibleSettled = [&] {
            for (auto* child : browser.findChildren<QObject*>())
                if (child->property("perfInFlight").toLongLong() > 0) return false;
            return grid->property("perfVisibleComplete").toBool();
        };
        auto* bar = grid->verticalScrollBar();
        const int step = qMax(1, grid->viewport()->height() / 2);
        timer.restart();
        const auto scrollTo = [&](int position, const QString& direction) {
            QElapsedTimer sample; sample.start();
            const auto before = grid->property("perfPaintCount").toULongLong();
            bar->setValue(position); grid->viewport()->update();
            if (!require(waitUntil([&] { return grid->property("perfPaintCount").toULongLong() > before && visibleSettled(); }),
                         "visible browse thumbnails did not settle")) {
                // Only a failed wait queries the extra state, before browser
                // destruction can clear it. Diagnostics cannot replace error.
                try {
                    diagnostics.insert("browseFailure", browse_failure_snapshot::capture(
                        browser, *grid, before, position, direction, double(sample.nsecsElapsed()) / 1e6));
                } catch (...) {
                    try { diagnostics.insert("browseFailure", QJsonObject{{"captureFailed", true}}); } catch (...) {}
                }
                return false;
            }
            metric(direction, double(sample.nsecsElapsed()) / 1e6);
            return true;
        };
        QList<int> positions;
        for (int position = 0;; position = qMin(bar->maximum(), position + step)) {
            positions << position;
            if (!scrollTo(position, "browse_scroll_forward")) return false;
            if (position == bar->maximum()) break;
        }
        for (qsizetype i = positions.size() - 2; i >= 0; --i)
            if (!scrollTo(positions[i], "browse_scroll_return")) return false;
        metric("browse_scroll_all", double(timer.nsecsElapsed()) / 1e6);
        metric("browse_cache_count", grid->property("perfCacheCount").toDouble(), "entries");
        metric("browse_cache_pixel_estimate", grid->property("perfCachePixelBytes").toDouble(), "bytes");
        if (!require(bar->value() == 0 && visibleSettled(), "browse return did not settle")) return false;
#ifdef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
        if (static_cast<ComparePaintProbeApplication*>(qApp)->lifecycleDiagnosticsActive())
            diagnostics.insert("browseCloseIdentities", closeIdentitySnapshot(&browser));
#endif
        memoryPoint("browse_before_close");
        timer.restart();
#ifdef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
        std::optional<GuiWindowStackProbe::ScopedClose> stackClose;
        {
            std::optional<base::PerfScope> closeObservation;
            if (static_cast<ComparePaintProbeApplication*>(qApp)->lifecycleDiagnosticsActive())
                closeObservation.emplace("ui.lifecycle.browse_close_call", base::perfNewContext());
            const auto descendants = static_cast<ComparePaintProbeApplication*>(qApp)
                ->scopedLifecycleCloseObservation(&browser);
            stackClose.emplace(static_cast<ComparePaintProbeApplication*>(qApp)
                ->scopedWindowStackCloseObservation(&browser));
            browser.close();
        }
#else
        browser.close();
#endif
        metric("browse_close_return", double(timer.nsecsElapsed()) / 1e6);
        if (!require(waitUntil([&] {
            for (auto* child : browser.findChildren<QObject*>()) {
                if (!child->inherits("janus::ui::ThumbnailLoader")) continue;
                bool busy = true;
                if (!QMetaObject::invokeMethod(child, "busy", Qt::DirectConnection, Q_RETURN_ARG(bool, busy)) || busy)
                    return false;
            }
            return !browser.isVisible();
        }), "hidden browser thumbnail work did not drain")) return false;
#ifdef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
        stackClose.reset();
#endif
        metric("browse_close_drain", double(timer.nsecsElapsed()) / 1e6);
        metric("browse_closed_cache_pixel_estimate", grid->property("perfCachePixelBytes").toDouble(), "bytes");
        memoryPoint("browse_after_close");
        return require(grid->property("perfCachePixelBytes").toLongLong() == 0,
                       "hidden persistent browser retained grid pixels");
    }
    bool pyramid() {
        const QString path = QDir(root).filePath("pyramid/memory-4096.png");
        QImage image(path);
        if (!require(image.size() == QSize(4096, 4096), "memory pyramid fixture missing or invalid")) return false;
        ui::ImageView view; view.resize(1200, 800); view.show();
        if (!require(QTest::qWaitForWindowExposed(&view), "pyramid window was not exposed")) return false;
        recordWindow("pyramid", &view, view.viewport());
        view.setPerfContextForDiagnostics(base::perfNewContext());
        QElapsedTimer timer; timer.start(); view.setImage(image);
        QObject* renderer = view.findChild<QObject*>("imagePyramidRenderer");
        if (!require(view.hasPyramid() && renderer, "image did not select pyramid rendering")) return false;
        const auto settle = [&] {
            return renderer->property("perfVisibleComplete").toBool()
                && renderer->property("perfInFlight").toInt() == 0;
        };
        if (!require(waitUntil(settle, 180000), "fit pyramid tiles did not finish")) return false;
        metric("pyramid_fit_clear", double(timer.nsecsElapsed()) / 1e6);
        for (int i = 0; i < 50; ++i) {
            timer.restart();
            const auto paints = view.property("perfPaintCount").toULongLong();
            const int row = i / 10;
            const int column = row % 2 ? 9 - i % 10 : i % 10;
            view.actualSize(); view.setCenter({double(650 + column * 310), double(500 + row * 770)});
            view.viewport()->update();
            if (!require(waitUntil([&] { return view.property("perfPaintCount").toULongLong() > paints && settle(); }),
                         "panned pyramid tiles did not finish")) return false;
            metric("pyramid_pan_clear", double(timer.nsecsElapsed()) / 1e6);
        }
        metric("pyramid_cache", renderer->property("perfCacheBytes").toDouble(), "bytes");
        view.clearImage();
        return require(waitUntil([&] { return renderer->property("perfInFlight").toInt() == 0; }), "pyramid cancellation did not drain");
    }
    QWidget* namedWindow(const char* name) {
        for (auto* widget : QApplication::topLevelWidgets())
            if (widget->objectName() == QLatin1String(name) && widget->isVisible()) return widget;
        return nullptr;
    }
    bool compare() {
        const auto paths = imagesIn(QDir(root).filePath("nav"));
        if (!require(paths.size() >= 4, "comparison requires navigation fixtures")) return false;
        ui::MainWindow window(&context);
        if (!require(observeRootWindow(&window, 1), "root window diagnostic registration failed")) return false;
        window.resize(1200, 800); window.show();
        if (!openPaint(window, paths.first()) || !drain()) return false;
        for (int i = 0; i < 50; ++i) {
            QElapsedTimer timer; timer.start();
            if (!require(QMetaObject::invokeMethod(&window, "onCompare", Qt::DirectConnection), "compare command unavailable")) return false;
            QPointer<QWidget> comparison;
#ifdef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
            // onCompare creates/shows synchronously. Registration is after
            // that call, before completion polling; the pre-registration
            // creation/show interval remains explicitly unobserved.
            if (static_cast<ComparePaintProbeApplication*>(qApp)->guiWindowStateDiagnosticsActive()) {
                for (auto* top : QApplication::topLevelWidgets()) {
                    if (top->objectName() == QLatin1String("compareWindow")) { comparison = top; break; }
                }
                if (comparison && !require(observeRootWindow(comparison.data(), GuiWindowStateProbe::CompareRootRole),
                        "comparison root diagnostic registration failed")) return false;
            }
#endif
            const auto captureFailure = [&](int expectedPanes, quint64 beforePaintCount) {
                try {
                    QWidget* existing = comparison.data();
                    // namedWindow() intentionally discovers only visible windows
                    // during success polling. A failed wait may have hidden its
                    // still-existing target, so include it in this snapshot.
                    if (!existing) for (auto* top : QApplication::topLevelWidgets()) {
                        if (top->objectName() == QLatin1String("compareWindow")) { existing = top; break; }
                    }
                    diagnostics.insert("compareFailure", compare_failure_snapshot::capture(
                        window, existing, expectedPanes, beforePaintCount, double(timer.nsecsElapsed()) / 1e6));
                } catch (...) {
                    // Snapshot failure must preserve the original benchmark
                    // failure and cannot turn it into a successful sample.
                }
            };
            if (!require(waitUntil([&] {
                comparison = namedWindow("compareWindow");
                return comparison && comparison->property("perfPaintCount").toULongLong() > 0
                    && comparison->property("perfPaintedPaneCount").toInt() == 2;
            }), "two pane comparison images did not paint")) {
                captureFailure(2, 0);
                return false;
            }
#ifdef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
            // The target can be created asynchronously after onCompare. A
            // second idempotent registration closes that pre-poll gap while
            // preserving the original success predicate and timing endpoint.
            if (static_cast<ComparePaintProbeApplication*>(qApp)->guiWindowStateDiagnosticsActive()
                    && !require(observeRootWindow(comparison.data(), GuiWindowStateProbe::CompareRootRole),
                        "comparison root diagnostic registration failed")) return false;
#endif
            metric("compare_two_first_paint", double(timer.nsecsElapsed()) / 1e6);
            recordWindow("comparison", comparison.data());
            const auto count = comparison->property("perfPaintCount").toULongLong();
            timer.restart(); QTest::keyClick(comparison.data(), Qt::Key_2);
            if (!require(waitUntil([&] {
                return comparison && comparison->property("perfPaintCount").toULongLong() > count
                    && comparison->property("perfPaintedPaneCount").toInt() == 4;
            }), "four pane comparison images did not paint")) {
                captureFailure(4, count);
                return false;
            }
            metric("compare_four_first_paint", double(timer.nsecsElapsed()) / 1e6);
            metric("compare_cache", comparison->property("perfCacheBytes").toDouble(), "bytes");
            timer.restart();
#ifdef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
            // Includes the original DeferredDelete wait. The bucket means
            // explicit-close observation is active, not causality for an
            // unrelated root event that happens during this interval.
            const auto stackClose = static_cast<ComparePaintProbeApplication*>(qApp)
                ->scopedWindowStackCloseObservation(comparison.data());
            comparison->close();
            if (!require(waitUntil([&] { return comparison.isNull(); }), "closed comparison window was not released")) return false;
#else
            comparison->close();
            if (!require(waitUntil([&] { return comparison.isNull(); }), "closed comparison window was not released")) return false;
#endif
            metric("compare_close_release", double(timer.nsecsElapsed()) / 1e6);
        }
        return drain();
    }
    bool slideshow() {
        const auto paths = imagesIn(QDir(root).filePath("nav"));
        if (!require(paths.size() >= 3, "slideshow requires navigation fixtures")) return false;
        ui::MainWindow window(&context);
        if (!require(observeRootWindow(&window, 1), "root window diagnostic registration failed")) return false;
        window.resize(1200, 800); window.show();
        if (!openPaint(window, paths.first()) || !drain()) return false;
        QList<QPointer<QWidget>> closing;
        for (int i = 0; i < 50; ++i) {
            QElapsedTimer timer; timer.start();
            if (!require(QMetaObject::invokeMethod(&window, "onSlideshow", Qt::DirectConnection), "slideshow command unavailable")) return false;
            QWidget* slide = nullptr;
            if (!require(waitUntil([&] {
                slide = namedWindow("slideshowWindow");
                return slide && slide->property("perfPaintedPath").toString() == paths.first()
                    && std::none_of(closing.cbegin(), closing.cend(), [slide](const auto& p) { return p.data() == slide; });
            }),
                         "slideshow target did not paint")) return false;
            metric("slideshow_first_paint", double(timer.nsecsElapsed()) / 1e6);
            recordWindow("slideshow", slide);
            QTest::keyClick(slide, Qt::Key_Right);
            QPointer<QWidget> pending(slide); closing << pending;
            const auto releaseTimer = std::make_shared<QElapsedTimer>();
            QObject::connect(slide, &QObject::destroyed, &heartbeat, [this, releaseTimer] {
                metric("slideshow_close_release", double(releaseTimer->nsecsElapsed()) / 1e6);
            });
            releaseTimer->start();
            timer.restart(); slide->close();
            metric("slideshow_close_return", double(timer.nsecsElapsed()) / 1e6);
            // The next iteration reopens before waiting for the old decoder.
        }
        QElapsedTimer drainTimer; drainTimer.start();
        if (!require(waitUntil([&] {
            return std::all_of(closing.cbegin(), closing.cend(), [](const auto& p) { return p.isNull(); });
        }), "closed slideshow windows did not drain")) return false;
        metric("slideshow_all_closed_drain", double(drainTimer.nsecsElapsed()) / 1e6);
        return drain();
    }
    bool slideshowNavigation(bool dwell, bool natural = false) {
        const auto paths = imagesIn(QDir(root).filePath("nav"));
        if (!require(paths.size() >= 26, "slideshow navigation requires 26 fixtures")) return false;
        ui::MainWindow window(&context);
        if (!require(observeRootWindow(&window, 1), "root window diagnostic registration failed")) return false;
        window.resize(1200, 800); window.show();
        if (!openPaint(window, paths.first()) || !drain()) return false;
        if (!require(QMetaObject::invokeMethod(&window, "onSlideshow", Qt::DirectConnection),
                     "slideshow command unavailable")) return false;
        QPointer<QWidget> slide;
        if (!require(waitUntil([&] {
            slide = namedWindow("slideshowWindow");
            return slide && slide->property("perfPaintedPath").toString() == paths.first();
        }), "slideshow initial target did not paint")) return false;
        recordWindow("slideshow", slide.data());
        naturalNavigation = natural;
        if (natural) {
            if (!require(QTest::defaultKeyDelay() == 0,
                         "natural dispatch requires zero QTest key event delay")) return false;
            // Setup above and teardown below retain their existing qWait
            // behavior. Only these 50 turns run directly in QApplication::exec.
            std::array<base::PerfContext, 50> contexts{};
            QElapsedTimer turnTimer;
            bool teardownScheduled = false, teardownCompleted = false, teardownSucceeded = false;
            qint64 teardownStartedNs = 0, teardownEndedNs = 0;
            QObject teardownContext; // Cancel the queued handoff if exec exits early.
            gui_perf_natural::Callbacks callbacks;
            callbacks.command = [](QWidget* target, Qt::Key key) {
                QTest::keyClick(target, key);
            };
            callbacks.event = [&](gui_perf_natural::Event event,
                                  const gui_perf_natural::Sample& sample) {
                auto& operation = contexts[size_t(sample.ordinal - 1)];
                switch (event) {
                case gui_perf_natural::Event::DwellBegin:
                    operation = base::perfNewContext();
                    base::perfInstant(dwell ? "benchmark.slideshow.dwell_begin"
                                            : "benchmark.slideshow.yield_begin", operation, sample.ordinal);
                    break;
                case gui_perf_natural::Event::DwellEnd:
                    base::perfInstant(dwell ? "benchmark.slideshow.dwell_end"
                                            : "benchmark.slideshow.yield_end", operation, sample.ordinal);
                    break;
                case gui_perf_natural::Event::CommandBegin:
                    base::perfInstant("benchmark.slideshow.command_begin", operation, sample.ordinal);
                    turnTimer.start();
                    break;
                case gui_perf_natural::Event::TargetObserved: {
                    const double elapsed = double(turnTimer.nsecsElapsed()) / 1e6;
                    base::perfInstant("benchmark.slideshow.target_observed", operation, sample.ordinal);
                    navigationWaitSamples.append(QJsonObject{{"ordinal", sample.ordinal},
                        {"targetIndex", sample.targetIndex},
                        {"operationId", QString::number(operation.operationId)},
                        {"commandStartedSteadyNs", sample.commandStartedNs},
                        {"observedSteadyNs", sample.observedNs}});
                    metric("slideshow_turn_first_paint", elapsed);
                    metric(sample.forward ? "slideshow_forward_first_paint" : "slideshow_reverse_first_paint", elapsed);
                    break;
                }
                }
            };
            callbacks.finished = [&](const gui_perf_natural::Report& phase) {
                if (!phase.complete()) { QCoreApplication::quit(); return; }
                // QApplication handles Quit by closing windows before leaving
                // the loop. First perform the ordinary explicit close/drain,
                // outside the completed measured phase.
                teardownScheduled = true;
                QTimer::singleShot(0, &teardownContext, [&] {
                    teardownStartedNs = steadyNowNs();
                    teardownSucceeded = finishSlideshowNavigation(slide);
                    teardownEndedNs = steadyNowNs();
                    teardownCompleted = true;
                    QCoreApplication::quit();
                });
            };
            const gui_perf_natural::Options options{dwell ? 500 : 0, 60000, 60000};
            gui_perf_natural::Navigation navigation(slide.data(), paths, options, std::move(callbacks));
            const bool started = navigation.start();
            const int exitCode = started ? QApplication::exec() : -1;
            if (!navigation.report().complete())
                navigation.cancel(QStringLiteral("application event loop exited before completion"));
            const auto& phase = navigation.report();
            QJsonArray samples;
            for (const auto& sample : phase.samples) {
                gui_perf_wait::Result waited;
                waited.mode = gui_perf_wait::Mode::ApplicationExec;
                waited.requestedMs = options.dwellMs;
                waited.timeoutMs = options.dwellTimeoutMs;
                waited.startedSteadyNs = sample.dwellStartedNs;
                waited.endedSteadyNs = sample.dwellEndedNs ? sample.dwellEndedNs : phase.phaseEndedNs;
                waited.outcome = waited.elapsedNs() >= qint64(options.dwellTimeoutMs) * 1000000
                    ? gui_perf_wait::Outcome::TimedOut
                    : sample.dwellEndedNs && waited.elapsedNs() >= qint64(options.dwellMs) * 1000000
                        ? gui_perf_wait::Outcome::Complete : gui_perf_wait::Outcome::Interrupted;
                dwellWaitSamples.append(waited);
                samples.append(QJsonObject{{"ordinal", sample.ordinal}, {"targetIndex", sample.targetIndex},
                    {"forward", sample.forward}, {"status", sample.status}, {"error", sample.error},
                    {"dwellStartedSteadyNs", QString::number(sample.dwellStartedNs)},
                    {"dwellEndedSteadyNs", QString::number(sample.dwellEndedNs)},
                    {"commandStartedSteadyNs", QString::number(sample.commandStartedNs)},
                    {"commandReturnedSteadyNs", QString::number(sample.commandReturnedNs)},
                    {"observedSteadyNs", QString::number(sample.observedNs)}});
            }
            diagnostics.insert("naturalNavigation", QJsonObject{{"schema", 1},
                {"outcome", gui_perf_natural::outcomeName(phase.outcome)}, {"error", phase.error},
                {"phaseStartedSteadyNs", QString::number(phase.phaseStartedNs)},
                {"phaseEndedSteadyNs", QString::number(phase.phaseEndedNs)},
                {"applicationExecCalls", started ? 1 : 0}, {"applicationExitCode", exitCode},
                {"teardownScheduledInsideApplicationExec", teardownScheduled},
                {"teardownCompleted", teardownCompleted}, {"teardownSucceeded", teardownSucceeded},
                {"teardownStartedSteadyNs", QString::number(teardownStartedNs)},
                {"teardownEndedSteadyNs", QString::number(teardownEndedNs)},
                {"scheduleKind", dwell ? "timed-dwell" : "zero-delay-yield"},
                {"dwellMs", options.dwellMs}, {"dwellTimeoutMs", options.dwellTimeoutMs},
                {"paintTimeoutMs", options.paintTimeoutMs}, {"samples", samples},
                {"paintEvents", qint64(phase.paintEvents)}, {"queuedPaintChecks", qint64(phase.queuedPaintChecks)},
                {"coalescedPaintEvents", qint64(phase.coalescedPaintEvents)},
                {"semantics", dwell
                    ? "Test-only dispatch experiment. One QApplication::exec for all 50 turns; precise single-shot dwell and failure deadlines; target path checked by a coalesced queued callback triggered by the target QWidget Paint event. No completion polling or nested event loop in this phase. The callback observes paint completion later; raw product first_target_paint remains the paint endpoint. After phaseEnded, a queued callback performs the ordinary explicit close/qWait drain before quitting the outer application loop. Setup retains qWait. This is a separate diagnostic population, not a product optimization."
                    : "Test-only natural fast navigation. One QApplication::exec for all 50 turns; each command is scheduled by a zero-delay single-shot timer, with no minimum workload dwell. Legacy dwellStarted/EndedSteadyNs fields delimit that asynchronous yield, not a 500ms dwell or a guaranteed zero elapsed interval. The target path is observed in a coalesced queued callback after a target QWidget Paint event; raw first_target_paint is the separate paint endpoint. No qWait completion polling or nested loop occurs inside the measured phase. Setup and queued post-phase close/drain retain qWait. This diagnostic population is independent of qwait-fast and natural-dwell; it does not establish a product optimization."}});
            if (!require(started && exitCode == 0 && phase.complete() && phase.samples.size() == 50
                            && teardownScheduled && teardownCompleted && teardownSucceeded
                            && teardownStartedNs >= phase.phaseEndedNs && teardownEndedNs >= teardownStartedNs
                            && std::all_of(dwellWaitSamples.cbegin(), dwellWaitSamples.cend(),
                                           [](const auto& sample) { return sample.complete(); }),
                         "natural slideshow navigation failed: " + phase.error)) {
                try {
                    QJsonObject snapshot{{"capturedSteadyNs", QString::number(steadyNowNs())},
                        {"root", gui_failure_snapshot::widgetState(window)},
                        {"rootNative", gui_failure_snapshot::nativeWindowState(window)},
                        {"slideshow", slide ? QJsonValue(gui_failure_snapshot::widgetState(*slide)) : QJsonValue::Null},
                        {"slideshowNative", slide ? QJsonValue(gui_failure_snapshot::nativeWindowState(*slide)) : QJsonValue::Null},
                        {"semantics", "Sequential failure-only snapshot after the natural phase and any attempted teardown; does not describe window state throughout the wait."}};
                    diagnostics.insert("naturalNavigationFailure", snapshot);
                } catch (...) {
                    diagnostics.insert("naturalNavigationFailure", QJsonObject{{"captureFailed", true}});
                }
                return false;
            }
        } else {
        // The dwell is a workload input, not a completion criterion. Each turn
        // waits for paint of the requested target; 25 forward + 25 backward
        // turns include both cache misses and a return through the same files.
        for (int i = 0; i < 50; ++i) {
            const auto waitContext = base::perfNewContext();
            if (dwell) {
                base::perfInstant("benchmark.slideshow.dwell_begin", waitContext, i + 1);
                const auto waited = gui_perf_wait::dwell(dwellWaitMode);
                dwellWaitSamples.append(waited);
                base::perfInstant("benchmark.slideshow.dwell_end", waitContext, i + 1);
                if (!require(waited.complete(), "slideshow dwell did not complete its 500ms deadline")) return false;
            }
            if (!require(!slide.isNull(), "slideshow was destroyed before the navigation command")) return false;
            const int target = i < 25 ? i + 1 : 49 - i;
            const qint64 commandStarted = steadyNowNs();
            base::perfInstant("benchmark.slideshow.command_begin", waitContext, i + 1);
            QElapsedTimer timer; timer.start();
            QTest::keyClick(slide.data(), i < 25 ? Qt::Key_Right : Qt::Key_Left);
            if (!require(waitUntil([&] {
                return slide && slide->property("perfPaintedPath").toString() == paths[target];
            }), "slideshow turned target did not paint")) return false;
            const double elapsed = double(timer.nsecsElapsed()) / 1e6;
            const qint64 observedAt = steadyNowNs();
            base::perfInstant("benchmark.slideshow.target_observed", waitContext, i + 1);
            navigationWaitSamples.append(QJsonObject{{"ordinal", i + 1}, {"targetIndex", target},
                {"operationId", QString::number(waitContext.operationId)},
                {"commandStartedSteadyNs", commandStarted}, {"observedSteadyNs", observedAt}});
            metric("slideshow_turn_first_paint", elapsed);
            metric(i < 25 ? "slideshow_forward_first_paint" : "slideshow_reverse_first_paint", elapsed);
        }
        }
        return natural || finishSlideshowNavigation(slide);
    }
    bool finishSlideshowNavigation(QPointer<QWidget>& slide) {
        if (!require(!slide.isNull(), "slideshow was destroyed before navigation teardown")) return false;
        QElapsedTimer timer; timer.start(); slide->close();
        metric("slideshow_navigation_close_return", double(timer.nsecsElapsed()) / 1e6);
        if (!require(waitUntil([&] { return slide.isNull(); }),
                     "slideshow navigation window did not release")) return false;
        metric("slideshow_navigation_close_release", double(timer.nsecsElapsed()) / 1e6);
        return drain();
    }
    bool dualPage() {
        const auto paths = imagesIn(QDir(root).filePath("nav"));
        if (!require(paths.size() >= 50, "dual-page requires 50 navigation fixtures")) return false;
        config.set("dualPage/direction", QStringLiteral("ltr"));
        config.set("dualPage/coverAlone", false);
        ui::MainWindow window(&context);
        if (!require(observeRootWindow(&window, 1), "root window diagnostic registration failed")) return false;
        window.resize(1200, 800); window.show();
        for (int round = 0; round < 50; ++round) {
            // Each new reader starts at a different pair, exercising the entire
            // corpus across independent window caches. Leave a following pair.
            const int left = 2 * (round % 24);
            if (!openPaint(window, paths[left]) || !drain()) return false;
            QElapsedTimer timer; timer.start();
            if (!require(QMetaObject::invokeMethod(&window, "onDualPage", Qt::DirectConnection),
                         "dual-page command unavailable")) return false;
            QPointer<QWidget> reader;
            const auto targetPainted = [&](int targetLeft, quint64 previousGeneration) {
                if (!reader) return false;
                const auto generation = reader->property("perfGeneration").toULongLong();
                return generation && generation != previousGeneration
                    && reader->property("perfPaintedGeneration").toULongLong() == generation
                    && reader->property("perfPaintedLeftPage").toInt() == targetLeft
                    && reader->property("perfPaintedRightPage").toInt() == targetLeft + 1;
            };
            if (!require(waitUntil([&] {
                reader = namedWindow("dualPageWindow");
                return targetPainted(left, 0);
            }), "initial dual-page target images did not paint")) return false;
            metric("dual_page_first_paint", double(timer.nsecsElapsed()) / 1e6);
            recordWindow("dualPage", reader.data());
            const auto previousGeneration = reader->property("perfGeneration").toULongLong();
            timer.restart(); QTest::keyClick(reader.data(), Qt::Key_Right);
            if (!require(waitUntil([&] { return targetPainted(left + 2, previousGeneration); }),
                         "turned dual-page target images did not paint")) return false;
            metric("dual_page_turn_first_paint", double(timer.nsecsElapsed()) / 1e6);
            metric("dual_page_cache", reader->property("perfCacheBytes").toDouble(), "bytes");
            timer.restart(); reader->close();
            metric("dual_page_close_return", double(timer.nsecsElapsed()) / 1e6);
            if (!require(waitUntil([&] { return reader.isNull(); }), "closed dual-page reader did not drain and release")) return false;
            metric("dual_page_close_release", double(timer.nsecsElapsed()) / 1e6);
        }
        return drain();
    }
    QJsonObject result() {
        heartbeat.stop();
        const double finalGap = double(clock.nsecsElapsed() - previousBeat) / 1e6;
        const qint64 heartbeatStoppedAt = steadyNowNs();
        heartbeatIntervals << finalGap;
        std::sort(heartbeatIntervals.begin(), heartbeatIntervals.end());
        if (!heartbeatIntervals.isEmpty()) {
            metric("gui_heartbeat_max", heartbeatIntervals.last());
            const auto index = qBound<qsizetype>(0, qsizetype(std::ceil(0.95 * heartbeatIntervals.size())) - 1, heartbeatIntervals.size() - 1);
            if (heartbeatIntervals.size() >= 50) metric("gui_heartbeat_p95", heartbeatIntervals[index]);
        }
        QMap<QString, QList<double>> samples;
        for (const auto& value : measurements) {
            const auto sample = value.toObject();
            if (sample.value("unit").toString() == "ms")
                samples[sample.value("name").toString()] << sample.value("value").toDouble();
        }
        QJsonObject distributions;
        for (auto it = samples.begin(); it != samples.end(); ++it) {
            auto& values = it.value();
            std::sort(values.begin(), values.end());
            if (values.size() < 2) continue; // A single startup timing is not a percentile distribution.
            const auto percentile = [&](double fraction) {
                return values[qBound<qsizetype>(0, qsizetype(std::ceil(fraction * values.size())) - 1, values.size() - 1)];
            };
            distributions.insert(it.key(), QJsonObject{{"count", values.size()}, {"unit", "ms"},
                {"min", values.first()}, {"median", percentile(0.5)},
                {"p95", values.size() >= 50 ? QJsonValue(percentile(0.95)) : QJsonValue(QJsonValue::Null)},
                {"max", values.last()}});
        }
        if (captureDwellDiagnostics) reportDwellDiagnostics(heartbeatStoppedAt);
        else if (naturalNavigation) reportNavigationWaitDiagnostics();
        QJsonObject value{{"measurements", measurements}, {"distributions", distributions}, {"windows", windows},
            {"error", error}, {"success", error.isEmpty()}};
        if (!diagnostics.isEmpty()) value.insert("diagnostics", diagnostics);
        return value;
    }
    void reportDwellDiagnostics(qint64 heartbeatStoppedAt) {
        QJsonArray waits;
        QList<gui_perf_wait::DwellWindow> windows;
        for (qsizetype i = 0; i < dwellWaitSamples.size(); ++i) {
            const auto& sample = dwellWaitSamples[i];
            waits.append(QJsonObject{{"ordinal", i + 1}, {"mode", gui_perf_wait::modeName(sample.mode)},
                {"status", gui_perf_wait::outcomeName(sample.outcome)}, {"requestedMs", sample.requestedMs},
                {"timeoutMs", sample.timeoutMs}, {"startedSteadyNs", sample.startedSteadyNs},
                {"endedSteadyNs", sample.endedSteadyNs}, {"elapsedNs", sample.elapsedNs()}});
            windows.append({sample.startedSteadyNs, sample.endedSteadyNs});
        }
        diagnostics.insert("dwellWait", QJsonObject{{"samples", waits},
            {"eventLoopTimerType", "PreciseTimer"}, {"eventLoopTimerSingleShot", true},
            {"completionWaitMode", naturalNavigation ? "queued-paint-event" : "qwait"},
            {"completionWaitIntervalMs", naturalNavigation ? 0 : 1}});
        QJsonArray intervals;
        int inside = 0, boundary = 0, outside = 0, invalid = 0;
        for (const auto& sample : dwellHeartbeatSamples) {
            const auto classified = gui_perf_wait::classifyInterval(sample.startNs, sample.endNs, windows);
            QString kind;
            switch (classified.kind) {
            case gui_perf_wait::IntervalKind::Inside: kind = "inside"; ++inside; break;
            case gui_perf_wait::IntervalKind::Boundary: kind = "boundary"; ++boundary; break;
            case gui_perf_wait::IntervalKind::Outside: kind = "outside"; ++outside; break;
            case gui_perf_wait::IntervalKind::Invalid: kind = "invalid"; ++invalid; break;
            }
            intervals.append(QJsonObject{{"startSteadyNs", sample.startNs}, {"endSteadyNs", sample.endNs},
                {"intervalNs", sample.endNs - sample.startNs}, {"legacyIntervalMs", sample.legacyIntervalMs},
                {"stratum", kind}, {"dwellOrdinal", classified.ordinal}});
        }
        diagnostics.insert("dwellHeartbeat", QJsonObject{{"samples", intervals},
            {"insideCount", inside}, {"boundaryCount", boundary}, {"outsideCount", outside},
            {"invalidCount", invalid}, {"droppedSamples", droppedDwellHeartbeatSamples},
            {"maximumSamples", MaximumDwellHeartbeatSamples}, {"timerIntervalMs", heartbeat.interval()},
            {"requestedQtTimerType", int(heartbeat.timerType())},
            {"terminalPartialGapNs", heartbeatStoppedAt - previousDwellHeartbeatNs},
            {"semantics", "Steady-clock captures at heartbeat callbacks. Only both endpoints inside the same dwell form an inside interval; boundary/outside intervals are retained. legacyIntervalMs is the unchanged existing heartbeat metric on its QElapsedTimer clock. Terminal partial gap is not a completed timer interval. Qt timerType is requested policy, not proof of the Windows backend."}});
        reportNavigationWaitDiagnostics();
    }
    void reportNavigationWaitDiagnostics() {
        diagnostics.insert("navigationWait", QJsonObject{{"samples", navigationWaitSamples},
            {"targetPaintSource", "raw ui.slideshow.first_target_paint"},
            {"semantics", "Pair each ordinal command interval with the existing raw target-paint instant. command-to-target-paint and target-paint-to-observation are distinct endpoints computed offline; no new product paint property or callback is installed. Qwait and natural dispatch observations are distinct populations; the legacy qwait endpoint is unchanged."}});
    }
    QString root, error;
    Config config;
    core::CoreContext context;
    QJsonArray measurements;
    QJsonObject windows;
    QJsonObject diagnostics;
    QTimer heartbeat;
    QElapsedTimer clock;
    qint64 previousBeat = 0;
    plugin::IEventBus::SubscriptionId openedSubscription = 0;
    QString availablePath;
    qint64 availableAt = 0;
    qint64 availableSteadyNs = 0;
    quint64 availableEvent = 0;
    QList<double> heartbeatIntervals;
    gui_perf_wait::Mode dwellWaitMode;
    bool captureDwellDiagnostics = false;
    bool naturalNavigation = false;
    static constexpr int MaximumDwellHeartbeatSamples = 16384;
    struct DwellHeartbeatSample { qint64 startNs, endNs; double legacyIntervalMs; };
    QList<DwellHeartbeatSample> dwellHeartbeatSamples;
    QList<gui_perf_wait::Result> dwellWaitSamples;
    QJsonArray navigationWaitSamples;
    qint64 previousDwellHeartbeatNs = 0;
    qint64 droppedDwellHeartbeatSamples = 0;
};
} // namespace

int main(int argc, char** argv) {
    const qint64 entryClock = steadyNowNs();
    const bool traceDisabled = qEnvironmentVariable("JANUS_PERF_DISABLE") == "1";
    std::unique_ptr<base::PerfSession> session;
    // The startup runner supplies this per-attempt directory so Qt/platform
    // initialization can be traced before QApplication exists. Other scenes
    // retain the explicit post-QApplication trace setup below.
    if (!traceDisabled && !qEnvironmentVariableIsEmpty("JANUS_PERF_DIR"))
        session = std::make_unique<base::PerfSession>("gui-benchmark");
    const bool tracedBeforeQt = session && session->started();
    std::unique_ptr<base::PerfScope> qtInit;
    if (tracedBeforeQt) qtInit = std::make_unique<base::PerfScope>("gui.startup.qt_init");
#ifdef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
    ComparePaintProbeApplication app(argc, argv);
#else
    QApplication app(argc, argv);
#endif
    const qint64 afterQt = steadyNowNs();
    qtInit.reset();
    app.setQuitOnLastWindowClosed(false);
    app.setProperty("janus.perf.observe", true);
    QCommandLineParser parser; parser.addHelpOption();
    parser.addOption({"fixtures", "Prepared fixture directory", "directory"});
    parser.addOption({"scenario", "startup, navigation, burst, browse-1000, browse-10000, pyramid, compare, slideshow, slideshow-navigation-fast, slideshow-navigation-dwell, dual-page, smoke", "name", "smoke"});
    parser.addOption({"output", "Results directory", "directory", "gui-perf-results"});
    parser.addOption({"prepare-ui-fixtures", "Prepare GUI fixtures only; not a measurement", "directory"});
    parser.addOption({"allow-offscreen", "Allow correctness-only offscreen execution; results are not a GUI performance baseline"});
    parser.addOption({"dwell-wait", "Dwell workload wait: qwait or event-loop (completion polling is unchanged)", "mode", "qwait"});
    parser.addOption({"navigation-dispatch", "Navigation dispatch: qwait or natural (natural is a separate diagnostic population)", "mode", "qwait"});
    parser.process(app);
    const auto dwellWaitMode = gui_perf_wait::parseMode(parser.value("dwell-wait"));
    const QString dispatchMode = parser.value("navigation-dispatch");
    const bool naturalDispatch = dispatchMode == "natural";
    const bool naturalFastDispatch = naturalDispatch
        && parser.value("scenario") == "slideshow-navigation-fast";
    if ((dispatchMode != "qwait" && !naturalDispatch)
            || (naturalDispatch && ((!naturalFastDispatch
                                    && parser.value("scenario") != "slideshow-navigation-dwell")
                                   || parser.value("dwell-wait") != "qwait"))) {
        qCritical() << "--navigation-dispatch requires qwait or natural; natural requires slideshow-navigation-fast or slideshow-navigation-dwell and --dwell-wait=qwait";
        return 2;
    }
    if (!dwellWaitMode || (*dwellWaitMode == gui_perf_wait::Mode::EventLoop
            && parser.value("scenario") != "slideshow-navigation-dwell")) {
        qCritical() << "--dwell-wait requires qwait or event-loop; event-loop is only valid for slideshow-navigation-dwell";
        return 2;
    }
    if (parser.isSet("prepare-ui-fixtures")) {
        QString error;
        if (!prepare(parser.value("prepare-ui-fixtures"), error)) { qCritical().noquote() << error; return 2; }
        return 0;
    }
    const QString platform = QGuiApplication::platformName();
    const bool native = platform == "windows";
    if (!native && !(platform == "offscreen" && parser.isSet("allow-offscreen"))) {
        qCritical() << "GUI performance measurement requires qwindows. Use --allow-offscreen only for correctness."; return 2;
    }
    if (parser.value("fixtures").isEmpty()) { qCritical() << "--fixtures is required"; return 2; }
    const QString output = QDir(parser.value("output")).absolutePath();
    if (!QDir().mkpath(output)) return 2;
    base::PerfOptions options; options.outputDirectory = QDir(output).filePath("trace"); options.role = "gui-benchmark"; options.sampleIntervalMs = 10;
    options.compressedTimeline = qEnvironmentVariable("JANUS_PERF_COMPRESS_TIMELINE") == "1";
    if (!traceDisabled) {
        if (!session) session = std::make_unique<base::PerfSession>(options);
        if (!session->started()) { qCritical() << "Performance trace could not start"; return 2; }
    }
    bool compareQtPrivateDiagnosticsActive = false;
#ifdef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
    compareQtPrivateDiagnosticsActive = app.enableComparePaintProbe();
#endif
    base::capGlobalThreadPool();
    QFont font(QStringLiteral("Microsoft YaHei"), 9); app.setFont(font);
    const QString scenario = parser.value("scenario");
    QJsonObject result;
    {
        Harness harness(parser.value("fixtures"), *dwellWaitMode, scenario == "slideshow-navigation-dwell");
        base::PerfScope scope("gui.scenario", base::perfNewContext());
        bool success = false;
        if (scenario == "startup") {
            harness.metric("startup_qt_ready", double(afterQt - entryClock) / 1e6);
            success = harness.navigation(false, 1, entryClock);
        } else if (scenario == "navigation") success = harness.navigation(false);
        else if (scenario == "burst") success = harness.navigation(true);
        else if (scenario == "browse-1000") success = harness.browse(1000);
        else if (scenario == "browse-10000") success = harness.browse(10000);
        else if (scenario == "pyramid") success = harness.pyramid();
        else if (scenario == "compare") success = harness.compare();
        else if (scenario == "slideshow") success = harness.slideshow();
        else if (scenario == "slideshow-navigation-fast") success = harness.slideshowNavigation(false, naturalDispatch);
        else if (scenario == "slideshow-navigation-dwell") success = harness.slideshowNavigation(true, naturalDispatch);
        else if (scenario == "dual-page") success = harness.dualPage();
        else if (scenario == "smoke") success = harness.navigation(false, 3);
        else harness.error = "unknown scenario";
        if (!success && harness.error.isEmpty()) harness.error = "scenario failed";
        if (!success) scope.outcome("failed");
        result = harness.result();
    }
#ifdef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
    const auto rootWindowDiagnostics = app.guiWindowStateDiagnostics();
    const auto windowStackDiagnostics = app.guiWindowStackDiagnostics();
#endif
    // Capture the session state before stop() disables the global tracer; the
    // result metadata must describe whether the observer actually ran.
    const bool perfSessionWasActive = session && session->started();
    const auto report = session ? session->stop() : base::PerfReport{};
    result.insert("schema", 1); result.insert("scenario", scenario);
    const QString reportedDwellMode = naturalFastDispatch ? QStringLiteral("not-applicable")
        : naturalDispatch ? QStringLiteral("application-exec") : gui_perf_wait::modeName(*dwellWaitMode);
    const QString completionMode = naturalDispatch ? QStringLiteral("queued-paint-event") : QStringLiteral("qwait");
    result.insert("navigationDispatchMode", dispatchMode);
    result.insert("setupTeardownWaitMode", "qwait");
    result.insert("keyEventDelayMs", QTest::defaultKeyDelay());
    result.insert("dwellWaitMode", reportedDwellMode);
    result.insert("completionWaitMode", completionMode);
    result.insert("completionWaitIntervalMs", naturalDispatch ? 0 : 1);
    result.insert("dwellRequestedMs", naturalFastDispatch ? 0 : 500);
    result.insert("dwellWaitApplied", scenario == "slideshow-navigation-dwell");
    result.insert("waitModes", QJsonObject{{"completionWaitMode", completionMode},
        {"dwellWaitMode", reportedDwellMode},
        {"dwellApplicable", scenario == "slideshow-navigation-dwell"}});
    result.insert("platform", platform); result.insert("performanceValid", native && !naturalDispatch);
    result.insert("diagnosticOnly", naturalDispatch);
    const bool comparePaintDiagnosticsRequested =
        qEnvironmentVariable("JANUS_PERF_COMPARE_PAINT_DIAGNOSTICS") == "1";
    const bool comparePaintDiagnosticsActive = comparePaintDiagnosticsRequested
        && scenario == "compare" && !traceDisabled && perfSessionWasActive;
    const bool compareQtPrivateDiagnosticsRequested =
        qEnvironmentVariable("JANUS_PERF_COMPARE_QT_PRIVATE_DIAGNOSTICS") == "1";
    const bool diagnosticRequested = naturalDispatch || comparePaintDiagnosticsRequested
        || compareQtPrivateDiagnosticsRequested;
    const bool diagnosticActive = naturalDispatch || comparePaintDiagnosticsActive
        || compareQtPrivateDiagnosticsActive;
    result.insert("diagnosticActivation", QJsonObject{
        {"naturalDispatch", QJsonObject{{"requested", naturalDispatch}, {"active", naturalDispatch}}},
        {"comparePaint", QJsonObject{{"requested", comparePaintDiagnosticsRequested},
                                      {"active", comparePaintDiagnosticsActive},
                                      {"rule", "JANUS_PERF_COMPARE_PAINT_DIAGNOSTICS=1, compare scenario, and an active PerfSession"}}},
        {"compareQtPrivate", QJsonObject{{"requested", compareQtPrivateDiagnosticsRequested},
                                          {"active", compareQtPrivateDiagnosticsActive},
                                          {"rule", "private diagnostic build, JANUS_PERF_COMPARE_QT_PRIVATE_DIAGNOSTICS=1, Qt 6.10.1, and an active PerfSession"}}},
        {"requested", diagnosticRequested}, {"active", diagnosticActive}});
    result.insert("comparePaintDiagnosticsRequested", comparePaintDiagnosticsRequested);
    result.insert("comparePaintDiagnosticsActive", comparePaintDiagnosticsActive);
    result.insert("compareQtPrivateDiagnosticsRequested", compareQtPrivateDiagnosticsRequested);
    result.insert("compareQtPrivateDiagnosticsActive", compareQtPrivateDiagnosticsActive);
    if (diagnosticRequested || diagnosticActive) {
        // The diagnostic executable path is intentionally the same benchmark
        // binary. Marking the result here prevents a direct invocation from
        // being mistaken for a performance baseline merely because the
        // runner was bypassed. A requested but inactive observer is also
        // excluded: the result cannot prove that the requested diagnostic
        // contract was actually installed.
        result.insert("diagnosticOnly", true);
        result.insert("performanceValid", false);
    }
#ifdef JANUS_PERF_QT_PRIVATE_DIAGNOSTICS
    result.insert("diagnosticOnly", true);
    result.insert("performanceValid", false);
    result.insert("qtPrivateDiagnosticVersion", "6.10.1");
    result.insert("guiWindowStateProbe", rootWindowDiagnostics);
    result.insert("guiWindowStackProbe", windowStackDiagnostics);
#endif
    result.insert("qtVersion", qVersion()); result.insert("trace", report.tracePath);
    result.insert("style", app.style()->objectName());
    result.insert("font", app.font().toString());
    result.insert("requestedWindowSize", QJsonObject{{"width", 1200}, {"height", 800}});
    if (auto* screen = app.primaryScreen()) {
        const auto asJson = [](const QRect& rect) {
            return QJsonObject{{"x", rect.x()}, {"y", rect.y()}, {"width", rect.width()}, {"height", rect.height()}};
        };
        result.insert("primaryScreen", QJsonObject{{"geometry", asJson(screen->geometry())},
            {"availableGeometry", asJson(screen->availableGeometry())},
            {"devicePixelRatio", screen->devicePixelRatio()}, {"refreshRate", screen->refreshRate()}});
    }
    result.insert("rawTrace", report.rawPath); result.insert("summary", report.summaryPath);
    result.insert("traceComplete", report.complete); result.insert("droppedEvents", qint64(report.droppedEvents));
    result.insert("traceError", report.error);
    result.insert("traceEnabled", !traceDisabled);
    result.insert("traceStartedBeforeQt", tracedBeforeQt);
    result.insert("cacheSemantics", "Per-component logical inventories; process memory is sampled separately. Shared QImages are not summed as actual private memory.");
    result.insert("timingSemantics", "image_available is document.opened before MainWindow presentation; first_paint requires the requested target. harness_window_startup covers MainWindow construction/show to exposure only, not process or application startup. Navigation clear_paint is reported separately when a pyramid is used.");
    if (scenario == "navigation" || scenario == "startup" || scenario == "smoke")
        result.insert("targetPaintTimingSemantics", "target_first_paint uses steady-clock timestamps immediately before openImage and at the requested image's QGraphicsView paint completion; it excludes polling observation delay and does not measure DWM composition or physical screen presentation. paint_observation_lag measures waitUntil returning after that paint. navigation_first_paint retains its legacy polling endpoint. These are distinct statistical endpoints: compare target_first_paint only with runs recording the same endpoint, not with prior navigation_first_paint A/B results. Other scenario timings are unchanged.");
    if (scenario == "startup")
        result.insert("startupSemantics", "One fresh-process Qt+viewer harness sample. startup_* durations begin at main entry, including QApplication, harness configuration, CoreContext and MainWindow, and end at the named checkpoint. Excludes PE/DLL loading and CRT before main, and is not the full production application's plugin/theme/single-instance startup. Target first paint is QGraphicsView paintEvent completion with an exposed window, not DWM composition or physical screen presentation. Normal drain and teardown occur after the startup timing.");
    if (scenario.startsWith("slideshow-navigation-"))
        result.insert("slideshowNavigationSemantics", "50 manual turns: 25 forward then 25 backward, waiting for the requested path to be drawn. Dwell variant waits at least 500ms before each command using dwellWaitMode as workload input; fast variant sends the next command immediately after observing target paint. Completion remains the original qWait(1) polling in every mode. Timings include polling observation delay, exclude transition completion and physical screen presentation. Automatic advancement interval is 30s, reset by each manual turn. Cache inventories are recorded in the raw trace. Different dwellWaitMode values identify a harness wait experiment, not a product optimization comparison; do not pool them or replace historical endpoints.");
    if (naturalDispatch)
        result.insert("slideshowNavigationSemantics", "Separate diagnostic population: 50 turns, 25 forward then 25 backward, with at least 500ms dwell before each command. The measured phase uses one QApplication::exec, precise single-shot dwell/deadline timers, and queued checks triggered only by target QWidget Paint events. QTest keyClick has zero configured delay and no internal qWait in this Qt build. Setup retains legacy qWait; after the measured phase, a queued callback performs the ordinary explicit close/qWait drain before application quit. This changes the outer dispatch context of teardown; its timing is not a historical close comparison. Raw first_target_paint and queued observation are distinct endpoints; neither measures physical presentation. Automatic advancement remains 30s, reset by each manual turn; product cache and quality settings are unchanged. Do not substitute these timings for historical qwait endpoints or describe this harness experiment as a product gain.");
    const bool okay = result.value("success").toBool() && (traceDisabled
        || (report.complete && !report.overflow && report.droppedEvents == 0 && report.error.isEmpty()));
    result.insert("success", okay);
    const auto path = QDir(output).filePath("gui-result.json");
    if (!writeJson(path, result)) return 2;
    qInfo().noquote() << path;
    return okay ? 0 : 1;
}
