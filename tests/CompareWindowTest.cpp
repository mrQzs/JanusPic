// 对比选片 · 窗口冒烟：默认 2 联、胶片条候选数、模式扩展、载图改活动窗格路径、解码接通。
// CompareWindow 为 ui/src 私有类，直接编译其源文件（连带控制器 + ThumbnailModel）。

#include "CompareWindow.h"
#include "CompareController.h"
#include "ImageLoadCoordinator.h"
#include "CompareStripDelegate.h"
#include "CullStore.h"
#include "HeavyWorkTestBudget.h"

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/base/PerfTrace.h"
#include "janus/core/IImageSource.h"

#include <QtTest>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QSlider>
#include <QListView>
#include <QPainter>
#include <QPushButton>
#include <QTemporaryDir>
#include <QColorSpace>
#include <QMutex>
#include <QScopeGuard>
#include <QTimer>
#include <QThread>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QWindow>
#include <QSet>
#include <atomic>
#include <memory>

using namespace janus::ui;

namespace {
constexpr auto kPaintDiagnosticEnvironment = "JANUS_PERF_COMPARE_PAINT_DIAGNOSTICS";
class PaintDiagnosticEnvironment final {
public:
    explicit PaintDiagnosticEnvironment(bool enabled)
        : PaintDiagnosticEnvironment(QByteArray(enabled ? "1" : "0")) {}
    explicit PaintDiagnosticEnvironment(const QByteArray& value)
        : m_present(qEnvironmentVariableIsSet(kPaintDiagnosticEnvironment)),
          m_old(qgetenv(kPaintDiagnosticEnvironment)) {
        qputenv(kPaintDiagnosticEnvironment, value);
    }
    ~PaintDiagnosticEnvironment() {
        if (m_present) qputenv(kPaintDiagnosticEnvironment, m_old);
        else qunsetenv(kPaintDiagnosticEnvironment);
    }
private:
    bool m_present;
    QByteArray m_old;
};
janus::base::PerfOptions paintCaptureOptions(const QString& directory) {
    janus::base::PerfOptions options;
    options.outputDirectory = directory;
    options.sampleProcess = false;
    return options;
}
QJsonArray paintDiagnosticEvents(const janus::base::PerfReport& report) {
    QFile trace(report.tracePath);
    if (!trace.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(trace.readAll()).object().value("traceEvents").toArray();
}
QString writePng(const QDir& dir, const QString& name, Qt::GlobalColor c) {
    QImage img(16, 16, QImage::Format_RGB32);
    img.fill(c);
    const QString p = dir.absoluteFilePath(name);
    img.save(p, "PNG");
    return p;
}
struct DecodeState {
    std::atomic_bool release{true}, onGui{false}, timedOut{false}, fail{false};
    std::atomic_int calls{0}, scaledCalls{0}, liveBuffers{0};
    QColor color{Qt::red};
};
struct PixelAllocation {
    std::shared_ptr<DecodeState> state;
    uchar* pixels;
};
class SlowFullStream final : public janus::core::IImageStream {
public:
    explicit SlowFullStream(std::shared_ptr<DecodeState> state) : m_state(std::move(state)) {}
    // Stay above the filmstrip's thumbnail edge so its independent request
    // uses readFrameScaled instead of sharing the gated full-decode counter.
    QSize size() const noexcept override { return {kWidth, kHeight}; }
    QImage readFrame(int = 0) override {
        ++m_state->calls;
        if (QThread::currentThread() == qApp->thread()) m_state->onGui.store(true);
        QElapsedTimer elapsed; elapsed.start();
        while (!m_state->release.load()) {
            if (elapsed.elapsed() > 5000) { m_state->timedOut.store(true); return {}; }
            QThread::msleep(1);
        }
        if (m_state->fail.load()) return {};
        ++m_state->liveBuffers;
        auto* allocation = new PixelAllocation{m_state, new uchar[kWidth * kHeight * 8]};
        QImage image(allocation->pixels, kWidth, kHeight, kWidth * 8, QImage::Format_RGBA64,
            [](void* info) {
                auto* allocation = static_cast<PixelAllocation*>(info);
                --allocation->state->liveBuffers;
                delete[] allocation->pixels; delete allocation;
            }, allocation);
        image.fill(m_state->color);
        image.setColorSpace(QColorSpace(QColorSpace::SRgb));
        return image;
    }
    QImage readFrameScaled(int, const QSize&) override {
        ++m_state->scaledCalls;
        QImage image(8, 8, QImage::Format_RGB32); image.fill(m_state->color); return image;
    }
private:
    static constexpr int kWidth = 640, kHeight = 480;
    std::shared_ptr<DecodeState> m_state;
};
class SlowFullRegistry final : public janus::core::IImageSourceRegistry {
public:
    std::shared_ptr<DecodeState> state(const QString& path) {
        QMutexLocker lock(&m_mutex);
        auto& state = m_states[path];
        if (!state) state = std::make_shared<DecodeState>();
        return state;
    }
    void registerSource(std::shared_ptr<janus::core::IImageSource>) override {}
    std::unique_ptr<janus::core::IImageStream> open(const QString& path) override {
        return std::make_unique<SlowFullStream>(state(path));
    }
    QStringList supportedExtensions() const override { return {"png"}; }
    QStringList sourceNames() const override { return {"controlled-full"}; }
private:
    QMutex m_mutex;
    QHash<QString, std::shared_ptr<DecodeState>> m_states;
};
}  // namespace

class CompareWindowTest : public QObject {
    Q_OBJECT
private slots:
    void paintDiagnosticsRequireBothSwitches_data();
    void paintDiagnosticsRequireBothSwitches();
    void deliveredImagesPaintAfterLifecycleResume_data();
    void deliveredImagesPaintAfterLifecycleResume();
    void deferredDeletionWithPaintDiagnostics_data();
    void deferredDeletionWithPaintDiagnostics();
    void blockedFullDecodeKeepsGuiResponsiveAndCloseDrains();
    void staleSelectionAndReorderKeepPathPixelIdentity();
    void closeCancelsSimilaritySortingWithoutLateSelection();
    void samePathFileChangeRevalidatesVisibleFrame();
    void currentSelectionRecoversAfterTransientDecodeFailure();
    void persistentFailureHasBoundedRetriesAndCloseCancelsBackoff();
    void constructsWithDefaults();
    void modeSwitchExpandsPanes();
    void loadIntoActiveChangesPath();
    void decodeReturnsImage();
    void modeSyncsToggleButtons();
    void cullAdoptActsOnActivePane();
    void cullRatingActsOnActivePane();
    void cullBestExclusiveAcrossPanes();
    void cullPersistsViaConfig();
    void sliderButtonSwitchesMode();
    void similaritySortClustersStrip();   // C2
    void sliderPaintSmoke();
    void stripDelegateInstalled();
    void stripBadgePaintSmoke();
    void exportAdoptedToCopiesAdopted();
    void moveRejectedToSubfolderRelocates();
    void batchButtonsEnabledByVerdict();
    void monoZoomLabelHasCjkFallback();

private:
    QStringList makePaths(QTemporaryDir& tmp) {
        QDir dir(tmp.path());
        return {writePng(dir, QStringLiteral("a.png"), Qt::red),
                writePng(dir, QStringLiteral("b.png"), Qt::green),
                writePng(dir, QStringLiteral("c.png"), Qt::blue)};
    }

    // P07 扩容:dock 头计数/缩放滑杆联动/完成选片钮。
    void dockHeadSliderAndDoneButton() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QStringList paths{writePng(dir, QStringLiteral("a.png"), Qt::red),
                                writePng(dir, QStringLiteral("b.png"), Qt::green)};
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                                     QStringLiteral("CompareDock"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));

        auto* head = w.findChild<QLabel*>(QStringLiteral("cmpHead"));
        QVERIFY(head);
        QVERIFY(head->text().contains(QStringLiteral("候选 · 2 张")));
        QVERIFY(head->text().contains(QStringLiteral("活动槽 A")));

        auto* slider = w.findChild<QSlider*>(QStringLiteral("cmpZoomSlider"));
        QVERIFY(slider);
        QCOMPARE(slider->minimum(), 100);
        QCOMPARE(slider->maximum(), 400);
        slider->setValue(200);
        QCOMPARE(w.controllerForTest()->zoom(), 200);

        auto* done = w.findChild<QPushButton*>(QStringLiteral("cullDone"));
        QVERIFY(done);
        QVERIFY(done->isVisibleTo(&w));   // 已入 cullBar 布局(回归:曾漏 addWidget)
    }
};

void CompareWindowTest::paintDiagnosticsRequireBothSwitches_data() {
    QTest::addColumn<bool>("capture");
    QTest::addColumn<bool>("diagnostic");
    QTest::addColumn<QByteArray>("flag");
    QTest::newRow("both-off") << false << false << QByteArray("0");
    QTest::newRow("flag-without-capture") << false << true << QByteArray("1");
    QTest::newRow("capture-without-flag") << true << false << QByteArray("0");
    QTest::newRow("both-on") << true << true << QByteArray("1");
    QTest::newRow("leading-zero-disabled") << true << false << QByteArray("01");
    QTest::newRow("explicit-plus-disabled") << true << false << QByteArray("+1");
    QTest::newRow("empty-disabled") << true << false << QByteArray();
    QTest::newRow("leading-space-disabled") << true << false << QByteArray(" 1");
    QTest::newRow("trailing-space-disabled") << true << false << QByteArray("1 ");
    QTest::newRow("other-whitespace-disabled") << true << false << QByteArray("\t1\n");
}

void CompareWindowTest::paintDiagnosticsRequireBothSwitches() {
    QFETCH(bool, capture);
    QFETCH(bool, diagnostic);
    QFETCH(QByteArray, flag);
    QVERIFY(!janus::base::perfEnabled());
    QTemporaryDir directory; QVERIFY(directory.isValid());
    PaintDiagnosticEnvironment environment(flag);
    std::unique_ptr<janus::base::PerfSession> session;
    if (capture) {
        session = std::make_unique<janus::base::PerfSession>(paintCaptureOptions(directory.path()));
        QVERIFY(session->started());
    }
    SlowFullRegistry registry;
    {
        CompareWindow window(&registry, {"first", "second"}, 0);
        // Neither constructor snapshots nor hidden image delivery may create a
        // native window merely to observe it. No rendering is forced in this test.
        QCOMPARE(window.internalWinId(), WId(0));
        QVERIFY(!window.windowHandle());
        QTRY_VERIFY(!window.decodeCandidate(0).isNull() && !window.decodeCandidate(1).isNull());
        QCOMPARE(window.internalWinId(), WId(0));
        QVERIFY(!window.windowHandle());
        window.controllerForTest()->setZoom(200);
        window.close(); QTRY_VERIFY(window.drainedForTest());
    }
    if (!session) {
        QVERIFY(QDir(directory.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());
        return;
    }
    const auto report = session->stop();
    QVERIFY2(report.complete, qPrintable(report.error));
    QCOMPARE(report.droppedEvents, quint64(0));
    QVERIFY(!report.overflow);
    int diagnosticEvents = 0;
    for (const auto& value : paintDiagnosticEvents(report))
        if (value.toObject().value("name").toString().startsWith("ui.compare.diag.")) ++diagnosticEvents;
    QCOMPARE(diagnosticEvents > 0, diagnostic);
}

void CompareWindowTest::deliveredImagesPaintAfterLifecycleResume_data() {
    QTest::addColumn<bool>("diagnostic");
    QTest::addColumn<bool>("hidden");
    QTest::addColumn<bool>("singleSlot");
    for (bool singleSlot : {false, true}) {
        const QByteArray suffix = singleSlot ? "-single-slot" : "-native-budget";
        QTest::newRow(("hidden-diagnostics-off" + suffix).constData()) << false << true << singleSlot;
        QTest::newRow(("hidden-diagnostics-on" + suffix).constData()) << true << true << singleSlot;
        QTest::newRow(("updates-disabled-diagnostics-off" + suffix).constData()) << false << false << singleSlot;
        QTest::newRow(("updates-disabled-diagnostics-on" + suffix).constData()) << true << false << singleSlot;
    }
}

void CompareWindowTest::deliveredImagesPaintAfterLifecycleResume() {
    QFETCH(bool, diagnostic);
    QFETCH(bool, hidden);
    QFETCH(bool, singleSlot);
    HeavyWorkTestBudget budget(singleSlot);
    QTemporaryDir directory; QVERIFY(directory.isValid());
    PaintDiagnosticEnvironment environment(diagnostic);
    janus::base::PerfSession session(paintCaptureOptions(directory.path()));
    QVERIFY(session.started());
    SlowFullRegistry registry;
    const auto first = registry.state("first");
    const auto second = registry.state("second");
    first->release.store(false); second->release.store(false);
    first->color = QColor(211, 29, 47, 83);
    second->color = QColor(17, 183, 53, 123);
    {
        CompareWindow window(&registry, {"first", "second"}, 0);
        const auto release = qScopeGuard([&] { first->release.store(true); second->release.store(true); });
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTRY_VERIFY(window.property("perfPaintCount").toULongLong() > 0);
        // Either worker can acquire the sole slot on a two-core machine.
        // Waiting for a specific image would hold the other behind its gate.
        QTRY_VERIFY(first->calls.load() + second->calls.load() > 0);
        if (hidden) window.hide();
        else window.setUpdatesEnabled(false);
        const auto paintsBeforeDelivery = window.property("perfPaintCount").toULongLong();
        first->release.store(true); second->release.store(true);
        QTRY_VERIFY(!window.decodeCandidate(0).isNull() && !window.decodeCandidate(1).isNull());
        QTRY_VERIFY(!window.loadingForTest());
        QCOMPARE(window.property("perfPaintCount").toULongLong(), paintsBeforeDelivery);
        QCOMPARE(window.decodeCandidate(0).format(), QImage::Format_RGBA64);
        QCOMPARE(window.decodeCandidate(0).colorSpace(), QColorSpace(QColorSpace::SRgb));
        QCOMPARE(window.decodeCandidate(0).pixelColor(0, 0), first->color);
        QCOMPARE(window.decodeCandidate(1).pixelColor(0, 0), second->color);

        // Only public lifecycle transitions resume normal Qt scheduling. Do not
        // call update/repaint/render/grab or synthesize paint/expose in the wait.
        if (hidden) window.show();
        else window.setUpdatesEnabled(true);
        QTRY_VERIFY(window.property("perfPaintCount").toULongLong() > paintsBeforeDelivery);
        QTRY_COMPARE(window.property("perfPaintedPaneCount").toInt(), 2);
        QTRY_VERIFY(first->scaledCalls.load() > 0 && second->scaledCalls.load() > 0);
        QCOMPARE(first->calls.load(), 1);
        QCOMPARE(second->calls.load(), 1);
        QVERIFY(!first->timedOut.load() && !second->timedOut.load());
        window.close(); QTRY_VERIFY(window.drainedForTest());
        QCOMPARE(first->liveBuffers.load(), 0);
        QCOMPARE(second->liveBuffers.load(), 0);
    }
    const auto report = session.stop();
    QVERIFY2(report.complete, qPrintable(report.error));
    QCOMPARE(report.droppedEvents, quint64(0));
    QVERIFY(!report.overflow);
    int diagnosticEvents = 0, deliveredWhileSuppressed = 0, updateRequests = 0;
    int paints = 0, exposes = 0;
    qint64 flags = -1;
    bool initializedState = false;
    for (const auto& value : paintDiagnosticEvents(report)) {
        const auto event = value.toObject();
        const auto name = event.value("name").toString();
        const auto args = event.value("args").toObject();
        if (!name.startsWith("ui.compare.diag.")) continue;
        ++diagnosticEvents;
        if (name == "ui.compare.diag.state_flags") {
            flags = args.value("value").toInteger(); initializedState = true;
        } else if (name == "ui.compare.diag.update.image_ready") {
            QVERIFY(initializedState);
            const qint64 suppressedBit = hidden ? 1 : 2;
            if (!(flags & suppressedBit)) ++deliveredWhileSuppressed;
        } else if (name == "ui.compare.diag.widget_event_before"
                   && args.value("value").toInt() == QEvent::UpdateRequest) ++updateRequests;
        else if (name == "ui.compare.diag.paint_begin") ++paints;
        else if (name == "ui.compare.diag.expose_before") ++exposes;
    }
    QCOMPARE(diagnosticEvents > 0, diagnostic);
    if (diagnostic) {
        QCOMPARE(deliveredWhileSuppressed, 2);
        QVERIFY(updateRequests > 0);
        QVERIFY(paints > 0);
        QVERIFY(exposes > 0);
    }
}

void CompareWindowTest::deferredDeletionWithPaintDiagnostics_data() {
    QTest::addColumn<bool>("diagnostic");
    QTest::addColumn<bool>("closeDeletes");
    QTest::newRow("delete-later-diagnostics-off") << false << false;
    QTest::newRow("delete-later-diagnostics-on") << true << false;
    QTest::newRow("delete-on-close-diagnostics-off") << false << true;
    QTest::newRow("delete-on-close-diagnostics-on") << true << true;
}

void CompareWindowTest::deferredDeletionWithPaintDiagnostics() {
    QFETCH(bool, diagnostic);
    QFETCH(bool, closeDeletes);
    QTemporaryDir directory; QVERIFY(directory.isValid());
    PaintDiagnosticEnvironment environment(diagnostic);
    janus::base::PerfSession session(paintCaptureOptions(directory.path()));
    QVERIFY(session.started());
    SlowFullRegistry registry;
    const auto pixels = registry.state("deferred-delete");
    int destroyed = 0;
    // Exercise actual DeferredDelete dispatch on heap windows, unlike the
    // stack-owned lifecycle tests. Sanitizers can also check the freed access;
    // no allocator assumptions or simulated paint/expose events are required.
    for (int iteration = 0; iteration < 3; ++iteration) {
        QPointer<CompareWindow> window = new CompareWindow(&registry, {"deferred-delete"}, 0);
        const auto cleanup = qScopeGuard([&] { if (window) delete window.data(); });
        const janus::base::PerfContext context{window->property("perfOperationId").toULongLong(),
                                               window->property("perfParentId").toULongLong()};
        connect(window, &QObject::destroyed, this, [&, context] {
            ++destroyed;
            janus::base::perfInstant("test.compare.destroyed", context);
        });
        window->setAttribute(Qt::WA_DeleteOnClose, closeDeletes);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QTRY_VERIFY(!window->decodeCandidate(0).isNull());
        QTRY_VERIFY(!window->loadingForTest());
        if (closeDeletes) window->close();
        else window->deleteLater();
        // Explicitly deliver the deletion event through CompareWindow::event.
        // QWidget::event delegates it to QObject::event, which deletes this.
        if (window) QCoreApplication::sendPostedEvents(window, QEvent::DeferredDelete);
        QTRY_VERIFY(window.isNull());
        QCOMPARE(destroyed, iteration + 1);
        QCOMPARE(pixels->liveBuffers.load(), 0);
    }
    const auto report = session.stop();
    QVERIFY2(report.complete, qPrintable(report.error));
    QCOMPARE(report.droppedEvents, quint64(0));
    QVERIFY(!report.overflow);
    QSet<QString> destroyedOperations;
    int deletionMarkers = 0;
    for (const auto& value : paintDiagnosticEvents(report)) {
        const auto event = value.toObject();
        const auto name = event.value("name").toString();
        const auto operation = event.value("args").toObject().value("operationId").toString();
        if (name == "test.compare.destroyed") {
            destroyedOperations.insert(operation); ++deletionMarkers;
        } else if (name.startsWith("ui.compare.diag.")) {
            QVERIFY2(!destroyedOperations.contains(operation), "Diagnostic accessed a destroyed comparison window");
        }
    }
    QCOMPARE(deletionMarkers, 3);
    QCOMPARE(destroyedOperations.size(), 3);
}

void CompareWindowTest::blockedFullDecodeKeepsGuiResponsiveAndCloseDrains() {
    SlowFullRegistry registry;
    const auto slow = registry.state("slow");
    slow->release.store(false);
    CompareWindow w(&registry, {"slow"}, 0);
    const auto cleanup = qScopeGuard([&] { slow->release.store(true); });
    QTRY_COMPARE(slow->calls.load(), 1);
    QVERIFY(w.decodeCandidate(0).isNull());
    int ticks = 0;
    QTimer heartbeat; heartbeat.setInterval(1);
    connect(&heartbeat, &QTimer::timeout, &w, [&] { ++ticks; });
    heartbeat.start();
    w.show();
    QImage shot(w.size(), QImage::Format_ARGB32);
    w.render(&shot);
    QTRY_VERIFY(ticks > 2);
    QVERIFY(!slow->onGui.load());
    w.close();
    QVERIFY(!w.isVisible());
    QVERIFY(!w.drainedForTest());
    slow->release.store(true);
    QTRY_VERIFY(w.drainedForTest());
    QVERIFY(!w.loadingForTest());
    QCOMPARE(slow->liveBuffers.load(), 0);
    QVERIFY(w.decodeCandidate(0).isNull());
    QVERIFY(!slow->timedOut.load());
}

void CompareWindowTest::staleSelectionAndReorderKeepPathPixelIdentity() {
    SlowFullRegistry registry;
    const auto slow = registry.state("slow"); slow->release.store(false);
    const auto green = registry.state("green"); green->color = QColor(10, 220, 20, 83);
    const auto blue = registry.state("blue"); blue->color = QColor(20, 30, 230, 123);
    CompareWindow w(&registry, {"slow", "green", "blue"}, 0);
    const auto cleanup = qScopeGuard([&] { slow->release.store(true); });
    QTRY_COMPARE(slow->calls.load(), 1);
    w.controllerForTest()->loadIntoActivePane(2);
    slow->release.store(true);
    QTRY_VERIFY(!w.loadingForTest());
    QVERIFY(w.decodeCandidate(0).isNull());
    QCOMPARE(w.decodeCandidate(2).pixelColor(0, 0), blue->color);
    QCOMPARE(w.decodeCandidate(2).format(), QImage::Format_RGBA64);
    QCOMPARE(w.decodeCandidate(2).colorSpace(), QColorSpace(QColorSpace::SRgb));
    w.controllerForTest()->reorderCandidates({2, 1, 0});
    QTRY_VERIFY(!w.decodeCandidate(0).isNull());
    QCOMPARE(w.controllerForTest()->pathForPane(0), QStringLiteral("blue"));
    QCOMPARE(w.decodeCandidate(0).pixelColor(0, 0), blue->color);
    QCOMPARE(blue->calls.load(), 1);
    QCOMPARE(green->calls.load(), 1);
    w.close();
    QTRY_VERIFY(w.drainedForTest());
    QCOMPARE(slow->liveBuffers.load(), 0);
    QCOMPARE(green->liveBuffers.load(), 0);
    QCOMPARE(blue->liveBuffers.load(), 0);
}

void CompareWindowTest::closeCancelsSimilaritySortingWithoutLateSelection() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const auto paths = makePaths(tmp);
    janus::base::ConfigStore cfg("JanusPicTest", "CmpCloseSort");
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0);
    auto* button = w.findChild<QPushButton*>("cmpSortSim");
    QVERIFY(button);
    button->click();
    QSignalSpy changed(w.controllerForTest(), &CompareController::changed);
    w.close();
    QTRY_VERIFY(w.drainedForTest());
    QCOMPARE(changed.size(), 0);
    QVERIFY(!w.loadingForTest());
}

void CompareWindowTest::samePathFileChangeRevalidatesVisibleFrame() {
    QTemporaryDir temp; QVERIFY(temp.isValid());
    const auto path = temp.filePath("changing.bin");
    QFile file(path); QVERIFY(file.open(QIODevice::WriteOnly)); file.write("a"); file.close();
    SlowFullRegistry registry;
    const auto state = registry.state(path);
    CompareWindow w(&registry, {path}, 0);
    QTRY_VERIFY(!w.decodeCandidate(0).isNull());
    QCOMPARE(w.decodeCandidate(0).pixelColor(0, 0), QColor(Qt::red));
    state->color = Qt::blue;
    QVERIFY(file.open(QIODevice::WriteOnly)); file.write("changed size"); file.close();
    w.controllerForTest()->loadIntoActivePane(0);
    QVERIFY(w.decodeCandidate(0).isNull());
    QTRY_VERIFY(!w.decodeCandidate(0).isNull());
    QCOMPARE(w.decodeCandidate(0).pixelColor(0, 0), QColor(Qt::blue));
    QCOMPARE(state->calls.load(), 2);
}

void CompareWindowTest::currentSelectionRecoversAfterTransientDecodeFailure() {
    SlowFullRegistry registry;
    const auto state = registry.state("recover"); state->fail.store(true);
    CompareWindow w(&registry, {"recover"}, 0);
    QTRY_COMPARE(state->calls.load(), 1);
    QVERIFY(w.decodeCandidate(0).isNull());
    state->fail.store(false);
    QTRY_VERIFY(!w.decodeCandidate(0).isNull());
    QCOMPARE(state->calls.load(), 2);
    w.close(); QTRY_VERIFY(w.drainedForTest());
    QCOMPARE(state->liveBuffers.load(), 0);
}

void CompareWindowTest::persistentFailureHasBoundedRetriesAndCloseCancelsBackoff() {
    SlowFullRegistry registry;
    const auto failed = registry.state("permanent"); failed->fail.store(true);
    CompareWindow bounded(&registry, {"permanent"}, 0);
    QTRY_VERIFY(!bounded.loadingForTest());
    QCOMPARE(failed->calls.load(), 3);
    bounded.controllerForTest()->setZoom(200);
    QVERIFY(!bounded.loadingForTest());
    QCOMPARE(failed->calls.load(), 3);
    bounded.close(); QTRY_VERIFY(bounded.drainedForTest());

    const auto pending = registry.state("backoff"); pending->fail.store(true);
    CompareWindow closing(&registry, {"backoff"}, 0);
    auto* loader = closing.findChild<ImageLoadCoordinator*>();
    QVERIFY(loader);
    QTRY_COMPARE(pending->calls.load(), 1);
    QTRY_COMPARE(loader->activeCount(), 0);
    QVERIFY(loader->busy()); // Only the retry timer remains.
    closing.close(); QTRY_VERIFY(closing.drainedForTest());
    QVERIFY(!loader->busy());
    QCOMPARE(pending->calls.load(), 1);
}

void CompareWindowTest::constructsWithDefaults() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Compare1"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    CompareWindow w(ctx.imageSources(), paths, 0);
    QCOMPARE(w.controllerForTest()->paneCount(), 2);
    QCOMPARE(w.controllerForTest()->candidateCount(), 3);
    auto* strip = w.findChild<QListView*>(QStringLiteral("compareStrip"));
    QVERIFY(strip && strip->model());
    QCOMPARE(strip->model()->rowCount(), 3);
}

void CompareWindowTest::modeSwitchExpandsPanes() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Compare2"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    CompareWindow w(ctx.imageSources(), paths, 0);
    w.controllerForTest()->setMode(CompareMode::Four);
    QCOMPARE(w.controllerForTest()->paneCount(), 4);
}

void CompareWindowTest::loadIntoActiveChangesPath() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Compare3"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    CompareWindow w(ctx.imageSources(), paths, 0);
    auto* c = w.controllerForTest();
    c->setActivePane(1);
    c->loadIntoActivePane(2);
    QVERIFY(c->pathForPane(1).endsWith(QStringLiteral("c.png")));
}

void CompareWindowTest::decodeReturnsImage() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Compare4"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    CompareWindow w(ctx.imageSources(), paths, 0);
    QTRY_VERIFY(!w.decodeCandidate(0).isNull());
    const QImage img = w.decodeCandidate(0);
    QVERIFY(!img.isNull());
    QCOMPARE(img.size(), QSize(16, 16));
}

void CompareWindowTest::modeSyncsToggleButtons() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Compare5"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    CompareWindow w(ctx.imageSources(), paths, 0);
    auto* two  = w.findChild<QPushButton*>(QStringLiteral("cmpTwoBtn"));
    auto* four = w.findChild<QPushButton*>(QStringLiteral("cmpFourBtn"));
    QVERIFY(two && four);
    QVERIFY(two->isChecked());
    QVERIFY(!four->isChecked());
    w.controllerForTest()->setMode(CompareMode::Four);   // 键盘路径同样经 controller -> changed
    QVERIFY(four->isChecked());
    QVERIFY(!two->isChecked());
}

void CompareWindowTest::cullAdoptActsOnActivePane() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpCull1"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    w.controllerForTest()->setActivePane(1);
    auto* adopt = w.findChild<QPushButton*>(QStringLiteral("cullAdopt"));
    QVERIFY(adopt);
    adopt->click();
    const QString active = w.controllerForTest()->pathForPane(1);
    QVERIFY(w.cullStoreForTest()->record(active).verdict == janus::ui::Verdict::Adopt);
    auto* counts = w.findChild<QLabel*>(QStringLiteral("cullCounts"));
    QVERIFY(counts && counts->text().contains(QStringLiteral("采用 1")));
}

void CompareWindowTest::cullRatingActsOnActivePane() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpCull2"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    auto* star3 = w.findChild<QPushButton*>(QStringLiteral("cullStar3"));
    QVERIFY(star3);
    star3->click();
    const QString active = w.controllerForTest()->pathForPane(0);
    QCOMPARE(w.cullStoreForTest()->record(active).rating, 3);
}

void CompareWindowTest::cullBestExclusiveAcrossPanes() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpCull3"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    auto* best = w.findChild<QPushButton*>(QStringLiteral("cullBest"));
    QVERIFY(best);
    const QString p0 = w.controllerForTest()->pathForPane(0);
    best->click();                                   // 活动=0 设最佳
    w.controllerForTest()->setActivePane(1);
    const QString p1 = w.controllerForTest()->pathForPane(1);
    best->click();                                   // 活动=1 设最佳（互斥）
    QVERIFY(!w.cullStoreForTest()->record(p0).best);
    QVERIFY(w.cullStoreForTest()->record(p1).best);
}

void CompareWindowTest::cullPersistsViaConfig() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpCullRT"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    QString active;
    {
        CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
        auto* adopt = w.findChild<QPushButton*>(QStringLiteral("cullAdopt"));
        QVERIFY(adopt);
        adopt->click();
        active = w.controllerForTest()->pathForPane(0);
    }
    janus::ui::CullStore reopened(&cfg);
    QVERIFY(reopened.record(active).verdict == janus::ui::Verdict::Adopt);
}

// C2:两对近似图乱序 [A,B,A2,B2] → 点「相似排序」→ 胶片序聚拢(A 组
// 相邻、B 组相邻),窗格从新序首张装填。
void CompareWindowTest::similaritySortClustersStrip() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const auto writePattern = [&dir](const QString& name, int blockX,
                                     bool invert) {
        QImage img(64, 48, QImage::Format_RGB32);
        QPainter p(&img);
        for (int x = 0; x < 64; ++x) {
            const int g = invert ? 255 - x * 4 : x * 4;
            p.setPen(QColor(g, g, g));
            p.drawLine(x, 0, x, 47);
        }
        p.fillRect(blockX, 12, 18, 18, invert ? Qt::white : Qt::black);
        const QString path = dir.absoluteFilePath(name);
        if (!img.save(path, "PNG")) qFatal("save failed");
        return path;
    };
    const QString a  = writePattern(QStringLiteral("a.png"), 10, false);
    const QString b  = writePattern(QStringLiteral("b.png"), 40, true);
    const QString a2 = writePattern(QStringLiteral("a2.png"), 12, false);
    const QString b2 = writePattern(QStringLiteral("b2.png"), 42, true);

    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                                 QStringLiteral("CmpSortSim"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), {a, b, a2, b2}, 0, &cfg);
    auto* btn = w.findChild<QPushButton*>(QStringLiteral("cmpSortSim"));
    QVERIFY(btn);
    btn->click();
    // 后台哈希完成后按钮恢复文字,候选序聚拢:a 后紧邻 a2。
    QTRY_COMPARE_WITH_TIMEOUT(btn->text(), QStringLiteral("相似排序"), 5000);
    const QStringList sorted = w.controllerForTest()->candidates();
    QCOMPARE(sorted.at(0), a);
    QCOMPARE(sorted.at(1), a2);
    const int posB  = int(sorted.indexOf(b));
    const int posB2 = int(sorted.indexOf(b2));
    QCOMPARE(qAbs(posB - posB2), 1);
    QCOMPARE(w.controllerForTest()->pathForPane(0), a);   // 新序首张装填

    // 锚点回归:活动窗格装入 b 后再排序 → b 居首且 b2 紧邻。
    const QStringList cur = w.controllerForTest()->candidates();
    w.controllerForTest()->setActivePane(0);
    w.controllerForTest()->loadIntoActivePane(int(cur.indexOf(b)));
    btn->click();
    QTRY_COMPARE_WITH_TIMEOUT(btn->text(), QStringLiteral("相似排序"), 5000);
    const QStringList re = w.controllerForTest()->candidates();
    QCOMPARE(re.at(0), b);
    QCOMPARE(re.at(1), b2);
    QCOMPARE(w.controllerForTest()->pathForPane(0), b);
}

void CompareWindowTest::sliderButtonSwitchesMode() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpSlider1"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    auto* sliderBtn = w.findChild<QPushButton*>(QStringLiteral("cmpSliderBtn"));
    QVERIFY(sliderBtn);
    sliderBtn->click();
    QVERIFY(w.controllerForTest()->mode() == CompareMode::Slider);
    QCOMPARE(w.controllerForTest()->paneCount(), 2);
}

void CompareWindowTest::sliderPaintSmoke() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpSlider2"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    w.controllerForTest()->setMode(CompareMode::Slider);
    w.controllerForTest()->setSplit(70);
    w.resize(900, 600);
    QImage shot(w.size(), QImage::Format_ARGB32);
    w.render(&shot);                    // paintSlider 不崩
    QVERIFY(!shot.isNull());
}

void CompareWindowTest::stripDelegateInstalled() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpBadge1"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    auto* strip = w.findChild<QListView*>(QStringLiteral("compareStrip"));
    QVERIFY(strip);
    QVERIFY(qobject_cast<janus::ui::CompareStripDelegate*>(strip->itemDelegate()) != nullptr);
}

void CompareWindowTest::stripBadgePaintSmoke() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpBadge2"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    w.cullStoreForTest()->setVerdict(paths[0], janus::ui::Verdict::Adopt);
    w.cullStoreForTest()->setRating(paths[0], 3);
    w.resize(900, 600);
    QImage shot(w.size(), QImage::Format_ARGB32);
    w.render(&shot);                    // delegate 叠徽标不崩
    QVERIFY(!shot.isNull());
}

void CompareWindowTest::exportAdoptedToCopiesAdopted() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpBatch1"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    w.cullStoreForTest()->setVerdict(paths[0], janus::ui::Verdict::Adopt);   // 仅 a 采用
    QTemporaryDir dest; QVERIFY(dest.isValid());
    const int n = w.exportAdoptedTo(dest.path());
    QCOMPARE(n, 1);
    QVERIFY(QFile::exists(QDir(dest.path()).absoluteFilePath(QStringLiteral("a.png"))));
    QVERIFY(QFile::exists(paths[0]));                                        // 复制:原件仍在
}

void CompareWindowTest::moveRejectedToSubfolderRelocates() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpBatch2"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    w.cullStoreForTest()->setVerdict(paths[1], janus::ui::Verdict::Reject);  // b 淘汰
    const int n = w.moveRejectedToSubfolder();
    QCOMPARE(n, 1);
    const QString moved = QDir(tmp.path()).absoluteFilePath(QStringLiteral("_rejected/b.png"));
    QVERIFY(QFile::exists(moved));
    QVERIFY(!QFile::exists(paths[1]));                                       // 原路径消失
}

void CompareWindowTest::batchButtonsEnabledByVerdict() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpBatch3"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    auto* exportBtn = w.findChild<QPushButton*>(QStringLiteral("cullExport"));
    auto* moveBtn = w.findChild<QPushButton*>(QStringLiteral("cullMoveReject"));
    QVERIFY(exportBtn && moveBtn);
    QVERIFY(!exportBtn->isEnabled());                  // 初始无裁决 → 皆禁用
    QVERIFY(!moveBtn->isEnabled());
    auto* adopt = w.findChild<QPushButton*>(QStringLiteral("cullAdopt"));
    QVERIFY(adopt);
    adopt->click();                                    // 活动=0 采用 → 导出启用
    QVERIFY(exportBtn->isEnabled());
    QVERIFY(!moveBtn->isEnabled());
    w.controllerForTest()->setActivePane(1);
    auto* reject = w.findChild<QPushButton*>(QStringLiteral("cullReject"));
    QVERIFY(reject);
    reject->click();                                   // 活动=1 淘汰 → 移走启用
    QVERIFY(moveBtn->isEnabled());
}

// 回归：缩放标签为 mono 字体，其字体栈含 CJK 回退，避免中文场景豆腐块。
void CompareWindowTest::monoZoomLabelHasCjkFallback() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpFont"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0);
    // CJK 回退换系统雅黑(片F1:NotoSansSC 不再打包,内存 ~186MB)
    QVERIFY(w.styleSheet().contains(QStringLiteral("'Microsoft YaHei'")));
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(CompareWindow, CompareWindowTest)
#include "CompareWindowTest.moc"
