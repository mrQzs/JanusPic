// 双页模式 · 窗口冒烟:默认配对、翻页、方向、封面偏移、解码接通、paint(含 RTL)、方向持久化。
// DualPageWindow 为 ui/src 私有类,直接编译其源文件(连带控制器)。offscreen。

#include "DualPageWindow.h"
#include "DualPageController.h"

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QKeyEvent>
#include <QTemporaryDir>

using namespace janus::ui;

namespace {
QString writePng(const QDir& dir, const QString& name, Qt::GlobalColor c) {
    QImage img(16, 16, QImage::Format_RGB32);
    img.fill(c);
    const QString p = dir.absoluteFilePath(name);
    img.save(p, "PNG");
    return p;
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

QTEST_MAIN(DualPageWindowTest)
#include "DualPageWindowTest.moc"
