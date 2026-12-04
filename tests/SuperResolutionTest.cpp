#include "janus/ai/ModelStore.h"
#include "janus/ai/SuperResolution.h"

#include <QtTest>
#include <QColorSpace>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QRgba64>
#include <QTemporaryDir>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <thread>
#include <vector>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#elif defined(Q_OS_MACOS)
#include <libproc.h>
#include <unistd.h>
#elif defined(Q_OS_LINUX)
#include <unistd.h>
#endif

using namespace janus::ai;

namespace {

QImage patternedSource(int bits, QSize size = {}) {
    if (!size.isValid()) size = bits == 8 ? QSize(289, 41) : QSize(35, 19);
    QImage source(size, bits == 8 ? QImage::Format_ARGB32 : QImage::Format_RGBA64);
    const int maximum = bits == 8 ? 255 : 65535;
    for (int y = 0; y < size.height(); ++y) {
        for (int x = 0; x < size.width(); ++x) {
            const int r = bits == 8 ? (x * 17 + y * 3 + (x / 11) * 29) % 256
                                    : (x * 1009 + y * 503 + 10001) % 65536;
            const int g = bits == 8 ? (x * 5 + y * 13 + (y / 7) * 41) % 256
                                    : (x * 607 + y * 997 + 20003) % 65536;
            const int b = bits == 8 ? ((x * x + 7 * y * y) / 3) % 256
                                    : (x * 1399 + y * 101 + 50005) % 65536;
            const int alpha = x < 4 ? 0 : x >= size.width() - 4 ? maximum
                : (x - 4) * maximum / (size.width() - 9);
            if (bits == 8)
                reinterpret_cast<QRgb*>(source.scanLine(y))[x] = qRgba(r, g, b, alpha);
            else
                reinterpret_cast<QRgba64*>(source.scanLine(y))[x] = QRgba64::fromRgba64(
                    quint16(r), quint16(g), quint16(b), quint16(alpha));
        }
    }
    source.setColorSpace(QColorSpace(QColorSpace::SRgb));
    source.setDotsPerMeterX(11811);
    source.setDotsPerMeterY(11811);
    source.setText(QStringLiteral("JanusTest"), QStringLiteral("unchanged-source"));
    return source;
}

bool copyFile(const QString& source, const QString& destination) {
    return QDir().mkpath(QFileInfo(destination).absolutePath())
        && QFile::copy(source, destination);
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

class SuperResolutionTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void catalogPinsAuditedSuperResolution();
    void missingModelsNeverFallBack();
    void preCancelledRequestDoesNotStartWork();
    void rejectsInvalidRequests_data();
    void rejectsInvalidRequests();
    void rejectsMainThreadInference();
    void realUpscaleMatchesWholeFrameReference_data();
    void realUpscaleMatchesWholeFrameReference();
    void cancellationReapsWorkerAndReleasesPermit();

private:
    QString m_assets;
    std::unique_ptr<QTemporaryDir> m_realRoot;
};

void SuperResolutionTest::initTestCase() {
    m_assets = qEnvironmentVariable("JANUS_AI_SMOKE_ASSETS");
    if (m_assets.isEmpty()) return;
    m_realRoot = std::make_unique<QTemporaryDir>();
    QVERIFY(m_realRoot->isValid());
    const QDir assets(m_assets);
    const auto& spec = modelSpec(ModelId::SuperResolution);
    QVERIFY2(copyFile(assets.filePath(spec.asset.fileName),
                     modelPath(ModelId::SuperResolution, m_realRoot->path())),
             "The opt-in asset directory must contain the pinned super-resolution model");
    const QDir runtime(QFileInfo(runtimePath(m_realRoot->path())).absolutePath());
    for (const auto& asset : runtimeSpec().files)
        QVERIFY2(copyFile(assets.filePath(asset.archivePath), runtime.filePath(asset.fileName)),
                 qPrintable(asset.archivePath));
    const auto checked = verify(ModelId::SuperResolution, nullptr, m_realRoot->path());
    QVERIFY2(checked.succeeded(), qPrintable(checked.error));
    QVERIFY(status(ModelId::SuperResolution, m_realRoot->path()).available);
}

void SuperResolutionTest::catalogPinsAuditedSuperResolution() {
    const auto& spec = modelSpec(ModelId::SuperResolution);
    QCOMPARE(spec.id, QStringLiteral("realesr-general-x4v3"));
    QCOMPARE(spec.asset.size, qint64(4866417));
    QCOMPARE(spec.asset.sha256,
             QStringLiteral("1940a93ee08283a0a7286183186357b1688fe9fa8ede74604b424586aaddf112"));
    QVERIFY(spec.asset.url.contains(QStringLiteral("c6a971706797c7502945a2b4c4274fce4900d4ab")));
    QCOMPARE(spec.license, QStringLiteral("BSD-3-Clause"));
}

void SuperResolutionTest::missingModelsNeverFallBack() {
    QTemporaryDir missing;
    QVERIFY(missing.isValid());
    const QImage source = patternedSource(8, QSize(17, 13));
    int progressEvents = 0;
    const auto result = std::async(std::launch::async, [&] {
        return upscaleImage(source, 4, nullptr, [&](UpscaleProgress) { ++progressEvents; }, missing.path());
    }).get();
    QVERIFY(!result.succeeded());
    QVERIFY(!result.error.isEmpty());
    QVERIFY(!result.cancelled);
    QVERIFY(result.image.isNull());
    QCOMPARE(progressEvents, 0);
}

void SuperResolutionTest::preCancelledRequestDoesNotStartWork() {
    QTemporaryDir missing;
    QVERIFY(missing.isValid());
    std::atomic_bool cancel{true};
    int progressEvents = 0;
    const int before = childWorkers();
    QVERIFY(before >= 0);
    const auto result = std::async(std::launch::async, [&] {
        return upscaleImage(patternedSource(16, QSize(17, 13)), 2, &cancel,
                            [&](UpscaleProgress) { ++progressEvents; }, missing.path());
    }).get();
    QVERIFY(result.cancelled);
    QVERIFY(!result.succeeded());
    QVERIFY(result.image.isNull());
    QCOMPARE(progressEvents, 0);
    QCOMPARE(childWorkers(), before);
}

void SuperResolutionTest::rejectsInvalidRequests_data() {
    QTest::addColumn<QSize>("size");
    QTest::addColumn<int>("format");
    QTest::addColumn<int>("scale");
    QTest::newRow("empty") << QSize() << int(QImage::Format_ARGB32) << 4;
    QTest::newRow("zero-scale") << QSize(17, 13) << int(QImage::Format_ARGB32) << 0;
    QTest::newRow("unsupported-3x") << QSize(17, 13) << int(QImage::Format_ARGB32) << 3;
    QTest::newRow("unsupported-rgb-format") << QSize(17, 13) << int(QImage::Format_RGB32) << 2;
    QTest::newRow("source-over-8MiPixels") << QSize(4096, 2049) << int(QImage::Format_ARGB32) << 2;
    QTest::newRow("output-over-32MiPixels") << QSize(2049, 1024) << int(QImage::Format_ARGB32) << 4;
    QTest::newRow("output-side-over-32768") << QSize(8193, 1) << int(QImage::Format_ARGB32) << 4;
}

void SuperResolutionTest::rejectsInvalidRequests() {
    QFETCH(QSize, size);
    QFETCH(int, format);
    QFETCH(int, scale);
    QTemporaryDir missing;
    QVERIFY(missing.isValid());
    QImage source(size, QImage::Format(format));
    if (size.isValid()) {
        QVERIFY(!source.isNull());
        source.fill(Qt::white);
    }
    int progressEvents = 0;
    const auto result = std::async(std::launch::async, [&] {
        return upscaleImage(source, scale, nullptr,
                            [&](UpscaleProgress) { ++progressEvents; }, missing.path());
    }).get();
    const auto missingAsset = std::async(std::launch::async, [&] {
        return upscaleImage(patternedSource(8, QSize(17, 13)), 2, nullptr, {}, missing.path());
    }).get();
    QVERIFY(!result.succeeded());
    QVERIFY(!result.error.isEmpty());
    QVERIFY(!result.cancelled);
    QVERIFY(result.image.isNull());
    QCOMPARE(progressEvents, 0);
    // A missing fixture must not mask an absent size/format/scale guard.
    QVERIFY2(result.error != missingAsset.error, qPrintable(result.error));
}

void SuperResolutionTest::rejectsMainThreadInference() {
    QTemporaryDir missing;
    QVERIFY(missing.isValid());
    const auto result = upscaleImage(patternedSource(8, QSize(17, 13)), 2, nullptr, {}, missing.path());
    QVERIFY(!result.succeeded());
    QVERIFY(!result.error.isEmpty());
    QVERIFY(result.image.isNull());
}

void SuperResolutionTest::realUpscaleMatchesWholeFrameReference_data() {
    QTest::addColumn<int>("bits");
    QTest::addColumn<int>("scale");
    QTest::newRow("8-bit-4x-crosses-tile-boundary") << 8 << 4;
    QTest::newRow("8-bit-2x-crosses-tile-boundary") << 8 << 2;
    QTest::newRow("16-bit-4x-preserves-alpha") << 16 << 4;
    QTest::newRow("16-bit-2x-premultiplied-alpha") << 16 << 2;
}

void SuperResolutionTest::realUpscaleMatchesWholeFrameReference() {
    if (m_assets.isEmpty())
        QSKIP("Set JANUS_AI_SMOKE_ASSETS to audited weights and whole-frame reference PNGs.");
    QFETCH(int, bits);
    QFETCH(int, scale);
    const QImage source = patternedSource(bits);
    const QImage before = source.copy();
    const QString referencePath = QDir(m_assets).filePath(
        QStringLiteral("samples/sr-reference-%1-%2x.png").arg(bits).arg(scale));
    const QImage reference(referencePath);
    QVERIFY2(!reference.isNull(), qPrintable(referencePath));
    std::vector<UpscaleProgress> progress;
    bool progressOnCallingThread = true;
    const auto result = std::async(std::launch::async, [&] {
        const auto callingThread = std::this_thread::get_id();
        return upscaleImage(source, scale, nullptr, [&](UpscaleProgress value) {
            progressOnCallingThread &= std::this_thread::get_id() == callingThread;
            progress.push_back(value);
        }, m_realRoot->path());
    }).get();
    QVERIFY2(result.succeeded(), qPrintable(result.error));
    QCOMPARE(result.image.size(), source.size() * scale);
    QCOMPARE(result.image.format(), source.format());
    QCOMPARE(result.image.size(), reference.size());
    QCOMPARE(source, before);
    QCOMPARE(source.colorSpace(), before.colorSpace());
    QCOMPARE(source.text(QStringLiteral("JanusTest")), QStringLiteral("unchanged-source"));
    QVERIFY(progressOnCallingThread);
    const int totalTiles = ((source.width() + 255) / 256) * ((source.height() + 255) / 256);
    QVERIFY(progress.size() >= size_t(totalTiles + 1));
    QCOMPARE(progress.front().completedTiles, 0);
    QCOMPARE(progress.back().completedTiles, totalTiles);
    int previous = -1;
    for (const auto& value : progress) {
        QCOMPARE(value.totalTiles, totalTiles);
        QVERIFY(value.completedTiles >= previous);
        QVERIFY(value.completedTiles <= totalTiles);
        previous = value.completedTiles;
    }

    // These golden PNGs were generated independently by whole-image ORT
    // inference (no tiler), then OpenCV linear alpha / premultiplied Lanczos4.
    // Comparing every pixel also covers the native 256px tile seam and catches
    // interpolation substituted for model inference or premature 8-bit input.
    int maximumDifference = 0;
    quint64 totalDifference = 0;
    qint64 transparent = 0, opaque = 0, partial = 0, nonEightBitColor = 0;
    for (int y = 0; y < result.image.height(); ++y) {
        for (int x = 0; x < result.image.width(); ++x) {
            const QRgba64 actual = result.image.pixelColor(x, y).rgba64();
            const QRgba64 expected = reference.pixelColor(x, y).rgba64();
            const int differences[] = {std::abs(int(actual.red()) - expected.red()),
                std::abs(int(actual.green()) - expected.green()),
                std::abs(int(actual.blue()) - expected.blue()),
                std::abs(int(actual.alpha()) - expected.alpha())};
            for (const int difference : differences) {
                maximumDifference = std::max(maximumDifference, difference);
                totalDifference += quint64(difference);
            }
            transparent += actual.alpha() == 0;
            opaque += actual.alpha() == 65535;
            partial += actual.alpha() > 0 && actual.alpha() < 65535;
            nonEightBitColor += actual.alpha() > 0 &&
                (actual.red() % 257 || actual.green() % 257 || actual.blue() % 257);
            if (actual.alpha() == 0) {
                QCOMPARE(actual.red(), quint16(0));
                QCOMPARE(actual.green(), quint16(0));
                QCOMPARE(actual.blue(), quint16(0));
            }
        }
    }
    const qint64 pixels = qint64(result.image.width()) * result.image.height();
    const double meanDifference = double(totalDifference) / (pixels * 4);
    qInfo("%d-bit %dx whole-frame reference: max=%d, mean=%.6f (16-bit units)",
          bits, scale, maximumDifference, meanDifference);
    QVERIFY(maximumDifference <= (bits == 8 ? 514 : 64));
    QVERIFY(meanDifference <= (bits == 8 ? 32.0 : 2.0));
    QVERIFY(transparent > 0);
    QVERIFY(opaque > 0);
    QVERIFY(partial > 0);
    if (bits == 16) QVERIFY(nonEightBitColor > pixels / 2);
}

void SuperResolutionTest::cancellationReapsWorkerAndReleasesPermit() {
    if (m_assets.isEmpty())
        QSKIP("Set JANUS_AI_SMOKE_ASSETS to exercise cancellation during real tile inference.");
    const int workersBefore = childWorkers();
    QVERIFY(workersBefore >= 0);
    std::atomic_bool cancel{false};
    bool cancelledAfterRealTile = false;
    QElapsedTimer elapsed;
    elapsed.start();
    auto running = std::async(std::launch::async, [&] {
        return upscaleImage(patternedSource(8, QSize(513, 257)), 4, &cancel,
            [&](UpscaleProgress progress) {
                if (progress.completedTiles >= 1 && progress.completedTiles < progress.totalTiles) {
                    cancelledAfterRealTile = true;
                    cancel.store(true, std::memory_order_relaxed);
                }
            }, m_realRoot->path());
    });
    QVERIFY(running.wait_for(std::chrono::seconds(30)) == std::future_status::ready);
    const auto result = running.get();
    QVERIFY(cancelledAfterRealTile);
    QVERIFY(result.cancelled);
    QVERIFY(!result.succeeded());
    QVERIFY(result.image.isNull());
    QVERIFY(elapsed.elapsed() < 30000);
    QTRY_COMPARE_WITH_TIMEOUT(childWorkers(), workersBefore, 5000);

    // A subsequent real request in the same process must acquire the released
    // permit and complete, not remain blocked by a cancelled worker/job.
    const QImage small = patternedSource(8, QSize(17, 13));
    const auto retried = std::async(std::launch::async, [&] {
        return upscaleImage(small, 2, nullptr, {}, m_realRoot->path());
    }).get();
    QVERIFY2(retried.succeeded(), qPrintable(retried.error));
    QCOMPARE(retried.image.size(), small.size() * 2);
    QTRY_COMPARE_WITH_TIMEOUT(childWorkers(), workersBefore, 5000);
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(SuperResolution, SuperResolutionTest)
#include "SuperResolutionTest.moc"
