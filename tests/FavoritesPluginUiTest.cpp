// P02 收藏插件端到端：插件装载 → 文件菜单出现"收藏/取消收藏"(F) 与"收藏夹"
// 命令 → F 键/菜单 toggle 落库 → 收藏夹对话框列出收藏、双击打开对应图片。

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IFavoritesService.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IDocumentChangeUiService.h"

#include "FavoritesStore.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QImage>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QScopeGuard>
#include <QTemporaryDir>

using namespace janus;

namespace {

class DocumentChangeGuard final : public uikit::IDocumentChangeUiService {
public:
    bool allow = false;
    int calls = 0;
    bool confirmDocumentChange() override { ++calls; return allow; }
};

QString writeImage(const QDir& dir, const QString& name, QColor color) {
    QImage image(64, 48, QImage::Format_RGB32);
    image.fill(color);
    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, "PNG")) qFatal("failed to write test image: %s", qPrintable(path));
    return path;
}

// 在窗口的全部菜单里按文本片段找 QAction（命令经队列接线，调用方需 QTRY）。
QAction* findActionByText(QWidget* root, const QString& fragment) {
    const auto menus = root->findChildren<QMenu*>();
    for (QMenu* menu : menus) {
        const auto actions = menu->actions();
        for (QAction* action : actions) {
            if (action->text().contains(fragment)) return action;
        }
    }
    return nullptr;
}

}  // namespace

class FavoritesPluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void pluginTogglesAndPanelOpens();
};

void FavoritesPluginUiTest::pluginTogglesAndPanelOpens() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString a = writeImage(dir, QStringLiteral("a.png"), QColor(200, 40, 40));
    const QString b = writeImage(dir, QStringLiteral("b.png"), QColor(40, 200, 40));
    const QString dbPath = dir.absoluteFilePath(QStringLiteral("fav.db"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("FavoritesPluginUi"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"), dbPath);
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    bool favoritesActive = false;
    for (const auto& entry : plugins.entries()) {
        if (entry.metadata.id == QStringLiteral("com.janus.favorites"))
            favoritesActive = entry.state == plugin::PluginState::Active;
    }
    QVERIFY2(favoritesActive, "favorites 插件未激活");

    // 命令接线走队列：等菜单动作出现。
    QAction* toggleAct = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (toggleAct = findActionByText(&window, QStringLiteral("收藏/取消收藏"))) != nullptr, 5000);
    QAction* panelAct = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (panelAct = findActionByText(&window, QStringLiteral("收藏夹"))) != nullptr, 5000);

    // 打开 a.png 后 toggle：落库为收藏。
    QVERIFY(ctx.navigator()->setCurrent(a));
    QVERIFY(ctx.document()->open(a));
    toggleAct->trigger();
    {
        FavoritesStore check(dbPath);
        QVERIFY2(check.contains(a), "菜单 toggle 后应已收藏 a.png");
    }

    // F 键快捷键：走 QPA 层（QWindow 重载）才会经过 QShortcutMap。
    // 再按一次取消收藏，再按一次恢复收藏。
    QCOMPARE(toggleAct->shortcut(), QKeySequence(Qt::Key_F));
    // toggle 应通过事件总线如实广播新状态（false=已取消收藏）。
    QVariantMap lastChange;
    int changedCount = 0;
    ctx.eventBus()->subscribe(QStringLiteral("favorites.changed"),
                              [&changedCount, &lastChange](const QVariantMap& payload) {
                                  ++changedCount;
                                  lastChange = payload;
                              });
    QTest::keyClick(window.windowHandle(), Qt::Key_F);
    {
        FavoritesStore check(dbPath);
        QTRY_VERIFY_WITH_TIMEOUT(!check.contains(a), 3000);
    }
    QCOMPARE(changedCount, 1);
    QCOMPARE(lastChange.value(QStringLiteral("path")).toString(), a);
    QCOMPARE(lastChange.value(QStringLiteral("favorited")).toBool(), false);

    QTest::keyClick(window.windowHandle(), Qt::Key_F);
    {
        FavoritesStore check(dbPath);
        QTRY_VERIFY_WITH_TIMEOUT(check.contains(a), 3000);
    }
    QCOMPARE(changedCount, 2);
    QCOMPARE(lastChange.value(QStringLiteral("favorited")).toBool(), true);

    // 切到 b.png，再从收藏夹双击 a.png 跳回。
    QVERIFY(ctx.navigator()->setCurrent(b));
    QVERIFY(ctx.document()->open(b));
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), b, 5000);

    panelAct->trigger();
    QDialog* dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (dlg = window.findChild<QDialog*>(QStringLiteral("favoritesDialog"))) != nullptr
            && dlg->isVisible(), 5000);
    auto* list = dlg->findChild<QListWidget*>(QStringLiteral("favoritesList"));
    QVERIFY(list);
    QCOMPARE(list->count(), 1);
    QCOMPARE(list->item(0)->data(Qt::UserRole).toString(), a);
    // A8:缩略图由后台池解码渐进回填(文字行先就位,icon 随后到)。
    QTRY_VERIFY_WITH_TIMEOUT(!list->item(0)->icon().isNull(), 5000);

    // 键盘激活（回车）与双击等价（offscreen 下合成鼠标双击不可靠，键盘路径已验证可靠）。
    QVERIFY(QTest::qWaitForWindowExposed(dlg));
    list->setCurrentRow(0);
    list->setFocus();
    auto* originalGuard = ctx.services()->get<uikit::IDocumentChangeUiService>();
    DocumentChangeGuard guard;
    ctx.services()->registerService<uikit::IDocumentChangeUiService>(&guard);
    const auto restoreGuard = qScopeGuard([&] {
        ctx.services()->registerService<uikit::IDocumentChangeUiService>(originalGuard);
    });
    const quint64 beforeRevision = ctx.document()->stateRevision();
    QTest::keyClick(list, Qt::Key_Return);
    QCOMPARE(guard.calls, 1);
    QCOMPARE(ctx.document()->currentPath(), b);
    QCOMPARE(ctx.navigator()->currentPath(), b);
    QCOMPARE(ctx.document()->stateRevision(), beforeRevision);
    guard.allow = true;
    QTest::keyClick(list, Qt::Key_Return);
    QCOMPARE(guard.calls, 2);
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), a, 5000);

    // B2 放映收藏:点按钮 → 事件总线收到 slideshow.requested,paths 为当前收藏。
    auto* slideshowBtn = dlg->findChild<QPushButton*>(QStringLiteral("favSlideshow"));
    QVERIFY(slideshowBtn);
    QStringList requestedPaths;
    int requested = 0;
    ctx.eventBus()->subscribe(
        QString::fromUtf8(core::topics::kSlideshowRequested),
        [&requested, &requestedPaths](const QVariantMap& payload) {
            ++requested;
            requestedPaths = payload.value(QStringLiteral("paths")).toStringList();
        });
    slideshowBtn->click();
    QTRY_COMPARE_WITH_TIMEOUT(requested, 1, 3000);
    QCOMPARE(requestedPaths, QStringList{a});

    // B1 IFavoritesService:插件已注册服务,contains/allPaths 与库一致;
    // 经服务 toggle 落库并广播 favorites.changed。
    auto* svc = ctx.services()->get<plugin::IFavoritesService>();
    QVERIFY2(svc, "favorites 插件应注册 IFavoritesService");
    QVERIFY(svc->contains(a));
    QVERIFY(!svc->contains(b));
    QCOMPARE(svc->allPaths(), QStringList{a});
    const int changedBefore = changedCount;
    QVERIFY(svc->toggle(b));                    // 收藏 b
    QCOMPARE(changedCount, changedBefore + 1);  // 服务路径同样广播
    QCOMPARE(lastChange.value(QStringLiteral("path")).toString(), b);
    QCOMPARE(lastChange.value(QStringLiteral("favorited")).toBool(), true);
    {
        FavoritesStore check(dbPath);
        QVERIFY(check.contains(b));
    }
    QVERIFY(!svc->toggle(b));                   // 取消收藏 b,恢复现场

    // 卸载时序回归:shutdown 必须同步销毁对话框。deleteLater 的延迟删除晚于
    // unloadAll 内的 DLL 卸载,残留对话框在宿主析构子控件时会调用已卸载
    // 代码段的虚函数(本测试偶发 SIGSEGV 的根因)。
    plugins.unloadAll();
    QVERIFY2(!window.findChild<QDialog*>(QStringLiteral("favoritesDialog")),
             "卸载后收藏夹对话框必须已同步销毁,不得等待 deleteLater");
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(FavoritesPluginUi) {
    QApplication app(argc, argv);
    FavoritesPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "FavoritesPluginUiTest.moc"
