#include "janus/ai/Inpainting.h"
#include "janus/ai/ModelStore.h"
#include "janus/base/PerfTrace.h"

#include <QtTest>
#include <QColorSpace>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRgba64>
#include <QTemporaryDir>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <future>
#include <memory>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#elif defined(Q_OS_MACOS)
#include <libproc.h>
#include <unistd.h>
#include <vector>
#elif defined(Q_OS_LINUX)
#include <unistd.h>
#endif

using namespace janus::ai;

namespace {

class EnvironmentOverride final {
public:
    EnvironmentOverride(const char* key, const QByteArray& value)
        : m_key(key), m_present(qEnvironmentVariableIsSet(key)), m_before(qgetenv(key)) {
        qputenv(key, value);
    }
    ~EnvironmentOverride() {
        if (m_present) qputenv(m_key.constData(), m_before);
        else qunsetenv(m_key.constData());
    }
private:
    QByteArray m_key;
    bool m_present;
    QByteArray m_before;
};

// Read only the five option counters from exactly one completed worker trace.
// This proves the real subprocess selected the profile, not merely that two
// otherwise identical default runs happened to return matching pixels.
QJsonObject workerProfileCounters(const QString& directory) {
    QDirIterator files(directory, {QStringLiteral("trace.json")}, QDir::Files,
                       QDirIterator::Subdirectories);
    const QStringList names{QStringLiteral("ai.inpaint.session_profile"),
        QStringLiteral("ai.inpaint.execution_mode"), QStringLiteral("ai.inpaint.inter_op_threads"),
        QStringLiteral("ai.inpaint.graph_optimization_level"), QStringLiteral("ai.inpaint.prepacking_enabled")};
    QJsonObject counters;
    int workers = 0;
    while (files.hasNext()) {
        QFile file(files.next());
        if (!file.open(QIODevice::ReadOnly) || file.size() > 64LL * 1024 * 1024) return {};
        const auto trace = QJsonDocument::fromJson(file.readAll()).object();
        const auto events = trace.value("traceEvents").toArray();
        bool worker = false;
        for (const auto& value : events) {
            const auto event = value.toObject();
            if (event.value("name") == "process_name"
                && event.value("args").toObject().value("name") == "ai-worker") worker = true;
        }
        if (!worker) continue;
        if (++workers != 1) return {};
        const auto status = trace.value("janus").toObject();
        if (!status.value("complete").toBool() || status.value("overflow").toBool()
            || status.value("droppedEvents").toString() != QStringLiteral("0")) return {};
        for (const auto& value : events) {
            const auto event = value.toObject();
            const auto name = event.value("name").toString();
            if (!names.contains(name)) continue;
            if (event.value("ph") != "C" || counters.contains(name)) return {};
            const auto count = event.value("args").toObject().value("value");
            if (!count.isDouble()) return {};
            counters.insert(name, count);
        }
    }
    return workers == 1 && counters.size() == names.size() ? counters : QJsonObject{};
}

QImage sourcePattern(int bits) {
    QImage image(512, 512, bits == 8 ? QImage::Format_ARGB32 : QImage::Format_RGBA64);
    const int maximum = bits == 8 ? 255 : 65535;
    for (int y = 0; y < 512; ++y) {
        for (int x = 0; x < 512; ++x) {
            const int r = bits == 8 ? (x / 3 + y / 5 + 17) % 256
                                    : (x * 101 + y * 59 + 10001) % 65536;
            const int g = bits == 8 ? (x / 5 + y / 2 + 59) % 256
                                    : (x * 47 + y * 113 + 20003) % 65536;
            const int b = bits == 8 ? (x / 2 + y / 7 + 107) % 256
                                    : (x * 131 + y * 31 + 30007) % 65536;
            const int a = x < 32 ? 0 : x >= 480 ? maximum : (x - 32) * maximum / 447;
            if (bits == 8)
                reinterpret_cast<QRgb*>(image.scanLine(y))[x] = qRgba(r, g, b, a);
            else
                reinterpret_cast<QRgba64*>(image.scanLine(y))[x] = QRgba64::fromRgba64(
                    quint16(r), quint16(g), quint16(b), quint16(a));
        }
    }
    image.setColorSpace(QColorSpace(QColorSpace::SRgb));
    image.setText(QStringLiteral("JanusTest"), QStringLiteral("source-untouched"));
    return image;
}

QImage binaryMask() {
    QImage mask(512, 512, QImage::Format_Grayscale8);
    mask.fill(0);
    const QRect regions[] = {QRect(207, 193, 114, 109), QRect(0, 90, 41, 63),
                             QRect(462, 370, 50, 41)};
    for (const QRect& region : regions)
        for (int y = region.top(); y <= region.bottom(); ++y)
            std::fill(mask.scanLine(y) + region.left(), mask.scanLine(y) + region.right() + 1, uchar(255));
    return mask;
}

bool copyFile(const QString& source, const QString& destination) {
    return QDir().mkpath(QFileInfo(destination).absolutePath()) && QFile::copy(source, destination);
}

int childWorkers() {
#ifdef Q_OS_WIN
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return -1;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    int count = 0;
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (entry.th32ParentProcessID == DWORD(QCoreApplication::applicationPid())
                && QString::fromWCharArray(entry.szExeFile).compare(
                       QStringLiteral("JanusAiWorker.exe"), Qt::CaseInsensitive) == 0)
                ++count;
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return count;
#elif defined(Q_OS_MACOS)
    const pid_t self = ::getpid();
    const int bytes = ::proc_listpids(PROC_ALL_PIDS, 0, nullptr, 0);
    if (bytes <= 0) return -1;
    std::vector<pid_t> pids(size_t(bytes) / sizeof(pid_t) + 32, 0);
    const int filled = ::proc_listpids(PROC_ALL_PIDS, 0, pids.data(), int(pids.size() * sizeof(pid_t)));
    if (filled <= 0) return -1;
    const size_t n = size_t(filled) / sizeof(pid_t);
    int count = 0;
    for (size_t i = 0; i < n; ++i) {
        if (pids[i] <= 0) continue;
        struct proc_bsdinfo info{};
        if (::proc_pidinfo(pids[i], PROC_PIDTBSDINFO, 0, &info, sizeof(info)) == int(sizeof(info))) {
            if (pid_t(info.pbi_ppid) == self && QByteArray(info.pbi_comm) == "JanusAiWorker") ++count;
        }
    }
    return count;
#elif defined(Q_OS_LINUX)
    const qint64 self = QCoreApplication::applicationPid();
    const QDir procDir(QStringLiteral("/proc"));
    int count = 0;
    for (const QString& entry : procDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool ok = false;
        const qint64 pid = entry.toLongLong(&ok);
        if (!ok || pid <= 0) continue;
        QFile statFile(procDir.filePath(entry + QStringLiteral("/stat")));
        if (!statFile.open(QIODevice::ReadOnly)) continue;
        const QByteArray raw = statFile.readAll();
        const int lparen = raw.indexOf('(');
        const int rparen = raw.lastIndexOf(')');
        if (lparen < 0 || rparen <= lparen) continue;
        if (raw.mid(lparen + 1, rparen - lparen - 1) != "JanusAiWorker") continue;
        const QList<QByteArray> fields = raw.mid(rparen + 2).trimmed().split(' ');
        if (fields.size() > 1 && fields.at(1).toLongLong() == self) ++count;
    }
    return count;
#else
    return 0;
#endif
}

} // namespace

class InpaintingTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void catalogPinsAuditedLaMa();
    void missingModelNeverFallsBack();
    void preCancelledDoesNotLaunchWorker();
    void rejectsInvalidRequests_data();
    void rejectsInvalidRequests();
    void rejectsMainThread();
    void realInferenceMatchesIndependentFloatReference_data();
    void realInferenceMatchesIndependentFloatReference();
    void realParallelStrategyPreservesEveryPixel_data();
    void realParallelStrategyPreservesEveryPixel();
    void cancellationReapsWorkerAndReleasesPermit();

private:
    QString m_assets;
    std::unique_ptr<QTemporaryDir> m_realRoot;
};

void InpaintingTest::initTestCase() {
    m_assets = qEnvironmentVariable("JANUS_AI_SMOKE_ASSETS");
    if (m_assets.isEmpty()) return;
    m_realRoot = std::make_unique<QTemporaryDir>();
    QVERIFY(m_realRoot->isValid());
    const QDir assets(m_assets);
    const auto& spec = modelSpec(ModelId::Inpainting);
    QVERIFY2(copyFile(assets.filePath(spec.asset.fileName),
                     modelPath(ModelId::Inpainting, m_realRoot->path())), qPrintable(spec.asset.fileName));
    const QDir runtime(QFileInfo(runtimePath(m_realRoot->path())).absolutePath());
    for (const auto& asset : runtimeSpec().files)
        QVERIFY2(copyFile(assets.filePath(asset.archivePath), runtime.filePath(asset.fileName)),
                 qPrintable(asset.archivePath));
    const auto checked = verify(ModelId::Inpainting, nullptr, m_realRoot->path());
    QVERIFY2(checked.succeeded(), qPrintable(checked.error));
    QVERIFY(status(ModelId::Inpainting, m_realRoot->path()).available);
}

void InpaintingTest::catalogPinsAuditedLaMa() {
    const auto& spec = modelSpec(ModelId::Inpainting);
    QCOMPARE(spec.id, QStringLiteral("lama-fp32"));
    QCOMPARE(spec.asset.fileName, QStringLiteral("lama-fp32.onnx"));
    QCOMPARE(spec.asset.size, qint64(208044816));
    QCOMPARE(spec.asset.sha256,
             QStringLiteral("1faef5301d78db7dda502fe59966957ec4b79dd64e16f03ed96913c7a4eb68d6"));
    QVERIFY(spec.asset.url.contains(QStringLiteral("c3c0c9e468934d62e79c329e35d82dd09ff8c444")));
    QCOMPARE(spec.license, QStringLiteral("Apache-2.0"));
}

void InpaintingTest::missingModelNeverFallsBack() {
    QTemporaryDir missing;
    QVERIFY(missing.isValid());
    const auto result = std::async(std::launch::async, [&] {
        return inpaintImage(sourcePattern(8), binaryMask(), nullptr, missing.path());
    }).get();
    QVERIFY(!result.succeeded());
    QVERIFY(!result.error.isEmpty());
    QVERIFY(!result.cancelled);
    QVERIFY(result.image.isNull());
}

void InpaintingTest::preCancelledDoesNotLaunchWorker() {
    QTemporaryDir missing;
    QVERIFY(missing.isValid());
    const int before = childWorkers();
    QVERIFY(before >= 0);
    std::atomic_bool cancel{true};
    const auto result = std::async(std::launch::async, [&] {
        return inpaintImage(sourcePattern(16), binaryMask(), &cancel, missing.path());
    }).get();
    QVERIFY(result.cancelled);
    QVERIFY(!result.succeeded());
    QVERIFY(result.image.isNull());
    QCOMPARE(childWorkers(), before);
}

void InpaintingTest::rejectsInvalidRequests_data() {
    QTest::addColumn<QString>("mutation");
    for (const char* name : {"empty-source", "source-size", "source-format", "premultiplied",
                             "empty-mask", "mask-size", "mask-format", "soft-mask",
                             "empty-selection", "full-selection"})
        QTest::newRow(name) << QString::fromLatin1(name);
}

void InpaintingTest::rejectsInvalidRequests() {
    QFETCH(QString, mutation);
    QImage source = sourcePattern(8);
    QImage mask = binaryMask();
    if (mutation == QStringLiteral("empty-source")) source = {};
    if (mutation == QStringLiteral("source-size")) source = source.copy(0, 0, 511, 512);
    if (mutation == QStringLiteral("source-format")) source = source.convertToFormat(QImage::Format_RGB32);
    if (mutation == QStringLiteral("premultiplied")) source = source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (mutation == QStringLiteral("empty-mask")) mask = {};
    if (mutation == QStringLiteral("mask-size")) mask = mask.copy(0, 0, 512, 511);
    if (mutation == QStringLiteral("mask-format")) mask = mask.convertToFormat(QImage::Format_ARGB32);
    if (mutation == QStringLiteral("soft-mask")) mask.scanLine(0)[0] = 127;
    if (mutation == QStringLiteral("empty-selection")) mask.fill(0);
    if (mutation == QStringLiteral("full-selection")) mask.fill(255);
    QTemporaryDir missing;
    QVERIFY(missing.isValid());
    const auto result = std::async(std::launch::async, [&] {
        return inpaintImage(source, mask, nullptr, missing.path());
    }).get();
    const auto missingAsset = std::async(std::launch::async, [&] {
        return inpaintImage(sourcePattern(8), binaryMask(), nullptr, missing.path());
    }).get();
    QVERIFY(!result.succeeded());
    QVERIFY(!result.error.isEmpty());
    QVERIFY(!result.cancelled);
    QVERIFY(result.image.isNull());
    // Fixture absence must not disguise an omitted validation guard.
    QVERIFY2(result.error != missingAsset.error, qPrintable(result.error));
}

void InpaintingTest::rejectsMainThread() {
    QTemporaryDir missing;
    QVERIFY(missing.isValid());
    const auto result = inpaintImage(sourcePattern(8), binaryMask(), nullptr, missing.path());
    const auto missingAsset = std::async(std::launch::async, [&] {
        return inpaintImage(sourcePattern(8), binaryMask(), nullptr, missing.path());
    }).get();
    QVERIFY(!result.succeeded());
    QVERIFY(result.image.isNull());
    QVERIFY(!result.error.isEmpty());
    QVERIFY(result.error != missingAsset.error);
}

void InpaintingTest::realInferenceMatchesIndependentFloatReference_data() {
    QTest::addColumn<int>("bits");
    QTest::newRow("8-bit-real-model") << 8;
    QTest::newRow("16-bit-real-model") << 16;
}

void InpaintingTest::realInferenceMatchesIndependentFloatReference() {
    if (m_assets.isEmpty())
        QSKIP("Set JANUS_AI_SMOKE_ASSETS to audited weights and direct FP32 reference PNGs.");
    QFETCH(int, bits);
    const EnvironmentOverride defaultProfile("JANUS_PERF_INPAINT_SESSION_PROFILE", "default");
    const QImage source = sourcePattern(bits);
    const QImage before = source.copy();
    const QImage mask = binaryMask();
    const QImage maskBefore = mask.copy();
    const QString referencePath = QDir(m_assets).filePath(
        QStringLiteral("samples/inpaint-reference-%1.png").arg(bits));
    const QImage reference(referencePath);
    QVERIFY2(!reference.isNull(), qPrintable(referencePath));
    const auto result = std::async(std::launch::async, [&] {
        return inpaintImage(source, mask, nullptr, m_realRoot->path());
    }).get();
    QVERIFY2(result.succeeded(), qPrintable(result.error));
    QCOMPARE(result.image.size(), QSize(512, 512));
    QCOMPARE(result.image.format(), source.format());
    QCOMPARE(result.image.colorSpace(), source.colorSpace());
    QCOMPARE(source, before);
    QCOMPARE(mask, maskBefore);
    QCOMPARE(source.colorSpace(), before.colorSpace());
    QCOMPARE(source.text(QStringLiteral("JanusTest")), QStringLiteral("source-untouched"));
    int maximumDifference = 0;
    quint64 differenceSum = 0;
    int selected = 0, changed = 0, unchangedTransparent = 0, selectedTransparent = 0, deepColors = 0;
    for (int y = 0; y < 512; ++y) {
        for (int x = 0; x < 512; ++x) {
            const QRgba64 original = source.pixelColor(x, y).rgba64();
            const QRgba64 actual = result.image.pixelColor(x, y).rgba64();
            QCOMPARE(actual.alpha(), original.alpha());
            if (mask.constScanLine(y)[x] == 0) {
                QCOMPARE(actual, original);
                unchangedTransparent += original.alpha() == 0;
                continue;
            }
            ++selected;
            selectedTransparent += original.alpha() == 0;
            changed += actual != original;
            deepColors += actual.red() % 257 || actual.green() % 257 || actual.blue() % 257;
            const QRgba64 expected = reference.pixelColor(x, y).rgba64();
            const int differences[] = {std::abs(int(actual.red()) - expected.red()),
                std::abs(int(actual.green()) - expected.green()),
                std::abs(int(actual.blue()) - expected.blue())};
            for (const int difference : differences) {
                maximumDifference = std::max(maximumDifference, difference);
                differenceSum += quint64(difference);
            }
        }
    }
    const double meanDifference = double(differenceSum) / (selected * 3);
    qInfo("%d-bit direct FP32 reference: max=%d, mean=%.6f (16-bit units)",
          bits, maximumDifference, meanDifference);
    QVERIFY(maximumDifference <= (bits == 8 ? 257 : 2));
    QVERIFY(meanDifference <= (bits == 8 ? 5.0 : 0.2));
    QVERIFY(changed > selected / 2);
    QVERIFY(unchangedTransparent > 0);
    QVERIFY(selectedTransparent > 0);
    if (bits == 16) QVERIFY(deepColors > selected / 2);
}

void InpaintingTest::realParallelStrategyPreservesEveryPixel_data() {
    realInferenceMatchesIndependentFloatReference_data();
}

void InpaintingTest::realParallelStrategyPreservesEveryPixel() {
    if (m_assets.isEmpty())
        QSKIP("Set JANUS_AI_SMOKE_ASSETS to compare real sequential and parallel inpainting.");
    QFETCH(int, bits);
    QVERIFY(!janus::base::perfEnabled());
    const EnvironmentOverride enabled("JANUS_PERF_DISABLE", "0");
    const EnvironmentOverride noOptimizerLogging("JANUS_PERF_INPAINT_ORT_OPTIMIZERS", "0");
    const EnvironmentOverride plainTimeline("JANUS_PERF_COMPRESS_TIMELINE", "0");
    const QImage source = sourcePattern(bits), sourceBefore = source.copy();
    const QImage mask = binaryMask(), maskBefore = mask.copy();
    const int workersBefore = childWorkers();
    QVERIFY(workersBefore >= 0);
    QTemporaryDir diagnostics;
    QVERIFY(diagnostics.isValid());
    std::array<QImage, 2> outputs;
    const std::array<const char*, 2> profiles{"sequential-baseline", "parallel-minimal"};
    for (int i = 0; i < int(profiles.size()); ++i) {
        const EnvironmentOverride profile("JANUS_PERF_INPAINT_SESSION_PROFILE", profiles[i]);
        janus::base::PerfOptions options;
        options.outputDirectory = diagnostics.filePath(QString::fromLatin1(profiles[i]));
        options.role = QStringLiteral("inpaint-quality-test");
        options.sampleProcess = false;
        janus::base::PerfSession capture(options);
        QVERIFY(capture.started());
        const auto result = std::async(std::launch::async, [&] {
            return inpaintImage(source, mask, nullptr, m_realRoot->path());
        }).get();
        QVERIFY2(result.succeeded(), qPrintable(result.error));
        QVERIFY(!result.cancelled);
        QTRY_COMPARE_WITH_TIMEOUT(childWorkers(), workersBefore, 5000);
        const auto report = capture.stop();
        QVERIFY2(report.complete, qPrintable(report.error));
        QVERIFY(!report.overflow);
        QCOMPARE(report.droppedEvents, quint64(0));
        const auto counters = workerProfileCounters(options.outputDirectory);
        QCOMPARE(counters.size(), 5);
        QCOMPARE(counters.value("ai.inpaint.session_profile").toInt(-1), i == 0 ? 5 : 4);
        QCOMPARE(counters.value("ai.inpaint.execution_mode").toInt(-1), i);
        QCOMPARE(counters.value("ai.inpaint.inter_op_threads").toInt(-1), i + 1);
        QCOMPARE(counters.value("ai.inpaint.graph_optimization_level").toInt(-1), 99);
        QCOMPARE(counters.value("ai.inpaint.prepacking_enabled").toInt(-1), 1);
        QCOMPARE(result.image.size(), source.size());
        QCOMPARE(result.image.format(), source.format());
        QCOMPARE(result.image.colorSpace(), source.colorSpace());
        outputs[i] = result.image;
    }
    const qsizetype rowBytes = source.width() * (bits == 8 ? 4 : 8);
    for (int y = 0; y < source.height(); ++y) {
        QVERIFY2(std::memcmp(outputs[0].constScanLine(y), outputs[1].constScanLine(y), size_t(rowBytes)) == 0,
                 qPrintable(QStringLiteral("Pixel bytes differ on row %1").arg(y)));
        for (int x = 0; x < source.width(); ++x) {
            const auto original = source.pixelColor(x, y).rgba64();
            const auto actual = outputs[1].pixelColor(x, y).rgba64();
            QCOMPARE(actual.alpha(), original.alpha());
            if (mask.constScanLine(y)[x] == 0) QCOMPARE(actual, original);
        }
    }
    QCOMPARE(source, sourceBefore);
    QCOMPARE(mask, maskBefore);
    QCOMPARE(source.colorSpace(), sourceBefore.colorSpace());
    QCOMPARE(source.text(QStringLiteral("JanusTest")), QStringLiteral("source-untouched"));
    QVERIFY(!janus::base::perfEnabled());
}

void InpaintingTest::cancellationReapsWorkerAndReleasesPermit() {
    if (m_assets.isEmpty())
        QSKIP("Set JANUS_AI_SMOKE_ASSETS to exercise cancellation after the real worker starts.");
    const int before = childWorkers();
    QVERIFY(before >= 0);
    std::atomic_bool cancel{false};
    auto running = std::async(std::launch::async, [&] {
        return inpaintImage(sourcePattern(8), binaryMask(), &cancel, m_realRoot->path());
    });
    // The process must actually start; a pre-cancelled validation path is not
    // evidence that loading/inference can be stopped and its resources reaped.
    QTRY_VERIFY_WITH_TIMEOUT(childWorkers() > before, 15000);
    QElapsedTimer timer;
    timer.start();
    cancel.store(true, std::memory_order_relaxed);
    QVERIFY(running.wait_for(std::chrono::seconds(10)) == std::future_status::ready);
    const auto result = running.get();
    QVERIFY(result.cancelled);
    QVERIFY(!result.succeeded());
    QVERIFY(result.image.isNull());
    QVERIFY(timer.elapsed() < 10000);
    QTRY_COMPARE_WITH_TIMEOUT(childWorkers(), before, 5000);
    const auto retried = std::async(std::launch::async, [&] {
        return inpaintImage(sourcePattern(8), binaryMask(), nullptr, m_realRoot->path());
    }).get();
    QVERIFY2(retried.succeeded(), qPrintable(retried.error));
    QCOMPARE(retried.image.size(), QSize(512, 512));
    QTRY_COMPARE_WITH_TIMEOUT(childWorkers(), before, 5000);
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(Inpainting, InpaintingTest)
#include "InpaintingTest.moc"
