// P21 放大镜插件端到端：插件装载 → "放大镜"命令开启 → 在视口按住左键拖动 →
// 放大镜浮窗出现并可见 → 松开隐藏 → 再次命令关闭功能后按住不再弹出。

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IImageEditUiService.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QGraphicsView>
#include <QImage>
#include <QMenu>
#include <QMouseEvent>
#include <QTemporaryDir>
#include <QWidget>

using namespace janus;

namespace {

QString writeSolid(const QDir& dir, const QString& name) {
    QImage img(64, 64, QImage::Format_RGB32);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x)
            img.setPixelColor(x, y, QColor(x * 4 % 256, y * 4 % 256, 128));
    const QString path = dir.absoluteFilePath(name);
    if (!img.save(path, "PNG")) qFatal("failed to write test image");
    return path;
}

QAction* findPluginActionByText(QWidget* root, const QString& fragment) {
    const auto menus = root->findChildren<QMenu*>();
    for (QMenu* menu : menus) {
        if (!menu->title().contains(QStringLiteral("插件"))) continue;
        const auto actions = menu->actions();
        for (QAction* action : actions)
            if (action->text().contains(fragment)) return action;
    }
    return nullptr;
}

QWidget* magnifierWidget(QWidget* window) {
    return window->findChild<QWidget*>(QStringLiteral("magnifierWidget"));
}

}  // namespace

class MagnifierPluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void toggleAndHoldShowsMagnifier();
    void magnifierFollowsDisplayedOrientation();
    void unloadDeletesWidgetNoLeak();
};

void MagnifierPluginUiTest::toggleAndHoldShowsMagnifier() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeSolid(dir, QStringLiteral("grad.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("MagnifierPluginUi"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"),
            dir.absoluteFilePath(QStringLiteral("fav.db")));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(900, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    bool active = false;
    for (const auto& entry : plugins.entries()) {
        if (entry.metadata.id == QStringLiteral("com.janus.magnifier"))
            active = entry.state == plugin::PluginState::Active;
    }
    QVERIFY2(active, "magnifier 插件未激活");

    auto* edit = ctx.services()->get<ui::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    QAction* toggle = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (toggle = findPluginActionByText(&window, QStringLiteral("放大镜"))) != nullptr, 5000);

    auto* view = window.findChild<QGraphicsView*>();
    QVERIFY(view);
    const auto sendMouse = [view](QEvent::Type type, const QPoint& pos,
                                  Qt::MouseButton btn, Qt::MouseButtons btns) {
        const QPointF fpos(pos);
        QMouseEvent e(type, fpos, fpos, fpos, btn, btns, Qt::NoModifier);
        QCoreApplication::sendEvent(view->viewport(), &e);
    };
    const QPoint vp = view->viewport()->rect().center();

    // 未开启时按住左键：不应弹出放大镜。
    sendMouse(QEvent::MouseButtonPress, vp, Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, vp + QPoint(4, 4), Qt::NoButton, Qt::LeftButton);
    QCoreApplication::processEvents();
    QWidget* mag = magnifierWidget(&window);
    QVERIFY2(!mag || !mag->isVisible(), "未开启时不应显示放大镜");
    sendMouse(QEvent::MouseButtonRelease, vp, Qt::LeftButton, Qt::NoButton);

    // 开启功能。
    toggle->trigger();

    // 按住左键拖动 → 放大镜浮窗出现且可见。
    sendMouse(QEvent::MouseButtonPress, vp, Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, vp + QPoint(6, 6), Qt::NoButton, Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT((mag = magnifierWidget(&window)) != nullptr
                             && mag->isVisible(), 5000);

    // 松开 → 隐藏。
    sendMouse(QEvent::MouseButtonRelease, vp + QPoint(6, 6), Qt::LeftButton, Qt::NoButton);
    QTRY_VERIFY_WITH_TIMEOUT(!magnifierWidget(&window)->isVisible(), 5000);

    // 关闭功能后再按住：不再弹出。
    toggle->trigger();
    sendMouse(QEvent::MouseButtonPress, vp, Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, vp + QPoint(4, 4), Qt::NoButton, Qt::LeftButton);
    QCoreApplication::processEvents();
    QVERIFY(!magnifierWidget(&window)->isVisible());
    sendMouse(QEvent::MouseButtonRelease, vp, Qt::LeftButton, Qt::NoButton);
}

// 回归（Codex review P2）：显示级旋转后，放大镜应采样显示图（与光标对应），
// 不因源图/显示图尺寸不一致而采到越界透明。用非方形图 + 旋转 90° 验证。
void MagnifierPluginUiTest::magnifierFollowsDisplayedOrientation() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    // 非方形（64×32）：旋转 90° 后显示为 32×64，触发尺寸不一致。
    QImage im(64, 32, QImage::Format_RGB32);
    im.fill(QColor(40, 160, 80));
    const QString img = dir.absoluteFilePath(QStringLiteral("wide.png"));
    QVERIFY(im.save(img, "PNG"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("MagnifierPluginUiRot"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"),
            dir.absoluteFilePath(QStringLiteral("fav.db")));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(900, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);

    auto* edit = ctx.services()->get<ui::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    // 触发视图菜单「向右旋转 90°」（任意菜单中查找）。
    QAction* rotate = nullptr;
    const auto menus = window.findChildren<QMenu*>();
    for (QMenu* menu : menus) {
        for (QAction* a : menu->actions())
            if (a->text().contains(QStringLiteral("向右旋转"))) { rotate = a; break; }
        if (rotate) break;
    }
    QVERIFY2(rotate, "未找到向右旋转动作");
    rotate->trigger();
    QCoreApplication::processEvents();

    QAction* toggle = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (toggle = findPluginActionByText(&window, QStringLiteral("放大镜"))) != nullptr, 5000);
    toggle->trigger();

    auto* view = window.findChild<QGraphicsView*>();
    QVERIFY(view);
    const QPoint vp = view->viewport()->rect().center();
    const auto sendMouse = [view](QEvent::Type type, const QPoint& pos,
                                  Qt::MouseButton btn, Qt::MouseButtons btns) {
        const QPointF fpos(pos);
        QMouseEvent e(type, fpos, fpos, fpos, btn, btns, Qt::NoModifier);
        QCoreApplication::sendEvent(view->viewport(), &e);
    };
    sendMouse(QEvent::MouseButtonPress, vp, Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, vp + QPoint(3, 3), Qt::NoButton, Qt::LeftButton);

    QWidget* mag = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((mag = magnifierWidget(&window)) != nullptr
                             && mag->isVisible(), 5000);

    // 渲染放大镜浮窗：中心应有不透明内容（采样命中显示图），而非越界透明。
    QImage shot(mag->size(), QImage::Format_ARGB32);
    shot.fill(Qt::transparent);
    mag->render(&shot);
    int opaque = 0;
    for (int y = 0; y < shot.height(); ++y)
        for (int x = 0; x < shot.width(); ++x)
            if (shot.pixelColor(x, y).alpha() > 0) ++opaque;
    QVERIFY2(opaque > shot.width() * shot.height() / 4,
             "旋转后放大镜应采样到显示图（大量不透明像素），而非越界透明");
    sendMouse(QEvent::MouseButtonRelease, vp + QPoint(3, 3), Qt::LeftButton, Qt::NoButton);
}

// 回归（Codex review P2）：启用后 widget 挂主窗；卸载插件必须删除它，
// 否则 reload 累积同名残留。
void MagnifierPluginUiTest::unloadDeletesWidgetNoLeak() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeSolid(dir, QStringLiteral("g.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("MagnifierPluginUiLeak"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"),
            dir.absoluteFilePath(QStringLiteral("fav.db")));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(900, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));

    auto* edit = ctx.services()->get<ui::IImageEditUiService>();
    QVERIFY(edit);
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    // 启用并拖一下，确保 widget 被创建（挂在主窗）。
    QAction* toggle = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (toggle = findPluginActionByText(&window, QStringLiteral("放大镜"))) != nullptr, 5000);
    toggle->trigger();
    auto* view = window.findChild<QGraphicsView*>();
    QVERIFY(view);
    const QPoint vp = view->viewport()->rect().center();
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(vp), QPointF(vp), QPointF(vp),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(view->viewport(), &press);
    QTRY_VERIFY_WITH_TIMEOUT(magnifierWidget(&window) != nullptr, 5000);
    QMouseEvent rel(QEvent::MouseButtonRelease, QPointF(vp), QPointF(vp), QPointF(vp),
                    Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(view->viewport(), &rel);

    // 卸载所有插件 → 放大镜 widget 必须被删除（不残留为主窗子对象）。
    plugins.unloadAll();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY2(magnifierWidget(&window) == nullptr, "卸载后放大镜 widget 应被删除");
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    MagnifierPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "MagnifierPluginUiTest.moc"
