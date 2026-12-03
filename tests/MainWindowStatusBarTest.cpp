// 主界面集成:定制状态栏装入 MainWindow(替换默认栏)、读出结构齐全、
// 打开图像后缩放% 标签经 updateStatus 填充(开图即 100% 不发 zoomChanged 也能显示)。

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"

#include <QtTest>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFrame>
#include <QImage>
#include <QGraphicsView>
#include <QLabel>
#include <QStatusBar>
#include <QTemporaryDir>

using namespace janus;

namespace {
QString writePng(const QDir& dir, const QString& name) {
    QImage img(80, 60, QImage::Format_RGB32);
    img.fill(QColor(120, 90, 60));
    const QString p = dir.absoluteFilePath(name);
    if (!img.save(p, "PNG")) qFatal("failed to write probe");
    return p;
}
}  // namespace

class MainWindowStatusBarTest : public QObject {
    Q_OBJECT
private slots:
    void customStatusBarInstalled();
    void readoutStructureInstalled();
    void zoomPercentPopulatedAfterOpen();
    void zoomClearedOnDocumentClose();
    void zoomClearedOnDecodeError();

    // P05 取色画布浮层:悬停显示(含 HSL 行),取色复制后隐藏。
    void pickReadoutOverlayShowsAndHides() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QImage img(24, 24, QImage::Format_RGB32);
        img.fill(QColor(200, 40, 40));
        const QString path = QDir(tmp.path()).absoluteFilePath(QStringLiteral("r.png"));
        QVERIFY(img.save(path, "PNG"));

        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                                     QStringLiteral("PickReadout"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        janus::ui::MainWindow w(&ctx);
        w.resize(800, 600);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(ctx.document()->open(path));
        // ImageView 为 ui/src 私有类型:经基类指针+元系统发信号驱动。
        auto* view = w.findChild<QGraphicsView*>();
        QVERIFY(view);
        auto* overlay = w.findChild<QLabel*>(QStringLiteral("pickReadout"));
        QVERIFY(overlay);
        QVERIFY(!overlay->isVisible());
        QVERIFY(QMetaObject::invokeMethod(
            view, "colorHovered", Qt::DirectConnection,
            Q_ARG(QColor, QColor(200, 40, 40)), Q_ARG(QPoint, QPoint(3, 5)),
            Q_ARG(QPoint, QPoint(700, 500))));   // 右下角:触发翻转+夹取
        QVERIFY(overlay->isVisible());
        QVERIFY(overlay->text().contains(QStringLiteral("HSL")));
        QVERIFY(overlay->text().contains(QStringLiteral("3 · 5")));   // B3-04「X · Y」
        // 位置不越界(Codex review:翻转后双向 qBound)。
        QVERIFY(overlay->pos().x() >= 0);
        QVERIFY(overlay->pos().y() >= 0);
        QVERIFY(overlay->pos().x() + overlay->width()
                <= view->viewport()->width());
        QVERIFY(overlay->pos().y() + overlay->height()
                <= view->viewport()->height());
        QVERIFY(QMetaObject::invokeMethod(
            view, "colorPicked", Qt::DirectConnection,
            Q_ARG(QColor, QColor(200, 40, 40)), Q_ARG(QPoint, QPoint(3, 5))));
        // B3-04:单击复制后卡片留着,底行写「✓ 已复制 #C82828」。
        QVERIFY(overlay->isVisible());
        QVERIFY(overlay->text().contains(QStringLiteral("已复制 #C82828")));
    }
};

void MainWindowStatusBarTest::customStatusBarInstalled() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("SbInstalled"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    // 默认 Qt 状态栏被替换为定制 JanusStatusBar(对齐设计稿)。
    QCOMPARE(window.statusBar()->objectName(), QStringLiteral("janusStatusBar"));
}

void MainWindowStatusBarTest::readoutStructureInstalled() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("SbStruct"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    auto* sb = window.statusBar();
    // B3-10 段结构已装入运行期 UI:取色段(色块 + 等宽读数)与缩放段,
    // 段左缘 1px 分隔由 janusSbSeg 属性承载。
    auto* zoom = sb->findChild<QLabel*>(QStringLiteral("sbZoom"));
    QVERIFY(zoom);
    QVERIFY(zoom->property("janusSbSeg").toBool());
    QVERIFY(sb->findChild<QLabel*>(QStringLiteral("sbMono")));
    QVERIFY(sb->findChild<QLabel*>(QStringLiteral("sbSwatch")));
    auto* readout = sb->findChild<QFrame*>(QStringLiteral("sbReadout"));
    QVERIFY(readout);
    QVERIFY(readout->property("janusSbSeg").toBool());
}

void MainWindowStatusBarTest::zoomPercentPopulatedAfterOpen() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writePng(dir, QStringLiteral("probe.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("SbZoom"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));

    auto* zoom = window.statusBar()->findChild<QLabel*>(QStringLiteral("sbZoom"));
    QVERIFY(zoom);
    // 开图路径经 updateStatus 据 m_view->zoom() 写缩放%,即便未发 zoomChanged 也能填充。
    QTRY_VERIFY_WITH_TIMEOUT(zoom->text().endsWith(QLatin1Char('%')) && zoom->text().size() >= 2, 5000);
}

// Codex review P2 回归:关文档后缩放%标签必须清空,不残留旧值。
void MainWindowStatusBarTest::zoomClearedOnDocumentClose() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writePng(dir, QStringLiteral("probe.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("SbZoomClose"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));

    auto* zoom = window.statusBar()->findChild<QLabel*>(QStringLiteral("sbZoom"));
    QVERIFY(zoom);
    QTRY_VERIFY_WITH_TIMEOUT(zoom->text().endsWith(QLatin1Char('%')), 5000);   // 先填充

    ctx.document()->close();
    QTRY_VERIFY_WITH_TIMEOUT(zoom->text().isEmpty(), 5000);                     // 关后清空
}

// Codex review P2 回归:解码失败后缩放%标签必须清空,不残留上一张的值。
void MainWindowStatusBarTest::zoomClearedOnDecodeError() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString good = writePng(dir, QStringLiteral("good.png"));
    const QString bad = dir.absoluteFilePath(QStringLiteral("broken.png"));
    { QFile f(bad); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("not a real png"); }

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("SbZoomErr"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(good));
    QVERIFY(ctx.document()->open(good));

    auto* zoom = window.statusBar()->findChild<QLabel*>(QStringLiteral("sbZoom"));
    QVERIFY(zoom);
    QTRY_VERIFY_WITH_TIMEOUT(zoom->text().endsWith(QLatin1Char('%')), 5000);   // 先填充

    auto* errBox = window.findChild<QLabel*>(QStringLiteral("stateErrBox"));
    QVERIFY(errBox);
    ctx.navigator()->setCurrent(bad);
    ctx.document()->open(bad);
    // 等错误态真正出现(而非仅“加载中”那步),确保观察的是解码失败后的状态。
    QTRY_VERIFY_WITH_TIMEOUT(errBox->isVisible(), 5000);
    QVERIFY(zoom->text().isEmpty());                     // 解码失败后缩放%清空
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowStatusBar, MainWindowStatusBarTest)
#include "MainWindowStatusBarTest.moc"
