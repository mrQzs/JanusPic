#include "janus/core/FrameCache.h"
#include <QtTest>
#include <QFileInfo>
#include <atomic>
#include <barrier>
#include <thread>
#include <vector>

using namespace janus::core;
namespace {
QImage pixels(QColor color = Qt::red, QSize size = {64, 64}) {
    QImage image(size, QImage::Format_ARGB32);
    image.fill(color);
    return image;
}
FrameEntry backed(const std::shared_ptr<const ExactImageBacking>& owner) {
    FrameEntry entry;
    entry.preview = pixels(Qt::cyan, {16, 16});
    entry.backing = owner;
    entry.fullSize = owner->descriptor().size;
    entry.downscaled = true;
    return entry;
}
}
class FrameCacheStorageTest : public QObject {
    Q_OBJECT
private slots:
    void compareExchangeRejectsOldIdentityAndEpoch() {
        FrameCache cache;
        cache.put("frame", pixels());
        const auto old = cache.token("frame");
        auto replacement = cache.entry("frame");
        replacement.image = pixels(Qt::green);
        QCOMPARE(cache.compareExchange("frame", old, replacement), FrameCache::Exchange::Stored);
        QCOMPARE(cache.token("frame").identity, old.identity);
        QVERIFY(cache.token("frame").storageEpoch > old.storageEpoch);
        QCOMPARE(cache.compareExchange("frame", old, replacement), FrameCache::Exchange::Stale);
        const auto released = cache.token("frame");
        cache.put("frame", pixels(Qt::blue)); // Same dimensions, different accepted pixels.
        QCOMPARE(cache.compareExchange("frame", released, replacement), FrameCache::Exchange::Stale);
        QCOMPARE(cache.get("frame").pixelColor(0, 0), QColor(Qt::blue));
        const auto missing = cache.token("missing");
        cache.put("unrelated", pixels());
        QCOMPARE(cache.compareExchange("missing", missing, replacement), FrameCache::Exchange::Stored);
        const auto absent = cache.token("removed");
        cache.put("removed", pixels());
        cache.remove("removed");
        QCOMPARE(cache.compareExchange("removed", absent, replacement), FrameCache::Exchange::Stale);
    }
    void concurrentWritersHaveOnlyOneWinner() {
        FrameCache cache;
        cache.put("frame", pixels());
        const auto token = cache.token("frame");
        std::atomic_int winners = 0;
        std::barrier ready(8);
        std::vector<std::thread> threads;
        for (int i = 0; i < 8; ++i) threads.emplace_back([&, i] {
            FrameEntry entry;
            entry.image = pixels(QColor(i, 20, 30));
            ready.arrive_and_wait();
            if (cache.compareExchange("frame", token, entry) == FrameCache::Exchange::Stored) ++winners;
        });
        for (auto& thread : threads) thread.join();
        QCOMPARE(winners.load(), 1);
        QCOMPARE(cache.token("frame").storageEpoch, token.storageEpoch + 1);
    }
    void rejectedCostsKeepOriginal() {
        FrameCache cache(64 * 1024, 128 * 1024); // Total can be smaller than maxEntry.
        cache.put("frame", pixels());
        const auto token = cache.token("frame");
        FrameEntry huge;
        huge.image = pixels(Qt::blue, {200, 100});
        QCOMPARE(cache.compareExchange("frame", token, huge), FrameCache::Exchange::Rejected);
        cache.put("frame", huge);
        QCOMPARE(cache.get("frame").pixelColor(0, 0), QColor(Qt::red));
        huge.image = pixels();
        huge.retainedBytes = std::numeric_limits<qint64>::max();
        QCOMPARE(cache.compareExchange("frame", token, huge), FrameCache::Exchange::Rejected);
        huge.retainedBytes = -1;
        QCOMPARE(cache.compareExchange("frame", token, huge), FrameCache::Exchange::Rejected);
        QVERIFY(cache.matches("frame", token));
        FrameCache enormous(std::numeric_limits<qint64>::max(), std::numeric_limits<qint64>::max());
        QCOMPARE(enormous.budgetBytes(), qint64(std::numeric_limits<int>::max()) * 1024);
        enormous.put("frame", pixels());
        QVERIFY(enormous.contains("frame"));
    }
    void backingBudgetDeduplicatesOwnersAndPreservesEntry() {
        auto first = ExactImageBacking::create(pixels());
        auto second = ExactImageBacking::create(pixels(Qt::blue));
        QVERIFY(first.succeeded()); QVERIFY(second.succeeded());
        FrameCache cache;
        cache.setBackingBudget(first.backing->storedBytes());
        cache.put("one", backed(first.backing));
        cache.put("two", backed(first.backing));
        QVERIFY(cache.contains("one")); QVERIFY(cache.contains("two"));
        QCOMPARE(cache.backingUsedBytes(), first.backing->storedBytes());
        const auto token = cache.token("two");
        QCOMPARE(cache.compareExchange("two", token, backed(second.backing)), FrameCache::Exchange::Rejected);
        QCOMPARE(cache.entry("two").backing, first.backing);
        cache.remove("one");
        QCOMPARE(cache.compareExchange("two", token, backed(second.backing)), FrameCache::Exchange::Stored);
        QCOMPARE(cache.backingUsedBytes(), second.backing->storedBytes());
    }
    void backingOnlyEntriesHaveDisplayAndLeaseLifetime() {
        FrameCache cache;
        auto created = ExactImageBacking::create(pixels());
        QVERIFY(created.succeeded());
        const QString file = created.backing->filePath();
        cache.put("frame", backed(created.backing));
        created = {};
        QVERIFY(cache.contains("frame"));
        QVERIFY(cache.entry("frame").image.isNull());
        QVERIFY(!cache.get("frame").isNull());
        auto lease = cache.entry("frame");
        cache.clear();
        QVERIFY(QFileInfo::exists(file));
        QCOMPARE(lease.backing->materialize().image.pixelColor(0, 0), QColor(Qt::red));
        lease = {};
        QVERIFY(!QFileInfo::exists(file));
        FrameEntry noDisplay;
        noDisplay.backing = ExactImageBacking::create(pixels()).backing;
        cache.put("invalid", noDisplay);
        QVERIFY(!cache.contains("invalid")); // Never a contains/image-null loading deadlock.
    }
    void diskAccountingDoesNotReorderLru() {
        FrameCache cache(32 * 1024, 32 * 1024);
        cache.put("a", pixels()); cache.put("b", pixels());
        QVERIFY(!cache.get("a").isNull());
        QCOMPARE(cache.backingUsedBytes(), 0);
        cache.put("c", pixels());
        QVERIFY(cache.contains("a")); QVERIFY(cache.contains("c"));
        QVERIFY(!cache.contains("b"));
    }
    void lruEvictionOfUnrelatedEntryPreservesConcurrentAbsentTokens() {
        // Each 64x64 ARGB32 frame is 16 KiB; 32 KiB holds 2 entries.
        FrameCache cache(32 * 1024, 32 * 1024);
        cache.put("nav-00", pixels(Qt::red));
        cache.put("nav-01", pixels(Qt::green));

        // Concurrent foreground ("nav-02") and prefetch ("nav-03") both capture absent tokens
        // while the cache is full.
        const auto tok02 = cache.token("nav-02");
        const auto tok03 = cache.token("nav-03");
        FrameEntry entry02; entry02.image = pixels(Qt::blue);
        FrameEntry entry03; entry03.image = pixels(Qt::yellow);

        // Foreground finishes first, evicting "nav-00"; prefetch for "nav-03" must still store.
        QCOMPARE(cache.compareExchange("nav-02", tok02, entry02), FrameCache::Exchange::Stored);
        QVERIFY(!cache.contains("nav-00"));
        QCOMPARE(cache.compareExchange("nav-03", tok03, entry03), FrameCache::Exchange::Stored);
        QVERIFY(cache.contains("nav-03"));

        // Negative 1: if the SAME absent key was inserted and later LRU-evicted back to absence,
        // an older pre-insert absent token for that key must still be rejected as Stale.
        const auto staleTargetTok = cache.token("target");
        cache.put("target", pixels(Qt::magenta));
        cache.put("evictor-1", pixels(Qt::cyan));
        cache.put("evictor-2", pixels(Qt::white));
        QVERIFY(!cache.contains("target"));
        QCOMPARE(cache.compareExchange("target", staleTargetTok, entry02), FrameCache::Exchange::Stale);

        // Negative 2: removeByPrefix invalidates in-flight absent multi-page tokens for that file
        // without invalidating unrelated multi-page files.
        const auto pageTokDoc = cache.token("doc.tif\n#page:3");
        const auto pageTokOther = cache.token("other.tif\n#page:3");
        cache.removeByPrefix("doc.tif");
        QCOMPARE(cache.compareExchange("doc.tif\n#page:3", pageTokDoc, entry02), FrameCache::Exchange::Stale);
        QCOMPARE(cache.compareExchange("other.tif\n#page:3", pageTokOther, entry03), FrameCache::Exchange::Stored);

        // Negative 3: tombstone table cap rollover (>4096 distinct keys) safely advances floor
        // epoch without unbounded growth, rejecting pre-rollover stale tokens.
        const auto preRolloverTok = cache.token("ancient-absent");
        for (int i = 0; i < 4200; ++i) {
            cache.remove(QStringLiteral("roll-%1").arg(i));
        }
        QCOMPARE(cache.compareExchange("ancient-absent", preRolloverTok, entry02), FrameCache::Exchange::Stale);
        const auto postRolloverTok = cache.token("fresh-absent");
        QCOMPARE(cache.compareExchange("fresh-absent", postRolloverTok, entry02), FrameCache::Exchange::Stored);
    }
};
#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(FrameCacheStorage, FrameCacheStorageTest)
#include "FrameCacheStorageTest.moc"
