// R1/T4.4(规划R1):ThumbnailLoader 代际守卫——clearPending() 只能丢弃
// 排队未启动的任务,在跑任务完成后仍会 emit ready:换目录瞬间旧目录的
// 缩略图可能回投到新目录网格(DocumentSession/BrowseModel 均有代际防护,
// 此处此前缺位)。

#include "ThumbnailLoader.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"
#ifdef Q_OS_WIN
#include "janus/core/SystemThumbnailer.h"
#endif

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QElapsedTimer>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>

#include <atomic>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace janus;

namespace {

class SlowThumbStream : public core::IImageStream {
public:
    QSize  size() const noexcept override { return {32, 32}; }
    QImage readFrame(int) override {
        QThread::msleep(60);
        QImage img(32, 32, QImage::Format_RGB32);
        img.fill(Qt::yellow);
        return img;
    }
};

class SlowThumbRegistry : public core::IImageSourceRegistry {
public:
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        return std::make_unique<SlowThumbStream>();
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("png")}; }
    QStringList sourceNames() const override { return {QStringLiteral("slow-thumb")}; }
};

// open() 恒失败:验证失败路径必发 failed(不发 ready)。
class FailingThumbRegistry : public core::IImageSourceRegistry {
public:
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        return nullptr;   // 打不开(文件锁/损坏/瞬时故障)
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("png")}; }
    QStringList sourceNames() const override { return {QStringLiteral("failing-thumb")}; }
};

class ThrowingThumbStream : public core::IImageStream {
public:
    QSize size() const noexcept override { return {32, 32}; }
    QImage readFrame(int) override { throw std::runtime_error("decode failed"); }
};

class ThrowingThumbRegistry : public core::IImageSourceRegistry {
public:
    explicit ThrowingThumbRegistry(bool throwOnOpen) : m_throwOnOpen(throwOnOpen) {}
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        if (m_throwOnOpen) throw std::runtime_error("open failed");
        return std::make_unique<ThrowingThumbStream>();
    }
    QStringList supportedExtensions() const override { return {}; }
    QStringList sourceNames() const override { return {QStringLiteral("throwing-thumb")}; }
private:
    bool m_throwOnOpen = false;
};

class HugeFallbackStream : public core::IImageStream {
public:
    explicit HugeFallbackStream(std::atomic<bool>* decoded) : m_decoded(decoded) {}
    QSize size() const noexcept override { return {12000, 9000}; }
    QImage readFrame(int) override {
        m_decoded->store(true);
        return QImage(1, 1, QImage::Format_RGB32);
    }
private:
    std::atomic<bool>* m_decoded;
};

class HugeFallbackRegistry : public core::IImageSourceRegistry {
public:
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        return std::make_unique<HugeFallbackStream>(&decoded);
    }
    QStringList supportedExtensions() const override { return {}; }
    QStringList sourceNames() const override { return {}; }
    std::atomic<bool> decoded{false};
};

struct ControlledStats {
    std::atomic<int> opened{0}, decoded{0}, releasedImages{0};
    QSemaphore enteredOpen, enteredRead, releaseOpen, releaseRead;
    bool blockFirstOpen = false;
    bool blockFirstRead = false;
};

class ControlledStream : public core::IImageStream {
public:
    ControlledStream(ControlledStats* stats, int ordinal) : m_stats(stats), m_ordinal(ordinal) {}
    QSize size() const noexcept override { return {32, 32}; }
    QImage readFrame(int) override {
        m_stats->decoded.fetch_add(1);
        m_stats->enteredRead.release();
        if (m_stats->blockFirstRead && m_ordinal == 1) m_stats->releaseRead.acquire();
        struct Storage {
            ControlledStats* stats;
            alignas(4) uchar bytes[32 * 32 * 4];
        };
        auto* storage = new Storage{m_stats, {}};
        QImage image(storage->bytes, 32, 32, 32 * 4, QImage::Format_RGB32,
            [](void* context) {
                auto* storage = static_cast<Storage*>(context);
                storage->stats->releasedImages.fetch_add(1);
                delete storage;
            }, storage);
        image.fill(m_ordinal == 1 ? Qt::red : Qt::green);
        return image;
    }
private:
    ControlledStats* m_stats;
    int m_ordinal;
};

class ControlledRegistry : public core::IImageSourceRegistry {
public:
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        const int ordinal = stats.opened.fetch_add(1) + 1;
        stats.enteredOpen.release();
        if (stats.blockFirstOpen && ordinal == 1) stats.releaseOpen.acquire();
        return std::make_unique<ControlledStream>(&stats, ordinal);
    }
    QStringList supportedExtensions() const override { return {}; }
    QStringList sourceNames() const override { return {}; }
    ControlledStats stats;
};

class SaturatedPermits {
public:
    SaturatedPermits() {
        for (int i = 0; i < base::heavyWorkLimit(); ++i) {
            m_threads.emplace_back([this] {
                base::HeavyWorkPermit permit;
                m_started.release();
                m_release.acquire();
            });
        }
        m_started.acquire(base::heavyWorkLimit());
    }
    ~SaturatedPermits() { release(); }
    void release() {
        m_release.release(int(m_threads.size()));
        for (auto& thread : m_threads) thread.join();
        m_threads.clear();
    }
private:
    QSemaphore m_started, m_release;
    std::vector<std::thread> m_threads;
};

template<typename Predicate>
bool waitWithoutGuiEvents(Predicate predicate, int timeoutMs = 5000) {
    QElapsedTimer elapsed;
    elapsed.start();
    while (!predicate() && elapsed.elapsed() < timeoutMs) QThread::msleep(1);
    return predicate();
}

}  // namespace

class ThumbnailLoaderTest : public QObject {
    Q_OBJECT
private slots:
    // 换目录(clearPending)后,旧代在跑任务完成不得回投;新代请求正常。
    void staleGenerationDoesNotEmitAfterClear() {
        SlowThumbRegistry reg;
        ui::ThumbnailLoader loader(&reg);
        QSignalSpy spy(&loader, &ui::ThumbnailLoader::ready);
        QVERIFY(spy.isValid());

        loader.request(QStringLiteral("old/a.png"), 64);
        QTest::qWait(10);          // worker 已开跑(60ms 睡眠中)
        loader.clearPending();     // 换目录

        QTest::qWait(200);         // 越过旧任务完成点
        QCOMPARE(spy.count(), 0);  // 旧代不回投

        loader.request(QStringLiteral("new/b.png"), 64);
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
        QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("new/b.png"));
    }

    // R1/T2.6:真实源走解码级降采样且保比例(setScaledSize 不保比例,
    // 直传 edge×edge 会拉方——本用例钉纵横比)。
    void scaledDecodeKeepsAspectRatio() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = QDir(tmp.path()).absoluteFilePath(QStringLiteral("w.jpg"));
        {
            QImage img(1600, 1200, QImage::Format_RGB32);
            img.fill(Qt::darkGreen);
            QVERIFY(img.save(path, "JPG"));
        }
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                                     QStringLiteral("ThumbScaled"));
        core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        ui::ThumbnailLoader loader(ctx.imageSources());
        QSignalSpy spy(&loader, &ui::ThumbnailLoader::ready);
        loader.request(path, 64);
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
        const QImage thumb = spy.at(0).at(1).value<QImage>();
        QCOMPARE(thumb.size(), QSize(64, 48));   // 4:3 保持,不拉方
    }

    // 同代正常路径回归:请求→回投一次,尺寸按长边缩。
    void normalRequestEmitsScaledThumb() {
        SlowThumbRegistry reg;
        ui::ThumbnailLoader loader(&reg);
        QSignalSpy spy(&loader, &ui::ThumbnailLoader::ready);

        loader.request(QStringLiteral("c.png"), 16);
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
        const QImage thumb = spy.at(0).at(1).value<QImage>();
        QVERIFY(!thumb.isNull());
        QVERIFY(thumb.width() <= 16 && thumb.height() <= 16);
    }

    // O1:解码失败(open 返回空)必发 failed、不发 ready——否则模型无从得知
    // 失败、在飞登记永不清除,该格永久空白(本会话再不重试)。
    void failedDecodeEmitsFailedNotReady() {
        FailingThumbRegistry reg;
        ui::ThumbnailLoader loader(&reg);
        QSignalSpy readySpy(&loader, &ui::ThumbnailLoader::ready);
        QSignalSpy failedSpy(&loader, &ui::ThumbnailLoader::failed);
        QVERIFY(readySpy.isValid() && failedSpy.isValid());

        loader.request(QStringLiteral("locked.png"), 32);
        QTRY_COMPARE_WITH_TIMEOUT(failedSpy.count(), 1, 5000);
        QCOMPARE(failedSpy.at(0).at(0).toString(), QStringLiteral("locked.png"));
        QCOMPARE(readySpy.count(), 0);   // 失败不误发 ready
    }

    // 换目录后旧代失败回投同样丢弃(不误发 failed 到新代)。
    void staleGenerationDoesNotEmitFailed() {
        FailingThumbRegistry reg;
        ui::ThumbnailLoader loader(&reg);
        QSignalSpy failedSpy(&loader, &ui::ThumbnailLoader::failed);
        loader.request(QStringLiteral("old/x.png"), 32);
        loader.clearPending();          // 立即换目录:旧任务回投须按代际丢弃
        QTest::qWait(200);
        QCOMPARE(failedSpy.count(), 0);
    }

    void exceptionsBecomeFailedSignal() {
        for (const bool throwOnOpen : {true, false}) {
            ThrowingThumbRegistry reg(throwOnOpen);
            ui::ThumbnailLoader loader(&reg);
            QSignalSpy readySpy(&loader, &ui::ThumbnailLoader::ready);
            QSignalSpy failedSpy(&loader, &ui::ThumbnailLoader::failed);
            loader.request(throwOnOpen ? QStringLiteral("throw-open.png")
                                       : QStringLiteral("throw-read.png"), 32);
            QTRY_COMPARE_WITH_TIMEOUT(failedSpy.count(), 1, 5000);
            QCOMPARE(readySpy.count(), 0);
        }
    }

    void hugeDefaultScaledPathFailsBeforeFullDecode() {
        HugeFallbackRegistry reg;
        ui::ThumbnailLoader loader(&reg);
        QSignalSpy failedSpy(&loader, &ui::ThumbnailLoader::failed);
        loader.request(QStringLiteral("huge.unspecialized"), 64);
        QTRY_COMPARE_WITH_TIMEOUT(failedSpy.count(), 1, 5000);
        QVERIFY(!reg.decoded.load());
    }

#ifdef Q_OS_WIN
    // 普通注册表打不开但 Windows Shell 能提供真缩略图时，loader 应回投
    // Shell 结果，且仍受请求边长约束。
    void shellThumbnailFallbackAfterDecodeFailure() {
        const QString path = QStringLiteral(JANUS_TEST_FIXTURES) +
                              QStringLiteral("/video/gate.jpg");
        if (core::SystemThumbnailer::load(path, 64).isNull())
            QSKIP("Windows Shell thumbnail pipeline unavailable in this session");
        FailingThumbRegistry reg;
        ui::ThumbnailLoader loader(&reg);
        QSignalSpy readySpy(&loader, &ui::ThumbnailLoader::ready);
        QSignalSpy failedSpy(&loader, &ui::ThumbnailLoader::failed);
        loader.request(path, 64);
        QTRY_COMPARE_WITH_TIMEOUT(readySpy.count(), 1, 5000);
        QCOMPARE(failedSpy.count(), 0);
        const QImage image = readySpy.at(0).at(1).value<QImage>();
        QVERIFY(!image.isNull());
        QVERIFY(image.width() <= 64 && image.height() <= 64);
    }
#endif

    void cancelledQueueAndPermitWaitNeverOpenFiles() {
        SaturatedPermits permits;
        ControlledRegistry registry;
        ui::ThumbnailLoader loader(&registry);
        QSignalSpy ready(&loader, &ui::ThumbnailLoader::ready);
        QSignalSpy failed(&loader, &ui::ThumbnailLoader::failed);
        for (int i = 0; i < base::heavyWorkLimit() + 8; ++i)
            loader.request(QStringLiteral("old/%1.png").arg(i), 32);
        QTRY_COMPARE(loader.workState().activeTasks, qint64(base::heavyWorkLimit()));
        QVERIFY(loader.workState().queuedTasks > 0);

        loader.clearPending();
        // The process permits remain held. A plain blocking permit would never
        // reach idle here; cancellation must leave the quota wait by itself.
        QTRY_VERIFY_WITH_TIMEOUT(!loader.busy(), 5000);
        QCOMPARE(registry.stats.opened.load(), 0);
        QCOMPARE(ready.count(), 0);
        QCOMPARE(failed.count(), 0);

        permits.release();
        loader.request(QStringLiteral("new/current.png"), 32);
        QTRY_COMPARE(ready.count(), 1);
        QCOMPARE(registry.stats.opened.load(), 1);
    }

    void cancellationAfterOpenSkipsDecode() {
        ControlledRegistry registry;
        registry.stats.blockFirstOpen = true;
        ui::ThumbnailLoader loader(&registry);
        const auto release = qScopeGuard([&] { registry.stats.releaseOpen.release(); });
        QSignalSpy ready(&loader, &ui::ThumbnailLoader::ready);
        QSignalSpy failed(&loader, &ui::ThumbnailLoader::failed);
        loader.request(QStringLiteral("old.png"), 32);
        QVERIFY(registry.stats.enteredOpen.tryAcquire(1, 5000));
        loader.clearPending();
        QVERIFY(loader.busy()); // open is genuinely still inside the codec.
        registry.stats.releaseOpen.release();
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(registry.stats.decoded.load(), 0);
        QCOMPARE(ready.count(), 0);
        QCOMPARE(failed.count(), 0);
    }

    void demandChangeCancelsQuotaWaitAndQueueButPreservesWantedRequest() {
        SaturatedPermits permits;
        ControlledRegistry registry;
        ui::ThumbnailLoader loader(&registry);
        QSignalSpy ready(&loader, &ui::ThumbnailLoader::ready);
        QSignalSpy failed(&loader, &ui::ThumbnailLoader::failed);
        for (int i = 0; i < base::heavyWorkLimit() + 8; ++i)
            loader.request(QStringLiteral("obsolete/%1.png").arg(i), 32);
        const QString wanted = QStringLiteral("current.png");
        loader.request(wanted, 32);
        QTRY_COMPARE(loader.workState().activeTasks, qint64(base::heavyWorkLimit()));
        QVERIFY(loader.workState().queuedTasks > 0);

        loader.retainRequests(QSet<QString>{wanted});
        // Obsolete workers leave the held global quota and queued requests
        // skip IO; the surviving request can now wait for the same quota.
        QTRY_COMPARE(loader.workState().queuedTasks, qint64(0));
        QTRY_COMPARE(loader.workState().activeTasks, qint64(1));
        QCOMPARE(registry.stats.opened.load(), 0);
        permits.release();
        QTRY_COMPARE(ready.count(), 1);
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(ready.at(0).at(0).toString(), wanted);
        QCOMPARE(registry.stats.opened.load(), 1);
        QCOMPARE(failed.count(), 0);
    }

    void demandChangeReleasesOnlyObsoletePostedImages() {
        ControlledRegistry registry;
        ui::ThumbnailLoader loader(&registry);
        QSignalSpy ready(&loader, &ui::ThumbnailLoader::ready);
        const int limit = base::heavyWorkLimit();
        if (limit < 2) QSKIP("This case requires two simultaneous posted images");
        const QString wanted = QStringLiteral("posted/0.png");
        for (int i = 0; i < limit; ++i)
            loader.request(QStringLiteral("posted/%1.png").arg(i), 32);
        QVERIFY(waitWithoutGuiEvents([&] { return loader.workState().pendingDeliveries == limit; }));
        loader.retainRequests(QSet<QString>{wanted});
        QCOMPARE(loader.workState().pendingDeliveries, qint64(1));
        QCOMPARE(loader.workState().pendingDeliveryBytes, qint64(32 * 32 * 4));
        QCOMPARE(registry.stats.releasedImages.load(), limit - 1);
        QTRY_COMPARE(ready.count(), 1);
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(ready.at(0).at(0).toString(), wanted);
        QCOMPARE(registry.stats.opened.load(), limit);
        ready.clear();
        QCOMPARE(registry.stats.releasedImages.load(), limit);
    }

    void returningToCancelledPathCannotConsumeOldCompletion() {
        ControlledRegistry registry;
        registry.stats.blockFirstRead = true;
        ui::ThumbnailLoader loader(&registry);
        const auto release = qScopeGuard([&] { registry.stats.releaseRead.release(); });
        QSignalSpy ready(&loader, &ui::ThumbnailLoader::ready);
        const QString path = QStringLiteral("return.png");
        loader.request(path, 32);
        QVERIFY(registry.stats.enteredRead.tryAcquire(1, 5000));
        loader.retainRequests({});
        loader.request(path, 32);
        registry.stats.releaseRead.release();
        QTRY_COMPARE(ready.count(), 1);
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(ready.at(0).at(1).value<QImage>().pixelColor(0, 0), QColor(Qt::green));
        QCOMPARE(registry.stats.opened.load(), 2);
    }

    void changedSizeCannotPublishOrRemoveNewerSamePath() {
        ControlledRegistry registry;
        registry.stats.blockFirstRead = true;
        ui::ThumbnailLoader loader(&registry);
        const auto release = qScopeGuard([&] { registry.stats.releaseRead.release(); });
        QSignalSpy ready(&loader, &ui::ThumbnailLoader::ready);
        QSignalSpy failed(&loader, &ui::ThumbnailLoader::failed);
        loader.request(QStringLiteral("same.png"), 16);
        QVERIFY(registry.stats.enteredRead.tryAcquire(1, 5000));
        loader.request(QStringLiteral("same.png"), 24);
        // Complete the obsolete read while the replacement is still registered.
        registry.stats.releaseRead.release();
        QTRY_COMPARE(ready.count(), 1);
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(ready.at(0).at(1).value<QImage>().size(), QSize(24, 24));
        QCOMPARE(failed.count(), 0);
        QCOMPARE(registry.stats.opened.load(), 2);
    }

    void newGenerationSamePathSurvivesOldCompletion() {
        ControlledRegistry registry;
        registry.stats.blockFirstRead = true;
        ui::ThumbnailLoader loader(&registry);
        const auto release = qScopeGuard([&] { registry.stats.releaseRead.release(); });
        QSignalSpy ready(&loader, &ui::ThumbnailLoader::ready);
        loader.request(QStringLiteral("same.png"), 32);
        QVERIFY(registry.stats.enteredRead.tryAcquire(1, 5000));
        loader.clearPending();
        loader.request(QStringLiteral("same.png"), 32);
        registry.stats.releaseRead.release();
        QTRY_COMPARE(ready.count(), 1);
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(ready.at(0).at(1).value<QImage>().pixelColor(0, 0), QColor(Qt::green));
        QCOMPARE(registry.stats.opened.load(), 2);
    }

    void pendingDeliveryIsBoundedAndInvalidationReleasesBacking() {
        ControlledRegistry registry;
        ui::ThumbnailLoader loader(&registry);
        QSignalSpy ready(&loader, &ui::ThumbnailLoader::ready);
        const int limit = base::heavyWorkLimit();
        for (int i = 0; i < limit + 10; ++i)
            loader.request(QStringLiteral("queued/%1.png").arg(i), 32);
        // Deliberately do not pump the GUI. Queued result callbacks must retain
        // at most one credit's image per allowed decoder, not the whole folder.
        QVERIFY(waitWithoutGuiEvents([&] { return loader.workState().pendingDeliveries == limit; }));
        QCOMPARE(loader.workState().pendingDeliveryBytes, qint64(limit * 32 * 32 * 4));
        QCOMPARE(registry.stats.decoded.load(), limit);
        QCOMPARE(registry.stats.releasedImages.load(), 0);
        loader.clearPending();
        QCOMPARE(loader.workState().pendingDeliveryBytes, qint64(0));
        QCOMPARE(registry.stats.releasedImages.load(), limit);
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(ready.count(), 0);
        QCOMPARE(registry.stats.decoded.load(), limit);
    }

    void shutdownRemainsResponsiveUntilCodecAndBuffersDrain() {
        ControlledRegistry registry;
        registry.stats.blockFirstRead = true;
        ui::ThumbnailLoader loader(&registry);
        const auto release = qScopeGuard([&] { registry.stats.releaseRead.release(); });
        QSignalSpy ready(&loader, &ui::ThumbnailLoader::ready);
        QSignalSpy drained(&loader, &ui::ThumbnailLoader::drained);
        loader.request(QStringLiteral("running.png"), 32);
        QVERIFY(registry.stats.enteredRead.tryAcquire(1, 5000));
        loader.shutdown();
        QVERIFY(loader.busy());
        QCOMPARE(drained.count(), 0);
        bool responsive = false;
        QTimer::singleShot(0, &loader, [&] { responsive = true; });
        QTRY_VERIFY(responsive);
        loader.request(QStringLiteral("after-shutdown.png"), 32);
        registry.stats.releaseRead.release();
        QTRY_COMPARE(drained.count(), 1);
        QVERIFY(!loader.busy());
        QCOMPARE(loader.workState().workingImageBytes, qint64(0));
        QCOMPARE(loader.workState().pendingDeliveryBytes, qint64(0));
        QCOMPARE(registry.stats.opened.load(), 1);
        QCOMPARE(registry.stats.releasedImages.load(), 1);
        QCOMPARE(ready.count(), 0);
        loader.shutdown();
        QCOMPARE(drained.count(), 1);
    }

    void destructionReleasesPostedImageWithoutGuiDelivery() {
        ControlledRegistry registry;
        auto loader = std::make_unique<ui::ThumbnailLoader>(&registry);
        loader->request(QStringLiteral("posted.png"), 32);
        QVERIFY(waitWithoutGuiEvents([&] { return loader->workState().pendingDeliveries == 1; }));
        QCOMPARE(registry.stats.releasedImages.load(), 0);
        loader.reset();
        QCOMPARE(registry.stats.releasedImages.load(), 1);
        QCoreApplication::processEvents();
        QCOMPARE(registry.stats.releasedImages.load(), 1);
    }

    void reentrantShutdownDrainsAfterGuiImageIsReleased() {
        ControlledRegistry registry;
        ui::ThumbnailLoader loader(&registry);
        QSignalSpy drained(&loader, &ui::ThumbnailLoader::drained);
        bool heldDuringSignal = false;
        connect(&loader, &ui::ThumbnailLoader::ready, &loader,
            [&](const QString&, const QImage&) {
                loader.shutdown();
                heldDuringSignal = loader.busy()
                    && loader.workState().guiDeliveryBytes == 32 * 32 * 4
                    && registry.stats.releasedImages.load() == 0;
                QCOMPARE(drained.count(), 0);
            });
        loader.request(QStringLiteral("reentrant.png"), 32);
        QTRY_COMPARE(drained.count(), 1);
        QVERIFY(heldDuringSignal);
        QVERIFY(!loader.busy());
        QCOMPARE(registry.stats.releasedImages.load(), 1);
    }

    void receiverCanDeleteLoaderDuringReady() {
        ControlledRegistry registry;
        auto loader = std::make_unique<ui::ThumbnailLoader>(&registry);
        connect(loader.get(), &ui::ThumbnailLoader::ready, this,
                [&](const QString&, const QImage&) { loader.reset(); });
        loader->request(QStringLiteral("delete-on-ready.png"), 32);
        QTRY_VERIFY(!loader);
        QCOMPARE(registry.stats.releasedImages.load(), 1);
    }

    void deferredDispatchAvoidsWorkerSubmissionForCancelledBurst() {
        ControlledRegistry registry;
        ui::ThumbnailLoader loader(&registry);
        QSignalSpy ready(&loader, &ui::ThumbnailLoader::ready);

        loader.deferDispatch(120);
        loader.request(QStringLiteral("burst-0.png"), 32);
        loader.request(QStringLiteral("burst-1.png"), 32);
        loader.request(QStringLiteral("burst-2.png"), 32);
        QVERIFY(loader.busy());
        QCOMPARE(loader.workState().queuedTasks, qint64(3));
        QCOMPARE(registry.stats.opened.load(), 0);

        // Re-deferring and trimming obsolete requests before settleMs expires
        // must cancel them in O(1) without ever calling registry->open().
        loader.deferDispatch(60);
        loader.retainRequests({QStringLiteral("burst-2.png")});
        QCOMPARE(loader.workState().queuedTasks, qint64(1));
        QCOMPARE(registry.stats.opened.load(), 0);

        QTRY_COMPARE(ready.count(), 1);
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(ready.at(0).at(0).toString(), QStringLiteral("burst-2.png"));
        QCOMPARE(registry.stats.opened.load(), 1);
    }

    void dispatchGateHoldsWhileBlockedAndShutdownDrainsImmediately() {
        ControlledRegistry registry;
        ui::ThumbnailLoader loader(&registry);
        QSignalSpy ready(&loader, &ui::ThumbnailLoader::ready);
        QSignalSpy drained(&loader, &ui::ThumbnailLoader::drained);

        bool allowDispatch = false;
        loader.setDispatchGate([&] { return allowDispatch; });
        loader.request(QStringLiteral("gated-a.png"), 32);
        loader.request(QStringLiteral("gated-b.png"), 32);
        QTest::qWait(60);
        QCOMPARE(registry.stats.opened.load(), 0);
        QCOMPARE(ready.count(), 0);
        QVERIFY(loader.busy());

        allowDispatch = true;
        QTRY_COMPARE(ready.count(), 2);
        QTRY_VERIFY(!loader.busy());
        QCOMPARE(registry.stats.opened.load(), 2);

        // Negative/teardown path: shutdown while gated must emit drained() synchronously.
        allowDispatch = false;
        loader.request(QStringLiteral("gated-shutdown.png"), 32);
        QVERIFY(loader.busy());
        loader.shutdown();
        QCOMPARE(drained.count(), 1);
        QVERIFY(!loader.busy());
        QCOMPARE(registry.stats.opened.load(), 2);
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(ThumbnailLoader) {
    QCoreApplication app(argc, argv);
    ThumbnailLoaderTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "ThumbnailLoaderTest.moc"
