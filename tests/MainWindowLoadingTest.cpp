// R1/T3.1(规划R1):白屏修复——缓存未命中不再立即清屏,保留旧帧 150ms,
// 超时仍未 opened/error 才显示加载指示;首开(无旧帧)立即显示;opened/
// error 到达即停表(含「快图跟在慢图后」的定时器取消竞态)。
// 测试缝:高优先级慢源注册进 registry(接口全虚,零产品代码改动),按
// .slowpng/.slowbad 扩展认领,readFrame 睡 400ms 后出图/出空(失败)。

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IImageSource.h"

#include <QtTest>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>
#include <QThread>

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

}  // namespace

class MainWindowLoadingTest : public QObject {
    Q_OBJECT

    QTemporaryDir m_tmp;
    base::ConfigStore* m_cfg = nullptr;

    struct Ctx {
        core::CoreContext ctx;
        explicit Ctx(base::IConfigStore* cfg)
            : ctx(&base::Logger::instance(), cfg) {
            ctx.registerBuiltinImageSources();
            ctx.imageSources()->registerSource(std::make_shared<SlowSource>());
        }
    };

    // 等待文档 opened(currentImage 非空)——与 harness 同语义。
    static bool waitOpened(core::CoreContext& ctx, int timeoutMs) {
        QElapsedTimer t; t.start();
        while (ctx.document()->currentImage().isNull() && t.elapsed() < timeoutMs)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        return !ctx.document()->currentImage().isNull();
    }

private slots:
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        m_cfg = new base::ConfigStore(QStringLiteral("JanusPicTest"),
                                      QStringLiteral("MainWindowLoading"));
    }
    void cleanupTestCase() { delete m_cfg; }

    // 慢源未命中:150ms 内旧帧保留、无加载指示;超时后显示;opened 后消失。
    void slowKeepsOldFrameUntilThreshold() {
        QDir dir(m_tmp.path());
        const QString png  = makePng(dir, QStringLiteral("old1.png"));
        const QString slow = makeStubFile(dir, QStringLiteral("s1.slowpng"));
        Ctx c(m_cfg);
        ui::MainWindow w(&c.ctx);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));

        w.openImage(png);
        QVERIFY(waitOpened(c.ctx, 5000));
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
        const QString a = makePng(dir, QStringLiteral("fa.png"));
        const QString b = makePng(dir, QStringLiteral("fb.png"), QColor(10, 60, 200));
        Ctx c(m_cfg);
        ui::MainWindow w(&c.ctx);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));

        w.openImage(a);
        QVERIFY(waitOpened(c.ctx, 5000));

        w.openImage(b);
        // 穿过 150ms 窗口持续监控:若定时器误触发,loading 会显示并保持
        //(无后续 opened 来隐藏),轮询必能抓住。
        QElapsedTimer t; t.start();
        while (t.elapsed() < 350) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            QVERIFY2(!w.loadingStateVisibleForTest(), "快图切换闪现了加载指示");
        }
        QCOMPARE(c.ctx.document()->currentPath(), b);
        QVERIFY(w.canvasHasImageForTest());
    }

    // 首开(画布无旧帧):立即显示加载指示,不等 150ms。
    void firstOpenShowsLoadingImmediately() {
        QDir dir(m_tmp.path());
        const QString slow = makeStubFile(dir, QStringLiteral("s2.slowpng"));
        Ctx c(m_cfg);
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
        const QString a    = makePng(dir, QStringLiteral("ra.png"));
        const QString b    = makePng(dir, QStringLiteral("rb.png"), QColor(220, 180, 30));
        const QString slow = makeStubFile(dir, QStringLiteral("s3.slowpng"));
        Ctx c(m_cfg);
        ui::MainWindow w(&c.ctx);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));

        w.openImage(a);
        QVERIFY(waitOpened(c.ctx, 5000));

        w.openImage(slow);        // t=0:启动 150ms 定时器
        QTest::qWait(50);
        w.openImage(b);           // 快图:loading 重启定时器,opened 立即停表
        QTRY_COMPARE_WITH_TIMEOUT(c.ctx.document()->currentPath(), b, 5000);
        QVERIFY(waitOpened(c.ctx, 5000));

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
        const QString png = makePng(dir, QStringLiteral("e1.png"));
        const QString bad = makeStubFile(dir, QStringLiteral("s4.slowbad"));
        Ctx c(m_cfg);
        ui::MainWindow w(&c.ctx);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));

        w.openImage(png);
        QVERIFY(waitOpened(c.ctx, 5000));

        w.openImage(bad);
        QTRY_VERIFY_WITH_TIMEOUT(w.loadingStateVisibleForTest(), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!w.loadingStateVisibleForTest(), 5000);   // error 替换 loading
        QVERIFY(!w.canvasHasImageForTest());   // 错误态:画布已清
    }
};

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    MainWindowLoadingTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "MainWindowLoadingTest.moc"
