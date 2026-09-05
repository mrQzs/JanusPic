#include <QCoreApplication>
#include <QApplication>
#include <QDesktopServices>   // F27 片5:视频交系统播放器
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QStandardPaths>
#include <QString>
#include <QTextStream>
#include <QUrl>
#include <QMessageBox>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#include <memory>
#include "janus/base/ConfigStore.h"
#include "janus/base/CrashHandler.h"
#include "janus/base/GlobalHotkeyManager.h"   // F14 片6:全局热键呼出
#include "janus/base/ThreadPoolTuning.h"
#include "janus/base/TranslationManager.h"
#include "janus/base/Logger.h"
#include "janus/base/SingleInstanceGuard.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/ScopedContextFactory.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/core/RecentFiles.h"
#include "janus/ui/FileBrowserWindow.h"
#include "janus/ui/MainWindow.h"
#include "janus/ui/ThemeService.h"
#include "CommandLine.h"
#include "../../ui/src/TrayController.h"            // F14 片6:托盘胶水(源在
#include "../../ui/src/TrayLifecycleCoordinator.h"  // ui/src,类导出供 app 装配)

namespace {

bool hasCommandLineOutput(bool error) {
#ifdef Q_OS_WIN
    const HANDLE handle = GetStdHandle(error ? STD_ERROR_HANDLE
                                             : STD_OUTPUT_HANDLE);
    if (!handle || handle == INVALID_HANDLE_VALUE) return false;
    SetLastError(NO_ERROR);
    return GetFileType(handle) != FILE_TYPE_UNKNOWN
        || GetLastError() == NO_ERROR;
#else
    Q_UNUSED(error);
    return true;
#endif
}

void presentCommandLineResult(const QString& message, bool error) {
    if (hasCommandLineOutput(error)) {
        QTextStream stream(error ? stderr : stdout);
        stream << message << Qt::endl;
        stream.flush();
    } else {
        // A GUI-subsystem executable launched from Explorer has no standard
        // handle. Keep help/errors discoverable without guessing from shell
        // environment variables (redirected output is a valid CLI target).
        QMessageBox box(error ? QMessageBox::Critical : QMessageBox::Information,
                        QStringLiteral("JanusPic"), message);
        box.exec();
    }
}

}  // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("JanusPic"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("janus.local"));
    QCoreApplication::setApplicationName(QStringLiteral("JanusPic"));
    QCoreApplication::setApplicationVersion(QStringLiteral(JANUS_VERSION));
    // 任务栏/Alt-Tab 图标:多尺寸 ICO(与 exe 资源图标同源,见 JanusPic.rc)
    app.setWindowIcon(QIcon(QStringLiteral(":/app/JanusPic.ico")));

    janus::base::ConfigStore config(QStringLiteral("JanusPic"),
                                    QStringLiteral("JanusPic"));

    // Install translations before constructing any widget or plugin.  A CLI
    // language override is per-run; the settings value remains untouched.
    QString cliLanguageHint;
    const QStringList rawArgs = QCoreApplication::arguments();
    for (qsizetype i = 1; i < rawArgs.size(); ++i) {
        if (rawArgs.at(i) == QLatin1String("--language") && i + 1 < rawArgs.size()) {
            cliLanguageHint = rawArgs.at(i + 1);
            break;
        }
        if (rawArgs.at(i).startsWith(QLatin1String("--language="))) {
            cliLanguageHint = rawArgs.at(i).section(QLatin1Char('='), 1);
            break;
        }
    }
    janus::base::TranslationManager translations;
    const QString languagePreference = cliLanguageHint.isEmpty()
        ? config.get(QStringLiteral("ui/general/language"),
                     QStringLiteral("system")).toString()
        : cliLanguageHint;
    translations.install(app, languagePreference);

    const janus::app::CommandLineOptions cli =
        janus::app::parseCommandLine(rawArgs);
    if (cli.result != janus::app::CommandLineOptions::Result::Run) {
        const bool isError =
            cli.result == janus::app::CommandLineOptions::Result::Error;
        presentCommandLineResult(cli.message, isError);
        return isError ? 2 : 0;
    }

    // R1/T3.3:全局池上限 = 核数-1(≥2)——扫描/相似排序两条重路径共用
    // 全局池,不设限会占满全核挤压 UI 线程。
    janus::base::capGlobalThreadPool();

    janus::base::ILogger& logger = janus::base::Logger::instance();
    logger.info("janus.app", QStringLiteral("JanusPic %1 starting")
                                  .arg(QCoreApplication::applicationVersion()));

    // ---- A3 单实例(默认开):命令行路径经 arguments() 取 Unicode 无损值;
    //      已有主实例则转投路径并退出,转投失败退化为独立实例继续启动。
    // S-SETTINGS 确认轮修正(中):目录参数不再被 isFile() 滤掉——「用
    // JanusPic 打开文件夹」与压缩包同走 openImage → navigator 异步 seed,
    // 启动三选据 m_startupOpenRequested 让位;不存在的参数仍丢弃。
    const QStringList cliPaths = cli.paths;
    const bool trayStart = cli.trayStart;
    for (const QString& missing : cli.missingPaths)
        logger.warn("janus.app", QStringLiteral("CLI target does not exist: %1")
                                     .arg(missing));
    janus::base::SingleInstanceGuard instanceGuard(QStringLiteral("JanusPic"));
    if (!cli.newInstance
        && config.get(QStringLiteral("ui/general/singleInstance"), true).toBool()) {
        if (!instanceGuard.tryBecomePrimary()) {
            // F14(二审中7):`--tray-start` 且无路径的次实例——空投递会激活
            // 主实例窗口,违背静默语义;直接静默退出(驻留进程已在)。
            if (trayStart && cliPaths.isEmpty()) {
                logger.info("janus.app",
                            QStringLiteral("tray-start: primary already "
                                           "resident, exiting silently"));
                return 0;
            }
            janus::base::LaunchRequest request;
            request.paths = cliPaths;
            request.sortMode = cli.sortMode;
            request.descending = cli.descending;
            request.slideshow = cli.slideshow;
            request.fullscreen = cli.fullscreen;
            if (instanceGuard.sendRequestToPrimary(request)) {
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
    // in-process 插件与宿主同权：只允许随应用同源发布的内置 ID。
    // 额外投放到 plugins/ 的 DLL 在 QLibrary::load 前即被拒绝。
    pluginMgr.requireTrustedPluginIds({
        QStringLiteral("com.janus.ai-matting"),
        QStringLiteral("com.janus.annotation"),
        QStringLiteral("com.janus.auto-enhance"),
        QStringLiteral("com.janus.batch"),
        QStringLiteral("com.janus.collage"),
        QStringLiteral("com.janus.color-adjust"),
        QStringLiteral("com.janus.convert"),
        QStringLiteral("com.janus.favorites"),
        QStringLiteral("com.janus.filters"),
        QStringLiteral("com.janus.frame"),
        QStringLiteral("com.janus.geometry"),
        QStringLiteral("com.janus.image-to-pdf"),
        QStringLiteral("com.janus.keybindings"),
        QStringLiteral("com.janus.long-image-split"),
        QStringLiteral("com.janus.magnifier"),
        QStringLiteral("com.janus.mosaic"),
        QStringLiteral("com.janus.ocr"),
        QStringLiteral("com.janus.palette"),
        QStringLiteral("com.janus.qrcode"),
        QStringLiteral("com.janus.redeye"),
        QStringLiteral("com.janus.resize"),
        QStringLiteral("com.janus.screenshot"),
        QStringLiteral("com.janus.sorting"),
        QStringLiteral("com.janus.watermark"),
    });
    janus::ui::MainWindow window(&ctx, &pluginMgr);

    if (auto* nav = ctx.navigator(); nav && (!cli.sortMode.isEmpty() || cli.descending))
        nav->setSortMode(cli.sortMode.isEmpty() ? nav->sortMode() : cli.sortMode,
                         cli.descending);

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
        // F27 片5:视频激活 → 系统默认播放器(设计 T6:看图窗不解视频)。
        QObject::connect(
            browser.get(),
            &janus::ui::FileBrowserWindow::openVideoExternallyRequested,
            browser.get(), [](const QString& path) {
                QDesktopServices::openUrl(QUrl::fromLocalFile(path));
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

    // A3:主实例收到次实例转投的路径 → 先离驻留(恢复预算/动画,F14 顺序
    //     契约)再逐张打开;空列表 = 次实例无参启动,仅激活既有窗口。
    QObject::connect(&instanceGuard,
                     &janus::base::SingleInstanceGuard::requestReceived,
                     &window, [&window, &ctx](const janus::base::LaunchRequest& request) {
                         window.leaveResidencyAndShow();
                         if (auto* nav = ctx.navigator(); nav
                             && (!request.sortMode.isEmpty() || request.descending))
                             nav->setSortMode(request.sortMode.isEmpty()
                                                  ? nav->sortMode()
                                                  : request.sortMode,
                                              request.descending);
                         for (const QString& p : request.paths) window.openImage(p);
                         if (request.slideshow)
                             QMetaObject::invokeMethod(&window, "onSlideshow",
                                                       Qt::QueuedConnection);
                         else if (request.fullscreen)
                             QMetaObject::invokeMethod(&window, "onActionFullScreen",
                                                       Qt::QueuedConnection);
                     });

    // ---- F14 片6:托盘常驻装配(设计 §3 接线表 + 动作顺序契约) ----
    janus::core::RecentFiles trayRecents(&config);
    janus::ui::TrayController tray(&config, &trayRecents);
    window.setTrayAvailabilityProbe([&tray]() { return tray.isAvailable(); });
    janus::base::GlobalHotkeyManager hotkeys;
    constexpr int kHotkeyToggleId = 0x4A50;   // 'JP',app 自留段 <0xC000
    // 托盘动作 → 先离驻留再执行(设置对话框会恢复预算,先 leave 防隐窗态
    // 被击穿,二审中2);退出直达 requestQuit(不闪窗)。
    QObject::connect(&tray, &janus::ui::TrayController::openMainRequested,
                     &window, &janus::ui::MainWindow::leaveResidencyAndShow);
    QObject::connect(&tray, &janus::ui::TrayController::openImageRequested,
                     &window, [&window]() {
                         window.leaveResidencyAndShow();
                         QMetaObject::invokeMethod(&window, "onActionOpen");
                     });
    QObject::connect(&tray, &janus::ui::TrayController::screenshotRequested,
                     &window, [&ctx, &window]() {
                         // 让截图控制器记录“主窗原本可见”，捕获前会自行隐藏，
                         // 完成后恢复并展示刚导入的截图；驻留态直接触发则结果不可见。
                         window.leaveResidencyAndShow();
                         if (ctx.commands())
                             ctx.commands()->trigger(QStringLiteral(
                                 "com.janus.screenshot.capture-region"));
                     });
    QObject::connect(&tray, &janus::ui::TrayController::clipboardOpenRequested,
                     &window, [&window]() {
                         window.leaveResidencyAndShow();
                         QMetaObject::invokeMethod(&window, "onPasteClipboard");
                     });
    QObject::connect(&tray, &janus::ui::TrayController::recentActivated,
                     &window, [&window](const QString& path) {
                         window.leaveResidencyAndShow();
                         window.openImage(path);
                     });
    QObject::connect(&tray, &janus::ui::TrayController::settingsRequested,
                     &window, [&window]() {
                         window.leaveResidencyAndShow();
                         QMetaObject::invokeMethod(
                             &window, "openSettingsPage",
                             Q_ARG(QString, qtTrId("托盘与后台")));
                     });
    QObject::connect(&tray, &janus::ui::TrayController::quitRequested, &window,
                     &janus::ui::MainWindow::requestQuit);
    // 驻留双向(三审高1):true→销毁浏览窗(释放网格缓存)+托盘驻留态+
    // 图标必可见(「仅驻留时显示」闭环)+首次气泡;false→反向。
    QObject::connect(
        &window, &janus::ui::MainWindow::residencyChanged, &window,
        [&](bool resident) {
            if (resident) browser.reset();
            tray.setResident(resident);
            const bool alwaysShow =
                config.get(QStringLiteral("ui/tray/alwaysShowIcon"), true)
                    .toBool();
            if (!alwaysShow) tray.setIconVisible(resident);
            if (resident) tray.showFirstResidencyBalloonOnce();
        });
    // 配置应用(启动一次 + 设置页变更即时):qOLWC 按有效驻留能力取反;
    // 图标显隐;热键注销重注(失败仅日志,不重试,设计 §6-3)。
    auto applyTrayConfig = [&]() {
        const bool closeToTray =
            config.get(QStringLiteral("ui/tray/closeToTray"), false).toBool();
        const bool alwaysShow =
            config.get(QStringLiteral("ui/tray/alwaysShowIcon"), true).toBool();
        const bool hotkeyOn =
            config.get(QStringLiteral("ui/tray/hotkeyEnabled"), false).toBool();
        app.setQuitOnLastWindowClosed(
            !janus::ui::TrayLifecycleCoordinator::effectiveResidencyCapable(
                closeToTray, tray.isAvailable()));
        tray.setIconVisible(alwaysShow || window.residentForTest());
        hotkeys.unregisterHotkey(kHotkeyToggleId);
        if (hotkeyOn) {
            const bool ok = hotkeys.registerHotkey(
                kHotkeyToggleId, 'J',
                janus::base::GlobalHotkeyManager::Control
                    | janus::base::GlobalHotkeyManager::Alt);
            if (!ok)
                logger.warn("janus.app",
                            QStringLiteral("global hotkey Ctrl+Alt+J denied "
                                           "(in use); tray toggle disabled"));
        }
    };
    QObject::connect(&window, &janus::ui::MainWindow::trayConfigChanged,
                     &window, applyTrayConfig);
    QObject::connect(&hotkeys, &janus::base::GlobalHotkeyManager::hotkeyPressed,
                     &window, [&window](int id) {
                         if (id == kHotkeyToggleId)
                             window.toggleMainWindowVisibility();
                     });
    applyTrayConfig();

    // 命令行带图启动(资源管理器双击/「打开方式」):覆盖会话恢复的当前图。
    // 与转发到既有主实例的行为一致，按参数顺序交付全部目标；单窗口模式下
    // 最后一个目标成为最终的前台文档。
    for (const QString& path : cliPaths) window.openImage(path);

    // F14(二审高1):`--tray-start` 静默冷启——压制启动三选/更新检查/
    // 关联引导,不 show 直接驻留;托盘不可达则回落正常启动(防不可达)。
    const bool silentTrayLaunch =
        trayStart && cliPaths.isEmpty() && tray.isAvailable();
    if (silentTrayLaunch) {
        window.setStartupIntent(janus::ui::MainWindow::StartupIntent::TrayStart);
        window.startInTrayResidency();
        // 片6 复核修正(中1):立即调一次——驻留态下其内部让位并置
        // deferred 标志,任何时刻首呼出都补跑引导;不调则 3 秒定时器前
        // 呼出的用户永久漏过首运行引导。
        window.scheduleAssocOnboardingHint();
        logger.info("janus.app", QStringLiteral("started resident in tray"));
    } else {
        if (cli.fullscreen) window.showFullScreen();
        else window.show();
        // F34 片4:首运行默认查看器引导(探测延后 2s,不挡首帧;
        // 「不再提示」/已探测过时为 no-op)。
        window.scheduleAssocOnboardingHint();
    }

    if (cli.slideshow)
        QMetaObject::invokeMethod(&window, "onSlideshow", Qt::QueuedConnection);

    const int rc = app.exec();

    browser.reset();   // 先于 ctx/插件销毁释放浏览窗（其析构会退订 ctx.eventBus()）
    pluginMgr.unloadAll();
    ctx.services()->unregisterService<janus::plugin::IThemeService>();
    logger.info("janus.app", QStringLiteral("JanusPic exited with %1").arg(rc));
    return rc;
}
