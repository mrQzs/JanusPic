// 双页模式 · 窗口冒烟:默认配对、翻页、方向、封面偏移、解码接通、paint(含 RTL)、方向持久化。
// DualPageWindow 为 ui/src 私有类,直接编译其源文件(连带控制器)。offscreen。

#include "DualPageWindow.h"
#include "DualPageController.h"
#include "ImageLoadCoordinator.h"
#include "SlowImageSource.h"

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/IImageSource.h"

#include <QtTest>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QHash>
#include <QKeyEvent>
#include <QWheelEvent>
#include <QFrame>
#include <QPushButton>
#include <QTemporaryDir>
#include <QColorSpace>
#include <QMutex>
#include <QPointer>
#include <QScopeGuard>
#include <QSlider>
#include <QSemaphore>
#include <atomic>
#include <memory>
#include <thread>
#include <vector>

using namespace janus::ui;

namespace {
QString writePng(const QDir& dir, const QString& name, Qt::GlobalColor c) {
    QImage img(16, 16, QImage::Format_RGB32);
    img.fill(c);
    const QString p = dir.absoluteFilePath(name);
    img.save(p, "PNG");
    return p;
}

struct PageState {
    std::atomic_int opens{0}, reads{0}, scaledReads{0}, liveBuffers{0};
    std::atomic_bool blockOpen{false}, blockRead{false}, fail{false};
    std::atomic_bool pauseEveryRead{false};
    QSemaphore releaseOpen, releaseRead;
};
class PageStream final : public janus::core::IImageStream {
public:
    explicit PageStream(std::shared_ptr<PageState> state) : m_state(std::move(state)) {}
    QSize size() const noexcept override { return {16, 12}; }
    QImage readFrame(int = 0) override {
        const int read = ++m_state->reads;
        if (m_state->pauseEveryRead.load() || (read == 1 && m_state->blockRead.load()))
            m_state->releaseRead.acquire();
        if (m_state->fail.load()) return {};
        struct Storage {
            std::shared_ptr<PageState> state;
            alignas(8) uchar pixels[16 * 12 * 8];
        };
        auto* storage = new Storage{m_state, {}};
        ++m_state->liveBuffers;
        QImage image(storage->pixels, 16, 12, 16 * 8, QImage::Format_RGBA64,
            [](void* data) {
                auto* pixels = static_cast<Storage*>(data);
                --pixels->state->liveBuffers;
                delete pixels;
            }, storage);
        image.fill(QColor::fromRgba64(1111, 22222, 33333, 44444));
        image.setColorSpace(QColorSpace::AdobeRgb);
        return image;
    }
    QImage readFrameScaled(int, const QSize&) override {
        ++m_state->scaledReads;
        return {};
    }
private:
    std::shared_ptr<PageState> m_state;
};
class PageRegistry final : public janus::core::IImageSourceRegistry {
public:
    std::shared_ptr<PageState> state(const QString& path) {
        QMutexLocker lock(&mutex);
        auto& state = states[path];
        if (!state) state = std::make_shared<PageState>();
        return state;
    }
    void releaseAll() {
        QMutexLocker lock(&mutex);
        for (const auto& state : states) {
            state->releaseOpen.release(); state->releaseRead.release();
        }
    }
    int liveBuffers() {
        QMutexLocker lock(&mutex);
        int count = 0;
        for (const auto& state : states) count += state->liveBuffers.load();
        return count;
    }
    QStringList openedPaths() {
        QMutexLocker lock(&mutex);
        QStringList paths;
        for (auto it = states.cbegin(); it != states.cend(); ++it)
            if (it.value()->opens.load()) paths.append(it.key());
        paths.sort();
        return paths;
    }
    void registerSource(std::shared_ptr<janus::core::IImageSource>) override {}
    std::unique_ptr<janus::core::IImageStream> open(const QString& path) override {
        const auto page = state(path);
        const int open = ++page->opens;
        if (open == 1 && page->blockOpen.load()) page->releaseOpen.acquire();
        return std::make_unique<PageStream>(page);
    }
    QStringList supportedExtensions() const override { return {}; }
    QStringList sourceNames() const override { return {QStringLiteral("controlled-dual")}; }
private:
    QMutex mutex;
    QHash<QString, std::shared_ptr<PageState>> states;
};
QStringList fakePages(int count = 8) {
    QStringList paths;
    for (int i = 0; i < count; ++i) paths.append(QStringLiteral("controlled-dual-%1").arg(i));
    return paths;
}
}  // namespace

class DualPageWindowTest : public QObject {
    Q_OBJECT
private slots:
    void constructsDefaults();
    void nextSpreadAdvances();
    void directionToggle();
    void coverAloneToggle();
    void decodeReturnsImage();
    void slowDecodeDoesNotBlockConstruction();
    void paintSmoke();
    void persistsDirection();
    void navZoneHitTest();
    void scrubMapsToPage();
    void scrubRespectsDirection();
    void scrubReachesLastPageLargeBook();   // 复核修正 F5:页数≫轨道像素时端点仍到首/末页
    void keyboardWakesFromIdle();           // 复核修正 F1:键盘翻页唤醒 idle chrome
    void failedDecodeNotCached();           // 复核修正 F4:空图不入缓存,可重试
    void spreadGeometryKeepsAspect();       // 片3:双页页框 0.69 开本比,整体居中,细书脊缝
    void spreadGeometryNarrowWindow();      // 片3:窄窗按宽反推高,不越画布
    void singlePageGeometryCentered();      // 片3:单页(封面)0.69 居中,right/gutter 为空
    void coverPlaceholderPainted();         // B8-03:封面页未解出 → 新品牌封面(本主题金属条)
    void interiorPendingStaysPlain();       // B8-03:内页解码中只是素纸,不画封面版式
    void spreadGeometryTinyAndTall();       // 复核修正:窄高窗缝随缩后页高;极窄返回空几何
    void coverPlaceholderTinySmoke();       // 复核修正:小封面文字降档,render 不崩
    void runningPrefetchPromotesWithoutDuplicateRead();
    void initialMiddleSpreadPrefetchesForwardFirst();
    void prefetchFollowsLogicalMovement_data();
    void prefetchFollowsLogicalMovement();
    void prefetchRespectsCoverAndEndpointSpreads_data();
    void prefetchRespectsCoverAndEndpointSpreads();
    void cancelledOpenNeverReadsAndDropsQueuedNeighbors();
    void closeDrainsWhileAllHeavyPermitsRemainOccupied();
    void closeWaitsForOpaqueCodecAndReleasesAllImages();
    void failedPageRetriesOnNextRequest();
    void fullFramePreservesDepthAlphaAndColorSpace();
    void oversizedCurrentFrameSurvivesDirectionChangesAndReleasesOnClose();
    void changedCurrentFileInvalidatesOversizedHolder();
    void topBarControlsDriveController();   // B8-01:单页 / 双页、方向、封面单页是真按钮
    void failedPageOffersRetryAndSkip();    // B8-03:解码失败页画「重试 / 跳过此页」并可点
    void immersiveHintShownOnce();          // B8-02:首次沉浸提示,「知道了」后不再出现
    void lastReadRecordedPerArchive();      // B8-04:按压缩包记上次读到的页
    void continuousStripScrollsPagesInOrder();   // B8-T1:连续长条竖排、滚动换页、按真实页高重排
    void continuousStripFailedPageRetries();     // B8-T1:无法显示的页只占一条,可重试
    void gapSliderAndScrubThemeAccent();

private:
    QStringList makePaths(QTemporaryDir& tmp) {
        QDir dir(tmp.path());
        const Qt::GlobalColor cs[6] = {Qt::red, Qt::green, Qt::blue, Qt::yellow, Qt::cyan, Qt::magenta};
        QStringList p;
        for (int i = 0; i < 6; ++i)
            p << writePng(dir, QStringLiteral("p%1.png").arg(i), cs[i]);
        return p;
    }
};

void DualPageWindowTest::constructsDefaults() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Dual1"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), paths, 0);
    // 6 页 + 封面单独 → [0],[1,2],[3,4],[5] = 4 跨页
    QCOMPARE(w.controllerForTest()->spreadCount(), 4);
    QCOMPARE(w.controllerForTest()->pageCount(), 6);
}

void DualPageWindowTest::nextSpreadAdvances() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Dual2"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), paths, 0);
    QCOMPARE(w.controllerForTest()->spreadIndex(), 0);
    w.controllerForTest()->nextSpread();
    QCOMPARE(w.controllerForTest()->spreadIndex(), 1);
}

void DualPageWindowTest::directionToggle() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Dual3"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), paths, 0);
    QVERIFY(w.controllerForTest()->direction() == ReadDir::LTR);
    w.controllerForTest()->setDirection(ReadDir::RTL);
    QVERIFY(w.controllerForTest()->direction() == ReadDir::RTL);
}

void DualPageWindowTest::coverAloneToggle() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Dual4"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), paths, 0);
    w.controllerForTest()->setCoverAlone(false);
    // 6 页从头成对 → [0,1],[2,3],[4,5] = 3 跨页
    QCOMPARE(w.controllerForTest()->spreadCount(), 3);
}

void DualPageWindowTest::decodeReturnsImage() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Dual5"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), paths, 0);
    const QImage img = w.decodePage(0);
    QVERIFY(!img.isNull());
    QCOMPARE(img.size(), QSize(16, 16));
}

void DualPageWindowTest::slowDecodeDoesNotBlockConstruction() {
    janus::test::SlowImageSourceRegistry sources(600, QSize(32, 24));
    QElapsedTimer elapsed;
    elapsed.start();
    DualPageWindow w(&sources, {QStringLiteral("slow-0.png"),
                                QStringLiteral("slow-1.png")}, 0);
    QVERIFY2(elapsed.elapsed() < 300,
             qPrintable(QStringLiteral("constructor blocked %1 ms")
                            .arg(elapsed.elapsed())));
    // GUI 构造先返回；后台首张完成后才进入有界缓存。
    QVERIFY(!w.cachedForTest(0));
    QTRY_VERIFY_WITH_TIMEOUT(w.cachedForTest(0), 2500);
}

void DualPageWindowTest::paintSmoke() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Dual6"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), paths, 0);
    w.resize(1000, 700);
    QImage shot(w.size(), QImage::Format_ARGB32);
    w.render(&shot);                                   // LTR 不崩
    w.controllerForTest()->setDirection(ReadDir::RTL);
    w.render(&shot);                                   // RTL 不崩
    QVERIFY(!shot.isNull());
}

void DualPageWindowTest::persistsDirection() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DualRT"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    {
        DualPageWindow w(ctx.imageSources(), paths, 0, &cfg);
        w.controllerForTest()->setDirection(ReadDir::RTL);
        w.controllerForTest()->setCoverAlone(false);
        w.close();                                     // closeEvent 持久化
    }
    DualPageWindow w2(ctx.imageSources(), paths, 0, &cfg);
    QVERIFY(w2.controllerForTest()->direction() == ReadDir::RTL);
    QVERIFY(!w2.controllerForTest()->coverAlone());
}

void DualPageWindowTest::navZoneHitTest() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DualNav"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), paths, 0);
    w.resize(1000, 700);                                   // 热区 band = 220
    QVERIFY(w.navZoneAt(QPoint(10, 350)) == DualPageWindow::NavZone::Left);
    QVERIFY(w.navZoneAt(QPoint(990, 350)) == DualPageWindow::NavZone::Right);
    QVERIFY(w.navZoneAt(QPoint(500, 350)) == DualPageWindow::NavZone::None);
}

void DualPageWindowTest::scrubMapsToPage() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DualScrub"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), paths, 0);        // 6 页 → last=5
    w.resize(1000, 700);
    const QRect t = w.scrubTrackRect();
    QCOMPARE(w.pageFromScrubX(t.left()), 0);               // 左端 → 首页
    QCOMPARE(w.pageFromScrubX(t.right()), 5);              // 右端 → 末页
    QCOMPARE(w.pageFromScrubX(t.left() - 50), 0);          // 越界钳制
    QCOMPARE(w.pageFromScrubX(t.right() + 50), 5);
}

void DualPageWindowTest::scrubRespectsDirection() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DualScrubR"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), paths, 0);
    w.resize(1000, 700);
    w.controllerForTest()->setDirection(ReadDir::RTL);
    const QRect t = w.scrubTrackRect();
    QCOMPARE(w.pageFromScrubX(t.left()), 5);               // RTL：左端 → 末页
    QCOMPARE(w.pageFromScrubX(t.right()), 0);              // RTL：右端 → 首页
}

// 复核修正 F5(Codex 中):页数远多于轨道像素时，scrub 端点必须能到首/末页。
// 旧实现用 t.width() 归一（可见端点是 width-1），最右端比例不足 1.0 → 尾页不可达。
void DualPageWindowTest::scrubReachesLastPageLargeBook() {
    QStringList many;
    for (int i = 0; i < 400; ++i)
        many << QStringLiteral("/nonexistent/p%1.png").arg(i);   // 仅需 pageCount，不必真解码
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DualBig"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), many, 0);
    w.resize(1000, 700);
    const QRect t = w.scrubTrackRect();
    QCOMPARE(w.pageFromScrubX(t.left()),  0);
    QCOMPARE(w.pageFromScrubX(t.right()), 399);            // 末页可达
    w.controllerForTest()->setDirection(ReadDir::RTL);
    QCOMPARE(w.pageFromScrubX(t.left()),  399);            // RTL 镜像
    QCOMPARE(w.pageFromScrubX(t.right()), 0);
}

// 复核修正 F1(Codex 高):进入 idle 后键盘翻页也应唤醒 chrome/光标（此前仅鼠标移动能唤醒）。
void DualPageWindowTest::keyboardWakesFromIdle() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DualIdle"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), paths, 0);
    w.forceIdleForTest();
    QVERIFY(w.isIdleForTest());
    QKeyEvent ev(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
    QApplication::sendEvent(&w, &ev);
    QVERIFY(!w.isIdleForTest());                           // 空格翻页唤醒
}

// 复核修正 F4(Codex 中):解码失败的空图不得入缓存，否则该页永久命中空图无法重试。
void DualPageWindowTest::failedDecodeNotCached() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DualFail"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), paths, 0);
    QVERIFY(!w.decodePage(2).isNull());                   // 正常页解码并缓存
    QVERIFY(w.cachedForTest(2));
    QVERIFY(QFile::remove(paths.at(3)));                  // 删源 → 解码失败
    QVERIFY(w.decodePage(3).isNull());
    QVERIFY(!w.cachedForTest(3));                         // 空图未入缓存
}

// 片3(S-DUAL 页框几何):设计 .page{aspect-ratio:0.69} 标准漫画开本——每页
// 固定 0.69 宽高比,双页+细书脊缝整体在舞台居中,不再各占画布一半随窗比走样。
void DualPageWindowTest::spreadGeometryKeepsAspect() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DualGeo"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), paths, 0);
    w.resize(1000, 700);
    w.controllerForTest()->nextSpread();               // [1,2] 双页跨页
    const auto g = w.spreadGeometry();
    QVERIFY(!g.left.isEmpty());
    QVERIFY(!g.right.isEmpty());
    // 两页等大,0.69 开本比(整数舍入公差)
    QCOMPARE(g.left.size(), g.right.size());
    const double aspect = double(g.left.width()) / g.left.height();
    QVERIFY2(qAbs(aspect - 0.69) < 0.02, qPrintable(QStringLiteral("aspect=%1").arg(aspect)));
    // 细书脊缝,紧贴两页
    QVERIFY2(g.gutter.width() >= 2 && g.gutter.width() <= 8, "书脊缝应为细缝");
    QCOMPARE(g.gutter.left(), g.left.right() + 1);
    QCOMPARE(g.right.left(), g.gutter.right() + 1);
    // 整体水平居中(画布左右 margin 对称,故窗口两侧留白对称)
    const int slackL = g.left.left();
    const int slackR = w.width() - 1 - g.right.right();
    QVERIFY2(qAbs(slackL - slackR) <= 2, "跨页应水平居中");
    QVERIFY(g.left.top() >= 0 && g.right.bottom() < w.height());
}

void DualPageWindowTest::spreadGeometryNarrowWindow() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DualGeoN"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), paths, 0);
    w.resize(500, 900);                                // 窄高窗:宽是约束边
    w.controllerForTest()->nextSpread();
    const auto g = w.spreadGeometry();
    QVERIFY(!g.right.isEmpty());
    // 总宽不越画布(窗宽扣两侧 margin),高按 0.69 反推(不再撑满)
    QVERIFY(g.right.right() < w.width());
    const double aspect = double(g.left.width()) / g.left.height();
    QVERIFY2(qAbs(aspect - 0.69) < 0.02, qPrintable(QStringLiteral("aspect=%1").arg(aspect)));
    QVERIFY2(g.left.height() < 900 - 112, "高应由宽反推,而非撑满画布");
    // 垂直居中
    const int slackT = g.left.top();
    const int slackB = w.height() - 1 - g.left.bottom();
    QVERIFY2(qAbs(slackT - slackB) <= 2, "窄窗跨页应垂直居中");
}

void DualPageWindowTest::singlePageGeometryCentered() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DualGeoS"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), paths, 0);    // 封面单独 → 单页跨页
    w.resize(1000, 700);
    const auto g = w.spreadGeometry();
    QVERIFY(!g.left.isEmpty());
    QVERIFY(g.right.isEmpty());
    QVERIFY(g.gutter.isEmpty());
    const double aspect = double(g.left.width()) / g.left.height();
    QVERIFY2(qAbs(aspect - 0.69) < 0.02, qPrintable(QStringLiteral("aspect=%1").arg(aspect)));
    const int slackL = g.left.left();
    const int slackR = w.width() - 1 - g.left.right();
    QVERIFY2(qAbs(slackL - slackR) <= 2, "单页应水平居中");
}

// B8-03 封面占位:封面图还没解出来时画新品牌封面——浅色主题是白底 + 上下两道
// 青色(本主题标题栏)金属条 + 书名与页数。
void DualPageWindowTest::coverPlaceholderPainted() {
    QStringList missing;
    for (int i = 0; i < 6; ++i)
        missing << QStringLiteral("/nonexistent/cover%1.png").arg(i);   // 全部解码失败
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DualCover"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), missing, 0);   // 封面单独 → 跨页0=单页0
    w.resize(1000, 700);
    QImage shot(w.size(), QImage::Format_ARGB32);
    w.render(&shot);
    const QRect cell = w.spreadGeometry().left;
    QVERIFY(!cell.isEmpty());
    // 浅色封面底(书名 / Logo 在中段,取上部空白处)
    const QColor paper = shot.pixelColor(cell.center().x(), cell.top() + cell.height() / 8);
    QVERIFY2(paper.red() > 200 && paper.green() > 200 && paper.blue() > 200,
             qPrintable(QStringLiteral("封面底应为浅色,实际 %1").arg(paper.name())));
    // 顶边金属条:行内应存在青系像素
    const int bandY = cell.top() + 2;
    bool cyanish = false;
    for (int x = cell.left(); x < cell.right() && !cyanish; ++x) {
        const QColor c = shot.pixelColor(x, bandY);
        cyanish = (c.blue() > c.red() + 30) && c.green() > 90;
    }
    QVERIFY2(cyanish, "封面顶边应是本主题(青)金属条");
}

void DualPageWindowTest::interiorPendingStaysPlain() {
    QStringList missing;
    for (int i = 0; i < 6; ++i)
        missing << QStringLiteral("/nonexistent/inner%1.png").arg(i);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DualInner"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), missing, 0);
    w.resize(1000, 700);
    w.controllerForTest()->nextSpread();                // [1,2] 内页跨页
    QImage shot(w.size(), QImage::Format_ARGB32);
    w.render(&shot);                                    // 失败回报要事件循环,此刻仍在解码中
    const QRect cell = w.spreadGeometry().left;
    const QColor mid = shot.pixelColor(cell.center());
    const int lo = qMin(mid.red(), qMin(mid.green(), mid.blue()));
    const int hi = qMax(mid.red(), qMax(mid.green(), mid.blue()));
    QVERIFY2(lo > 200 && hi - lo < 20, qPrintable(QStringLiteral("内页应是素纸,实际 %1").arg(mid.name())));
    const QColor top = shot.pixelColor(cell.center().x(), cell.top() + 2);
    QVERIFY2(!(top.blue() > top.red() + 30 && top.green() > 90), "金属条只属封面页");
}

// 复核修正(Codex 中):① 窄高窗宽约束分支曾沿用「缩放前画布高」算书脊缝,
// 缝宽炸 3 倍;须按缩后页高重估。② 画布宽 < 缝宽时曾产出负尺寸 QRect;
// 须返回空几何且 paint 安全跳过。
void DualPageWindowTest::spreadGeometryTinyAndTall() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DualTiny"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), paths, 0);
    w.controllerForTest()->nextSpread();               // 双页跨页
    w.resize(300, 1500);                               // 窄高:宽是约束边
    auto g = w.spreadGeometry();
    QVERIFY(!g.left.isEmpty());
    QVERIFY2(g.gutter.width() <= 3, "缝宽应随缩后页高(≈2px),不得沿用高画布口径");
    QVERIFY(g.left.width() > 0 && g.left.height() > 0);
    w.resize(29, 800);                                 // 画布宽 1px:放不下双页
    g = w.spreadGeometry();
    QVERIFY2(g.left.isEmpty() && g.right.isEmpty() && g.gutter.isEmpty(),
             "极窄画布应返回空几何,而非负尺寸矩形");
    QImage shot(w.size(), QImage::Format_ARGB32);
    w.render(&shot);                                   // 空几何下 paint 不崩
    QVERIFY(!shot.isNull());
}

// 复核修正(Codex 低):小封面高度预算不足时文字逐级降档(丢 kicker→丢卷号行),
// 书名字号钳可用高;此处冒烟保障不崩不越界。
void DualPageWindowTest::coverPlaceholderTinySmoke() {
    QStringList missing;
    for (int i = 0; i < 6; ++i)
        missing << QStringLiteral("/nonexistent/tiny%1.png").arg(i);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DualTinyC"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), missing, 0);
    w.resize(1000, 152);                               // 页高约 40px
    QImage shot(w.size(), QImage::Format_ARGB32);
    w.render(&shot);
    QVERIFY(!shot.isNull());
}

void DualPageWindowTest::runningPrefetchPromotesWithoutDuplicateRead() {
    PageRegistry registry;
    const auto paths = fakePages(6);
    const auto neighbor = registry.state(paths[1]);
    neighbor->blockRead.store(true);
    std::unique_ptr<DualPageWindow> window;
    const auto release = qScopeGuard([&] { registry.releaseAll(); });
    window = std::make_unique<DualPageWindow>(&registry, paths, 0);
    auto* loader = window->findChild<ImageLoadCoordinator*>();
    QVERIFY(loader);
    QTRY_COMPARE(neighbor->reads.load(), 1);
    // Initial cover prefetch [1,2] becomes the current spread. Its opaque read
    // remains blocked across navigation so a fresh read would be observable.
    window->controllerForTest()->nextSpread();
    neighbor->releaseRead.release();
    QTRY_VERIFY(!loader->busy());
    QVERIFY(window->cachedForTest(1)); QVERIFY(window->cachedForTest(2));
    QCOMPARE(neighbor->opens.load(), 1);
    QCOMPARE(neighbor->reads.load(), 1);
    QCOMPARE(registry.state(paths[2])->reads.load(), 1);
}

void DualPageWindowTest::initialMiddleSpreadPrefetchesForwardFirst() {
    PageRegistry registry;
    const auto paths = fakePages(12);
    for (const auto& path : paths) registry.state(path)->pauseEveryRead.store(true);
    // Allow only the current [5,6] to complete. The first two neighboring reads
    // then remain blocked, making the selected side observable without sleeps.
    registry.state(paths[5])->releaseRead.release();
    registry.state(paths[6])->releaseRead.release();
    std::unique_ptr<DualPageWindow> window;
    const auto cleanup = qScopeGuard([&] { registry.releaseAll(); });
    window = std::make_unique<DualPageWindow>(&registry, paths, 5);
    if (janus::base::heavyWorkLimit() == 1) {
        QTRY_COMPARE(registry.state(paths[7])->reads.load() + registry.state(paths[8])->reads.load(), 1);
        // Worker admission does not promise which of these two starts first.
        // Let that actual reader finish so the other can acquire the only permit.
        const int reading = registry.state(paths[7])->reads.load() ? 7 : 8;
        QCOMPARE(registry.state(paths[3])->opens.load(), 0);
        QCOMPARE(registry.state(paths[4])->opens.load(), 0);
        registry.state(paths[reading])->releaseRead.release();
    }
    QTRY_COMPARE(registry.state(paths[7])->reads.load(), 1);
    QTRY_COMPARE(registry.state(paths[8])->reads.load(), 1);
    QCOMPARE(registry.state(paths[3])->opens.load(), 0);
    QCOMPARE(registry.state(paths[4])->opens.load(), 0);
    QCOMPARE(registry.state(paths[5])->reads.load(), 1);
    QCOMPARE(registry.state(paths[6])->reads.load(), 1);
    auto* loader = window->findChild<ImageLoadCoordinator*>();
    QVERIFY(loader);
    QCOMPARE(loader->activeCount(), 2);
}

void DualPageWindowTest::prefetchFollowsLogicalMovement_data() {
    QTest::addColumn<int>("startPage");
    QTest::addColumn<int>("setupPage");
    QTest::addColumn<QString>("action");
    QTest::addColumn<int>("targetPage");
    QTest::addColumn<QList<int>>("current");
    QTest::addColumn<QList<int>>("preferred");
    QTest::addColumn<QList<int>>("opposite");
    QTest::newRow("actual-forward") << 3 << -1 << QStringLiteral("page") << 11
        << QList<int>{11, 12} << QList<int>{13, 14} << QList<int>{9, 10};
    QTest::newRow("actual-backward") << 15 << -1 << QStringLiteral("page") << 9
        << QList<int>{9, 10} << QList<int>{7, 8} << QList<int>{11, 12};
    QTest::newRow("rtl-preserves-initial-forward") << 9 << -1 << QStringLiteral("rtl") << -1
        << QList<int>{9, 10} << QList<int>{11, 12} << QList<int>{7, 8};
    QTest::newRow("cover-repair-preserves-forward") << 9 << -1 << QStringLiteral("cover") << -1
        << QList<int>{8, 9} << QList<int>{10, 11} << QList<int>{6, 7};
    QTest::newRow("rtl-preserves-backward") << 15 << 9 << QStringLiteral("rtl") << -1
        << QList<int>{9, 10} << QList<int>{7, 8} << QList<int>{11, 12};
    QTest::newRow("cover-repair-preserves-backward") << 15 << 9 << QStringLiteral("cover") << -1
        << QList<int>{8, 9} << QList<int>{6, 7} << QList<int>{10, 11};
    QTest::newRow("same-spread-preserves-backward") << 15 << 9 << QStringLiteral("page") << 10
        << QList<int>{9, 10} << QList<int>{7, 8} << QList<int>{11, 12};
    QTest::newRow("actual-forward-replaces-backward") << 15 << 9 << QStringLiteral("page") << 13
        << QList<int>{13, 14} << QList<int>{15, 16} << QList<int>{11, 12};
}

void DualPageWindowTest::prefetchFollowsLogicalMovement() {
    QFETCH(int, startPage);
    QFETCH(int, setupPage);
    QFETCH(QString, action);
    QFETCH(int, targetPage);
    QFETCH(QList<int>, current);
    QFETCH(QList<int>, preferred);
    QFETCH(QList<int>, opposite);
    PageRegistry registry;
    const auto paths = fakePages(20);
    std::unique_ptr<DualPageWindow> window;
    const auto cleanup = qScopeGuard([&] { registry.releaseAll(); });
    // No cache hits can hide a wrong neighbor order. The current holders still
    // preserve the exact images, including across the RTL/layout-only changes.
    window = std::make_unique<DualPageWindow>(&registry, paths, startPage, nullptr, nullptr, 0);
    auto* loader = window->findChild<ImageLoadCoordinator*>();
    QVERIFY(loader);
    QTRY_VERIFY(!loader->busy());
    if (setupPage >= 0) {
        window->controllerForTest()->goToPage(setupPage);
        QTRY_VERIFY(!loader->busy());
    }
    QList<int> opensBefore, readsBefore;
    for (const auto& path : paths) {
        const auto state = registry.state(path);
        opensBefore.append(state->opens.load());
        readsBefore.append(state->reads.load());
        state->pauseEveryRead.store(true);
    }
    for (int page : current) registry.state(paths[page])->releaseRead.release();
    if (action == QStringLiteral("page")) window->controllerForTest()->goToPage(targetPage);
    else if (action == QStringLiteral("rtl")) window->controllerForTest()->setDirection(ReadDir::RTL);
    else if (action == QStringLiteral("cover")) window->controllerForTest()->setCoverAlone(false);
    else QFAIL("Unknown navigation fixture action");
    const auto spread = window->controllerForTest()->currentSpread();
    QCOMPARE(spread.left, current[0]);
    QCOMPARE(spread.right, current[1]);
    if (janus::base::heavyWorkLimit() == 1) {
        const int first = preferred[0], second = preferred[1];
        QTRY_COMPARE(registry.state(paths[first])->reads.load() - readsBefore[first]
                         + registry.state(paths[second])->reads.load() - readsBefore[second], 1);
        const int reading = registry.state(paths[first])->reads.load() > readsBefore[first] ? first : second;
        for (int page : opposite)
            QCOMPARE(registry.state(paths[page])->opens.load(), opensBefore[page]);
        registry.state(paths[reading])->releaseRead.release();
    }
    for (int page : preferred) {
        QTRY_COMPARE(registry.state(paths[page])->opens.load(), opensBefore[page] + 1);
        QTRY_COMPARE(registry.state(paths[page])->reads.load(), readsBefore[page] + 1);
    }
    for (int page : opposite)
        QCOMPARE(registry.state(paths[page])->opens.load(), opensBefore[page]);
    QCOMPARE(loader->activeCount(), 2);
    QCOMPARE(loader->cacheBytes(), 0);
    for (const auto& path : paths) registry.state(path)->pauseEveryRead.store(false);
    registry.releaseAll();
    QTRY_VERIFY(!loader->busy());
}

void DualPageWindowTest::prefetchRespectsCoverAndEndpointSpreads_data() {
    QTest::addColumn<int>("pages");
    QTest::addColumn<int>("startPage");
    QTest::addColumn<bool>("coverAlone");
    QTest::addColumn<QList<int>>("expectedReads");
    QTest::newRow("empty") << 0 << 0 << true << QList<int>{};
    QTest::newRow("single") << 1 << 0 << true << QList<int>{0};
    QTest::newRow("cover-only-current") << 9 << 0 << true << QList<int>{0, 1, 2};
    QTest::newRow("no-cover-first-pair") << 8 << 0 << false << QList<int>{0, 1, 2, 3};
    QTest::newRow("cover-final-pair") << 9 << 8 << true << QList<int>{5, 6, 7, 8};
    QTest::newRow("cover-single-tail") << 8 << 7 << true << QList<int>{5, 6, 7};
    QTest::newRow("no-cover-single-tail") << 9 << 8 << false << QList<int>{6, 7, 8};
}

void DualPageWindowTest::prefetchRespectsCoverAndEndpointSpreads() {
    QFETCH(int, pages);
    QFETCH(int, startPage);
    QFETCH(bool, coverAlone);
    QFETCH(QList<int>, expectedReads);
    class CoverPreference final : public janus::base::IConfigStore {
    public:
        explicit CoverPreference(bool cover) : cover(cover) {}
        QVariant get(const QString& key, const QVariant& fallback) const override {
            return key == QStringLiteral("dualPage/coverAlone") ? QVariant(cover) : fallback;
        }
        void set(const QString&, const QVariant&) override {}
        void remove(const QString&) override {}
        void sync() override {}
        bool cover;
    } config(coverAlone);
    PageRegistry registry;
    const auto paths = fakePages(pages);
    DualPageWindow window(&registry, paths, startPage, &config);
    auto* loader = window.findChild<ImageLoadCoordinator*>();
    QVERIFY(loader);
    QTRY_VERIFY(!loader->busy());
    QStringList expectedPaths;
    for (int page : expectedReads) {
        expectedPaths.append(paths[page]);
        QCOMPARE(registry.state(paths[page])->opens.load(), 1);
        QCOMPARE(registry.state(paths[page])->reads.load(), 1);
    }
    expectedPaths.sort();
    QCOMPARE(registry.openedPaths(), expectedPaths);
}

void DualPageWindowTest::cancelledOpenNeverReadsAndDropsQueuedNeighbors() {
    PageRegistry registry;
    const auto paths = fakePages();
    const auto old = registry.state(paths[0]);
    const auto other = registry.state(paths[1]);
    old->blockOpen.store(true); other->blockOpen.store(true);
    std::unique_ptr<DualPageWindow> window;
    const auto release = qScopeGuard([&] { registry.releaseAll(); });
    window = std::make_unique<DualPageWindow>(&registry, paths, 0);
    auto* loader = window->findChild<ImageLoadCoordinator*>();
    QVERIFY(loader);
    QTRY_COMPARE(old->opens.load(), 1);
    QCOMPARE(registry.state(paths[2])->opens.load(), 0);
    window->controllerForTest()->goToPage(6); // Current [5,6], neighbors [3,4,7].
    registry.releaseAll();
    QTRY_VERIFY(!loader->busy());
    QCOMPARE(old->reads.load(), 0);
    QCOMPARE(other->reads.load(), 0);
    QCOMPARE(registry.state(paths[2])->opens.load(), 0);
    QVERIFY(!window->cachedForTest(0));
    QVERIFY(window->cachedForTest(5)); QVERIFY(window->cachedForTest(6));
}

void DualPageWindowTest::closeDrainsWhileAllHeavyPermitsRemainOccupied() {
    std::atomic_int held{0};
    QSemaphore releasePermits;
    std::vector<std::thread> owners;
    const int permits = janus::base::heavyWorkLimit();
    for (int i = 0; i < permits; ++i) owners.emplace_back([&] {
        janus::base::HeavyWorkPermit permit;
        ++held;
        releasePermits.acquire();
    });
    PageRegistry registry;
    QPointer<DualPageWindow> window;
    const auto cleanup = qScopeGuard([&] {
        releasePermits.release(permits);
        for (auto& owner : owners) owner.join();
        delete window.data();
    });
    QTRY_COMPARE(held.load(), permits);
    const auto paths = fakePages();
    window = new DualPageWindow(&registry, paths, 0);
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->show();
    auto* loader = window->findChild<ImageLoadCoordinator*>();
    QVERIFY(loader); QVERIFY(loader->busy());
    window->close();
    // No permit is released by this test until after the window is destroyed.
    // Obsolete waiters must withdraw rather than acquire a budget slot to exit.
    QTRY_VERIFY(window.isNull());
    for (const auto& path : paths) QCOMPARE(registry.state(path)->opens.load(), 0);
    QCOMPARE(registry.liveBuffers(), 0);
}

void DualPageWindowTest::closeWaitsForOpaqueCodecAndReleasesAllImages() {
    PageRegistry registry;
    const auto paths = fakePages();
    const auto old = registry.state(paths[0]);
    old->blockRead.store(true);
    QPointer<DualPageWindow> window;
    const auto cleanup = qScopeGuard([&] { registry.releaseAll(); delete window.data(); });
    window = new DualPageWindow(&registry, paths, 0);
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->show();
    auto* loader = window->findChild<ImageLoadCoordinator*>();
    QVERIFY(loader);
    int drains = 0;
    bool releasedAtDrain = false;
    connect(loader, &ImageLoadCoordinator::drained, this, [&] {
        ++drains;
        releasedAtDrain = registry.liveBuffers() == 0;
    });
    QTRY_COMPARE(old->reads.load(), 1);
    window->close();
    QVERIFY(window); QVERIFY(!window->isVisible());
    QCOMPARE(drains, 0);
    old->releaseRead.release();
    QTRY_VERIFY(window.isNull());
    QCOMPARE(drains, 1);
    QVERIFY(releasedAtDrain);
    QCOMPARE(registry.liveBuffers(), 0);
}

void DualPageWindowTest::failedPageRetriesOnNextRequest() {
    PageRegistry registry;
    const auto paths = fakePages();
    const auto bad = registry.state(paths[0]);
    bad->fail.store(true);
    DualPageWindow window(&registry, paths, 0);
    auto* loader = window.findChild<ImageLoadCoordinator*>();
    QVERIFY(loader);
    QTRY_VERIFY(!loader->busy());
    QCOMPARE(bad->reads.load(), 1); QVERIFY(!window.cachedForTest(0));
    bad->fail.store(false);
    window.controllerForTest()->setDirection(ReadDir::RTL);
    QTRY_VERIFY(!loader->busy());
    QCOMPARE(bad->reads.load(), 2); QVERIFY(window.cachedForTest(0));
}

void DualPageWindowTest::fullFramePreservesDepthAlphaAndColorSpace() {
    PageRegistry registry;
    const auto paths = fakePages();
    DualPageWindow window(&registry, paths, 0);
    auto* loader = window.findChild<ImageLoadCoordinator*>();
    QVERIFY(loader);
    QTRY_VERIFY(!loader->busy());
    const QImage image = window.decodePage(0);
    QCOMPARE(image.format(), QImage::Format_RGBA64);
    QCOMPARE(image.colorSpace(), QColorSpace(QColorSpace::AdobeRgb));
    QCOMPARE(image.pixelColor(0, 0).rgba64(), QRgba64::fromRgba64(1111, 22222, 33333, 44444));
    window.controllerForTest()->setDirection(ReadDir::RTL);
    QImage painted(window.size(), QImage::Format_RGB32);
    window.render(&painted);
    QTRY_VERIFY(!loader->busy());
    QCOMPARE(registry.state(paths[0])->reads.load(), 1);
    for (const auto& path : paths) QCOMPARE(registry.state(path)->scaledReads.load(), 0);
}

void DualPageWindowTest::oversizedCurrentFrameSurvivesDirectionChangesAndReleasesOnClose() {
    PageRegistry registry;
    const auto paths = fakePages();
    DualPageWindow window(&registry, paths, 0, nullptr, nullptr, 1024);
    auto* loader = window.findChild<ImageLoadCoordinator*>();
    QVERIFY(loader);
    QTRY_VERIFY(!loader->busy());
    // Each returned RGBA64 image is 1536 bytes, so only the window can retain
    // its current frame. No large allocation or second image cache is used.
    QCOMPARE(loader->cacheBytes(), 0);
    QVERIFY(!window.cachedForTest(0));
    QCOMPARE(registry.state(paths[0])->reads.load(), 1);
    QCOMPARE(registry.state(paths[0])->liveBuffers.load(), 1);
    for (int i = 0; i < 4; ++i) {
        window.controllerForTest()->setDirection(i % 2 ? ReadDir::LTR : ReadDir::RTL);
        QImage shot(window.size(), QImage::Format_RGB32);
        window.render(&shot);
        QTRY_VERIFY(!loader->busy());
        QCOMPARE(registry.state(paths[0])->reads.load(), 1);
        QCOMPARE(registry.state(paths[0])->liveBuffers.load(), 1);
    }
    window.close();
    QTRY_VERIFY(!loader->busy());
    QCOMPARE(loader->cacheBytes(), 0);
    QCOMPARE(loader->pendingBytes(), 0);
    QCOMPARE(registry.liveBuffers(), 0);
}

void DualPageWindowTest::changedCurrentFileInvalidatesOversizedHolder() {
    QTemporaryDir dir; QVERIFY(dir.isValid());
    QFile file(dir.filePath("current.png"));
    QVERIFY(file.open(QIODevice::WriteOnly)); file.write("original"); file.close();
    PageRegistry registry;
    const auto current = registry.state(file.fileName());
    DualPageWindow window(&registry, {file.fileName()}, 0, nullptr, nullptr, 1024);
    auto* loader = window.findChild<ImageLoadCoordinator*>();
    QVERIFY(loader);
    QTRY_VERIFY(!loader->busy());
    QCOMPARE(current->reads.load(), 1); QCOMPARE(current->liveBuffers.load(), 1);
    QVERIFY(!window.cachedForTest(0));
    QVERIFY(file.open(QIODevice::Append)); file.write("new version"); file.close();
    window.controllerForTest()->setDirection(ReadDir::RTL);
    QTRY_VERIFY(!loader->busy());
    QCOMPARE(current->reads.load(), 2);
    QCOMPARE(current->liveBuffers.load(), 1);
    window.close();
    QTRY_VERIFY(!loader->busy());
    QCOMPARE(current->liveBuffers.load(), 0);
}

void DualPageWindowTest::topBarControlsDriveController() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DualBar"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    DualPageWindow w(ctx.imageSources(), paths, 0);
    w.resize(1200, 760);
    auto* single = w.findChild<QPushButton*>(QStringLiteral("readerSingle"));
    auto* dual = w.findChild<QPushButton*>(QStringLiteral("readerDouble"));
    auto* dir = w.findChild<QPushButton*>(QStringLiteral("readerDirection"));
    auto* cover = w.findChild<QPushButton*>(QStringLiteral("readerCover"));
    QVERIFY(single && dual && dir && cover);
    QVERIFY(dual->isChecked());
    QCOMPARE(single->focusPolicy(), Qt::NoFocus);       // 空格 / 方向键留给翻页
    single->click();
    QVERIFY(w.controllerForTest()->singlePage());
    QCOMPARE(w.controllerForTest()->spreadCount(), 6);  // 每页自成一个跨页
    QVERIFY(!cover->isEnabled());                       // 单页没有配对,封面偏移不起作用
    dual->click();
    QVERIFY(!w.controllerForTest()->singlePage());
    QCOMPARE(w.controllerForTest()->spreadCount(), 4);
    dir->click();
    QVERIFY(w.controllerForTest()->direction() == ReadDir::RTL);
    QVERIFY(cover->isChecked());
    cover->click();
    QVERIFY(!w.controllerForTest()->coverAlone());
    QVERIFY(!cover->isChecked());
    QVERIFY(!w.findChild<QPushButton*>(QStringLiteral("readerExit"))->accessibleName().isEmpty());
}

void DualPageWindowTest::continuousStripScrollsPagesInOrder() {
    PageRegistry registry;
    const auto paths = fakePages(12);
    DualPageWindow w(&registry, paths, 4);
    w.resize(1000, 700);
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    auto* cont = w.findChild<QPushButton*>(QStringLiteral("readerContinuous"));
    QVERIFY(cont);
    QTest::mouseClick(cont, Qt::LeftButton);
    QVERIFY(w.continuousMode());
    QVERIFY(cont->isChecked());
    QVERIFY(w.findChild<QPushButton*>(QStringLiteral("readerDirection"))->isHidden());
    QCOMPARE(w.continuousPage(), 3);                       // 从当前跨页 [3,4] 的左页接着读

    // 页按顺序竖排,中间隔着页间隙;解出来后按真实开本(16×12)重排。
    QTRY_COMPARE(w.continuousPageRect(4).height(), qRound(w.continuousPageRect(4).width() * 0.75));
    const QRect p4 = w.continuousPageRect(4), p5 = w.continuousPageRect(5);
    QCOMPARE(p5.top() - p4.bottom() - 1, w.pageGap());
    w.setPageGap(24);
    QCOMPARE(w.continuousPageRect(5).top() - w.continuousPageRect(4).bottom() - 1, 24);

    // 键盘往下翻一页、滚轮往回滚。
    w.setFocus();
    QTest::keyClick(&w, Qt::Key_Right);
    QCOMPARE(w.continuousPage(), 4);
    const Spread follow = w.controllerForTest()->currentSpread();     // 控制器跟着走
    QVERIFY(follow.left == 4 || follow.right == 4);
    QWheelEvent wheel(QPointF(500, 350), w.mapToGlobal(QPointF(500, 350)), {}, QPoint(0, 2400),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&w, &wheel);
    QVERIFY(w.continuousPage() < 4);
    QImage shot(w.size(), QImage::Format_ARGB32);
    w.render(&shot);                                       // 连续模式可画

    // 回到双页:停在刚才读的那页所在的跨页。
    const int reading = w.continuousPage();
    QTest::mouseClick(w.findChild<QPushButton*>(QStringLiteral("readerDouble")), Qt::LeftButton);
    QVERIFY(!w.continuousMode());
    const Spread sp = w.controllerForTest()->currentSpread();
    QVERIFY(sp.left == reading || sp.right == reading);
}

void DualPageWindowTest::continuousStripFailedPageRetries() {
    PageRegistry registry;
    const auto paths = fakePages(6);
    registry.state(paths[1])->fail.store(true);
    DualPageWindow w(&registry, paths, 0);
    w.resize(1000, 900);
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    w.setContinuousMode(true);
    QTRY_VERIFY(w.pageFailedForTest(1));
    QTRY_COMPARE(w.continuousPageRect(1).height(), 56);    // 坏页只占一条
    const QRect retry = w.continuousRetryRect(1);
    QVERIFY(!retry.isEmpty());
    QVERIFY(w.continuousRetryRect(0).isEmpty());
    const int readsBefore = registry.state(paths[1])->reads.load();
    QTest::mouseClick(&w, Qt::LeftButton, Qt::NoModifier, retry.center());
    QTRY_VERIFY(registry.state(paths[1])->reads.load() > readsBefore);
}

void DualPageWindowTest::failedPageOffersRetryAndSkip() {
    PageRegistry registry;
    const auto paths = fakePages(8);
    registry.state(paths[1])->fail.store(true);
    DualPageWindow w(&registry, paths, 0);
    w.resize(1000, 700);
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));
    w.controllerForTest()->nextSpread();               // [1,2]
    QTRY_VERIFY(w.pageFailedForTest(1));
    QVERIFY(!w.pageFailedForTest(2));
    const QRect retry = w.pageActionRectForTest(1, true);
    const QRect skip = w.pageActionRectForTest(1, false);
    QVERIFY(!retry.isEmpty() && !skip.isEmpty());
    QVERIFY(w.pageActionRectForTest(2, true).isEmpty());
    QImage shot(w.size(), QImage::Format_ARGB32);
    w.render(&shot);                                   // 无法显示页可画
    // 重试:清掉失败记号重新解码(源仍坏 → 再次失败)
    const int readsBefore = registry.state(paths[1])->reads.load();
    QTest::mouseClick(&w, Qt::LeftButton, Qt::NoModifier, retry.center());
    QVERIFY(!w.pageFailedForTest(1));
    QTRY_VERIFY(registry.state(paths[1])->reads.load() > readsBefore);
    QTRY_VERIFY(w.pageFailedForTest(1));
    QCOMPARE(w.controllerForTest()->spreadIndex(), 1); // 点按钮不翻页
    QTest::mouseClick(&w, Qt::LeftButton, Qt::NoModifier, skip.center());
    QCOMPARE(w.controllerForTest()->spreadIndex(), 2); // 跳过此页 = 下一跨页
}

void DualPageWindowTest::immersiveHintShownOnce() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DualHint"));
    cfg.set(QStringLiteral("dualPage/immersiveHintShown"), false);
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    {
        DualPageWindow w(ctx.imageSources(), paths, 0, &cfg);
        auto* hint = w.findChild<QFrame*>(QStringLiteral("readerImmersiveHint"));
        QVERIFY(hint);
        QVERIFY(!hint->isHidden());
        QVERIFY(w.findChild<QWidget*>(QStringLiteral("readerTopBar"))->isHidden());   // 提示时顶栏让位
        w.findChild<QPushButton*>(QStringLiteral("readerHintOk"))->click();
        QVERIFY(hint->isHidden());
        QVERIFY(!w.findChild<QWidget*>(QStringLiteral("readerTopBar"))->isHidden());
        QVERIFY(cfg.get(QStringLiteral("dualPage/immersiveHintShown"), false).toBool());
    }
    DualPageWindow again(ctx.imageSources(), paths, 0, &cfg);
    QVERIFY(again.findChild<QFrame*>(QStringLiteral("readerImmersiveHint"))->isHidden());
}

void DualPageWindowTest::lastReadRecordedPerArchive() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DualLast"));
    cfg.set(QStringLiteral("dualPage/lastRead"), QString());
    cfg.set(QStringLiteral("dualPage/immersiveHintShown"), true);
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    const QString book = QDir(tmp.path()).absoluteFilePath(QStringLiteral("海港灯塔 第03话.cbz"));
    QCOMPARE(DualPageWindow::lastRead(&cfg, book).page, -1);
    {
        DualPageWindow w(ctx.imageSources(), paths, 0, &cfg);
        w.setBookSource(book);
        w.controllerForTest()->goToPage(4);            // 封面单页:[0],[1,2],[3,4],[5]
        w.close();
    }
    const auto last = DualPageWindow::lastRead(&cfg, book);
    QCOMPARE(last.page, 3);                            // 记跨页左页
    QVERIFY(last.when.isValid());
    QCOMPARE(DualPageWindow::lastRead(&cfg, book.toUpper()).page, 3);   // 路径不分大小写
    QCOMPARE(DualPageWindow::lastRead(&cfg, book + QStringLiteral(".other")).page, -1);
    {
        DualPageWindow w(ctx.imageSources(), paths, 0, &cfg);
        w.setBookSource(book);                         // 停在封面关掉 = 清掉记录
        w.close();
    }
    QCOMPARE(DualPageWindow::lastRead(&cfg, book).page, -1);
}

void DualPageWindowTest::gapSliderAndScrubThemeAccent() {
    PageRegistry registry;
    const auto paths = fakePages(8);
    registry.state(paths[2])->fail.store(true);
    DualPageWindow w(&registry, paths, 0);
    w.resize(1000, 700);
    w.show();
    QVERIFY(QTest::qWaitForWindowExposed(&w));

    auto* slider = w.findChild<QSlider*>(QStringLiteral("readerGap"));
    QVERIFY(slider);
    slider->setValue(18);
    QCOMPARE(w.pageGap(), 18);
    w.setPageGap(22);
    QCOMPARE(slider->value(), 22);

    const QRect scrub = w.scrubTrackRect();
    QVERIFY(!scrub.isEmpty());
    QTest::mouseMove(&w, scrub.center());
    QCoreApplication::processEvents();

    w.controllerForTest()->goToPage(2);
    QTRY_VERIFY(w.pageFailedForTest(2));

    for (bool dark : {false, true}) {
        QPalette pal = w.palette();
        pal.setColor(QPalette::Window, dark ? QColor(20, 22, 26) : QColor(246, 247, 249));
        w.setPalette(pal);
        QEvent ev(QEvent::PaletteChange);
        QCoreApplication::sendEvent(&w, &ev);
        QImage shot(w.size(), QImage::Format_ARGB32);
        w.render(&shot);
        QVERIFY(!shot.isNull());
    }
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(DualPageWindow, DualPageWindowTest)
#include "DualPageWindowTest.moc"
