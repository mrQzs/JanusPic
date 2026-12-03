// 片I3(F10/P27) 图片拼接插件端到端:装载真实插件 DLL → 命令弹对话框(预填浏览清单)→
// 归「工具」分组 → 经 Q_INVOKABLE 跨 DLL 边界验张数并真导出一张合成图。

#include "MenuTestSupport.h"

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/PluginManager.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QMenu>
#include <QPushButton>
#include <QTemporaryDir>

using namespace janus;
using janus::test::findPluginActionByText;

namespace {

QString writeImage(const QDir& dir, const QString& name, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(Qt::darkCyan);
    const QString p = dir.absoluteFilePath(name);
    if (!img.save(p, "PNG")) qFatal("write test image failed");
    return p;
}

}  // namespace

class CollagePluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void commandOpensDialogAndExports() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        QStringList imgs;
        for (int i = 0; i < 3; ++i)
            imgs << writeImage(dir, QStringLiteral("p%1.png").arg(i), 80, 60);

        base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                              QStringLiteral("CollagePluginUi"));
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
        for (const auto& e : plugins.entries())
            if (e.metadata.id == QStringLiteral("com.janus.collage"))
                active = e.state == plugin::PluginState::Active;
        QVERIFY2(active, "collage 插件未激活");

        // 建立浏览清单(扫描该目录 → entries 三张),供命令预填。
        // T9.2:setCurrent 异步——等扫描完成再触发命令(否则 entries 只含
        // seed 单条,对话框预填 1 张;生产侧此窗口极短且属已知限制)。
        QVERIFY(ctx.navigator()->setCurrent(imgs.first()));
        QVERIFY(ctx.document()->open(imgs.first()));
        QTRY_VERIFY_WITH_TIMEOUT(!ctx.navigator()->isScanning(), 5000);

        QAction* act = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            (act = findPluginActionByText(&window, QStringLiteral("图片拼接"))) != nullptr, 5000);
        // category=tool → 归「工具」分组子菜单。
        auto* toolsMenu = window.findChild<QMenu*>(QStringLiteral("pluginGroupTools"));
        QVERIFY2(toolsMenu, "未找到「工具」插件分组子菜单");
        QVERIFY2(janus::test::findActionInMenuTree(toolsMenu, QStringLiteral("图片拼接")),
                 "「图片拼接」未归入「工具」分组");

        act->trigger();

        QDialog* dlg = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            (dlg = window.findChild<QDialog*>(QStringLiteral("collageDialog"))) != nullptr
                && dlg->isVisible(), 5000);

        QVERIFY(dlg->findChild<QWidget*>(QStringLiteral("clLayout")));
        auto* exportBtn = dlg->findChild<QPushButton*>(QStringLiteral("clExport"));
        QVERIFY(exportBtn);
        QTRY_VERIFY_WITH_TIMEOUT(exportBtn->isEnabled(), 5000);

        // 预填三张(Q_INVOKABLE 跨 DLL)。
        int n = 0;
        QTRY_VERIFY_WITH_TIMEOUT(([&] {
            return QMetaObject::invokeMethod(
                       dlg, "imageCount", Qt::DirectConnection,
                       Q_RETURN_ARG(int, n))
                && n == 3;
        })(), 5000);

        // 真导出一张合成图并校验落盘。
        const QString out = dir.absoluteFilePath(QStringLiteral("collage.png"));
        QString written;
        QVERIFY(QMetaObject::invokeMethod(dlg, "exportTo", Qt::DirectConnection,
                                          Q_RETURN_ARG(QString, written),
                                          Q_ARG(QString, out)));
        QCOMPARE(written, out);
        QVERIFY(QFile::exists(out));
        const QImage r(out);
        QVERIFY(!r.isNull());
        QVERIFY(r.width() > 80 && r.height() >= 60);   // 横向三图 → 比单图更宽
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(CollagePluginUi) {
    QApplication app(argc, argv);
    CollagePluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "CollagePluginUiTest.moc"
