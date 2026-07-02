#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QStandardPaths>
#include <QString>

#include <memory>

#include "janus/base/ConfigStore.h"
#include "janus/base/CrashHandler.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/FileBrowserWindow.h"
#include "janus/ui/MainWindow.h"
#include "janus/ui/ThemeService.h"

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("JanusPic"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("janus.local"));
    QCoreApplication::setApplicationName(QStringLiteral("JanusPic"));
    QCoreApplication::setApplicationVersion(QStringLiteral("2.0.0"));
    // 任务栏/Alt-Tab 图标:多尺寸 ICO(与 exe 资源图标同源,见 JanusPic.rc)
    app.setWindowIcon(QIcon(QStringLiteral(":/app/JanusPic.ico")));

    janus::base::ConfigStore config(QStringLiteral("JanusPic"),
                                    QStringLiteral("JanusPic"));
    janus::base::ILogger& logger = janus::base::Logger::instance();
    logger.info("janus.app", QStringLiteral("JanusPic %1 starting")
                                  .arg(QCoreApplication::applicationVersion()));
    const janus::base::CrashHandlerStatus crashHandler =
        janus::base::installCrashHandler();
    if (crashHandler.installed) {
        logger.info("janus.app", QStringLiteral("crash dumps enabled at %1")
                                      .arg(crashHandler.dumpDirectory));
    } else {
        logger.warn("janus.app", QStringLiteral("crash dumps disabled: %1")
                                      .arg(crashHandler.message));
    }

    janus::core::CoreContext ctx(&logger, &config);
    ctx.registerBuiltinImageSources();

    janus::ui::ThemeService theme(&config, ctx.eventBus(), &logger);
    ctx.services()->registerService<janus::plugin::IThemeService>(&theme);
    theme.loadBundledFonts();
    theme.apply();

    janus::plugin::PluginManager pluginMgr(&ctx, &config);
    janus::ui::MainWindow window(&ctx, &pluginMgr);

    const QString pluginsDir = QDir(QCoreApplication::applicationDirPath())
                                   .absoluteFilePath(QStringLiteral("plugins"));
    pluginMgr.scan(pluginsDir);
    const int loaded = pluginMgr.loadAll();
    logger.info("janus.app", QStringLiteral("loaded %1 plugin(s)").arg(loaded));

    // 文件浏览窗：懒建,首次「浏览…」时创建。声明在 ctx/theme/window 之后,
    // 故其析构(会退订 ctx.eventBus())先于 ctx 销毁,顺序安全。
    std::unique_ptr<janus::ui::FileBrowserWindow> browser;
    auto ensureBrowser = [&]() -> janus::ui::FileBrowserWindow* {
        if (browser) return browser.get();
        browser = std::make_unique<janus::ui::FileBrowserWindow>(&ctx);
        // 关浏览窗=隐藏,且永不令 app 退出（看图窗仍是唯一的 quit-on-close 窗口）。
        browser->setAttribute(Qt::WA_QuitOnClose, false);
        QObject::connect(browser.get(),
                         &janus::ui::FileBrowserWindow::openImageRequested,
                         &window, [&window](const QString& path) {
                             window.openImage(path);
                             window.show();
                             window.raise();
                             window.activateWindow();
                         });
        // 初始目录：优先当前文档所在目录,否则图片库,再退回主目录。
        QString initialDir;
        if (auto* doc = ctx.document()) {
            const QString cur = doc->currentPath();
            if (!cur.isEmpty()) initialDir = QFileInfo(cur).absolutePath();
        }
        if (initialDir.isEmpty())
            initialDir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
        if (initialDir.isEmpty())
            initialDir = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
        if (!initialDir.isEmpty()) browser->setDirectory(initialDir);
        return browser.get();
    };
    QObject::connect(&window, &janus::ui::MainWindow::browseRequested,
                     &window, [&ensureBrowser]() {
                         auto* b = ensureBrowser();
                         b->show();
                         b->raise();
                         b->activateWindow();
                     });

    window.show();

    const int rc = app.exec();

    browser.reset();   // 先于 ctx/插件销毁释放浏览窗（其析构会退订 ctx.eventBus()）
    pluginMgr.unloadAll();
    ctx.services()->unregisterService<janus::plugin::IThemeService>();
    logger.info("janus.app", QStringLiteral("JanusPic exited with %1").arg(rc));
    return rc;
}
