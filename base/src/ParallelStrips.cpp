#include "janus/base/ParallelStrips.h"

#include <QCoreApplication>
#include <QThread>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace janus::base {
namespace {

constexpr int kMaxPoolWorkers = 31;

thread_local bool t_inParallelStrip = false;

struct WorkBatch {
    StripRangeFn fn = nullptr;
    void* context = nullptr;
    int totalItems = 0;
    int numChunks = 1;

    void runChunk(int chunkIdx) const noexcept {
        const bool prev = t_inParallelStrip;
        t_inParallelStrip = true;
        const int base = totalItems / numChunks;
        const int rem  = totalItems % numChunks;
        const int b = chunkIdx * base + std::min(chunkIdx, rem);
        const int e = b + base + (chunkIdx < rem ? 1 : 0);
        if (b < e) fn(context, b, e);
        t_inParallelStrip = prev;
    }
};

struct alignas(64) WorkerSlot {
    std::mutex mtx;
    std::condition_variable cv;
    const WorkBatch* batch = nullptr;
    int chunkIdx = 0;
    bool hasWork = false;
    bool stop = false;
    std::thread thread;
};

struct FixedStripPool {
    std::mutex initMutex;
    std::atomic<bool> initialized{false};
    std::atomic<bool> shutdown{false};
    std::atomic<bool> busy{false};
    std::atomic<int> pendingWorkers{0};
    std::mutex doneMutex;
    std::condition_variable doneCv;
    int workerCount = 0;
    std::array<WorkerSlot, kMaxPoolWorkers> workerSlots{};

    void ensureInitialized() {
        if (initialized.load(std::memory_order_acquire) ||
            shutdown.load(std::memory_order_acquire))
            return;
        std::scoped_lock lock(initMutex);
        if (initialized.load(std::memory_order_relaxed) ||
            shutdown.load(std::memory_order_relaxed))
            return;

        const int ideal = std::max(1, QThread::idealThreadCount());
        workerCount = std::clamp(ideal - 1, 1, kMaxPoolWorkers);
        for (int i = 0; i < workerCount; ++i) {
            WorkerSlot* slot = &workerSlots[static_cast<size_t>(i)];
            slot->thread = std::thread([this, slot]() noexcept {
                for (;;) {
                    const WorkBatch* job = nullptr;
                    int myChunk = 0;
                    {
                        std::unique_lock lk(slot->mtx);
                        slot->cv.wait(lk, [slot] { return slot->hasWork || slot->stop; });
                        if (slot->stop && !slot->hasWork) break;
                        job = slot->batch;
                        myChunk = slot->chunkIdx;
                        slot->batch = nullptr;
                        slot->hasWork = false;
                    }
                    if (job) {
                        job->runChunk(myChunk);
                        // `job` (caller stack) is never touched after runChunk returns;
                        // completion signaling uses persistent pool-owned synchronization.
                        if (this->pendingWorkers.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                            std::scoped_lock dlk(this->doneMutex);
                            this->doneCv.notify_one();
                        }
                    }
                }
            });
        }
        initialized.store(true, std::memory_order_release);

        if (QCoreApplication::instance()) {
            qAddPostRoutine([] {
                FixedStripPool& p = instance();
                p.stopAll();
            });
        }
    }

    void stopAll() noexcept {
        std::scoped_lock lock(initMutex);
        if (shutdown.exchange(true, std::memory_order_acq_rel))
            return;
        if (!initialized.load(std::memory_order_acquire))
            return;
        while (busy.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        for (int i = 0; i < workerCount; ++i) {
            WorkerSlot& slot = workerSlots[static_cast<size_t>(i)];
            {
                std::scoped_lock lk(slot.mtx);
                slot.stop = true;
            }
            slot.cv.notify_one();
        }
        for (int i = 0; i < workerCount; ++i) {
            WorkerSlot& slot = workerSlots[static_cast<size_t>(i)];
            if (slot.thread.joinable())
                slot.thread.join();
        }
    }

    static FixedStripPool& instance() noexcept {
        // Intentional heap singleton: avoids Windows PE Loader Lock deadlock on
        // static destruction in QTEST_APPLESS_MAIN binaries without QCoreApplication,
        // while joining cleanly via qAddPostRoutine in all QCoreApplication hosts.
        static FixedStripPool* s = new FixedStripPool();
        return *s;
    }
};

}  // namespace

void parallelForStripsRaw(int totalItems,
                          int maxChunks,
                          int minGrainSize,
                          StripRangeFn fn,
                          void* context) noexcept {
    if (totalItems <= 0 || !fn) return;
    const int safeMinGrain = std::max(1, minGrainSize);
    if (t_inParallelStrip || maxChunks <= 1 || totalItems <= safeMinGrain) {
        fn(context, 0, totalItems);
        return;
    }

    const int maxPossibleChunks = totalItems / safeMinGrain;
    int k = std::clamp(std::min(maxChunks, maxPossibleChunks), 1, kMaxPoolWorkers + 1);
    if (k <= 1) {
        fn(context, 0, totalItems);
        return;
    }

    FixedStripPool& pool = FixedStripPool::instance();
    pool.ensureInitialized();

    if (!pool.shutdown.load(std::memory_order_acquire) &&
        pool.initialized.load(std::memory_order_acquire) &&
        !pool.busy.exchange(true, std::memory_order_acq_rel)) {
        const int activeChunks = std::min(k, pool.workerCount + 1);
        if (activeChunks <= 1) {
            pool.busy.store(false, std::memory_order_release);
            fn(context, 0, totalItems);
            return;
        }

        const int spawnCount = activeChunks - 1;
        WorkBatch batch;
        batch.fn = fn;
        batch.context = context;
        batch.totalItems = totalItems;
        batch.numChunks = activeChunks;
        pool.pendingWorkers.store(spawnCount, std::memory_order_relaxed);

        // Always wake the first [0 .. spawnCount-1] slots so P-core affinity
        // and L1/L2 caches stay hot across back-to-back multi-pass filters!
        for (int i = 0; i < spawnCount; ++i) {
            WorkerSlot& slot = pool.workerSlots[static_cast<size_t>(i)];
            {
                std::scoped_lock lk(slot.mtx);
                slot.batch = &batch;
                slot.chunkIdx = i;
                slot.hasWork = true;
            }
            slot.cv.notify_one();
        }

        // Calling thread executes the final chunk directly.
        batch.runChunk(spawnCount);

        if (pool.pendingWorkers.load(std::memory_order_acquire) > 0) {
            std::unique_lock dlk(pool.doneMutex);
            pool.doneCv.wait(dlk, [&pool] {
                return pool.pendingWorkers.load(std::memory_order_acquire) == 0;
            });
        }

        pool.busy.store(false, std::memory_order_release);
        return;
    }

    // Fallback when two outer threads invoke parallelForStrips concurrently:
    // spawn bounded ephemeral threads so neither outer caller blocks or starves.
    const int fallbackChunks = std::min(k, 8);
    if (fallbackChunks <= 1) {
        fn(context, 0, totalItems);
        return;
    }
    WorkBatch batch;
    batch.fn = fn;
    batch.context = context;
    batch.totalItems = totalItems;
    batch.numChunks = fallbackChunks;
    std::vector<std::thread> fallbackThreads;
    fallbackThreads.reserve(static_cast<size_t>(fallbackChunks - 1));
    for (int i = 0; i < fallbackChunks - 1; ++i) {
        fallbackThreads.emplace_back([&batch, i]() noexcept { batch.runChunk(i); });
    }
    batch.runChunk(fallbackChunks - 1);
    for (auto& t : fallbackThreads) {
        if (t.joinable()) t.join();
    }
}

}  // namespace janus::base
