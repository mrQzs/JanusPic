// F07 片3 端到端：装载真实插件 DLL → 「图片转 PDF」命令在插件菜单 →
// 触发弹出对话框 → 直连注入图片 → 导出 PDF 落盘。验证插件封装/命令/入口整链。

#include "MenuTestSupport.h"

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/plugin/PluginManager.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QTemporaryDir>

using namespace janus;
using janus::test::findPluginActionByText;

namespace {

QString writeImage(const QDir& dir, const QString& name, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(QColor(70, 120, 180));
    const QString path = dir.absoluteFilePath(name);
    if (!img.save(path, "PNG")) qFatal("failed to write test image");
    return path;
}

}  // namespace

class ImageToPdfPluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void commandLoadsOpensAndExports();
};

void ImageToPdfPluginUiTest::commandLoadsOpensAndExports() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    QStringList imgs;
    for (int i = 0; i < 3; ++i)
        imgs << writeImage(dir, QStringLiteral("p%1.png").arg(i), 400, 300);

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("ImageToPdfPluginUi"));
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
        if (entry.metadata.id == QStringLiteral("com.janus.image-to-pdf"))
            active = entry.state == plugin::PluginState::Active;
    }
    QVERIFY2(active, "image-to-pdf 插件未激活");

    // 命令挂在「插件」菜单，标题「图片转 PDF」。
    QAction* act = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (act = findPluginActionByText(&window, QStringLiteral("图片转 PDF")))
            != nullptr, 5000);

    // 应归入「工具」分组子菜单（category=tool 一致性；Codex 复核）。
    auto* toolsMenu =
        window.findChild<QMenu*>(QStringLiteral("pluginGroupTools"));
    QVERIFY2(toolsMenu, "未找到「工具」插件分组子菜单");
    QVERIFY2(janus::test::findActionInMenuTree(
                 toolsMenu, QStringLiteral("图片转 PDF")),
             "「图片转 PDF」未归入「工具」分组");

    act->trigger();

    QDialog* dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (dlg = window.findChild<QDialog*>(QStringLiteral("imageToPdfDialog")))
            != nullptr && dlg->isVisible(), 5000);

    // 测试环境无打开目录 → 预填为空；直连注入三张后导出验证整链。
    QVERIFY(QMetaObject::invokeMethod(dlg, "setPages", Qt::DirectConnection,
                                      Q_ARG(QStringList, imgs)));
    int n = 0;
    QVERIFY(QMetaObject::invokeMethod(dlg, "pageCount", Qt::DirectConnection,
                                      Q_RETURN_ARG(int, n)));
    QCOMPARE(n, 3);

    const QString out = dir.absoluteFilePath(QStringLiteral("merged.pdf"));
    bool ok = false;
    QVERIFY(QMetaObject::invokeMethod(dlg, "exportTo", Qt::DirectConnection,
                                      Q_RETURN_ARG(bool, ok),
                                      Q_ARG(QString, out)));
    QVERIFY(ok);
    QVERIFY(QFile::exists(out));
    QVERIFY(QFileInfo(out).size() > 1000);
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(ImageToPdfPluginUi) {
    QApplication app(argc, argv);
    ImageToPdfPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "ImageToPdfPluginUiTest.moc"
