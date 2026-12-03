// F18 片3c:MainWindow APNG 异步接通 E2E——真 APNG(.apng/.png 后缀)开图
// 后异步安装帧序列播放器(objectName=apngPlayer 探测,类型不出 DLL);
// 三条世代失效用例(设计一审高1/二审高1):解码中关档、解码中开新图、
// 解码中编辑冻结,均不得安装旧动画(经 setApngDecodeDelayForTest 制造
// 确定性窗口);静态 PNG 不受影响且保持可编辑。

#include "janus/ui/MainWindow.h"
#include <QHash>
#include <QElapsedTimer>
#include "janus/uikit/IImageEditUiService.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/ServiceLocator.h"

#include "ApngFixtures.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>

using namespace janus;

namespace {

QString writeImage(const QDir& dir, const QString& name, QColor color) {
    QImage image(64, 48, QImage::Format_RGB32);
    image.fill(color);
    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, "PNG")) qFatal("写测试图失败: %s", qPrintable(path));
    return path;
}

// 2×2 双帧 APNG(结构A:红→蓝,100ms)。首帧全红便于像素断言。
QString writeApng(const QDir& dir, const QString& name) {
    const QByteArray bytes = apngfx::buildApng(
        {2, 2},
        {apngfx::FrameSpec{apngfx::solid(2, 2, Qt::red)},
         apngfx::FrameSpec{apngfx::solid(2, 2, Qt::blue)}},
        /*defaultImageInAnimation=*/true);
    if (bytes.isEmpty()) return {};
    const QString path = dir.absoluteFilePath(name);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return {};
    f.write(bytes);
    return path;
}

QImage tile(QColor c) {
    QImage img(64, 48, QImage::Format_ARGB32);
    img.fill(c);
    return img;
}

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

// 解码延迟注入的作用域守卫(先例三审低2:断言失败不得污染后续用例)。
struct DelayGuard {
    explicit DelayGuard(int ms) { ui::MainWindow::setApngDecodeDelayForTest(ms); }
    ~DelayGuard() { ui::MainWindow::setApngDecodeDelayForTest(0); }
};

}  // namespace

class MainWindowApngTest : public QObject {
    Q_OBJECT

    struct Env {
        FakeConfig cfg;
        std::unique_ptr<core::CoreContext> ctx;
        std::unique_ptr<ui::MainWindow> window;
        uikit::IImageEditUiService* edit = nullptr;
        QAction* undoAct = nullptr;
        QAction* openedProbe = nullptr;
    };

    bool makeEnv(Env& e, const QString& firstImage) {
        e.ctx = std::make_unique<core::CoreContext>(&base::Logger::instance(), &e.cfg);
        e.ctx->registerBuiltinImageSources();
        e.window = std::make_unique<ui::MainWindow>(e.ctx.get());
        e.edit = e.ctx->services()->get<uikit::IImageEditUiService>();
        e.undoAct = e.window->findChild<QAction*>(QStringLiteral("actEditUndo"));
        e.openedProbe = e.window->findChild<QAction*>(QStringLiteral("actFileRename"));
        if (!e.edit || !e.undoAct || !e.openedProbe) return false;
        e.window->openImage(firstImage);
        return true;
    }

    static QObject* playerOf(Env& e) {
        return e.window->findChild<QObject*>(QStringLiteral("apngPlayer"));
    }

    static bool waitPlayer(Env& e, int timeoutMs = 8000) {
        QElapsedTimer t; t.start();
        while (t.elapsed() < timeoutMs) {
            if (playerOf(e)) return true;
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        }
        return false;
    }

    // 静态帧就绪(像素+opened 探针合取,惯例见 MainWindowUndoTest)。
    static bool waitPixel(Env& e, QColor expect, int timeoutMs = 5000) {
        QElapsedTimer t; t.start();
        while (t.elapsed() < timeoutMs) {
            const QImage img = e.edit->currentImage();
            if (!img.isNull() && img.pixelColor(0, 0) == expect
                && e.openedProbe && e.openedProbe->isEnabled())
                return true;
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        }
        return false;
    }

    // 泵事件循环固定时长(等待「不该发生的事」须实际流逝时间)。
    static void pumpFor(int ms) {
        QElapsedTimer t; t.start();
        while (t.elapsed() < ms)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    }

private slots:
    void openApngExtensionInstallsPlayer() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        Env e;
        QVERIFY(makeEnv(e, writeApng(QDir(tmp.path()), QStringLiteral("a.apng"))));
        QVERIFY(waitPlayer(e));                       // 异步安装
        // 安装后与 QMovie 通道同语义:撤销置灰。
        QVERIFY(!e.undoAct->isEnabled());
    }

    void openPngExtensionApngInstallsPlayer() {
        // 真实世界 APNG 多以 .png 分发(设计 §3.3 嗅探路径)。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        Env e;
        QVERIFY(makeEnv(e, writeApng(QDir(tmp.path()), QStringLiteral("a.png"))));
        QVERIFY(waitPlayer(e));
    }

    void staticPngStaysEditable() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        Env e;
        QVERIFY(makeEnv(e, writeImage(dir, QStringLiteral("s.png"), Qt::green)));
        QVERIFY(waitPixel(e, Qt::green));
        pumpFor(150);                                 // 静态图永不装播放器
        QVERIFY(!playerOf(e));
        QVERIFY(e.edit->applyImage(tile(Qt::red)));
        QVERIFY(e.undoAct->isEnabled());              // 可编辑可撤销
    }

    void closeDuringDecodeDoesNotInstall() {
        // 世代失效①:解码中关档——旧动画不得复活画布(二审高1)。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        DelayGuard delay(300);
        Env e;
        QVERIFY(makeEnv(e, writeApng(QDir(tmp.path()), QStringLiteral("a.apng"))));
        QVERIFY(waitPixel(e, Qt::red));               // 静态首帧已显示
        QVERIFY(!playerOf(e));                        // 解码窗口内尚未安装
        e.ctx->document()->close();
        pumpFor(700);                                 // 越过解码完成点
        QVERIFY(!playerOf(e));                        // 不安装
        QVERIFY(e.edit->currentImage().isNull());     // 画布保持关闭态
    }

    void switchDuringDecodeDoesNotInstallOld() {
        // 世代失效②:解码中开新图(静态)——旧动画不得盖到新图。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QString stat = writeImage(dir, QStringLiteral("s.png"), Qt::green);
        DelayGuard delay(300);
        Env e;
        QVERIFY(makeEnv(e, writeApng(dir, QStringLiteral("a.apng"))));
        QVERIFY(waitPixel(e, Qt::red));
        e.window->openImage(stat);
        QVERIFY(waitPixel(e, Qt::green));             // 新图落地
        pumpFor(700);
        QVERIFY(!playerOf(e));                        // 旧动画被世代闸丢弃
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::green));
    }

    void editFreezeDuringDecodeDoesNotInstall() {
        // 世代失效③:解码中编辑冻结——动画不得覆盖编辑结果。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        DelayGuard delay(300);
        Env e;
        QVERIFY(makeEnv(e, writeApng(QDir(tmp.path()), QStringLiteral("a.apng"))));
        QVERIFY(waitPixel(e, Qt::red));               // 静态首帧(此刻可编辑)
        QVERIFY(e.edit->applyImage(tile(Qt::yellow)));   // 冻结
        pumpFor(700);
        QVERIFY(!playerOf(e));
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::yellow));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowApng, MainWindowApngTest)
#include "MainWindowApngTest.moc"
