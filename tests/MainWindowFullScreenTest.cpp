// 设计稿 B2-08 全屏:控制条贴底居中、3 秒无操作收起只留把手、鼠标移到底部唤回、
// 按键翻页不唤回;顶部什么都不放;查找栏全屏时让位,退出后原样回来;
// 退出全屏回到进入前的最大化 / 普通窗口。

#include "janus/ui/MainWindow.h"
#include "janus/plugin/ThemeTypes.h"
#include <QHash>
#include "janus/ui/ThemeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QPainter>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QWindow>

using namespace janus;

namespace {
class Config final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& fallback = {}) const override {
        return values.value(key, fallback);
    }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

// 晨昏渐变的风景占位图,截图里看得出控制条压在图上的效果。
QString writeImage(const QDir& dir, const QString& name) {
    QImage image(1600, 1200, QImage::Format_RGB32);
    QPainter painter(&image);
    QLinearGradient sky(0, 0, 0, image.height());
    sky.setColorAt(0.0, QColor(0x25, 0x31, 0x4A));
    sky.setColorAt(0.4, QColor(0x7E, 0x6A, 0x80));
    sky.setColorAt(0.6, QColor(0xD9, 0xA0, 0x7E));
    sky.setColorAt(0.61, QColor(0xED, 0xBB, 0x8E));
    sky.setColorAt(1.0, QColor(0x26, 0x2E, 0x42));
    painter.fillRect(image.rect(), sky);
    painter.end();
    const QString path = dir.filePath(name);
    return image.save(path) ? path : QString();
}

QAction* windowAction(ui::MainWindow& window, const QString& objectName) {
    return window.findChild<QAction*>(objectName);
}

QString currentName(core::CoreContext& ctx) {
    return QFileInfo(ctx.document()->currentPath()).fileName();
}

struct FullScreenParts {
    QWidget* bar = nullptr;
    QWidget* handle = nullptr;
    QLabel* count = nullptr;
};

FullScreenParts fullScreenParts(ui::MainWindow& window) {
    FullScreenParts parts;
    parts.bar = window.findChild<QWidget*>(QStringLiteral("fullScreenBar"));
    parts.handle = window.findChild<QWidget*>(QStringLiteral("fullScreenHandle"));
    parts.count = window.findChild<QLabel*>(QStringLiteral("fsCount"));
    return parts;
}

// 画布视口底部正中(窗口坐标),用来把指针移到唤回区。
QPoint viewportBottom(ui::MainWindow& window, QWidget* viewport) {
    return viewport->mapTo(&window, QPoint(viewport->width() / 2, viewport->height() - 6));
}
}  // namespace

class MainWindowFullScreenTest : public QObject {
    Q_OBJECT
private slots:
    void barAnchorsAutoHidesAndRecallsAtTheBottom();
    void findBarYieldsToFullScreenAndComesBack();
    void exitRestoresAMaximizedWindow();
    void snapshotFullScreenStates();
};

void MainWindowFullScreenTest::barAnchorsAutoHidesAndRecallsAtTheBottom() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QDir dir(tmp.path());
    const QString a = writeImage(dir, QStringLiteral("a.png"));
    writeImage(dir, QStringLiteral("b.png"));
    writeImage(dir, QStringLiteral("c.png"));
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    ctx.navigator()->setCurrent(a);
    QVERIFY(ctx.document()->open(a));
    QTRY_VERIFY(!ctx.document()->currentImage().isNull());

    const FullScreenParts fs = fullScreenParts(window);
    QVERIFY(fs.bar && fs.handle && fs.count);
    QVERIFY(!window.findChild<QWidget*>(QStringLiteral("fullScreenHint")));
    QWidget* viewport = fs.bar->parentWidget();
    QVERIFY(!fs.bar->isVisible() && !fs.handle->isVisible());

    windowAction(window, QStringLiteral("daily.fullscreen"))->trigger();
    QTRY_VERIFY(window.isFullScreen());
    QVERIFY(!window.menuBar()->isVisible());
    QVERIFY(fs.bar->isVisible());
    QTRY_COMPARE(fs.count->accessibleName(), QStringLiteral("1 / 3"));

    // 落定在全屏画布的底部正中,不停在进全屏前的窗口尺寸上。
    QTRY_VERIFY(!fs.bar->graphicsEffect());
    QVERIFY(std::abs(fs.bar->x() - (viewport->width() - fs.bar->width()) / 2) <= 1);
    const int gap = viewport->height() - fs.bar->geometry().bottom() - 1;
    QVERIFY2(gap >= 16 && gap <= 60, qPrintable(QString::number(gap)));
    QVERIFY(window.height() - viewport->mapTo(&window, fs.bar->geometry().bottomLeft()).y() <= 80);

    // 3 秒无操作:控制条收起,只留把手;边缘箭头照旧(设计稿三态都在)。
    QTRY_VERIFY_WITH_TIMEOUT(!fs.bar->isVisible(), 6000);
    QVERIFY(fs.handle->isVisible());
    QVERIFY(window.findChild<QWidget*>(QStringLiteral("navPrevArrow"))->isVisible());
    QVERIFY(window.findChild<QWidget*>(QStringLiteral("navNextArrow"))->isVisible());

    // 键盘翻页不唤回。
    QTest::keyClick(window.windowHandle(), Qt::Key_Right);
    QTRY_COMPARE(currentName(ctx), QStringLiteral("b.png"));
    QTest::qWait(50);
    QVERIFY(!fs.bar->isVisible());

    // 鼠标移到底部唤回。
    QTest::mouseMove(window.windowHandle(), viewportBottom(window, viewport));
    QTRY_VERIFY(fs.bar->isVisible());
    QVERIFY(!fs.handle->isVisible());
    QTRY_COMPARE(fs.count->accessibleName(), QStringLiteral("2 / 3"));

    // Esc 退出:全屏的东西全部收干净;再进入从显示开始。
    QTest::keyClick(window.windowHandle(), Qt::Key_Escape);
    QTRY_VERIFY(!window.isFullScreen());
    QVERIFY(!fs.bar->isVisible() && !fs.handle->isVisible());
    QVERIFY(window.menuBar()->isVisible());
    windowAction(window, QStringLiteral("daily.fullscreen"))->trigger();
    QTRY_VERIFY(window.isFullScreen());
    QVERIFY(fs.bar->isVisible() && !fs.handle->isVisible());
    windowAction(window, QStringLiteral("daily.fullscreen"))->trigger();
    QTRY_VERIFY(!window.isFullScreen());
    QVERIFY(!fs.bar->isVisible() && !fs.handle->isVisible());
}

void MainWindowFullScreenTest::findBarYieldsToFullScreenAndComesBack() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QDir dir(tmp.path());
    const QString cat = writeImage(dir, QStringLiteral("cat-1.png"));
    writeImage(dir, QStringLiteral("cat-2.png"));
    writeImage(dir, QStringLiteral("dog-1.png"));
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    window.activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    ctx.navigator()->setCurrent(cat);
    QVERIFY(ctx.document()->open(cat));

    windowAction(window, QStringLiteral("daily.find"))->trigger();
    auto* findBar = window.findChild<QWidget*>(QStringLiteral("findBar"));
    auto* edit = window.findChild<QLineEdit*>(QStringLiteral("findEdit"));
    auto* count = window.findChild<QLabel*>(QStringLiteral("findCountLabel"));
    QVERIFY(findBar && edit && count);
    edit->setText(QStringLiteral("cat"));
    QTRY_COMPARE(count->text(), QStringLiteral("2 / 3"));
    const FullScreenParts fs = fullScreenParts(window);

    // 进全屏:查找栏让位,过滤照旧(页码按过滤后的列表)。
    auto* fullscreen = windowAction(window, QStringLiteral("daily.fullscreen"));
    fullscreen->trigger();
    QTRY_VERIFY(window.isFullScreen());
    QVERIFY(!findBar->isVisible());
    QTRY_COMPARE(fs.count->accessibleName(), QStringLiteral("1 / 2"));
    fullscreen->trigger();
    QTRY_VERIFY(!window.isFullScreen());
    QVERIFY(findBar->isVisible());
    QCOMPARE(edit->text(), QStringLiteral("cat"));

    // 全屏里 Ctrl+F 照样打开;第一下 Esc 关查找,第二下退出全屏。
    fullscreen->trigger();
    QTRY_VERIFY(window.isFullScreen());
    windowAction(window, QStringLiteral("daily.find"))->trigger();
    QVERIFY(findBar->isVisible());
    QTRY_VERIFY(edit->hasFocus());
    QTest::keyClick(edit, Qt::Key_Escape);
    QVERIFY(!findBar->isVisible());
    QVERIFY(window.isFullScreen());
    QTest::keyClick(window.windowHandle(), Qt::Key_Escape);
    QTRY_VERIFY(!window.isFullScreen());
    QVERIFY(!findBar->isVisible());   // 全屏里关掉的不再还原
    QVERIFY(edit->text().isEmpty());
}

// 进全屏前是最大化的,退出后回到最大化(不是缩成上次的普通窗口)。
void MainWindowFullScreenTest::exitRestoresAMaximizedWindow() {
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(900, 600);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.showMaximized();
    QTRY_VERIFY(window.isMaximized());
    auto* fullscreen = windowAction(window, QStringLiteral("daily.fullscreen"));
    fullscreen->trigger();
    QTRY_VERIFY(window.isFullScreen());
    fullscreen->trigger();
    QTRY_VERIFY(!window.isFullScreen());
    QTRY_VERIFY(window.isMaximized());
    QVERIFY(window.menuBar()->isVisible());

    window.showNormal();   // 普通窗口进出全屏仍回到普通窗口
    QTRY_VERIFY(!window.isMaximized());
    fullscreen->trigger();
    QTRY_VERIFY(window.isFullScreen());
    fullscreen->trigger();
    QTRY_VERIFY(!window.isFullScreen());
    QVERIFY(!window.isMaximized());
}

// 对稿用:设 JANUS_SNAP_DIR 时按两套主题截全屏三态(进入 / 自动收起 / 唤回)。
void MainWindowFullScreenTest::snapshotFullScreenStates() {
    const QString out = qEnvironmentVariable("JANUS_SNAP_DIR");
    if (out.isEmpty()) QSKIP("JANUS_SNAP_DIR 未设置");
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QDir dir(tmp.path());
    QString first;
    for (int i = 1; i <= 12; ++i) {
        const QString path = writeImage(dir, QStringLiteral("IMG_%1.png").arg(i, 2, 10, QLatin1Char('0')));
        if (first.isEmpty()) first = path;
    }
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    const auto oldPalette = qApp->palette();
    const auto oldStyle = qApp->styleSheet();
    ui::ThemeService theme(&cfg, ctx.eventBus());
    ctx.services()->registerService<plugin::IThemeService>(&theme);
    const auto restore = qScopeGuard([&] {
        ctx.services()->unregisterService<plugin::IThemeService>();
        qApp->setStyleSheet(oldStyle);
        qApp->setPalette(oldPalette);
    });
    cfg.set(QStringLiteral("ui/theme/followMode"), false);   // 两套主题各看一遍
    for (plugin::ThemeMode themeMode : {plugin::ThemeMode::Light, plugin::ThemeMode::Dark}) {
        theme.setMode(themeMode);
        theme.apply();
        const QString suffix = themeMode == plugin::ThemeMode::Light ? QStringLiteral("light")
                                                                     : QStringLiteral("dark");
        ui::MainWindow window(&ctx);
        window.resize(1200, 800);
        window.show();
        window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        ctx.navigator()->setCurrent(first);
        QVERIFY(ctx.document()->open(first));
        QTRY_VERIFY(!ctx.document()->currentImage().isNull());
        const FullScreenParts fs = fullScreenParts(window);

        windowAction(window, QStringLiteral("daily.fullscreen"))->trigger();
        QTRY_VERIFY(window.isFullScreen());
        QTRY_VERIFY(!fs.bar->graphicsEffect());
        QTest::qWait(150);
        window.grab().save(out + QStringLiteral("/fs-entry-%1.png").arg(suffix));
        fs.bar->grab().save(out + QStringLiteral("/fs-bar-%1.png").arg(suffix));
        QTRY_VERIFY_WITH_TIMEOUT(!fs.bar->isVisible(), 6000);
        window.grab().save(out + QStringLiteral("/fs-hidden-%1.png").arg(suffix));
        // 指针可能还停在上一轮的同一点(原地移动不产生事件):先移到画面中部再到底部。
        QTest::mouseMove(window.windowHandle(), window.rect().center());
        QTest::mouseMove(window.windowHandle(), viewportBottom(window, fs.bar->parentWidget()));
        QTRY_VERIFY(fs.bar->isVisible() && !fs.bar->graphicsEffect());
        QTest::qWait(100);
        window.grab().save(out + QStringLiteral("/fs-shown-%1.png").arg(suffix));
        windowAction(window, QStringLiteral("daily.fullscreen"))->trigger();
        QTRY_VERIFY(!window.isFullScreen());
    }
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowFullScreen, MainWindowFullScreenTest)
#include "MainWindowFullScreenTest.moc"
