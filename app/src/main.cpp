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
#include "janus/base/ThreadPoolTuning.h"
#include "janus/base/Logger.h"
#include "janus/base/SingleInstanceGuard.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/ScopedContextFactory.h"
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

    // R1/T3.3:全局池上限 = 核数-1(≥2)——扫描/相似排序两条重路径共用
    // 全局池,不设限会占满全核挤压 UI 线程。
    janus::base::capGlobalThreadPool();

    janus::base::ConfigStore config(QStringLiteral("JanusPic"),
                                    QStringLiteral("JanusPic"));
    janus::base::ILogger& logger = janus::base::Logger::instance();
    logger.info("janus.app", QStringLiteral("JanusPic %1 starting")
                                  .arg(QCoreApplication::applicationVersion()));

    // ---- A3 单实例(默认开):命令行路径经 arguments() 取 Unicode 无损值;
    //      已有主实例则转投路径并退出,转投失败退化为独立实例继续启动。
    // S-SETTINGS 确认轮修正(中):目录参数不再被 isFile() 滤掉——「用
    // JanusPic 打开文件夹」与压缩包同走 openImage → navigator 异步 seed,
    // 启动三选据 m_startupOpenRequested 让位;不存在的参数仍丢弃。
    QStringList cliPaths;
    const QStringList rawArgs = QCoreApplication::arguments();
    for (qsizetype i = 1; i < rawArgs.size(); ++i) {
        const QFileInfo fi(rawArgs.at(i));
        if (fi.isFile() || fi.isDir()) cliPaths << fi.absoluteFilePath();
    }
    janus::base::SingleInstanceGuard instanceGuard(QStringLiteral("JanusPic"));
    if (config.get(QStringLiteral("ui/general/singleInstance"), true).toBool()) {
        if (!instanceGuard.tryBecomePrimary()) {
            if (instanceGuard.sendToPrimary(cliPaths)) {
                logger.info("janus.app",
                            QStringLiteral("forwarded %1 path(s) to primary instance, exiting")
                                .arg(cliPaths.size()));
                return 0;
            }
            // 转投失败(主实例卡死/锁初始化失败等):退化为独立实例继续
            // 启动,留痕便于排查,不阻断用户。
            logger.warn("janus.app",
                        QStringLiteral("single-instance forwarding failed (%1); "
                                       "continuing standalone")
                            .arg(instanceGuard.lastError()));
        }
    }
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

    // 审查 H2 片2:注入作用域上下文工厂,使插件加载走 owner 回滚保护路径——某
    // 插件 initialize 失败/抛异常时只撤它自己的注册,不残留、不误伤他插件。声明
    // 在 pluginMgr 之前,故析构晚于 pluginMgr(pluginMgr 析构时销毁 m_loaded 内的
    // 作用域上下文句柄,期间工厂须仍存活)。
    janus::core::ScopedContextFactory scopedFactory;
    janus::plugin::PluginManager pluginMgr(&ctx, &config);
    pluginMgr.setScopedContextFactory(&scopedFactory);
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
        // F21 浏览器片4:归档内图片 → 看图窗以 archive 上下文打开并定位
        // (id+displayPath 双凭;两窗会话物理隔离,看图窗自抽自管)。
        QObject::connect(
            browser.get(),
            &janus::ui::FileBrowserWindow::openArchiveImageRequested, &window,
            [&window](const QString& archivePath, int naturalId,
                      const QString& displayPath) {
                window.openPathInArchive(archivePath, naturalId, displayPath);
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

    // A3:主实例收到次实例转投的路径 → 逐张打开(末张为当前)并抢前台;
    //     空列表 = 次实例无参启动,仅激活既有窗口。
    QObject::connect(&instanceGuard,
                     &janus::base::SingleInstanceGuard::pathsReceived,
                     &window, [&window](const QStringList& paths) {
                         for (const QString& p : paths) window.openImage(p);
                         window.show();
                         window.setWindowState(window.windowState()
                                               & ~Qt::WindowMinimized);
                         window.raise();
                         window.activateWindow();
                     });

    // 命令行带图启动(资源管理器双击/「打开方式」):覆盖会话恢复的当前图。
    if (!cliPaths.isEmpty()) window.openImage(cliPaths.constFirst());

    window.show();

    // F34 片4:首运行默认查看器引导(探测延后 2s,不挡首帧;
    // 「不再提示」/已探测过时为 no-op)。
    window.scheduleAssocOnboardingHint();

    const int rc = app.exec();

    browser.reset();   // 先于 ctx/插件销毁释放浏览窗（其析构会退订 ctx.eventBus()）
    pluginMgr.unloadAll();
    ctx.services()->unregisterService<janus::plugin::IThemeService>();
    logger.info("janus.app", QStringLiteral("JanusPic exited with %1").arg(rc));
    return rc;
}
