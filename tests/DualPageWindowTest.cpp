// 双页模式 · 窗口冒烟:默认配对、翻页、方向、封面偏移、解码接通、paint(含 RTL)、方向持久化。
// DualPageWindow 为 ui/src 私有类,直接编译其源文件(连带控制器)。offscreen。

#include "DualPageWindow.h"
#include "DualPageController.h"
#include "SlowImageSource.h"

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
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
    void coverPlaceholderPainted();         // 片4:封面页无图 → 渐变底+品牌 band 版式
    void interiorPlaceholderStaysPanel();   // 片4:内页无图仍是 panel 素底
    void spreadGeometryTinyAndTall();       // 复核修正:窄高窗缝随缩后页高;极窄返回空几何
    void coverPlaceholderTinySmoke();       // 复核修正:小封面文字降档,render 不崩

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

// 片4(S-DUAL 封面占位):设计 .page.cover——无图封面页画品牌版式
// (对角渐变底 + top 14% cyan→magenta band + 书名文字块),不再是素灰块。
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
    // 渐变底:页身不再是 panel 素底(kPanelBg=20,22,28)
    const QColor mid = shot.pixelColor(cell.center());
    const bool isPanel = qAbs(mid.red() - 20) <= 6 && qAbs(mid.green() - 22) <= 6 &&
                         qAbs(mid.blue() - 28) <= 6;
    QVERIFY2(!isPanel, "封面页应画渐变版式,而非素灰占位");
    // 品牌 band(top 14%):行内应存在青系像素(cyan→magenta 渐变左端)
    const int bandY = cell.top() + qRound(cell.height() * 0.14);
    bool cyanish = false;
    for (int x = cell.left(); x < cell.left() + cell.width() / 2 && !cyanish; ++x) {
        const QColor c = shot.pixelColor(x, bandY);
        cyanish = (c.blue() > c.red() + 30) && c.green() > 90;
    }
    QVERIFY2(cyanish, "封面 band 应含 cyan 渐变段");
}

void DualPageWindowTest::interiorPlaceholderStaysPanel() {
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
    w.render(&shot);
    const QColor mid = shot.pixelColor(w.spreadGeometry().left.center());
    QVERIFY2(qAbs(mid.red() - 20) <= 6 && qAbs(mid.green() - 22) <= 6 &&
                 qAbs(mid.blue() - 28) <= 6,
             "内页无图应保持 panel 素底(封面版式只属封面页)");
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

QTEST_MAIN(DualPageWindowTest)
#include "DualPageWindowTest.moc"
