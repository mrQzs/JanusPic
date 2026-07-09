// 用户需求:主界面显示区两侧常驻 ←/→ 边缘导航箭头,点击直接切上/下一张;
// 左箭头 glyph 用品牌青 #21d3ef,右箭头用品牌品红 #ed6ef3(logo 双色)。
// 无图(欢迎/错误态)隐藏;开图亮相,骑 viewport 左右缘垂直居中;全屏保留
// (fs-bar 自动隐藏时仍可单手切图);viewport 尺寸变化跟随重排。
#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDirectoryNavigator.h"

#include <QtTest>
#include <QAbstractButton>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QDir>
#include <QImage>
#include <QTemporaryDir>
#include <QToolButton>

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

// 控件渲染图中是否存在接近 target 的像素(抗锯齿边缘有色偏,逐通道容差)。
bool hasPixelNear(QWidget* w, const QColor& target, int tol = 24) {
    const QImage img = w->grab().toImage().convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const QRgb px = img.pixel(x, y);
            if (qAlpha(px) > 200
                && qAbs(qRed(px) - target.red()) <= tol
                && qAbs(qGreen(px) - target.green()) <= tol
                && qAbs(qBlue(px) - target.blue()) <= tol)
                return true;
        }
    return false;
}

struct Arrows {
    QAbstractButton* prev = nullptr;
    QAbstractButton* next = nullptr;
};

Arrows findArrows(ui::MainWindow& window) {
    return {window.findChild<QAbstractButton*>(QStringLiteral("navPrevArrow")),
            window.findChild<QAbstractButton*>(QStringLiteral("navNextArrow"))};
}

}  // namespace

class MainWindowNavArrowsTest : public QObject {
    Q_OBJECT
private slots:
    void hiddenOnWelcomeVisibleAfterOpen();
    void rideViewportEdgesVerticallyCentered();
    void clickSwitchesPrevNext();
    void glyphsUseBrandColors();
    void fullScreenKeepsArrows();
};

// 欢迎态(无图)隐藏——画布让给状态页;开图后两箭头亮相。
void MainWindowNavArrowsTest::hiddenOnWelcomeVisibleAfterOpen() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString src = writeImage(QDir(tmp.path()), QStringLiteral("a.png"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    const Arrows a = findArrows(window);
    QVERIFY2(a.prev && a.next, "缺少 navPrevArrow/navNextArrow");
    QVERIFY(!a.prev->isVisible());               // 无图:隐藏
    QVERIFY(!a.next->isVisible());

    QVERIFY(ctx.navigator()->setCurrent(src));
    QVERIFY(ctx.document()->open(src));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(a.prev->isVisible(), 3000);   // 开图:亮相
    QTRY_VERIFY_WITH_TIMEOUT(a.next->isVisible(), 3000);
}

// 骑 viewport 左右缘垂直居中(箭头为 viewport 子件,geometry 即 viewport 坐标);
// viewport 尺寸变化(窗口 resize)跟随重排。
void MainWindowNavArrowsTest::rideViewportEdgesVerticallyCentered() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString src = writeImage(QDir(tmp.path()), QStringLiteral("a.png"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(src));
    QVERIFY(ctx.document()->open(src));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    auto* view = qobject_cast<QAbstractScrollArea*>(window.centralWidget());
    QVERIFY(view);
    const Arrows a = findArrows(window);
    QVERIFY(a.prev && a.next);
    QTRY_VERIFY_WITH_TIMEOUT(a.prev->isVisible() && a.next->isVisible(), 3000);

    const auto assertPlacement = [&]() {
        const QRect vp = view->viewport()->rect();
        // 左缘:留白不超过一个按钮宽;右缘对称。
        QVERIFY2(a.prev->geometry().left() >= 0
                     && a.prev->geometry().left() <= a.prev->width(),
                 "左箭头应贴 viewport 左缘");
        QVERIFY2(vp.right() - a.next->geometry().right() >= 0
                     && vp.right() - a.next->geometry().right() <= a.next->width(),
                 "右箭头应贴 viewport 右缘");
        QVERIFY2(qAbs(a.prev->geometry().center().y() - vp.center().y()) <= 2,
                 "左箭头应垂直居中");
        QVERIFY2(qAbs(a.next->geometry().center().y() - vp.center().y()) <= 2,
                 "右箭头应垂直居中");
    };
    assertPlacement();

    window.resize(760, 520);                     // viewport 变化 → 跟随重排
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(a.next->geometry().center().y()
             - view->viewport()->rect().center().y()) <= 2, 3000);
    assertPlacement();
}

// 点击 → 与菜单「上一张/下一张」同链路切图;到边界由 wrapAround 语义兜底。
void MainWindowNavArrowsTest::clickSwitchesPrevNext() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString pathA = writeImage(dir, QStringLiteral("a.png"));
    const QString pathB = writeImage(dir, QStringLiteral("b.png"), QColor(200, 60, 60));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(pathA));
    QVERIFY(ctx.document()->open(pathA));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    const Arrows a = findArrows(window);
    QVERIFY(a.prev && a.next);
    QTRY_VERIFY_WITH_TIMEOUT(a.next->isVisible(), 3000);

    QTest::mouseClick(a.next, Qt::LeftButton);   // → 下一张
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), pathB, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    QTest::mouseClick(a.prev, Qt::LeftButton);   // ← 上一张
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), pathA, 5000);
}

// 品牌双色(用户点名 logo 双色):左箭头 glyph #21d3ef,右箭头 #ed6ef3。
void MainWindowNavArrowsTest::glyphsUseBrandColors() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString src = writeImage(QDir(tmp.path()), QStringLiteral("a.png"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(src));
    QVERIFY(ctx.document()->open(src));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    const Arrows a = findArrows(window);
    QVERIFY(a.prev && a.next);
    QTRY_VERIFY_WITH_TIMEOUT(a.prev->isVisible() && a.next->isVisible(), 3000);

    QVERIFY2(hasPixelNear(a.prev, QColor(0x21, 0xd3, 0xef)),
             "左箭头 glyph 应为品牌青 #21d3ef");
    QVERIFY2(hasPixelNear(a.next, QColor(0xed, 0x6e, 0xf3)),
             "右箭头 glyph 应为品牌品红 #ed6ef3");
}

// 全屏 chrome 让位时箭头保留(fs-bar 贴底自动隐藏,两侧箭头仍可单手切图);
// 退出全屏依旧可见。
void MainWindowNavArrowsTest::fullScreenKeepsArrows() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString src = writeImage(QDir(tmp.path()), QStringLiteral("a.png"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(src));
    QVERIFY(ctx.document()->open(src));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    const Arrows a = findArrows(window);
    QVERIFY(a.prev && a.next);
    QTRY_VERIFY_WITH_TIMEOUT(a.next->isVisible(), 3000);

    auto* full = window.findChild<QToolButton*>(QStringLiteral("qbFull"));
    QVERIFY(full);
    full->click();                               // 进全屏
    QTRY_VERIFY_WITH_TIMEOUT(window.isFullScreen(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(a.prev->isVisible() && a.next->isVisible(), 3000);

    full->click();                               // 退出
    QTRY_VERIFY_WITH_TIMEOUT(!window.isFullScreen(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(a.prev->isVisible() && a.next->isVisible(), 3000);
}

QTEST_MAIN(MainWindowNavArrowsTest)
#include "MainWindowNavArrowsTest.moc"
