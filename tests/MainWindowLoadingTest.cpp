// R1/T3.1(规划R1):白屏修复——缓存未命中不再立即清屏,保留旧帧 150ms,
// 超时仍未 opened/error 才显示加载指示;首开(无旧帧)立即显示;opened/
// error 到达即停表(含「快图跟在慢图后」的定时器取消竞态)。
// 测试缝:高优先级慢源注册进 registry(接口全虚,零产品代码改动),按
// .slowpng/.slowbad 扩展认领,readFrame 睡 400ms 后出图/出空(失败)。

#include "janus/ui/MainWindow.h"
#include <QHash>
#include <QElapsedTimer>
#include "HeavyWorkTestBudget.h"

#include "janus/base/ConfigStore.h"   // 含 IConfigStore 接口
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IImageSource.h"

#include <QtTest>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QListView>
#include <QPointer>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QThread>
#include <atomic>
#include <memory>

using namespace janus;

namespace {

QString makePng(const QDir& dir, const QString& name, QColor color = QColor(20, 140, 60)) {
    QImage img(64, 48, QImage::Format_RGB32);
    img.fill(color);
    const QString p = dir.absoluteFilePath(name);
    if (!img.save(p, "PNG")) qFatal("写测试图失败: %s", qPrintable(p));
    return p;
}

QString makeStubFile(const QDir& dir, const QString& name) {
    const QString p = dir.absoluteFilePath(name);
    QFile f(p);
    if (!f.open(QIODevice::WriteOnly)) qFatal("写桩文件失败: %s", qPrintable(p));
    f.write("slow-stub");
    return p;
}

class SlowStream : public core::IImageStream {
public:
    SlowStream(int delayMs, bool fail) : m_delayMs(delayMs), m_fail(fail) {}
    QSize  size() const noexcept override { return {64, 48}; }
    QImage readFrame(int) override {
        QThread::msleep(ulong(m_delayMs));
        if (m_fail) return {};
        QImage img(64, 48, QImage::Format_RGB32);
        img.fill(QColor(200, 40, 40));
        return img;
    }
private:
    int  m_delayMs;
    bool m_fail;
};

// 内存配置(undo 测试先例):不落注册表;prefetchNeighbors=0 隔离预读——
// 共享目录下 opened 触发的邻居预读会把慢源桩拉进 2 线程解码池,占满池后
// 快图排队超过 150ms 阈值,把「预读交叉」误报成「定时器闪现」。
class FakeConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& d = {}) const override {
        return values.value(k, d);
    }
    void set(const QString& k, const QVariant& v) override { values.insert(k, v); }
    void remove(const QString& k) override { values.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

class SlowSource : public core::IImageSource {
public:
    bool canHandle(const QByteArray&, const QString& filePath) const override {
        return filePath.endsWith(QStringLiteral(".slowpng")) ||
               filePath.endsWith(QStringLiteral(".slowbad"));
    }
    std::unique_ptr<core::IImageStream> open(const QString& filePath) override {
        return std::make_unique<SlowStream>(400, filePath.endsWith(QStringLiteral(".slowbad")));
    }
    QStringList supportedExtensions() const override {
        return {QStringLiteral("slowpng"), QStringLiteral("slowbad")};
    }
    int     priority() const override { return 100; }   // 抢在全部内置源之前
    QString name() const override { return QStringLiteral("slow-test-source"); }
};

struct CompareReopenState {
    std::atomic_bool releaseOld{false}, oldDestroyed{false}, timedOut{false};
    std::atomic_bool newStartedBeforeOldDestroyed{false};
    std::atomic_int oldCalls{0}, oldActive{0}, oldActiveAtDestroy{-1};
    std::atomic_int newCalls{0}, unselectedCalls{0};
};

class CompareReopenStream final : public core::IImageStream {
public:
    CompareReopenStream(std::shared_ptr<CompareReopenState> state, QString path)
        : m_state(std::move(state)), m_path(std::move(path)) {}
    // Larger than the filmstrip edge so thumbnail requests use their dedicated
    // scaled entry point; already-small images correctly use readFrame instead.
    QSize size() const noexcept override { return {640, 480}; }
    QImage readFrame(int) override {
        if (QFileInfo(m_path).fileName().startsWith(QStringLiteral("old"))) {
            ++m_state->oldCalls;
            ++m_state->oldActive;
            const auto active = qScopeGuard([&] { --m_state->oldActive; });
            QElapsedTimer timer; timer.start();
            while (!m_state->releaseOld.load()) {
                if (timer.elapsed() > 5000) {
                    m_state->timedOut.store(true);
                    return {};
                }
                QThread::msleep(1);
            }
        } else {
            ++m_state->newCalls;
            if (!m_state->oldDestroyed.load())
                m_state->newStartedBeforeOldDestroyed.store(true);
            if (QFileInfo(m_path).fileName().startsWith(QStringLiteral("new-a")))
                ++m_state->unselectedCalls;
        }
        return image();
    }
    // Filmstrips must not occupy the controlled full-resolution decode gate.
    QImage readFrameScaled(int, const QSize& target) override {
        QImage thumbnail(size().scaled(target, Qt::KeepAspectRatio), QImage::Format_RGB32);
        thumbnail.fill(Qt::green);
        return thumbnail;
    }
private:
    static QImage image() {
        QImage image(640, 480, QImage::Format_RGB32);
        image.fill(Qt::green);
        return image;
    }
    std::shared_ptr<CompareReopenState> m_state;
    QString m_path;
};

class CompareReopenSource final : public core::IImageSource {
public:
    explicit CompareReopenSource(std::shared_ptr<CompareReopenState> state)
        : m_state(std::move(state)) {}
    bool canHandle(const QByteArray&, const QString& path) const override {
        return path.endsWith(QStringLiteral(".comparewait"));
    }
    std::unique_ptr<core::IImageStream> open(const QString& path) override {
        return std::make_unique<CompareReopenStream>(m_state, path);
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("comparewait")}; }
    int priority() const override { return 100; }
    QString name() const override { return QStringLiteral("compare-reopen-test-source"); }
private:
    std::shared_ptr<CompareReopenState> m_state;
};

}  // namespace

class MainWindowLoadingTest : public QObject {
    Q_OBJECT

    QTemporaryDir m_tmp;

    struct Ctx {
        FakeConfig cfg;
        core::CoreContext ctx;
        Ctx() : ctx(&base::Logger::instance(), &cfg) {
            cfg.set(QStringLiteral("ui/perf/prefetchNeighbors"), 0);   // 隔离预读
            ctx.registerBuiltinImageSources();
            ctx.imageSources()->registerSource(std::make_shared<SlowSource>());
        }
    };

    // 强就绪等待:opened 事件已被 MainWindow 处理(m_shownPath 推进到目标)。
    // 「doc 帧非空」不够——onFrameReady 落帧后 opened 经 QueuedConnection 才
    // 派发,弱条件下断言会在视图/撤销接线前早退一个事件轮次(时序偶合绿)。
    static bool waitShown(ui::MainWindow& w, const QString& path, int timeoutMs) {
        QElapsedTimer t; t.start();
        while (w.shownPathForTest() != path && t.elapsed() < timeoutMs)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        return w.shownPathForTest() == path;
    }

private slots:
    void initTestCase() { QVERIFY(m_tmp.isValid()); }

    // 慢源未命中:150ms 内旧帧保留、无加载指示;超时后显示;opened 后消失。
    void slowKeepsOldFrameUntilThreshold() {
        QDir dir(m_tmp.path());
        QVERIFY(dir.mkpath(QStringLiteral("sub_slowKeeps")));
        QVERIFY(dir.cd(QStringLiteral("sub_slowKeeps")));
        const QString png  = makePng(dir, QStringLiteral("old1.png"));
        const QString slow = makeStubFile(dir, QStringLiteral("s1.slowpng"));
        Ctx c;
        ui::MainWindow w(&c.ctx);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));

        w.openImage(png);
        QVERIFY(waitShown(w, png, 5000));
        QVERIFY(w.canvasHasImageForTest());

        w.openImage(slow);                    // 慢源:400ms 解码
        QTest::qWait(60);                     // 阈值内
        QVERIFY2(w.canvasHasImageForTest(), "150ms 内旧帧被清空:白屏回归");
        QVERIFY2(!w.loadingStateVisibleForTest(), "150ms 内不应显示加载指示");

        QTRY_VERIFY_WITH_TIMEOUT(w.loadingStateVisibleForTest(), 2000);   // 超时显示
        QTRY_VERIFY_WITH_TIMEOUT(!w.loadingStateVisibleForTest(), 5000);  // opened 后消失
        QVERIFY(w.canvasHasImageForTest());
    }

    // 快图切换(解码 << 150ms):加载指示全程不闪现。
    void fastSwitchNeverFlashesLoading() {
        QDir dir(m_tmp.path());
        QVERIFY(dir.mkpath(QStringLiteral("sub_fast")));
        QVERIFY(dir.cd(QStringLiteral("sub_fast")));
        const QString a = makePng(dir, QStringLiteral("fa.png"));
        const QString b = makePng(dir, QStringLiteral("fb.png"), QColor(10, 60, 200));
        Ctx c;
        ui::MainWindow w(&c.ctx);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));

        w.openImage(a);
        QVERIFY(waitShown(w, a, 5000));

        w.openImage(b);
        // 穿过 150ms 窗口持续监控:若定时器误触发,loading 会显示并保持
        //(无后续 opened 来隐藏),轮询必能抓住。
        QElapsedTimer t; t.start();
        while (t.elapsed() < 350) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            QVERIFY2(!w.loadingStateVisibleForTest(), "快图切换闪现了加载指示");
        }
        QVERIFY(waitShown(w, b, 5000));
        QVERIFY(w.canvasHasImageForTest());
    }

    // 首开(画布无旧帧):立即显示加载指示,不等 150ms。
    void firstOpenShowsLoadingImmediately() {
        QDir dir(m_tmp.path());
        QVERIFY(dir.mkpath(QStringLiteral("sub_first")));
        QVERIFY(dir.cd(QStringLiteral("sub_first")));
        const QString slow = makeStubFile(dir, QStringLiteral("s2.slowpng"));
        Ctx c;
        ui::MainWindow w(&c.ctx);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));

        w.openImage(slow);
        QTest::qWait(30);
        QVERIFY2(w.loadingStateVisibleForTest(), "首开应立即显示加载指示");
        QTRY_VERIFY_WITH_TIMEOUT(!w.loadingStateVisibleForTest(), 5000);
    }

    // 竞态:慢图后紧跟快图——慢图的 150ms 定时器必须被 opened 停掉,
    // 快图显示后不得再冒出加载指示(Codex 设计门中级项的回归钉)。
    void fastAfterSlowCancelsPendingTimer() {
        QDir dir(m_tmp.path());
        QVERIFY(dir.mkpath(QStringLiteral("sub_race")));
        QVERIFY(dir.cd(QStringLiteral("sub_race")));
        const QString a    = makePng(dir, QStringLiteral("ra.png"));
        const QString b    = makePng(dir, QStringLiteral("rb.png"), QColor(220, 180, 30));
        const QString slow = makeStubFile(dir, QStringLiteral("s3.slowpng"));
        Ctx c;
        ui::MainWindow w(&c.ctx);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));

        w.openImage(a);
        QVERIFY(waitShown(w, a, 5000));

        w.openImage(slow);        // t=0:启动 150ms 定时器
        QTest::qWait(50);
        w.openImage(b);           // 快图:loading 重启定时器,opened 立即停表
        QVERIFY(waitShown(w, b, 5000));

        // 穿过两个定时器的原定触发点(slow: t=150;b: t≈60+150)。
        QElapsedTimer t; t.start();
        while (t.elapsed() < 400) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            QVERIFY2(!w.loadingStateVisibleForTest(), "已 opened 后加载指示不得再冒出");
        }
        QVERIFY(w.canvasHasImageForTest());
    }

    // 慢源失败:150ms 后显示加载指示,error 到达替换为错误态(停表对称性)。
    void slowFailureEndsInErrorState() {
        QDir dir(m_tmp.path());
        QVERIFY(dir.mkpath(QStringLiteral("sub_error")));
        QVERIFY(dir.cd(QStringLiteral("sub_error")));
        const QString png = makePng(dir, QStringLiteral("e1.png"));
        const QString bad = makeStubFile(dir, QStringLiteral("s4.slowbad"));
        Ctx c;
        ui::MainWindow w(&c.ctx);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));

        w.openImage(png);
        QVERIFY(waitShown(w, png, 5000));

        w.openImage(bad);
        QTRY_VERIFY_WITH_TIMEOUT(w.loadingStateVisibleForTest(), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!w.loadingStateVisibleForTest(), 5000);   // error 替换 loading
        QVERIFY(!w.canvasHasImageForTest());   // 错误态:画布已清
    }

    void compareReopenWaitsForDrainAndUsesLatestSelection_data() {
        QTest::addColumn<bool>("singleSlot");
        QTest::newRow("native-budget") << false;
        QTest::newRow("single-slot") << true;
    }

    void compareReopenWaitsForDrainAndUsesLatestSelection() {
        QFETCH(bool, singleSlot);
        HeavyWorkTestBudget budget(singleSlot);
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        QVERIFY(dir.mkdir(QStringLiteral("old")));
        QVERIFY(dir.mkdir(QStringLiteral("latest")));
        const QDir oldDir(dir.filePath(QStringLiteral("old")));
        const QDir latestDir(dir.filePath(QStringLiteral("latest")));
        const QString oldA = makeStubFile(oldDir, QStringLiteral("old-a.comparewait"));
        makeStubFile(oldDir, QStringLiteral("old-b.comparewait"));
        makeStubFile(latestDir, QStringLiteral("new-a.comparewait"));
        const QString latest = makeStubFile(latestDir, QStringLiteral("new-b.comparewait"));
        makeStubFile(latestDir, QStringLiteral("new-c.comparewait"));
        FakeConfig cfg;
        cfg.set(QStringLiteral("ui/general/startupMode"), QStringLiteral("blank"));
        cfg.set(QStringLiteral("ui/perf/prefetchNeighbors"), 0);
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        const auto state = std::make_shared<CompareReopenState>();
        ctx.imageSources()->registerSource(std::make_shared<CompareReopenSource>(state));
        ui::MainWindow window(&ctx);
        const auto unblock = qScopeGuard([&] { state->releaseOld.store(true); });
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(ctx.navigator()->setCurrent(oldA));
        QTRY_VERIFY(!ctx.navigator()->isScanning());
        QCOMPARE(ctx.navigator()->count(), 2);
        QVERIFY(QMetaObject::invokeMethod(&window, "onCompare", Qt::DirectConnection));
        QPointer<QWidget> old = window.findChild<QWidget*>(QStringLiteral("compareWindow"));
        QVERIFY(old);
        connect(old.data(), &QObject::destroyed, &window, [state] {
            state->oldActiveAtDestroy.store(state->oldActive.load());
            state->oldDestroyed.store(true);
        });
        QTRY_COMPARE(state->oldCalls.load(), budget.availableSlots());
        old->close();
        QVERIFY(old && !old->isVisible());
        QVERIFY(QMetaObject::invokeMethod(&window, "onCompare", Qt::DirectConnection));

        // Change both the directory and starting candidate after queuing the
        // command. The eventual open must use this selection, not the old one.
        QVERIFY(ctx.navigator()->setCurrent(latest));
        QTRY_VERIFY(!ctx.navigator()->isScanning());
        QCOMPARE(ctx.navigator()->count(), 3);
        QCOMPARE(ctx.navigator()->index(), 1);
        for (int i = 0; i < 4; ++i)
            QVERIFY(QMetaObject::invokeMethod(&window, "onCompare", Qt::DirectConnection));
        QCOMPARE(window.findChildren<QWidget*>(QStringLiteral("compareWindow"), Qt::FindDirectChildrenOnly).size(), 1);
        QVERIFY(old && !old->isVisible());
        QCOMPARE(state->newCalls.load(), 0);

        state->releaseOld.store(true);
        QTRY_VERIFY(old.isNull());
        QTRY_VERIFY(window.findChild<QWidget*>(QStringLiteral("compareWindow")));
        QPointer<QWidget> reopened = window.findChild<QWidget*>(QStringLiteral("compareWindow"));
        QVERIFY(reopened->isVisible());
        auto* strip = reopened->findChild<QListView*>(QStringLiteral("compareStrip"));
        QVERIFY(strip && strip->model());
        QCOMPARE(strip->model()->rowCount(), 3);
        QCOMPARE(strip->model()->data(strip->model()->index(0, 0)).toString(), QStringLiteral("new-a.comparewait"));
        QTRY_COMPARE(state->newCalls.load(), 2);
        QCOMPARE(state->unselectedCalls.load(), 0); // Initial panes are B/C, not A/B.
        QCOMPARE(state->oldCalls.load(), budget.availableSlots());
        QCOMPARE(state->oldActiveAtDestroy.load(), 0);
        QVERIFY(!state->newStartedBeforeOldDestroyed.load());
        QVERIFY(!state->timedOut.load());
        QCOMPARE(window.findChildren<QWidget*>(QStringLiteral("compareWindow"), Qt::FindDirectChildrenOnly).size(), 1);
        reopened->close();
        QTRY_VERIFY(reopened.isNull());
        QCoreApplication::processEvents();
        QVERIFY(!window.findChild<QWidget*>(QStringLiteral("compareWindow")));
        QCOMPARE(state->newCalls.load(), 2); // Repeated commands were consumed once.
    }

    void compareQueuedReopenDoesNotOutliveOwner_data() {
        QTest::addColumn<bool>("destroyOldFirst");
        QTest::addColumn<bool>("singleSlot");
        QTest::newRow("owner-during-drain") << false << false;
        QTest::newRow("owner-before-reopen-callback") << true << false;
        QTest::newRow("owner-during-drain-single-slot") << false << true;
        QTest::newRow("owner-before-reopen-callback-single-slot") << true << true;
    }

    void compareQueuedReopenDoesNotOutliveOwner() {
        QFETCH(bool, destroyOldFirst);
        QFETCH(bool, singleSlot);
        HeavyWorkTestBudget budget(singleSlot);
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QDir dir(tmp.path());
        const QString first = makeStubFile(dir, QStringLiteral("old-a.comparewait"));
        makeStubFile(dir, QStringLiteral("old-b.comparewait"));
        FakeConfig cfg;
        cfg.set(QStringLiteral("ui/general/startupMode"), QStringLiteral("blank"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        const auto state = std::make_shared<CompareReopenState>();
        ctx.imageSources()->registerSource(std::make_shared<CompareReopenSource>(state));
        auto window = std::make_unique<ui::MainWindow>(&ctx);
        const auto unblock = qScopeGuard([&] { state->releaseOld.store(true); });
        QVERIFY(ctx.navigator()->setCurrent(first));
        QTRY_VERIFY(!ctx.navigator()->isScanning());
        QCOMPARE(ctx.navigator()->count(), 2);
        QVERIFY(QMetaObject::invokeMethod(window.get(), "onCompare", Qt::DirectConnection));
        QPointer<QWidget> old = window->findChild<QWidget*>(QStringLiteral("compareWindow"));
        QVERIFY(old);
        QTRY_COMPARE(state->oldCalls.load(), budget.availableSlots());
        old->close();
        QVERIFY(QMetaObject::invokeMethod(window.get(), "onCompare", Qt::DirectConnection));
        state->releaseOld.store(true);
        // Direct deletion exercises the supported destructor safety drain. In
        // the second row it also queues reopening immediately before owner death.
        if (destroyOldFirst) delete old.data();
        window.reset();
        QVERIFY(old.isNull());
        QCoreApplication::processEvents();
        QCOMPARE(state->oldCalls.load(), budget.availableSlots());
        QCOMPARE(state->oldActive.load(), 0);
        QVERIFY(!state->timedOut.load());
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(MainWindowLoading) {
    QApplication app(argc, argv);
    MainWindowLoadingTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "MainWindowLoadingTest.moc"
