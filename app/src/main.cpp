#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QString>

#include "janus/base/ConfigStore.h"
#include "janus/base/CrashHandler.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/MainWindow.h"
#include "janus/ui/ThemeService.h"

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("JanusPic"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("janus.local"));
    QCoreApplication::setApplicationName(QStringLiteral("JanusPic"));
    QCoreApplication::setApplicationVersion(QStringLiteral("2.0.0"));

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

    window.show();

    const int rc = app.exec();

    pluginMgr.unloadAll();
    ctx.services()->unregisterService<janus::plugin::IThemeService>();
    logger.info("janus.app", QStringLiteral("JanusPic exited with %1").arg(rc));
    return rc;
}
