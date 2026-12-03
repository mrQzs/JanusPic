// 片U1:全局编辑撤销的 MainWindow 集成——编辑类插件统一走
// IImageEditUiService::applyImage 单点,本测试全程经该公共服务面观察
// (currentImage 读帧),动作经 objectName 定位(actEditUndo/actEditRedo)。
// 覆盖:应用→撤销→重做像素往返;动作可用态联动;切换文档清栈;
// 撤销后新编辑作废 redo 链。

#include "janus/ui/MainWindow.h"
#include <QHash>
#include <QElapsedTimer>
#include "janus/uikit/IImageEditUiService.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/ServiceLocator.h"

#include <QtTest>
#include <QDialog>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QImage>
#include <QMessageBox>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTimer>

using namespace janus;

namespace {

QString writeImage(const QDir& dir, const QString& name, QColor color) {
    QImage image(64, 48, QImage::Format_RGB32);
    image.fill(color);
    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, "PNG")) qFatal("写测试图失败: %s", qPrintable(path));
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

}  // namespace

class MainWindowUndoTest : public QObject {
    Q_OBJECT

    // 各用例独立窗口环境;等待帧就绪(异步解码)后返回服务指针。
    struct Env {
        FakeConfig cfg;
        std::unique_ptr<core::CoreContext> ctx;
        std::unique_ptr<ui::MainWindow> window;
        uikit::IImageEditUiService* edit = nullptr;
        QAction* undoAct = nullptr;
        QAction* redoAct = nullptr;
        // kDocumentOpened 接线完成的探针:产品侧仅 opened 处理器 setEnabled(true),
        // loading/closed/error 均置 false。注:它不是严格的「当前 open 世代」标记——
        // 缓存命中的 open 直接发 opened、不经 loading 置灰,该动作可能沿用上一张图的
        // true。故须与 waitPixel 的目标像素条件合取:编辑态切图时像素必等 opened 的
        // setImage 才变,二者合起来才是本测试各路径下「已解码且视图/撤销栈已接线」的
        // 充分信号。
        QAction* openedProbe = nullptr;
    };

    bool makeEnv(Env& e, const QString& firstImage) {
        e.ctx = std::make_unique<core::CoreContext>(&base::Logger::instance(), &e.cfg);
        e.ctx->registerBuiltinImageSources();
        e.window = std::make_unique<ui::MainWindow>(e.ctx.get());
        e.edit = e.ctx->services()->get<uikit::IImageEditUiService>();
        e.undoAct = e.window->findChild<QAction*>(QStringLiteral("actEditUndo"));
        e.redoAct = e.window->findChild<QAction*>(QStringLiteral("actEditRedo"));
        e.openedProbe = e.window->findChild<QAction*>(QStringLiteral("actFileRename"));
        if (!e.edit || !e.undoAct || !e.redoAct || !e.openedProbe) return false;
        e.window->openImage(firstImage);
        return true;
    }

    static void openDiscardingEdits(Env& e, const QString& path) {
        // These cases exercise history invalidation after an accepted switch;
        // cancellation and saving are covered by MainWindowUnsavedTest.
        if (e.window->isWindowModified()) {
            QTimer::singleShot(0, e.window.get(), [&e] {
                auto* box = e.window->findChild<QDialog*>(QStringLiteral("unsavedEditsBox"));
                auto* button = box ? box->findChild<QPushButton*>(QStringLiteral("discardEdits")) : nullptr;
                if (!button) qFatal("Expected unsaved-edit confirmation");
                button->click();
            });
        }
        e.window->openImage(path);
    }

    // 就绪 = 帧已解码为 expect 且 kDocumentOpened 接线已跑完(openedProbe 启用)。
    // 二者缺一不可:未命中缓存的 open 走 loading→异步解码→opened,解码线程先把
    // DocumentSession::m_currentImage 落地并投递 kDocumentOpened(QueuedConnection),
    // 此刻 IImageEditUiService::currentImage() 已能经 doc->currentImage() 回退返回
    // expect——但视图 setImage 与 m_undoStack->reset(基态) 都在尚未派发的 opened
    // 处理器里。仅凭像素判就绪会早退一个事件轮次:随后 applyImage 落在未 reset 的
    // 空栈上(pushState 把该帧当基态,canUndo=false),且待派发的 opened 会 reset
    // 掉这次编辑——即本测试此前 11/13 失败的竞态根因。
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

    // 文档事件经 QueuedConnection 投递到 onDocumentEvent,同步 openImage/close
    // 返回时尚未派发——泵事件循环直到撤销动作变为期望的失效态(或超时)。
    static bool waitUndoDisabled(Env& e, int timeoutMs = 5000) {
        QElapsedTimer t; t.start();
        while (t.elapsed() < timeoutMs) {
            if (!e.undoAct->isEnabled()) return true;
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        }
        return false;
    }

private slots:
    void applyThenUndoRedoRestoresPixels() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        Env e;
        QVERIFY(makeEnv(e, writeImage(dir, QStringLiteral("a.png"), Qt::blue)));
        QVERIFY(waitPixel(e, Qt::blue));

        QVERIFY(e.edit->applyImage(tile(Qt::red)));      // 模拟一键增强
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::red));

        e.undoAct->trigger();                            // Ctrl+Z 同源动作
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::blue));

        e.redoAct->trigger();                            // Ctrl+Y
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::red));
    }

    void actionEnablementFollowsHistory() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        Env e;
        QVERIFY(makeEnv(e, writeImage(dir, QStringLiteral("a.png"), Qt::blue)));
        QVERIFY(waitPixel(e, Qt::blue));
        QVERIFY(!e.undoAct->isEnabled());                // 无编辑:双灰
        QVERIFY(!e.redoAct->isEnabled());

        QVERIFY(e.edit->applyImage(tile(Qt::red)));
        QVERIFY(e.undoAct->isEnabled());
        QVERIFY(!e.redoAct->isEnabled());

        e.undoAct->trigger();                            // 撤到底
        QVERIFY(!e.undoAct->isEnabled());
        QVERIFY(e.redoAct->isEnabled());
    }

    void switchingDocumentClearsHistory() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QString a = writeImage(dir, QStringLiteral("a.png"), Qt::blue);
        const QString b = writeImage(dir, QStringLiteral("b.png"), Qt::green);
        Env e;
        QVERIFY(makeEnv(e, a));
        QVERIFY(waitPixel(e, Qt::blue));
        QVERIFY(e.edit->applyImage(tile(Qt::red)));
        QVERIFY(e.undoAct->isEnabled());

        openDiscardingEdits(e, b);                       // 翻页/换图
        QVERIFY(waitPixel(e, Qt::green));
        QVERIFY(!e.undoAct->isEnabled());                // 跨图历史作废
        QVERIFY(!e.redoAct->isEnabled());
    }

    void newEditAfterUndoKillsRedoChain() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        Env e;
        QVERIFY(makeEnv(e, writeImage(dir, QStringLiteral("a.png"), Qt::blue)));
        QVERIFY(waitPixel(e, Qt::blue));

        QVERIFY(e.edit->applyImage(tile(Qt::red)));
        e.undoAct->trigger();                            // 回蓝,红进 redo 链
        QVERIFY(e.edit->applyImage(tile(Qt::yellow)));   // 新编辑
        QVERIFY(!e.redoAct->isEnabled());                // redo 链作废
        e.undoAct->trigger();
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::blue));
    }

    // Codex 复核高危项:未命中缓存打开新图的 loading 窗口期,DocumentSession
    // 的 isOpen() 已为真(currentPath 已设)但新帧未到——此时旧图历史必须
    // 已作废,否则 Ctrl+Z 把上一文档历史帧回写到正在加载的新图视图。
    void loadingPhaseDisablesUndoNoCrossDocWriteback() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QString a = writeImage(dir, QStringLiteral("a.png"), Qt::blue);
        const QString b = writeImage(dir, QStringLiteral("b.png"), Qt::green);
        Env e;
        QVERIFY(makeEnv(e, a));
        QVERIFY(waitPixel(e, Qt::blue));
        QVERIFY(e.edit->applyImage(tile(Qt::red)));      // a 上有历史
        QVERIFY(e.undoAct->isEnabled());

        // invalidate 使 b 必走未命中缓存的异步路径(open→loading→异步解码)。
        // 事件经 QueuedConnection 投递,泵到撤销失效即验证 loading 分支已清史;
        // 关键跨文档不变量:全程任何时刻 Ctrl+Z 都不得把 a 的红帧写到 b 的视图。
        e.ctx->document()->invalidate(b);
        openDiscardingEdits(e, b);
        QVERIFY(waitUndoDisabled(e));                    // loading→opened 期撤销失效
        QVERIFY(!e.redoAct->isEnabled());
        e.undoAct->trigger();                            // 即便触发也不得回写红
        QVERIFY(e.edit->currentImage().pixelColor(0, 0) != QColor(Qt::red));
        QVERIFY(waitPixel(e, Qt::green));                // 新图正常落地为绿
    }

    // Codex 复核高危项:解码失败后 currentPath 仍保留(isOpen 为真),旧历史
    // 不得长期回写到错误态界面。用写入非图像字节的 .png 触发解码失败。
    void errorStateDisablesUndo() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QString good = writeImage(dir, QStringLiteral("a.png"), Qt::blue);
        const QString bad = dir.absoluteFilePath(QStringLiteral("broken.png"));
        { QFile f(bad); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("not a png"); }
        Env e;
        QVERIFY(makeEnv(e, good));
        QVERIFY(waitPixel(e, Qt::blue));
        QVERIFY(e.edit->applyImage(tile(Qt::red)));
        QVERIFY(e.undoAct->isEnabled());

        e.ctx->document()->invalidate(bad);
        openDiscardingEdits(e, bad);                     // 解码失败 → document.error
        QVERIFY(waitUndoDisabled(e));                    // 错误态撤销失效(异步落地)
        QVERIFY(!e.redoAct->isEnabled());
    }

    // 关文档后动作置灰、历史释放(不再驻留旧图快照)。
    void closingDocumentClearsUndo() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        Env e;
        QVERIFY(makeEnv(e, writeImage(dir, QStringLiteral("a.png"), Qt::blue)));
        QVERIFY(waitPixel(e, Qt::blue));
        QVERIFY(e.edit->applyImage(tile(Qt::red)));
        QVERIFY(e.undoAct->isEnabled());

        e.ctx->document()->close();                      // 事件 queued,泵到失效
        QVERIFY(waitUndoDisabled(e));
        QVERIFY(!e.redoAct->isEnabled());
    }

    // ---- 片F5(P24) 前后对比动作(与撤销历史同源联动) ----

    void beforeAfterActionFollowsHistory() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        Env e;
        QVERIFY(makeEnv(e, writeImage(dir, QStringLiteral("a.png"), Qt::blue)));
        QVERIFY(waitPixel(e, Qt::blue));
        auto* ba = e.window->findChild<QAction*>(QStringLiteral("actBeforeAfter"));
        QVERIFY(ba);
        QVERIFY(ba->isCheckable());
        QVERIFY(!ba->isEnabled());                       // 无编辑:无「前后」可比,置灰

        QVERIFY(e.edit->applyImage(tile(Qt::red)));      // 一次编辑 → 出现历史
        QVERIFY(ba->isEnabled());

        ba->trigger();                                   // 开对比(checkable → 勾选)
        QVERIFY(ba->isChecked());

        e.undoAct->trigger();                            // 撤到底:当前帧回到基态
        QVERIFY(!ba->isEnabled());                       // 无「前后」差异 → 置灰
        QVERIFY(!ba->isChecked());                       // 且自动退出对比态
    }

    void switchingImageResetsBeforeAfter() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QString a = writeImage(dir, QStringLiteral("a.png"), Qt::blue);
        const QString b = writeImage(dir, QStringLiteral("b.png"), Qt::green);
        Env e;
        QVERIFY(makeEnv(e, a));
        QVERIFY(waitPixel(e, Qt::blue));
        auto* ba = e.window->findChild<QAction*>(QStringLiteral("actBeforeAfter"));
        QVERIFY(ba);
        QVERIFY(e.edit->applyImage(tile(Qt::red)));
        ba->trigger();
        QVERIFY(ba->isEnabled());
        QVERIFY(ba->isChecked());

        openDiscardingEdits(e, b);                       // 换图:新基态,历史作废
        QVERIFY(waitPixel(e, Qt::green));
        QVERIFY(!ba->isEnabled());                       // 跨图对比失效
        QVERIFY(!ba->isChecked());                       // 自动退出对比态
    }

    // 片F6b:开对比 → 悬浮控制条现身;关对比 → 隐。经 objectName 观察(不依赖导出符号)。
    void beforeAfterTogglesCompareBar() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        Env e;
        QVERIFY(makeEnv(e, writeImage(dir, QStringLiteral("a.png"), Qt::blue)));
        QVERIFY(waitPixel(e, Qt::blue));
        auto* ba  = e.window->findChild<QAction*>(QStringLiteral("actBeforeAfter"));
        auto* bar = e.window->findChild<QWidget*>(QStringLiteral("compareBar"));
        QVERIFY(ba && bar);
        QVERIFY(bar->isHidden());                        // 未对比:控制条隐
        QVERIFY(e.window->findChild<QWidget*>(QStringLiteral("cmpBarMode")));   // B3-05 模式胶囊就位

        QVERIFY(e.edit->applyImage(tile(Qt::red)));
        ba->trigger();                                   // 开对比
        QVERIFY(!bar->isHidden());                       // 控制条现身
        ba->trigger();                                   // 关对比
        QVERIFY(bar->isHidden());                        // 控制条隐去
    }

    // Codex 复核中 1 回归:开对比后关文档,控制条必须隐去(clearImage 静默关对比时若
    // 不发 compareChanged,控制条会残留在欢迎页)。
    void closingDocumentHidesCompareBar() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        Env e;
        QVERIFY(makeEnv(e, writeImage(dir, QStringLiteral("a.png"), Qt::blue)));
        QVERIFY(waitPixel(e, Qt::blue));
        auto* ba  = e.window->findChild<QAction*>(QStringLiteral("actBeforeAfter"));
        auto* bar = e.window->findChild<QWidget*>(QStringLiteral("compareBar"));
        QVERIFY(ba && bar);
        QVERIFY(e.edit->applyImage(tile(Qt::red)));
        ba->trigger();
        QVERIFY(!bar->isHidden());                       // 对比中:控制条在

        e.ctx->document()->close();                      // 关文档(事件 queued)
        QVERIFY(waitUndoDisabled(e));                    // 泵到关态落地
        QVERIFY(bar->isHidden());                        // 控制条随之隐去
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowUndo, MainWindowUndoTest)
#include "MainWindowUndoTest.moc"
