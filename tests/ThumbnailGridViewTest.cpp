#include "ThumbnailGridView.h"
#include "BrowseModel.h"

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/IImageSource.h"
#include "ThumbnailLoader.h"
#include "VideoThumbQueue.h"

#include <QtTest/QtTest>
#include <QDir>
#include <QImage>
#include <QFile>
#include <QHideEvent>
#include <QMutex>
#include <QMutexLocker>
#include <QPaintEvent>
#include <QScopeGuard>
#include <QSemaphore>
#include <QShowEvent>
#include <QScrollBar>
#include <QTemporaryDir>

using janus::ui::BrowseModel;
using janus::ui::ThumbnailGridView;

static void writePng(const QString& p, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32); img.fill(Qt::gray);
    QVERIFY2(img.save(p, "PNG"), qPrintable(p));
}

namespace {
class GatedGridStream : public janus::core::IImageStream {
public:
    GatedGridStream(QSemaphore* entered, QSemaphore* release)
        : m_entered(entered), m_release(release) {}
    QSize size() const noexcept override { return {32, 32}; }
    QImage readFrame(int) override {
        m_entered->release();
        m_release->acquire();
        QImage image(32, 32, QImage::Format_RGB32);
        image.fill(Qt::green);
        return image;
    }
private:
    QSemaphore* m_entered;
    QSemaphore* m_release;
};

class GatedGridRegistry : public janus::core::IImageSourceRegistry {
public:
    void registerSource(std::shared_ptr<janus::core::IImageSource>) override {}
    std::unique_ptr<janus::core::IImageStream> open(const QString& path) override {
        { QMutexLocker lock(&mutex); openedPaths.append(path); }
        return std::make_unique<GatedGridStream>(&entered, &release);
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("png")}; }
    QStringList sourceNames() const override { return {QStringLiteral("gated-grid")}; }
    QStringList opened() {
        QMutexLocker lock(&mutex);
        return openedPaths;
    }
    QSemaphore entered, release;
private:
    QMutex mutex;
    QStringList openedPaths;
};

class PaintRegionObserver : public QObject {
public:
    int partialPaints = 0;
    int fullPaints = 0;
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Paint) {
            // Equality after clipping is independent of the production
            // subtraction check. QRegion::contains(QRect) is only overlap.
            const QRegion viewport(static_cast<QWidget*>(watched)->rect());
            const QRegion painted = static_cast<QPaintEvent*>(event)->region().intersected(viewport);
            if (painted == viewport) ++fullPaints;
            else ++partialPaints;
        }
        return false;
    }
};
} // namespace

class ThumbnailGridViewTest : public QObject {
    Q_OBJECT
    janus::base::ConfigStore* m_cfg = nullptr;
    janus::core::CoreContext* m_ctx = nullptr;
    janus::ui::ThumbnailLoader* m_loader = nullptr;
private slots:
    void initTestCase() {
        // UiPerf caches this harness flag on first use. Enable it before any
        // component is constructed, so the full suite and isolated cases use
        // the same observation contract without enabling trace collection.
        qApp->setProperty("janus.perf.observe", true);
        m_cfg = new janus::base::ConfigStore(QStringLiteral("JanusPicTest"), QStringLiteral("Grid"));
        m_ctx = new janus::core::CoreContext(&janus::base::Logger::instance(), m_cfg);
        m_ctx->registerBuiltinImageSources();
        m_loader = new janus::ui::ThumbnailLoader(m_ctx->imageSources());
    }
    void cleanupTestCase() { delete m_loader; delete m_ctx; delete m_cfg; }

    void loaderMayBeDestroyedBeforeGrid() {
        auto* loader = new janus::ui::ThumbnailLoader(m_ctx->imageSources());
        auto* view = new ThumbnailGridView;
        view->setLoader(loader);
        delete loader;
        view->clearPixmapCache();
        view->setCellSize(260);
        delete view;
    }

    void videoFailureAndRetryMetadataRemainCurrentWhileHidden() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = QDir(tmp.path()).filePath(QStringLiteral("clip.mp4"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        BrowseModel model(m_ctx->imageSources());
        ThumbnailGridView view;
        view.setModel(&model);
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        // Explicit hide event avoids starting a Shell extractor for this
        // metadata-admission test; no video pixels are required.
        QHideEvent hidden;
        QCoreApplication::sendEvent(&view, &hidden);
        auto* queue = janus::ui::VideoThumbQueue::instance();
        QVERIFY(QMetaObject::invokeMethod(queue, "thumbFailed", Qt::DirectConnection,
                    Q_ARG(QString, path), Q_ARG(bool, false)));
        QVERIFY(view.isVideoFailedForTest(path));
        QVERIFY(QMetaObject::invokeMethod(queue, "retryEligible", Qt::DirectConnection,
                    Q_ARG(QString, path)));
        QVERIFY(!view.isVideoFailedForTest(path));
        QImage late(256, 256, QImage::Format_ARGB32);
        late.fill(Qt::red);
        QVERIFY(QMetaObject::invokeMethod(queue, "thumbReady", Qt::DirectConnection,
                    Q_ARG(QString, path), Q_ARG(QImage, late)));
        QCOMPARE(view.cachedThumbnailBytesForTest(), 0);
    }

    void videoQueueInvalidationResetsFailureAdmissionForReopen() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = QDir(tmp.path()).filePath(QStringLiteral("clip.mp4"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        BrowseModel model(m_ctx->imageSources());
        ThumbnailGridView view;
        view.setModel(&model);
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        auto* queue = janus::ui::VideoThumbQueue::instance();
        QVERIFY(QMetaObject::invokeMethod(queue, "thumbFailed", Qt::DirectConnection,
                    Q_ARG(QString, path), Q_ARG(bool, false)));
        QVERIFY(view.isVideoFailedForTest(path));

        // Switching to details hides the grid without resetting the shared
        // queue. Preserve its failure placeholder until retryEligible arrives.
        QHideEvent hidden;
        QCoreApplication::sendEvent(&view, &hidden);
        QVERIFY(view.isVideoFailedForTest(path));

        // Closing the persistent browser invalidates the queue, including its
        // retry timer. Its caller must also reset view-side failure admission;
        // otherwise no future repaint can request this path on reopen.
        queue->invalidate();
        view.resetVideoFailures();
        QVERIFY(!view.isVideoFailedForTest(path));
        QCOMPARE(view.cachedThumbnailBytesForTest(), 0);
        QShowEvent shown;
        QCoreApplication::sendEvent(&view, &shown);
        QImage recovered(16, 16, QImage::Format_ARGB32);
        recovered.fill(Qt::green);
        QVERIFY(QMetaObject::invokeMethod(queue, "thumbReady", Qt::DirectConnection,
                    Q_ARG(QString, path), Q_ARG(QImage, recovered)));
        QCOMPARE(view.cachedThumbnailCountForTest(), 1);
        QVERIFY(!view.isVideoFailedForTest(path));
    }

    void defaultBudgetAndSizeChangeDiscardOldPixels() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = QDir(tmp.path()).filePath(QStringLiteral("only.png"));
        writePng(path, 24, 24);
        BrowseModel model(m_ctx->imageSources());
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(600, 400);
        view.show();
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        QTRY_COMPARE(view.cachedThumbnailCountForTest(), 1);
        QCOMPARE(view.thumbnailBudgetBytesForTest(), 64LL * 1024 * 1024);
        QVERIFY(view.cachedThumbnailBytesForTest() > 0);

        view.setCellSize(260);
        QCOMPARE(view.cachedThumbnailCountForTest(), 0);
        QCOMPARE(view.cachedThumbnailBytesForTest(), 0);
        QImage obsolete(168, 168, QImage::Format_ARGB32);
        obsolete.fill(Qt::red);
        QVERIFY(QMetaObject::invokeMethod(m_loader, "ready", Qt::DirectConnection,
                    Q_ARG(QString, path), Q_ARG(QImage, obsolete)));
        QCOMPARE(view.cachedThumbnailCountForTest(), 0);
        view.viewport()->repaint();
        QTRY_COMPARE(view.cachedThumbnailCountForTest(), 1);
        QCOMPARE(view.cachedThumbnailBytesForTest(), 260LL * 260 * 4);
    }

    void hideDrainsPixelsAndRejectsLateResultsUntilReopened() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = QDir(tmp.path()).filePath(QStringLiteral("only.png"));
        writePng(path, 24, 24);
        BrowseModel model(m_ctx->imageSources());
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(600, 400);
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        for (int cycle = 0; cycle < 3; ++cycle) {
            view.show();
            QTRY_COMPARE(view.cachedThumbnailCountForTest(), 1);
            view.hide();
            QCOMPARE(view.cachedThumbnailBytesForTest(), 0);
            QCOMPARE(view.cachedThumbnailCountForTest(), 0);
            // The persistent browser and a final destruction can repeat a
            // clear while suspended. No hidden viewport update is needed;
            // showEvent must restart demand and draw fresh pixels instead.
            view.clearPixmapCache();
            view.clearPixmapCache();
            QImage late(168, 168, QImage::Format_ARGB32);
            late.fill(Qt::red);
            QVERIFY(QMetaObject::invokeMethod(m_loader, "ready", Qt::DirectConnection,
                        Q_ARG(QString, path), Q_ARG(QImage, late)));
            QTRY_VERIFY(!m_loader->busy());
            QCOMPARE(view.cachedThumbnailBytesForTest(), 0);
            QCOMPARE(view.cachedThumbnailCountForTest(), 0);
        }
    }

    void directoryChangeRejectsOldSourceResults() {
        QTemporaryDir before, after;
        QVERIFY(before.isValid());
        QVERIFY(after.isValid());
        const QString path = QDir(before.path()).filePath(QStringLiteral("old.png"));
        writePng(path, 24, 24);
        BrowseModel model(m_ctx->imageSources());
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(600, 400);
        view.show();
        model.setDirectory(before.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        QTRY_COMPARE(view.cachedThumbnailCountForTest(), 1);
        model.setDirectory(after.path());
        QCOMPARE(view.cachedThumbnailBytesForTest(), 0);
        QImage late(168, 168, QImage::Format_ARGB32);
        late.fill(Qt::red);
        QVERIFY(QMetaObject::invokeMethod(m_loader, "ready", Qt::DirectConnection,
                    Q_ARG(QString, path), Q_ARG(QImage, late)));
        QTRY_COMPARE(model.state(), BrowseModel::State::Empty);
        QTRY_VERIFY(!m_loader->busy());
        QCOMPARE(view.cachedThumbnailCountForTest(), 0);
        QCOMPARE(view.cachedThumbnailBytesForTest(), 0);
    }

    void contentHeightGrowsWithItems() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        for (int i = 0; i < 12; ++i) writePng(d.filePath(QStringLiteral("i%1.png").arg(i)), 16, 16);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(600, 400);
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        QVERIFY(view.contentHeight() > 0);
        QVERIFY(view.verticalScrollBar()->maximum() >= 0);
    }
    void columnsFollowWidthAndCellSize() {
        BrowseModel model(m_ctx->imageSources());
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(640, 400);
        view.setCellSize(100);
        const int c1 = view.columnsForTest();
        view.setCellSize(200);
        const int c2 = view.columnsForTest();
        QVERIFY2(c1 >= 4, qPrintable(QString::number(c1)));   // 100px 单元 → 多列
        QVERIFY(c2 >= 1);
        QVERIFY2(c2 < c1, qPrintable(QStringLiteral("c1=%1 c2=%2").arg(c1).arg(c2)));  // 更大单元 → 更少列
    }
    void visibleCellsRequestThumbnails() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        for (int i = 0; i < 6; ++i) writePng(d.filePath(QStringLiteral("p%1.png").arg(i)), 24, 24);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(600, 400);
        view.show();
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        // 触发一次绘制以发起可视单元的缩略图请求
        view.viewport()->repaint();
        QTRY_VERIFY(view.cachedThumbnailCountForTest() >= 1);
    }
    void offscreenCellsNotRequested() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        for (int i = 0; i < 100; ++i) writePng(d.filePath(QStringLiteral("g%1.png").arg(i)), 16, 16);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(600, 400);
        view.show();
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        view.viewport()->repaint();
        // 至少有可视单元被请求…
        QTRY_VERIFY(view.cachedThumbnailCountForTest() >= 1);
        // …但虚拟化保证远不会请求全部 100 张(仅可视行)。
        QVERIFY2(view.cachedThumbnailCountForTest() < 50,
                 qPrintable(QStringLiteral("cached=%1").arg(view.cachedThumbnailCountForTest())));
    }

    void intermediateDeliveryRepaintsCellAndCompletionWaitsForTargetPaint() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        for (int i = 0; i < 2; ++i)
            writePng(QDir(tmp.path()).filePath(QStringLiteral("p%1.png").arg(i)), 32, 32);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        GatedGridRegistry registry;
        janus::ui::ThumbnailLoader loader(&registry);
        ThumbnailGridView view;
        const auto release = qScopeGuard([&] { registry.release.release(1000); });
        view.setLoader(&loader);
        view.setModel(&model);
        view.resize(600, 300);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        view.viewport()->repaint();
        QVERIFY(registry.entered.tryAcquire(janus::base::heavyWorkLimit(), 5000));
        QVERIFY(view.property("perfPaintCount").isValid());
        QVERIFY(!view.property("perfVisibleComplete").toBool());
        QCoreApplication::processEvents();
        PaintRegionObserver observer;
        view.viewport()->installEventFilter(&observer);
        const qint64 fullBefore = view.property("perfFullPaintCount").toLongLong();

        registry.release.release();
        QTRY_COMPARE(view.cachedThumbnailCountForTest(), 1);
        QTRY_VERIFY(observer.partialPaints > 0);
        QCOMPARE(view.property("perfFullPaintCount").toLongLong(), fullBefore + observer.fullPaints);
        QVERIFY(!view.property("perfVisibleComplete").toBool());

        // The last ready callback may populate every pixel, but certification
        // must remain false until paintEvent actually draws the final target.
        view.setUpdatesEnabled(false);
        registry.release.release();
        QTRY_COMPARE(view.cachedThumbnailCountForTest(), 2);
        QTRY_VERIFY(!loader.busy());
        QVERIFY(!view.property("perfVisibleComplete").toBool());
        view.setUpdatesEnabled(true);
        view.viewport()->repaint();
        QTRY_VERIFY(view.property("perfVisibleComplete").toBool());
        QCOMPARE(view.property("perfVisibleImageCount").toInt(), 2);

        // A direct clear without a model/size change must restore demand.
        view.clearPixmapCache();
        QCOMPARE(view.cachedThumbnailCountForTest(), 0);
        registry.release.release(2);
        QTRY_COMPARE(view.cachedThumbnailCountForTest(), 2);
        QTRY_VERIFY(!loader.busy());
    }

    void rapidScrollCancelsOldVisibleQueueAndRejectsRunningResults() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        for (int i = 0; i < 100; ++i)
            writePng(QDir(tmp.path()).filePath(QStringLiteral("p%1.png").arg(i, 3, 10, QLatin1Char('0'))), 32, 32);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        model.setSort(BrowseModel::SortMode::Name, false);
        GatedGridRegistry registry;
        janus::ui::ThumbnailLoader loader(&registry);
        QSignalSpy ready(&loader, &janus::ui::ThumbnailLoader::ready);
        ThumbnailGridView view;
        const auto release = qScopeGuard([&] { registry.release.release(1000); });
        view.setLoader(&loader);
        view.setModel(&model);
        view.resize(600, 400);
        view.show();
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        view.viewport()->repaint();
        QVERIFY(registry.entered.tryAcquire(janus::base::heavyWorkLimit(), 5000));
        QVERIFY(loader.workState().queuedTasks > 0);
        const QStringList alreadyOpened = registry.opened();
        QCOMPARE(alreadyOpened.size(), janus::base::heavyWorkLimit());

        // Both codec workers are blocked while the UI moves repeatedly. The
        // metadata queue for every abandoned viewport must skip file opening.
        view.verticalScrollBar()->setValue(view.verticalScrollBar()->maximum() / 2);
        view.viewport()->repaint();
        view.verticalScrollBar()->setValue(view.verticalScrollBar()->maximum());
        view.viewport()->repaint();
        registry.release.release(1000);
        QTRY_VERIFY(!loader.busy());
        QVERIFY(ready.count() > 0);
        QCOMPARE(view.cachedThumbnailCountForTest(), ready.count());
        const QStringList opened = registry.opened();
        QCOMPARE(opened.size(), alreadyOpened.size() + ready.count());
        for (const auto& emission : ready) {
            const QString path = emission.at(0).toString();
            QVERIFY(!alreadyOpened.contains(path));
            QVERIFY(QFileInfo(path).baseName().mid(1).toInt() >= 90);
        }
        view.hide();
        QCOMPARE(view.cachedThumbnailBytesForTest(), 0);
        QCOMPARE(loader.workState().pendingDeliveryBytes, qint64(0));
    }
    void selectByPathUpdatesFocusAndSignals() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("only.png"), 16, 16);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        ThumbnailGridView view; view.setLoader(m_loader); view.setModel(&model);
        view.resize(600, 400);
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        const QString p = QDir(tmp.path()).absoluteFilePath("only.png");
        QSignalSpy focus(&view, &ThumbnailGridView::focusEntryChanged);
        QSignalSpy act(&view, &ThumbnailGridView::activated);
        view.selectByPath(p);
        QCOMPARE(view.focusPath(), p);
        QCOMPARE(focus.count(), 1);
        view.activateFocused();
        QCOMPARE(act.count(), 1);
        QCOMPARE(act.at(0).at(0).toString(), p);
    }
    void entryPathAtHitTest() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        for (int i = 0; i < 4; ++i) writePng(d.filePath(QStringLiteral("h%1.png").arg(i)), 16, 16);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        ThumbnailGridView view; view.setLoader(m_loader); view.setModel(&model);
        view.resize(800, 600);
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        // 首格中心(默认 cellSize 168,pad 22,header 34,未滚动)→ 命中第 0 个条目
        const QString first = view.entryPathAt(QPoint(22 + 80, 34 + 80));
        QVERIFY(!first.isEmpty());
        QCOMPARE(first, model.entryAt(0, 0).path);
        // 分组标题区(y < kHeaderH)→ 无命中
        QVERIFY(view.entryPathAt(QPoint(22 + 80, 10)).isEmpty());
        // 左边距(x < kPad)→ 无命中
        QVERIFY(view.entryPathAt(QPoint(5, 34 + 80)).isEmpty());
        // 远超右侧列范围 → 无命中
        QVERIFY(view.entryPathAt(QPoint(100000, 34 + 80)).isEmpty());
    }

    void ctrlShiftAndSelectAllMaintainOrderedSelection() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        for (int i = 0; i < 4; ++i)
            writePng(d.filePath(QStringLiteral("m%1.png").arg(i)), 16, 16);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        model.setSort(BrowseModel::SortMode::Name, false);
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(900, 500);
        view.show();
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);

        const QPoint first(22 + 84, 34 + 84);
        const QPoint second(22 + (168 + 14) + 84, 34 + 84);
        const QPoint third(22 + 2 * (168 + 14) + 84, 34 + 84);
        QTest::mouseClick(view.viewport(), Qt::LeftButton, Qt::NoModifier, first);
        QCOMPARE(view.selectedPaths(), QStringList{model.entryAt(0, 0).path});

        QTest::mouseClick(view.viewport(), Qt::LeftButton,
                          Qt::ControlModifier, third);
        QCOMPARE(view.selectedPaths(),
                 (QStringList{model.entryAt(0, 0).path,
                              model.entryAt(0, 2).path}));

        // 普通点击重设锚点，Shift 从该锚点连续选择到第三项。
        QTest::mouseClick(view.viewport(), Qt::LeftButton, Qt::NoModifier, first);
        QTest::mouseClick(view.viewport(), Qt::LeftButton,
                          Qt::ShiftModifier, third);
        QCOMPARE(view.selectedPaths(),
                 (QStringList{model.entryAt(0, 0).path,
                              model.entryAt(0, 1).path,
                              model.entryAt(0, 2).path}));

        QTest::keyClick(&view, Qt::Key_A, Qt::ControlModifier);
        QCOMPARE(view.selectedPaths().size(), 4);
        QVERIFY(view.selectedPaths().contains(model.entryAt(0, 3).path));
        Q_UNUSED(second);
    }

    void contextMenuPreservesMultiSelectionAndSelectsNewTarget() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        for (int i = 0; i < 3; ++i)
            writePng(d.filePath(QStringLiteral("r%1.png").arg(i)), 16, 16);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        model.setSort(BrowseModel::SortMode::Name, false);
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(900, 500);
        view.show();
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);

        const QString p0 = model.entryAt(0, 0).path;
        const QString p1 = model.entryAt(0, 1).path;
        const QString p2 = model.entryAt(0, 2).path;
        view.selectPaths({p0, p1}, p1);
        QSignalSpy menu(&view, &ThumbnailGridView::contextMenuRequested);

        // 已选项上右键保留整个选择集，批量菜单才能对两项生效。
        const QPoint second(22 + (168 + 14) + 84, 34 + 84);
        QVERIFY(QMetaObject::invokeMethod(
            view.viewport(), "customContextMenuRequested", Qt::DirectConnection,
            Q_ARG(QPoint, second)));
        QCOMPARE(view.selectedPaths(), (QStringList{p0, p1}));
        QCOMPARE(menu.count(), 1);
        QCOMPARE(menu.at(0).at(1).toString(), p1);

        // 未选项上右键切为该单项，避免误操作原来的批量选择。
        const QPoint third(22 + 2 * (168 + 14) + 84, 34 + 84);
        QVERIFY(QMetaObject::invokeMethod(
            view.viewport(), "customContextMenuRequested", Qt::DirectConnection,
            Q_ARG(QPoint, third)));
        QCOMPARE(view.selectedPaths(), QStringList{p2});
        QCOMPARE(menu.count(), 2);
    }

    // 设计滑杆上限 260:setCellSize 不再被旧 248 上限截断(Codex review 高级项)。
    void cellSize260Effective() {
        janus::ui::ThumbnailGridView view;
        view.setCellSize(260);
        QCOMPARE(view.cellSizeForTest(), 260);
        view.setCellSize(500);
        QCOMPARE(view.cellSizeForTest(), 260);   // 上限夹取
        view.setCellSize(60);
        QCOMPARE(view.cellSizeForTest(), 120);   // 下限夹取
    }

    // S-BROWSE 片3:文件夹单元=青色剪影+右下计数药丸(替 emoji);
    // palette 钉探针色平台无关(Highlight=剪影、Mid=药丸边)。
    void folderCellRendersIconAndCountPill() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkpath(QStringLiteral("album")));
        writePng(QDir(d.filePath(QStringLiteral("album")))
                     .filePath(QStringLiteral("in1.png")), 8, 8);
        writePng(QDir(d.filePath(QStringLiteral("album")))
                     .filePath(QStringLiteral("in2.png")), 8, 8);

        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        model.setSort(BrowseModel::SortMode::Name, false);
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(800, 600);
        view.show();
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);

        QPalette pal = view.palette();
        const QColor kIcon(25, 179, 196);     // 剪影探针(青)
        const QColor kPillEdge(219, 39, 119); // 药丸边探针(品红)
        pal.setColor(QPalette::Link, kIcon);   // 剪影 = accent.ink
        pal.setColor(QPalette::Mid, kPillEdge);
        view.setPalette(pal);

        QImage shot(view.viewport()->size(), QImage::Format_ARGB32);
        shot.fill(Qt::white);
        view.viewport()->render(&shot);
        const auto hasNear = [&shot](const QRect& r, QColor want, int tol) {
            for (int y = r.top(); y <= r.bottom(); ++y)
                for (int x = r.left(); x <= r.right(); ++x) {
                    if (!shot.rect().contains(x, y)) continue;
                    const QColor c = shot.pixelColor(x, y);
                    if (qAbs(c.red() - want.red()) <= tol
                        && qAbs(c.green() - want.green()) <= tol
                        && qAbs(c.blue() - want.blue()) <= tol)
                        return true;
                }
            return false;
        };
        // 格 0=album 文件夹:缩略区(22,36)+168 见方。
        const QRect thumb(22, 36, 168, 168);
        QVERIFY2(hasNear(thumb, kIcon, 60),      // 剪影描边像素在
                 "folder 剪影未渲出(emoji 时代无 accent 像素)");
        const QRect pillZone(22 + 168 - 90, 36 + 168 - 40, 90, 40);
        QVERIFY2(hasNear(pillZone, kPillEdge, 60),
                 "计数药丸边未渲出");
    }

    // S-BROWSE 片3:hover 描边随鼠标进出(accent-line 半透明,选中覆盖)。
    void hoverOutlineTracksMouse() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath(QStringLiteral("a.png")), 8, 8);
        writePng(d.filePath(QStringLiteral("b.png")), 8, 8);

        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        model.setSort(BrowseModel::SortMode::Name, false);
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(800, 600);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);

        QPalette pal = view.palette();
        const QColor kProbe(25, 179, 196);
        pal.setColor(QPalette::Highlight, kProbe);
        pal.setColor(QPalette::PlaceholderText, kProbe);   // B5-01:悬停环 = 次级字色 1px
        view.setPalette(pal);

        const QPoint inCell0(22 + 84, 36 + 84);
        QMouseEvent mv(QEvent::MouseMove, QPointF(inCell0), QPointF(inCell0),
                       view.viewport()->mapToGlobal(inCell0), Qt::NoButton,
                       Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(view.viewport(), &mv);
        // 状态级断言先行:hover 命中该格(像素断言其上再验描边)。
        QVERIFY2(!view.hoverPathForTest().isEmpty(),
                 qPrintable(QStringLiteral("hover 未命中,pos 可能偏移")));

        const auto edgeHasTint = [&view]() {
            QImage shot(view.viewport()->size(), QImage::Format_ARGB32);
            shot.fill(Qt::white);
            view.viewport()->render(&shot);
            // 格 0 顶缘行带(y 33..40,布局取整余量):alpha120 青在浅底
            // ≈蓝绿显著高于红。
            for (int y = 28; y <= 40; ++y)   // B5-01 卡片外扩 4px
                for (int x = 24; x < 22 + 166; ++x) {
                    const QColor c = shot.pixelColor(x, y);
                    // alpha120 青混灰占位底(altBase)后 b≈174:判「蓝绿
                    // 显著高于红」而非绝对亮度。
                    if (c.blue() > c.red() + 25 && c.blue() > 140
                        && c.green() > c.red())
                        return true;
                }
            return false;
        };
        QVERIFY2(edgeHasTint(), "hover 描边未出现");

        // 移出到留白:描边消失。
        const QPoint inGap(10, 300);
        QMouseEvent mv2(QEvent::MouseMove, QPointF(inGap), QPointF(inGap),
                        view.viewport()->mapToGlobal(inGap), Qt::NoButton,
                        Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(view.viewport(), &mv2);
        QVERIFY2(!edgeHasTint(), "移出后 hover 描边未清");
    }

    // 复核修正(片3+4 低级项):选中态优先——同格 hover 不得改写选中
    // 描边。先选中后 hover 同格,渲染须与纯选中逐像素一致。
    void hoverSkippedOnSelectedCell() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath(QStringLiteral("a.png")), 8, 8);
        writePng(d.filePath(QStringLiteral("b.png")), 8, 8);

        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        model.setSort(BrowseModel::SortMode::Name, false);
        // 不挂 loader:占位纯灰确定性渲染(异步缩略回填会打破逐像素比较)。
        ThumbnailGridView view;
        view.setModel(&model);
        view.resize(800, 600);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);

        // 归一 hover(重建可能按真实指针命中过):先移到留白清空。
        const QPoint inGap(10, 300);
        QMouseEvent mvGap(QEvent::MouseMove, QPointF(inGap), QPointF(inGap),
                          view.viewport()->mapToGlobal(inGap), Qt::NoButton,
                          Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(view.viewport(), &mvGap);
        QVERIFY(view.hoverPathForTest().isEmpty());

        const QString target = model.entryAt(0, 0).path;
        view.selectByPath(target);
        const auto shotNow = [&view] {
            QImage s(view.viewport()->size(), QImage::Format_ARGB32);
            s.fill(Qt::white);
            view.viewport()->render(&s);
            return s;
        };
        const QImage selectedOnly = shotNow();

        // hover 落在同一格(格 0 中心):
        const QPoint inCell0(22 + 84, 36 + 84);
        QMouseEvent mv(QEvent::MouseMove, QPointF(inCell0), QPointF(inCell0),
                       view.viewport()->mapToGlobal(inCell0), Qt::NoButton,
                       Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(view.viewport(), &mv);
        QCOMPARE(view.hoverPathForTest(), target);   // hover 态确已命中
        // 选中优先:hover 被跳过,渲染与纯选中完全一致。
        QCOMPARE(shotNow(), selectedOnly);
    }

    // B1 star 收藏角标:注入收藏集后,收藏单元右上渲出琥珀星,未收藏格无;
    // 清空集合星移除。
    void starBadgeRendersForStarredPaths() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        const QString starred = d.filePath(QStringLiteral("a-star.png"));
        const QString plain   = d.filePath(QStringLiteral("b-plain.png"));
        writePng(starred, 24, 24);
        writePng(plain, 24, 24);

        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        model.setSort(BrowseModel::SortMode::Name, false);
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(800, 600);
        view.show();
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);

        view.setStarredPaths({starred});
        QVERIFY(view.isStarredForTest(starred));
        QVERIFY(!view.isStarredForTest(plain));

        const auto renderShot = [&view] {
            QImage shot(view.viewport()->size(), QImage::Format_ARGB32);
            shot.fill(Qt::white);
            view.viewport()->render(&shot);
            return shot;
        };
        const auto hasAmber = [](const QImage& shot, const QRect& r) {
            for (int y = r.top(); y <= r.bottom(); ++y)
                for (int x = r.left(); x <= r.right(); ++x) {
                    if (!shot.rect().contains(x, y)) continue;
                    const QColor c = shot.pixelColor(x, y);
                    if (c.red() > 200 && c.green() > 130 && c.blue() < 110)
                        return true;
                }
            return false;
        };
        // 默认 cellSize 168、pad 22、header 34、gap 14:
        // 格 0 缩略区右上 44px 见方;格 1 同理向右平移一格。
        const QRect cell0TopRight(22 + 168 - 44, 34 + 2, 44, 44);
        const QRect cell1TopRight(22 + 168 + 14 + 168 - 44, 34 + 2, 44, 44);
        const QImage shot = renderShot();
        QVERIFY(hasAmber(shot, cell0TopRight));    // a-star.png(名称升序第 0 格)
        QVERIFY(!hasAmber(shot, cell1TopRight));   // b-plain.png 无星

        view.setStarredPaths({});                  // 清空:星移除
        QVERIFY(!hasAmber(renderShot(), cell0TopRight));
    }

    // 片4 评分圆点(设计 .rating:rate>0 时缩略图左下 5 点,on=accent):
    // 注入评分表后可查询;左下角渲出 accent 青色点,未评分格无。
    void ratingDotsRenderForRatedPaths() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        const QString rated = d.filePath(QStringLiteral("a-rated.png"));
        const QString plain = d.filePath(QStringLiteral("b-plain.png"));
        writePng(rated, 24, 24);
        writePng(plain, 24, 24);

        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        model.setSort(BrowseModel::SortMode::Name, false);
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(800, 600);
        view.show();
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);

        // 显式钉死 Link(评分点 = accent.ink):平台/主题无关
        // (Codex 片4低级项——不依赖系统高亮色恰为蓝系)。
        QPalette pal = view.palette();
        const QColor kProbe(25, 179, 196);   // 设计 accent 青
        pal.setColor(QPalette::Link, kProbe);
        view.setPalette(pal);

        view.setRatings({{rated, 4}});
        QCOMPARE(view.ratingForTest(rated), 4);
        QCOMPARE(view.ratingForTest(plain), 0);
        view.setRating(plain, 2);            // 增量单点(高级项修正 API)
        QCOMPARE(view.ratingForTest(plain), 2);
        view.setRating(plain, 0);            // 归零即出表
        QCOMPARE(view.ratingForTest(plain), 0);

        QImage shot(view.viewport()->size(), QImage::Format_ARGB32);
        shot.fill(Qt::white);
        view.viewport()->render(&shot);
        const auto hasAccentDot = [&shot, &kProbe](const QRect& r) {
            for (int y = r.top(); y <= r.bottom(); ++y)
                for (int x = r.left(); x <= r.right(); ++x) {
                    if (!shot.rect().contains(x, y)) continue;
                    const QColor c = shot.pixelColor(x, y);
                    if (qAbs(c.red() - kProbe.red()) < 40
                        && qAbs(c.green() - kProbe.green()) < 40
                        && qAbs(c.blue() - kProbe.blue()) < 40)
                        return true;
                }
            return false;
        };
        const int cell = view.cellSizeForTest();
        // 单元 0(a-rated)缩略图左下区;+34 为组头,布局参数同星标测试。
        const QRect cell0BottomLeft(8, 34 + cell - 24, 40, 24);
        const QRect cell1BottomLeft(8 + cell + 14, 34 + cell - 24, 40, 24);
        QVERIFY(hasAccentDot(cell0BottomLeft));    // 有评分 → 青点
        QVERIFY(!hasAccentDot(cell1BottomLeft));   // 无评分 → 无点

        view.setRatings({});                       // 清空:点移除
        QImage shot2(view.viewport()->size(), QImage::Format_ARGB32);
        shot2.fill(Qt::white);
        view.viewport()->render(&shot2);
        bool any = false;
        for (int y = cell0BottomLeft.top(); y <= cell0BottomLeft.bottom() && !any; ++y)
            for (int x = cell0BottomLeft.left(); x <= cell0BottomLeft.right(); ++x) {
                const QColor c = shot2.pixelColor(x, y);
                if (qAbs(c.red() - kProbe.red()) < 40
                    && qAbs(c.green() - kProbe.green()) < 40
                    && qAbs(c.blue() - kProbe.blue()) < 40) {
                    any = true; break;
                }
            }
        QVERIFY(!any);
        // RAW/GIF 徽标共存的上移让位为纯布局偏移(dy -= 徽标高+4),
        // 像素级探测受品红徽标底干扰,以实现内定值为准不另行截图断言。
    }

    void multiSelectionFocusRingRendersDistinctly() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        const QString p0 = d.filePath(QStringLiteral("a.png"));
        const QString p1 = d.filePath(QStringLiteral("b.png"));
        writePng(p0, 16, 16);
        writePng(p1, 16, 16);

        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        model.setSort(BrowseModel::SortMode::Name, false);
        ThumbnailGridView view;
        view.setModel(&model);
        view.resize(800, 400);
        view.show();
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);

        QPalette pal = view.palette();
        const QColor kAltBase(240, 240, 240);
        const QColor kRing(220, 30, 140);
        pal.setColor(QPalette::Base, Qt::white);
        pal.setColor(QPalette::AlternateBase, kAltBase);
        pal.setColor(QPalette::Highlight, QColor(30, 120, 220));
        pal.setColor(QPalette::Accent, kRing);
        view.setPalette(pal);

        view.selectPaths({p0, p1}, p1);
        const auto renderViewport = [&view] {
            QImage shot(view.viewport()->size(), QImage::Format_ARGB32);
            shot.fill(Qt::white);
            view.viewport()->render(&shot);
            return shot;
        };

        const QImage multiShot = renderViewport();
        // Cell 0 is selected but not focused -> thumbRect top edge remains altBase.
        QCOMPARE(multiShot.pixelColor(22 + 84, 34), kAltBase);
        // Cell 1 is selected AND focused -> 1px inner ring in Accent color.
        QCOMPARE(multiShot.pixelColor(204 + 84, 34), kRing);

        // Single selection must not draw the multi-selection focus ring.
        view.selectByPath(p1);
        const QImage singleShot = renderViewport();
        QCOMPARE(singleShot.pixelColor(204 + 84, 34), kAltBase);
    }

    void rawGifBadgesAndVideoFailurePlaceholderRender() {
        class BadgeRegistry final : public janus::core::IImageSourceRegistry {
        public:
            void registerSource(std::shared_ptr<janus::core::IImageSource>) override {}
            std::unique_ptr<janus::core::IImageStream> open(const QString&) override { return nullptr; }
            QStringList supportedExtensions() const override {
                return {QStringLiteral("arw"), QStringLiteral("gif"), QStringLiteral("png")};
            }
            QStringList sourceNames() const override { return {QStringLiteral("badge-test")}; }
        };

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        for (const char* name : {"a-shot.arw", "b-anim.gif", "c-clip.mp4"}) {
            QFile f(d.filePath(QLatin1String(name)));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("stub");
        }
        const QString mp4Path = d.filePath(QStringLiteral("c-clip.mp4"));

        BadgeRegistry registry;
        BrowseModel model(&registry);
        model.setGroupMode(BrowseModel::GroupMode::Name);
        model.setSort(BrowseModel::SortMode::Name, false);
        ThumbnailGridView view;
        view.setModel(&model);
        view.resize(800, 400);
        view.show();
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);

        auto* queue = janus::ui::VideoThumbQueue::instance();
        const auto resetQueue = qScopeGuard([queue] { queue->invalidate(); });
        QVERIFY(QMetaObject::invokeMethod(queue, "thumbFailed", Qt::DirectConnection,
                                          Q_ARG(QString, mp4Path), Q_ARG(bool, false)));
        QVERIFY(view.isVideoFailedForTest(mp4Path));

        QPalette pal = view.palette();
        pal.setColor(QPalette::Base, Qt::white);
        pal.setColor(QPalette::AlternateBase, QColor(200, 200, 200));
        view.setPalette(pal);

        QImage shot(view.viewport()->size(), QImage::Format_ARGB32);
        shot.fill(Qt::white);
        view.viewport()->render(&shot);

        const auto hasDarkAndLight = [&shot](const QRect& r) {
            bool dark = false;
            bool light = false;
            for (int y = r.top(); y <= r.bottom(); ++y) {
                for (int x = r.left(); x <= r.right(); ++x) {
                    const QColor c = shot.pixelColor(x, y);
                    if (c.red() < 60 && c.green() < 60 && c.blue() < 60) dark = true;
                    if (c.red() > 230 && c.green() > 230 && c.blue() > 230) light = true;
                }
            }
            return dark && light;
        };
        QVERIFY2(hasDarkAndLight(QRect(22 + 7, 34 + 7, 48, 22)), "RAW badge missing");
        QVERIFY2(hasDarkAndLight(QRect(204 + 7, 34 + 7, 48, 22)), "GIF badge missing");
        QCOMPARE(shot.pixelColor(386 + 10, 34 + 10), QColor(30, 33, 40));
    }

    void partialDirtyPaintPreservesCacheRectsAndDefersCertification() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        for (int i = 0; i < 2; ++i)
            writePng(QDir(tmp.path()).filePath(QStringLiteral("p%1.png").arg(i)), 32, 32);

        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        model.setSort(BrowseModel::SortMode::Name, false);
        GatedGridRegistry registry;
        janus::ui::ThumbnailLoader loader(&registry);
        ThumbnailGridView view;
        const auto release = qScopeGuard([&] { registry.release.release(1000); });
        view.setLoader(&loader);
        view.setModel(&model);
        view.resize(600, 300);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);

        // Initial paint requests both thumbnails; deliver only the first so
        // perfVisibleComplete remains false and no full update is queued.
        view.viewport()->repaint();
        QVERIFY(registry.entered.tryAcquire(janus::base::heavyWorkLimit(), 5000));
        registry.release.release(1);
        QTRY_COMPARE(view.cachedThumbnailCountForTest(), 1);
        QCoreApplication::processEvents();
        QVERIFY(!view.property("perfVisibleComplete").toBool());

        PaintRegionObserver observer;
        view.viewport()->installEventFilter(&observer);
        const qint64 fullBefore = view.property("perfFullPaintCount").toLongLong();

        // Repaint ONLY cell 0: must not certify full viewport completion, yet must still
        // populate m_visibleCellRect for off-dirty cell 1.
        view.viewport()->repaint(QRect(22, 34, 168, 218));
        QCOMPARE(observer.fullPaints, 0);
        QVERIFY(observer.partialPaints > 0);
        QCOMPARE(view.property("perfFullPaintCount").toLongLong(), fullBefore);
        QVERIFY(!view.property("perfVisibleComplete").toBool());

        const int partialAfterDirty = observer.partialPaints;
        const QPoint cell1Center(204 + 84, 34 + 84);
        QMouseEvent mv(QEvent::MouseMove, QPointF(cell1Center), QPointF(cell1Center),
                       view.viewport()->mapToGlobal(cell1Center), Qt::NoButton,
                       Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(view.viewport(), &mv);
        QCoreApplication::processEvents();
        QCOMPARE(observer.fullPaints, 0);
        QVERIFY(observer.partialPaints > partialAfterDirty);

        // Release the second thumbnail and run a full viewport paint to certify completion.
        registry.release.release(1);
        QTRY_COMPARE(view.cachedThumbnailCountForTest(), 2);
        QTRY_VERIFY(!loader.busy());
        view.viewport()->repaint();
        QTRY_VERIFY(view.property("perfVisibleComplete").toBool());
    }

    void nullModelPaintIsSafe() {
        ThumbnailGridView view;
        view.resize(400, 300);
        view.show();
        view.viewport()->repaint();
        QCOMPARE(view.contentHeight(), 0);
        QVERIFY(view.entryPathAt(QPoint(50, 50)).isEmpty());
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ThumbnailGridView, ThumbnailGridViewTest)
#include "ThumbnailGridViewTest.moc"
