// P19 滤镜插件端到端：插件装载 → IFilterService 内置滤镜（黑白确定性）→
// "滤镜库"对话框选黑白 → 确认后显示图灰度化。

#include "MenuTestSupport.h"

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/IFilterService.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QImage>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QTemporaryDir>

using namespace janus;

namespace {

QString writeSolid(const QDir& dir, const QString& name, QColor c) {
    QImage img(40, 30, QImage::Format_RGB32);
    img.fill(c);
    const QString path = dir.absoluteFilePath(name);
    if (!img.save(path, "PNG")) qFatal("failed to write test image");
    return path;
}

using janus::test::findPluginActionByText;

}  // namespace

class FiltersPluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void serviceAndDialogApplyGrayscale();
};

void FiltersPluginUiTest::serviceAndDialogApplyGrayscale() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeSolid(dir, QStringLiteral("base.png"), QColor(200, 50, 10));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("FiltersPluginUi"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"),
            dir.absoluteFilePath(QStringLiteral("fav.db")));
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
    bool active = false;
    for (const auto& entry : plugins.entries()) {
        if (entry.metadata.id == QStringLiteral("com.janus.filters"))
            active = entry.state == plugin::PluginState::Active;
    }
    QVERIFY2(active, "filters 插件未激活");

    // 跨插件服务：黑白滤镜把 (200,50,10) 灰度化（R==G==B≈luma 84）。
    auto* svc = ctx.services()->get<plugin::IFilterService>();
    QVERIFY2(svc, "IFilterService 未注册");
    QVERIFY(svc->builtinFilters().contains(QStringLiteral("黑白")));
    QImage probe(8, 8, QImage::Format_ARGB32); probe.fill(QColor(200, 50, 10));
    const QColor gray = svc->applyBuiltin(probe, QStringLiteral("黑白"), 1.0).pixelColor(4, 4);
    QCOMPARE(gray.red(), gray.green());
    QCOMPARE(gray.green(), gray.blue());
    const int luma = qRound(0.299 * 200 + 0.587 * 50 + 0.114 * 10);   // ≈ 90
    QVERIFY(qAbs(gray.red() - luma) <= 3);

    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    QAction* act = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (act = findPluginActionByText(&window, QStringLiteral("滤镜库"))) != nullptr, 5000);
    act->trigger();

    QDialog* dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (dlg = window.findChild<QDialog*>(QStringLiteral("filterDialog"))) != nullptr
            && dlg->isVisible(), 5000);
    auto* list = dlg->findChild<QListWidget*>(QStringLiteral("filterList"));
    QVERIFY(list);
    // 选中「黑白」项。
    int row = -1;
    for (int i = 0; i < list->count(); ++i)
        // 行文本含分类后缀("黑白 · 经典"),按 UserRole+1 原名匹配。
        if (list->item(i)->data(Qt::UserRole + 1).toString()
                == QStringLiteral("黑白")) { row = i; break; }
    QVERIFY2(row >= 0, "滤镜列表缺少黑白");
    // 回归(Codex review):双击收藏不得把选中重置为原图。
    list->setCurrentRow(row);
    QTest::qWait(50);
    emit list->itemDoubleClicked(list->item(row));
    QTest::qWait(50);
    QVERIFY(list->currentItem());
    QCOMPARE(list->currentItem()->data(Qt::UserRole + 1).toString(),
             QStringLiteral("黑白"));
    // 收藏★前缀出现后,重找该行继续原流程。
    row = -1;
    for (int i = 0; i < list->count(); ++i)
        if (list->item(i)->data(Qt::UserRole + 1).toString()
                == QStringLiteral("黑白")) { row = i; break; }
    QVERIFY(row >= 0);
    list->setCurrentRow(row);

    // 片5:底栏改为具名「应用」按钮(重置全部/取消/应用并另存为/应用)。
    auto* applyBtn = dlg->findChild<QPushButton*>(QStringLiteral("filterApply"));
    QVERIFY(applyBtn);
    applyBtn->click();

    // 显示图灰度化：原 (200,50,10) → R==G==B。
    QTRY_VERIFY_WITH_TIMEOUT([edit]() {
        const QColor c = edit->currentImage().pixelColor(20, 15);
        return c.red() == c.green() && c.green() == c.blue() && c.red() != 200;
    }(), 5000);
    // B7-T4:内置滤镜记成可重调的一步,卡片上有「调整…」。
    auto* history = window.findChild<QAction*>(QStringLiteral("actEditHistory"));
    QVERIFY(history);
    history->setChecked(true);
    QTRY_VERIFY(window.findChild<QPushButton*>(QStringLiteral("editStepAdjust0")));
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(FiltersPluginUi) {
    QApplication app(argc, argv);
    FiltersPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "FiltersPluginUiTest.moc"
