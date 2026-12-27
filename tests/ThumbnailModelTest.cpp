// O1:缩略图解码瞬时失败(文件被锁/网络抖动/OOM)后,ThumbnailModel 须清在飞
// 登记并【定时自动】有限重试——旧行为是首次失败即永久空白、本会话再不请求。
// 用例只做一次初始 data() 请求,其余重试由模型内定时器驱动(不靠视图重绘),
// 以真实验证空闲视图上的自愈。
#include "ThumbnailModel.h"
#include "ThumbnailPixmapCache.h"

#include "janus/core/IImageSource.h"

#include <QtTest>
#include <QGuiApplication>
#include <QImage>
#include <QFile>
#include <QSemaphore>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QThread>
#include <QPixmap>
#include <QVariant>

#include <array>
#include <atomic>
#include <memory>

using namespace janus;

namespace {

struct CacheBackingProbe {
    static constexpr int Width = 12, Height = 8, Stride = Width * 4;
    static constexpr qint64 Bytes = Stride * Height;
    uchar* pixels = nullptr;
    QThread* ownerThread = QThread::currentThread();
    int releases = 0;
    bool releasedOnOwnerThread = true;

    ~CacheBackingProbe() { delete[] pixels; }
    CacheBackingProbe() = default;
    CacheBackingProbe(const CacheBackingProbe&) = delete;
    CacheBackingProbe& operator=(const CacheBackingProbe&) = delete;

    static void cleanup(void* pointer) {
        auto& probe = *static_cast<CacheBackingProbe*>(pointer);
        delete[] probe.pixels;
        probe.pixels = nullptr;
        ++probe.releases;
        probe.releasedOnOwnerThread &= QThread::currentThread() == probe.ownerThread;
    }
    QPixmap makePixmap() {
        pixels = new uchar[Bytes];
        QImage image(pixels, Width, Height, Stride, QImage::Format_RGB32, cleanup, this);
        image.fill(qRgb(31, 127, 223));
        // Windows/offscreen raster pixmaps share this RGB32 backing. The test
        // verifies identity and rejects conversion copies instead of skipping.
        return QPixmap::fromImage(image);
    }
};

class OkStream : public core::IImageStream {
public:
    QSize  size() const noexcept override { return {24, 24}; }
    QImage readFrame(int) override {
        QImage img(24, 24, QImage::Format_RGB32);
        img.fill(Qt::cyan);
        return img;
    }
};

// open() 恒失败并计数(worker 线程调用 → atomic)。
class CountingFailRegistry : public core::IImageSourceRegistry {
public:
    std::atomic<int> openCount{0};
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        openCount.fetch_add(1, std::memory_order_relaxed);
        return nullptr;
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("png")}; }
    QStringList sourceNames() const override { return {QStringLiteral("counting-fail")}; }
};

// 前 failFirst 次失败、之后成功:模拟瞬时故障后恢复。
class FlakyRegistry : public core::IImageSourceRegistry {
public:
    explicit FlakyRegistry(int failFirst) : m_failFirst(failFirst) {}
    std::atomic<int> openCount{0};
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        const int n = openCount.fetch_add(1, std::memory_order_relaxed);
        return (n < m_failFirst) ? nullptr
                                 : std::unique_ptr<core::IImageStream>(new OkStream);
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("png")}; }
    QStringList sourceNames() const override { return {QStringLiteral("flaky")}; }
private:
    int m_failFirst;
};

class WideStream : public core::IImageStream {
public:
    // Keep the scaled height nonzero: QSize::scaled(96, 96) rounds a 1000x10
    // source down to an empty target, which intentionally exercises the source
    // fallback instead of this test's rectangular cache-cost contract.
    QSize size() const noexcept override { return {1000, 100}; }
    QImage readFrame(int) override {
        QImage image(size(), QImage::Format_ARGB32);
        image.fill(Qt::cyan);
        return image;
    }
};

class WideRegistry : public core::IImageSourceRegistry {
public:
    std::atomic<int> openCount{0};
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        ++openCount;
        return std::make_unique<WideStream>();
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("png")}; }
    QStringList sourceNames() const override { return {QStringLiteral("wide")}; }
};

struct DecodeGate {
    QSemaphore entered;
    QSemaphore resume;
};

class GatedStream : public OkStream {
public:
    explicit GatedStream(std::shared_ptr<DecodeGate> gate) : m_gate(std::move(gate)) {}
    QImage readFrame(int frame) override {
        if (m_gate) {
            m_gate->entered.release();
            m_gate->resume.acquire();
        }
        return OkStream::readFrame(frame);
    }
private:
    std::shared_ptr<DecodeGate> m_gate;
};

class GatedRegistry : public core::IImageSourceRegistry {
public:
    std::shared_ptr<DecodeGate> gate = std::make_shared<DecodeGate>();
    std::atomic<int> openCount{0};
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        const int count = openCount.fetch_add(1);
        return std::make_unique<GatedStream>(count == 0 ? gate : nullptr);
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("png")}; }
    QStringList sourceNames() const override { return {QStringLiteral("gated")}; }
};

bool writeVersion(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate)
        && file.write(bytes) == bytes.size();
}

// 一轮完整重试序列的等待上限(初次 + 至多 kMaxThumbRetries-1 次定时重试 + 余量)。
int retryWindowMs() {
    return ui::ThumbnailModel::kMaxThumbRetries * ui::ThumbnailModel::kRetryDelayMs
         + 1000;
}

}  // namespace

class ThumbnailModelTest : public QObject {
    Q_OBJECT
private slots:
    void pixelBudgetUsesPhysicalDimensionsAndDprOnce() {
        ui::ThumbnailPixmapCache cache;
        QCOMPARE(cache.budgetBytes(), 64LL * 1024 * 1024);
        QPixmap rectangle(200, 40);
        rectangle.fill(Qt::cyan);
        rectangle.setDevicePixelRatio(2.0);
        const qint64 expected = 200LL * 40 * rectangle.depth() / 8;
        QVERIFY(cache.insert(QStringLiteral("wide"), rectangle));
        QCOMPARE(cache.pixelBytes(), expected);
        QCOMPARE(cache.peek(QStringLiteral("wide"))->devicePixelRatio(), 2.0);
        QCOMPARE(cache.peek(QStringLiteral("wide"))->size(), QSize(200, 40));
        cache.clear();
        QCOMPARE(cache.size(), 0);
        QCOMPARE(cache.pixelBytes(), 0);
        // An external holder is independent of cache ownership after eviction.
        QVERIFY(!rectangle.isNull());
    }

    void clearReleasesLastReferencesBeforeReturnAndRemainsReusable() {
        // Callback state outlives every image/pixmap even on an early QVERIFY
        // return: cache and external holder are destroyed before probes.
        std::array<CacheBackingProbe, 4> probes;
        QPixmap external;
        ui::ThumbnailPixmapCache cache(3 * CacheBackingProbe::Bytes);
        for (int i = 0; i < 3; ++i) {
            const QPixmap pixmap = probes[size_t(i)].makePixmap();
            QVERIFY(!pixmap.isNull());
            QCOMPARE(pixmap.depth(), 32);
            QCOMPARE(probes[size_t(i)].releases, 0);
            QCOMPARE(pixmap.toImage().constBits(), probes[size_t(i)].pixels);
            QVERIFY(cache.insert(QString::number(i), pixmap));
            if (i == 2) external = pixmap;
        }
        // Only the cache holds the first two backing allocations now. Access
        // changes recency without making release order part of this contract.
        QVERIFY(cache.find(QStringLiteral("0")));
        QCOMPARE(cache.size(), 3);
        QCOMPARE(cache.pixelBytes(), 3 * CacheBackingProbe::Bytes);
        for (int i = 0; i < 3; ++i) QCOMPARE(probes[size_t(i)].releases, 0);

        cache.clear();
        QCOMPARE(cache.size(), 0);
        QCOMPARE(cache.pixelBytes(), 0);
        QCOMPARE(probes[0].releases, 1);
        QCOMPARE(probes[1].releases, 1);
        QVERIFY(probes[0].pixels == nullptr);
        QVERIFY(probes[1].pixels == nullptr);
        QCOMPARE(probes[2].releases, 0);
        QCOMPARE(external.toImage().constBits(), probes[2].pixels);
        QCOMPARE(external.toImage().pixel(0, 0), qRgb(31, 127, 223));

        cache.clear(); // No duplicate release and no change to another holder.
        QCOMPARE(probes[0].releases, 1);
        QCOMPARE(probes[1].releases, 1);
        QCOMPARE(probes[2].releases, 0);
        external = QPixmap();
        QCOMPARE(probes[2].releases, 1);
        QVERIFY(probes[2].pixels == nullptr);

        {
            const QPixmap pixmap = probes[3].makePixmap();
            QVERIFY(!pixmap.isNull());
            QCOMPARE(probes[3].releases, 0);
            QCOMPARE(pixmap.toImage().constBits(), probes[3].pixels);
            QVERIFY(cache.insert(QStringLiteral("0"), pixmap));
        }
        QVERIFY(cache.find(QStringLiteral("0")));
        QCOMPARE(cache.size(), 1);
        QCOMPARE(cache.pixelBytes(), CacheBackingProbe::Bytes);
        cache.clear();
        QCOMPARE(cache.size(), 0);
        QCOMPARE(cache.pixelBytes(), 0);
        QCOMPARE(probes[3].releases, 1);
        cache.clear();
        for (const auto& probe : probes) {
            QCOMPARE(probe.releases, 1);
            QVERIFY(probe.pixels == nullptr);
            QVERIFY(probe.releasedOnOwnerThread);
        }
    }

    void inventoryDoesNotPromoteEntriesAndReplacementUpdatesCost() {
        QPixmap small(10, 1);
        small.fill(Qt::red);
        const qint64 unit = ui::ThumbnailPixmapCache::pixelCost(small);
        ui::ThumbnailPixmapCache cache(3 * unit);
        for (const auto* key : {"a", "b", "c"})
            QVERIFY(cache.insert(QString::fromLatin1(key), small,
                                 ui::ThumbnailPixmapCache::Validation{{}, 1}));
        QVERIFY(cache.find(QStringLiteral("a"))); // b is now the true LRU.
        for (int poll = 0; poll < 20; ++poll) {
            QCOMPARE(cache.pixelBytes(), 3 * unit);
            QCOMPARE(cache.size(), 3);
            QVERIFY(cache.contains(QStringLiteral("b")));
            QVERIFY(cache.peek(QStringLiteral("b")));
            cache.markValidated(QStringLiteral("b"), quint64(poll + 2));
            QCOMPARE(cache.validation(QStringLiteral("b"))->generation, quint64(poll + 2));
        }
        QVERIFY(cache.insert(QStringLiteral("d"), small));
        QVERIFY(!cache.contains(QStringLiteral("b")));
        QVERIFY(!cache.validation(QStringLiteral("b")));
        QVERIFY(cache.contains(QStringLiteral("a")));

        QPixmap twice(20, 1);
        twice.fill(Qt::green);
        QVERIFY(cache.insert(QStringLiteral("a"), twice));
        QCOMPARE(cache.pixelBytes(), 3 * unit);
        QCOMPARE(cache.size(), 2);
        QVERIFY(!cache.contains(QStringLiteral("c")));
        QVERIFY(cache.contains(QStringLiteral("d")));

        QPixmap oversized(40, 1);
        oversized.fill(Qt::blue);
        QVERIFY(!cache.insert(QStringLiteral("a"), oversized));
        QVERIFY(!cache.contains(QStringLiteral("a"))); // Never retain an obsolete replacement.
        QCOMPARE(cache.pixelBytes(), unit);
        QVERIFY(!cache.insert(QStringLiteral("null"), QPixmap()));
        QCOMPARE(cache.size(), 1);
    }

    void defaultBudgetAndFilmstripEntryLimitAreBothEnforced() {
        ui::ThumbnailPixmapCache cache;
        QPixmap pixelBlock(512, 512);
        pixelBlock.fill(Qt::yellow);
        for (int i = 0; i < 80; ++i) {
            QVERIFY(cache.insert(QString::number(i), pixelBlock));
            QVERIFY(cache.pixelBytes() <= cache.budgetBytes());
        }
        QCOMPARE(cache.pixelBytes(), cache.budgetBytes());
        QCOMPARE(cache.size(), 64);
        QVERIFY(!cache.contains(QStringLiteral("15")));
        QVERIFY(cache.contains(QStringLiteral("16")));

        ui::ThumbnailPixmapCache filmstrip(ui::ThumbnailPixmapCache::kDefaultBudgetBytes, 512);
        QPixmap tiny(1, 1);
        tiny.fill(Qt::red);
        for (int i = 0; i < 513; ++i)
            QVERIFY(filmstrip.insert(QString::number(i), tiny));
        QCOMPARE(filmstrip.size(), 512);
        QVERIFY(!filmstrip.contains(QStringLiteral("0")));
        QVERIFY(filmstrip.contains(QStringLiteral("1")));
    }

    void actualAspectCostAndDirectoryClear() {
        WideRegistry reg;
        ui::ThumbnailModel model(&reg);
        model.setPaths({QStringLiteral("wide.png")});
        model.data(model.index(0), Qt::DecorationRole);
        QTRY_COMPARE(model.cachedThumbnailCountForTest(), 1);
        const QPixmap pixmap = model.data(model.index(0), Qt::DecorationRole).value<QPixmap>();
        QVERIFY(!pixmap.isNull());
        QVERIFY(pixmap.height() < pixmap.width());
        QCOMPARE(model.approxMemoryBytes(), ui::ThumbnailPixmapCache::pixelCost(pixmap));
        QVERIFY(model.approxMemoryBytes() < 96LL * 96 * 4);
        model.setPaths({QStringLiteral("other-directory/next.png")});
        QCOMPARE(model.approxMemoryBytes(), 0);
        QCOMPARE(model.cachedThumbnailCountForTest(), 0);
        // An unrelated or late signal cannot refill a new directory's cache.
        QImage late(8, 8, QImage::Format_ARGB32);
        late.fill(Qt::red);
        QVERIFY(QMetaObject::invokeMethod(&model, "onReady", Qt::DirectConnection,
                    Q_ARG(QString, QStringLiteral("wide.png")), Q_ARG(QImage, late)));
        QCOMPARE(model.approxMemoryBytes(), 0);
    }

    void sameDirectorySeedAndFullListRetainBoundedPixels() {
        FlakyRegistry reg(0);
        ui::ThumbnailModel model(&reg);
        const QStringList full{QStringLiteral("album/a.png"), QStringLiteral("album/b.png")};
        model.setPaths(full);
        model.data(model.index(0), Qt::DecorationRole);
        model.data(model.index(1), Qt::DecorationRole);
        QTRY_COMPARE(model.cachedThumbnailCountForTest(), 2);
        QTRY_VERIFY(!model.busy());
        const qint64 bytes = model.approxMemoryBytes();
        QCOMPARE(reg.openCount.load(), 2);

        for (int round = 0; round < 4; ++round) {
            model.setPaths({full.at(round % 2)});
            QVERIFY(!model.data(model.index(0), Qt::DecorationRole).value<QPixmap>().isNull());
            model.setPaths(full);
            QVERIFY(!model.data(model.index(0), Qt::DecorationRole).value<QPixmap>().isNull());
            QVERIFY(!model.data(model.index(1), Qt::DecorationRole).value<QPixmap>().isNull());
            QCOMPARE(model.cachedThumbnailCountForTest(), 2);
            QCOMPARE(model.approxMemoryBytes(), bytes);
            QCOMPARE(reg.openCount.load(), 2);
        }
        model.setPaths({full.first(), QStringLiteral("another-album/c.png")});
        QCOMPARE(model.approxMemoryBytes(), 0);
        model.data(model.index(0), Qt::DecorationRole);
        QTRY_COMPARE(model.cachedThumbnailCountForTest(), 1);
        model.setPaths({full.first()}); // A mixed source list has no stable directory identity.
        QCOMPARE(model.approxMemoryBytes(), 0);
        model.data(model.index(0), Qt::DecorationRole);
        QTRY_COMPARE(model.cachedThumbnailCountForTest(), 1);
        model.setPaths({});
        QCOMPARE(model.approxMemoryBytes(), 0);
        QCOMPARE(model.cachedThumbnailCountForTest(), 0);
    }

    void retainedEntryRevalidatesOnNextListGeneration() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("a.png"));
        QVERIFY(writeVersion(path, "old"));
        FlakyRegistry reg(0);
        ui::ThumbnailModel model(&reg);
        model.setPaths({path});
        model.data(model.index(0), Qt::DecorationRole);
        QTRY_COMPARE(model.cachedThumbnailCountForTest(), 1);
        QTRY_VERIFY(!model.busy());
        QVERIFY(writeVersion(path, "a-new-file-version"));
        model.setPaths({path}); // Identical list still denotes a new validation generation.
        QVERIFY(!model.data(model.index(0), Qt::DecorationRole).isValid());
        QCOMPARE(model.cachedThumbnailCountForTest(), 0);
        QTRY_COMPARE(reg.openCount.load(), 2);
        QTRY_COMPARE(model.cachedThumbnailCountForTest(), 1);
        model.setEdge(64);
        QCOMPARE(model.approxMemoryBytes(), 0);
    }

    void changedFileDuringDecodeCannotPopulateCache() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("a.png"));
        QVERIFY(writeVersion(path, "old"));
        GatedRegistry reg;
        ui::ThumbnailModel model(&reg);
        const auto releaseOnFailure = qScopeGuard([&] { reg.gate->resume.release(); });
        model.setPaths({path});
        model.data(model.index(0), Qt::DecorationRole);
        QVERIFY(reg.gate->entered.tryAcquire(1, 5000));
        QVERIFY(writeVersion(path, "a-new-file-version"));
        reg.gate->resume.release();
        QTRY_VERIFY(!model.busy());
        QCOMPARE(model.cachedThumbnailCountForTest(), 0);
        QCOMPARE(reg.openCount.load(), 1);
        model.data(model.index(0), Qt::DecorationRole);
        QTRY_COMPARE(model.cachedThumbnailCountForTest(), 1);
        QCOMPARE(reg.openCount.load(), 2);
    }

    void sameDirectoryListChangeStillCancelsOldRequests() {
        GatedRegistry reg;
        ui::ThumbnailModel model(&reg);
        const auto releaseOnFailure = qScopeGuard([&] { reg.gate->resume.release(); });
        const QStringList full{QStringLiteral("album/a.png"), QStringLiteral("album/b.png")};
        model.setPaths(full);
        model.data(model.index(0), Qt::DecorationRole);
        QVERIFY(reg.gate->entered.tryAcquire(1, 5000));
        model.setPaths({full.at(1)});
        reg.gate->resume.release();
        QTRY_VERIFY(!model.busy());
        QCOMPARE(model.cachedThumbnailCountForTest(), 0);
        model.setPaths(full);
        model.data(model.index(0), Qt::DecorationRole);
        QTRY_COMPARE(model.cachedThumbnailCountForTest(), 1);
        QCOMPARE(reg.openCount.load(), 2);
    }

    void filmstripKeepsExistingEntryCapWithSharedCache() {
        FlakyRegistry reg(0);
        ui::ThumbnailModel model(&reg);
        model.setEdge(8);
        QStringList paths;
        for (int i = 0; i < 513; ++i) paths.push_back(QStringLiteral("tiny-%1.png").arg(i));
        model.setPaths(paths);
        for (int row = 0; row < paths.size(); ++row)
            model.data(model.index(row), Qt::DecorationRole);
        QTRY_VERIFY_WITH_TIMEOUT(!model.busy(), 10000);
        QCOMPARE(reg.openCount.load(), 513);
        QCOMPARE(model.cachedThumbnailCountForTest(), 512);
        QCOMPARE(model.approxMemoryBytes(), 512LL * 8 * 8 * 4);
        model.clearPixmapCache();
        QCOMPARE(model.cachedThumbnailCountForTest(), 0);
        QCOMPARE(model.approxMemoryBytes(), 0);
    }

    void clearingAndShutdownReleasePixelsAndPreventRefill() {
        FlakyRegistry reg(0);
        ui::ThumbnailModel model(&reg);
        model.setPaths({QStringLiteral("ok.png")});
        model.data(model.index(0), Qt::DecorationRole);
        QTRY_COMPARE(model.cachedThumbnailCountForTest(), 1);
        model.clearPixmapCache();
        QCOMPARE(model.approxMemoryBytes(), 0);
        QCOMPARE(model.cachedThumbnailCountForTest(), 0);
        model.data(model.index(0), Qt::DecorationRole);
        QTRY_COMPARE(model.cachedThumbnailCountForTest(), 1);
        QTRY_VERIFY(!model.busy());
        const int previousOpens = reg.openCount.load();
        model.shutdown();
        QCOMPARE(model.approxMemoryBytes(), 0);
        QVERIFY(!model.busy());
        QVERIFY(!model.data(model.index(0), Qt::DecorationRole).isValid());
        QCOMPARE(reg.openCount.load(), previousOpens);
    }

    // 持续失败:一次初始请求后,定时器自动把 open 驱动到恰 kMaxThumbRetries 次
    // 即止损——空闲视图(不再调 data())也会重试,但不无限重解。
    void boundedRetryStopsAtCap() {
        CountingFailRegistry reg;
        ui::ThumbnailModel model(&reg);
        model.setPaths({QStringLiteral("bad.png")});
        QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
        QVERIFY(!model.data(model.index(0), ui::ThumbnailModel::FailedRole).toBool());
        model.data(model.index(0), Qt::DecorationRole);   // 仅一次初始请求
        QTest::qWait(retryWindowMs());
        QCOMPARE(reg.openCount.load(), ui::ThumbnailModel::kMaxThumbRetries);
        // B3-09:试满后这一格报「无法解码」,并通知视图重画。
        QVERIFY(model.data(model.index(0), ui::ThumbnailModel::FailedRole).toBool());
        bool failedNotified = false;
        for (const auto& args : changed)
            failedNotified = failedNotified
                || args.at(2).value<QList<int>>().contains(ui::ThumbnailModel::FailedRole);
        QVERIFY(failedNotified);
        // 再等一轮:确认止损后不再有定时器继续重解。
        QTest::qWait(retryWindowMs());
        QCOMPARE(reg.openCount.load(), ui::ThumbnailModel::kMaxThumbRetries);
    }

    // 瞬时失败后自动恢复:失败次数 < 上限,定时重试内成功交付缩略图(非永久空白)。
    void transientFailureRecoversWithinCap() {
        FlakyRegistry reg(ui::ThumbnailModel::kMaxThumbRetries - 1);
        ui::ThumbnailModel model(&reg);
        model.setPaths({QStringLiteral("flaky.png")});
        model.data(model.index(0), Qt::DecorationRole);   // 仅一次初始请求
        QTest::qWait(retryWindowMs());
        const QPixmap pm =
            model.data(model.index(0), Qt::DecorationRole).value<QPixmap>();
        QVERIFY(!pm.isNull());   // 自动重试后成功交付
    }

    // 换目录(setPaths)重置失败预算:耗尽预算的路径切走再切回后可再解满额。
    void setPathsResetsFailBudget() {
        CountingFailRegistry reg;
        ui::ThumbnailModel model(&reg);
        model.setPaths({QStringLiteral("bad.png")});
        model.data(model.index(0), Qt::DecorationRole);
        QTest::qWait(retryWindowMs());
        QCOMPARE(reg.openCount.load(), ui::ThumbnailModel::kMaxThumbRetries);

        model.setPaths({QStringLiteral("other.png")});   // 切走
        model.setPaths({QStringLiteral("bad.png")});      // 切回:预算应已清
        model.data(model.index(0), Qt::DecorationRole);
        QTest::qWait(retryWindowMs());
        QCOMPARE(reg.openCount.load(), 2 * ui::ThumbnailModel::kMaxThumbRetries);
    }

    void retainPathWindowCancelsScrolledPastRowsAndAllowsReRequest() {
        FlakyRegistry reg(0);
        ui::ThumbnailModel model(&reg);
        QStringList paths;
        for (int i = 0; i < 10; ++i)
            paths << QStringLiteral("strip-%1.png").arg(i);
        model.setPaths(paths);
        model.deferDispatch(150);

        for (int i = 0; i < 10; ++i)
            (void)model.data(model.index(i), Qt::DecorationRole);
        QVERIFY(model.busy());
        QCOMPARE(reg.openCount.load(), 0);

        // Negative boundary inputs are safe no-ops.
        model.retainPathWindow(-1, 2);
        model.retainPathWindow(5, -1);

        // Trimming to rows [8..9] cancels scrolled-past rows [0..7] before worker submission.
        model.retainPathWindow(9, 1);
        model.deferDispatch(0);
        QTRY_VERIFY(!model.busy());
        QCOMPARE(reg.openCount.load(), 2);
        QVERIFY(!model.data(model.index(8), Qt::DecorationRole).value<QPixmap>().isNull());
        QVERIFY(!model.data(model.index(9), Qt::DecorationRole).value<QPixmap>().isNull());

        // Scrolling back to row 0 must re-request cleanly because m_requested was pruned.
        (void)model.data(model.index(0), Qt::DecorationRole);
        QTRY_VERIFY(!model.data(model.index(0), Qt::DecorationRole).value<QPixmap>().isNull());
        QCOMPARE(reg.openCount.load(), 3);
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(ThumbnailModel) {
    QGuiApplication app(argc, argv);
    ThumbnailModelTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "ThumbnailModelTest.moc"
