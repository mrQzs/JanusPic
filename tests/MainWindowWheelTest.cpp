// 用户反馈调整:主界面(含全屏)滚轮默认应缩放图片,不是切换上下张——
// 看图器常规预期。出厂默认 ui/general/wheelNavigates 由 true 翻转为 false;
// 设置页仍可切回「滚轮切换图片」,该路径同测防退化。
#include "janus/ui/MainWindow.h"
#include <QHash>

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDirectoryNavigator.h"

#include <QtTest>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QDir>
#include <QImage>
#include <QPoint>
#include <QRegularExpression>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QWheelEvent>

using namespace janus;

namespace {

QString writeImage(const QDir& dir, const QString& name,
                   QColor color = QColor(30, 120, 220)) {
    QImage image(160, 120, QImage::Format_RGB32);
    image.fill(color);
    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, "PNG"))
        qFatal("failed to write test image: %s", qPrintable(path));
    return path;
}

class FakeConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& defaultValue = {}) const override {
        return values.value(key, defaultValue);
    }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

// 状态栏末尾缩放百分比(先例 MainWindowSessionTest::statusPct)。
int statusPct(janus::ui::MainWindow& window) {
    static const QRegularExpression pctRe(QStringLiteral("(\\d+)%\\s*$"));
    const auto m = pctRe.match(window.statusBar()->currentMessage());
    return m.hasMatch() ? m.captured(1).toInt() : -1;
}

// 向中央 ImageView 的 viewport 送一记垂直滚轮(经 viewportEvent 走真实
// wheelEvent 链路,不直调保护成员)。
void sendWheel(janus::ui::MainWindow& window, int dy,
               Qt::KeyboardModifiers mods = Qt::NoModifier) {
    auto* view = qobject_cast<QAbstractScrollArea*>(window.centralWidget());
    QVERIFY(view);
    QWidget* vp = view->viewport();
    const QPointF pos = QRectF(vp->rect()).center();
    QWheelEvent we(pos, vp->mapToGlobal(pos.toPoint()), QPoint(),
                   QPoint(0, dy), Qt::NoButton, mods, Qt::NoScrollPhase, false);
    QApplication::sendEvent(vp, &we);
}

}  // namespace

class MainWindowWheelTest : public QObject {
    Q_OBJECT
private slots:
    void defaultWheelZoomsNotSwitches();
    void optInWheelStillNavigates();
};

// 出厂默认(config 无键):滚轮=缩放画布——当前图不变,缩放百分比上行;
// 全屏同一 ImageView 同一语义,无需单测全屏路径。
void MainWindowWheelTest::defaultWheelZoomsNotSwitches() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString pathA = writeImage(dir, QStringLiteral("a.png"));
    writeImage(dir, QStringLiteral("b.png"), QColor(200, 60, 60));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(pathA));
    QVERIFY(ctx.document()->open(pathA));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(statusPct(window) > 0, 5000);   // 状态栏缩放%就绪

    const int pctBefore = statusPct(window);
    sendWheel(window, +120);                                 // 上滚一格
    QCOMPARE(ctx.document()->currentPath(), pathA);          // 不切图
    QTRY_VERIFY2_WITH_TIMEOUT(statusPct(window) > pctBefore,
                              "默认滚轮应放大画布(缩放百分比上行)", 5000);
}

// 设置页切回「滚轮切换图片」后:滚轮下滚 → 下一张(该配置路径不退化);
// Ctrl+滚轮仍保留缩放。
void MainWindowWheelTest::optInWheelStillNavigates() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString pathA = writeImage(dir, QStringLiteral("a.png"));
    const QString pathB = writeImage(dir, QStringLiteral("b.png"), QColor(200, 60, 60));

    FakeConfig cfg;
    cfg.set(QStringLiteral("ui/general/wheelNavigates"), true);   // 用户显式选回切图
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(pathA));
    QVERIFY(ctx.document()->open(pathA));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    sendWheel(window, -120);                                 // 下滚一格 → 下一张
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), pathB, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(statusPct(window) > 0, 5000);

    const int pctBefore = statusPct(window);
    sendWheel(window, +120, Qt::ControlModifier);            // Ctrl+滚轮恒缩放
    QCOMPARE(ctx.document()->currentPath(), pathB);
    QTRY_VERIFY2_WITH_TIMEOUT(statusPct(window) > pctBefore,
                              "切图模式下 Ctrl+滚轮应仍为缩放", 5000);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowWheel, MainWindowWheelTest)
#include "MainWindowWheelTest.moc"
