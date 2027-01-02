#include <QCoreApplication>
#include <QApplication>
#include <QDeadlineTimer>
#include <QMouseEvent>
#include <QStyle>
#include <QToolBar>
#include <cstdio>
#include <QDesktopServices>   // F27 片5:视频交系统播放器
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QIcon>
#include <QMenu>
#include <QMenuBar>
#include <QMetaObject>
#include <QPointer>
#include <QProcess>
#include <QScopeGuard>
#include <QSettings>
#include <QStandardPaths>
#include <QString>
#include <QTextStream>
#include <QUrl>
#include <QMessageBox>

#include "AppPlatformBootstrap.h"

#include <functional>
#include <memory>
#include "janus/base/BasePlatformRegistry.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/CrashHandler.h"
#include "janus/base/NetworkProxyPolicy.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/base/TranslationManager.h"
#include "janus/base/Logger.h"
#include "janus/base/PerfTrace.h"
#include "janus/base/SingleInstanceGuard.h"
#include "janus/base/TempSessionCleanup.h"
#include "janus/core/CoreContext.h"
#include "janus/core/CorePlatformRegistry.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/ScopedContextFactory.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/PluginMarketplace.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/ApplicationTray.h"
#include "janus/ui/FileBrowserWindow.h"
#include "janus/ui/MainWindow.h"
#include "janus/ui/ThemeService.h"
#include "janus/ui/UiShellRegistry.h"
#include "CommandLine.h"

namespace {

bool hasCommandLineOutput(bool error) {
    return janus::app::AppPlatformBootstrap::hasCommandLineOutput(error);
}

class FileOpenEventFilter final : public QObject {
public:
    explicit FileOpenEventFilter(QObject* parent = nullptr) : QObject(parent) {}

    bool hasPendingPaths() const noexcept { return !m_pendingPaths.isEmpty(); }
    QStringList pendingPaths() const { return m_pendingPaths; }

    void bindWindow(janus::ui::MainWindow* window, bool replayPending = true) {
        m_window = window;
        if (replayPending) {
            for (const QString& path : std::as_const(m_pendingPaths)) {
                dispatchPath(path);
            }
        }
        m_pendingPaths.clear();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event && event->type() == QEvent::FileOpen) {
            const auto* openEvent = static_cast<QFileOpenEvent*>(event);
            QString path = openEvent->file();
            if (path.isEmpty() && openEvent->url().isLocalFile()) {
                path = openEvent->url().toLocalFile();
            }
            if (!path.isEmpty()) {
                if (m_window) {
                    dispatchPath(path);
                } else {
                    m_pendingPaths.append(path);
                }
            }
            return true;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    void dispatchPath(const QString& path) {
        if (!m_window) return;
        m_window->leaveResidencyAndShow();
        m_window->openImageInNewTab(path);
    }

    QPointer<janus::ui::MainWindow> m_window;
    QStringList m_pendingPaths;
};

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

#ifdef Q_OS_MACOS
// Built-in UI smoke for the black-box e2e harness when the calling terminal has
// no Accessibility TCC grant (AXUIElement / CGEvent cannot drive other apps).
// Drives the real fused title-bar drag path in-process and exits with 0/1.
int runSelfUiSmoke(janus::ui::MainWindow& window) {
    window.resize(1000, 700);
    window.show();
    window.raise();
    window.activateWindow();
    QDeadlineTimer deadline(8000);
    while (!window.isVisible() && !deadline.hasExpired()) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    if (!window.isVisible()) {
        fprintf(stderr, "self-ui-smoke: window not exposed\n");
        return 1;
    }
    QCoreApplication::processEvents();
    // App-level QSS wraps the base style in a QStyleSheetStyle proxy whose
    // objectName is empty; lift the sheet momentarily to audit the real base.
    const QString activeQss = qApp->styleSheet();
    qApp->setStyleSheet(QString());
    const bool fusionBase = qApp->style()->objectName().compare(
        QLatin1String("fusion"), Qt::CaseInsensitive) == 0;
    qApp->setStyleSheet(activeQss);
    if (!fusionBase) {
        fprintf(stderr, "self-ui-smoke: base style is not Fusion\n");
        return 1;
    }
    auto* bar = window.findChild<QToolBar*>(QStringLiteral("macTitleBar"));
    if (!bar) {
        fprintf(stderr, "self-ui-smoke: fused title bar missing\n");
        return 1;
    }
    const QPoint start = window.pos();
    const QPoint local(bar->width() - 60, bar->height() / 2);
    const QPointF global = bar->mapToGlobal(local);
    const auto send = [&](QEvent::Type type, const QPointF& g, const QPoint& l) {
        QMouseEvent ev(type, l, g, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(bar, &ev);
    };
    send(QEvent::MouseButtonPress, global, local);
    const QPointF global2 = global + QPointF(40, 25);
    send(QEvent::MouseMove, global2, local + QPoint(40, 25));
    send(QEvent::MouseButtonRelease, global2, local + QPoint(40, 25));
    QCoreApplication::processEvents();
    const QPoint delta = window.pos() - start;
    if (qAbs(delta.x() - 40) > 1 || qAbs(delta.y() - 25) > 1) {
        fprintf(stderr, "self-ui-smoke: title bar drag failed (delta %d,%d)\n",
                delta.x(), delta.y());
        return 1;
    }
    fprintf(stdout, "self-ui-smoke: OK (Fusion base style + fused title bar drag)\n");
    return 0;
}
#endif

int main(int argc, char** argv) {
    janus::base::PerfSession diagnostics("app");
    auto platformBootstrap = janus::app::AppPlatformBootstrap::beforeApplicationInit(argc, argv);
    QApplication app(argc, argv);
    platformBootstrap.afterApplicationInit();
    FileOpenEventFilter fileOpenFilter;
    app.installEventFilter(&fileOpenFilter);
    janus::base::perfInstant("app.qt_ready");
    QCoreApplication::setOrganizationName(QStringLiteral("JanusPic"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("janus.local"));
    QCoreApplication::setApplicationName(QStringLiteral("JanusPic"));
    QCoreApplication::setApplicationVersion(QStringLiteral(JANUS_VERSION));
    // 任务栏/Alt-Tab 图标:多尺寸 ICO(与 exe 资源图标同源,见 JanusPic.rc)
#if defined(Q_OS_MACOS) || defined(Q_OS_LINUX)
    app.setWindowIcon(QIcon(QStringLiteral(":/janus/brand/logo-metal.png")));
#else
    app.setWindowIcon(QIcon(QStringLiteral(":/app/JanusPic.ico")));
#endif

    // 「立即重启」与「退出时无感升级」:新进程/替换器要等当前进程把配置写盘、放开单实例锁与插件句柄之后再起。
    // 放在 config 与 instanceGuard 之前声明 → 析构晚于它们和其后的一切。
    bool relaunch = false;
    const qint64 selfPid = QCoreApplication::applicationPid();
    std::function<bool(qint64)> exitSeamlessUpdateFn;
    const auto relaunchOnExit = qScopeGuard([&relaunch, &exitSeamlessUpdateFn, selfPid] {
        if (exitSeamlessUpdateFn && exitSeamlessUpdateFn(selfPid)) return;
        if (relaunch) QProcess::startDetached(QCoreApplication::applicationFilePath(), {});
    });

    const QString configDir = qEnvironmentVariable("JANUS_CONFIG_DIR");
    if (!configDir.isEmpty()) {
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, configDir);
    }

    janus::base::ConfigStore config(QStringLiteral("JanusPic"),
                                    QStringLiteral("JanusPic"));
    // 类 Chrome 默认无感自动升级:首次启动预置开启后台检查与静默预下载(用户若在设置页主动关掉则尊重其配置)。
    if (!config.get(QStringLiteral("update/checkOnLaunch"), QVariant()).isValid())
        config.set(QStringLiteral("update/checkOnLaunch"), true);
    if (!config.get(QStringLiteral("update/silentAutoStage"), QVariant()).isValid())
        config.set(QStringLiteral("update/silentAutoStage"), true);
    // 对标 Snipaste / PixPin 常驻快速截图体验:首次启动(或从未手动拨动该开关)默认开启「关闭窗口时最小化到托盘」,
    // 点击 × 退居托盘零帧缓存常驻并保持全局截图快捷键随时可用(用户在设置页主动关闭后尊重其显式配置)。
    if (!config.get(QStringLiteral("ui/tray/closeToTray"), QVariant()).isValid())
        config.set(QStringLiteral("ui/tray/closeToTray"), true);
    janus::base::ScopedNetworkProxyConfig networkProxyGuard(&config);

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

    // Explicit composition-root SPI initialization for base, core, ui-kit, and ui shell backends.
    janus::base::BasePlatformRegistry::initializeDefaults();
    janus::core::CorePlatformRegistry::initializeDefaults();
    janus::ui::UiShellRegistry::initializeDefaults();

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
    if (cli.quit) {
        if (instanceGuard.tryBecomePrimary()) {
            logger.info("janus.app",
                        QStringLiteral("quit requested, no primary instance running"));
            return 0;
        }
        janus::base::LaunchRequest request;
        request.quit = true;
        if (instanceGuard.sendRequestToPrimary(request)) {
            logger.info("janus.app",
                        QStringLiteral("sent quit request to primary instance"));
            return 0;
        }
        logger.warn("janus.app",
                    QStringLiteral("failed to send quit request (%1)")
                        .arg(instanceGuard.lastError()));
        return 1;
    }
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
            request.browse = cli.browse;
            request.activationToken = qEnvironmentVariable("XDG_ACTIVATION_TOKEN");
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
    // Must outlive CoreContext, plugins, and MainWindow so screenshots/downloaded
    // cleanup runs only after decode pools and watchers drain, and before
    // instanceGuard unlocks / relaunchOnExit respawns.
    janus::base::TempSessionCleanup tempCleanup(
        janus::base::TempSessionCleanup::defaultRootDir(), &logger);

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
    // 普通目录只信任随应用发布的 ID；市场插件另外经过签名、兼容性和内容验证。
    pluginMgr.requireTrustedPluginIds({
        QStringLiteral("com.janus.ai-inpaint"),
        QStringLiteral("com.janus.ai-matting"),
        QStringLiteral("com.janus.ai-models"),
        QStringLiteral("com.janus.ai-upscale"),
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
        QStringLiteral("com.janus.lens-correction"),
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
    // 固定本次启动的选择；市场安装/移除只在下次启动生效。
    // 重扫也不能把正在运行的插件替换为磁盘上的新版本。
    QStringList marketWarnings;
    const auto marketCandidates = janus::plugin::market::Store{}.candidates(&marketWarnings);
    for (const auto& warning : marketWarnings)
        logger.warn("janus.market", warning);
    pluginMgr.setVerifiedPluginProvider([marketCandidates] { return marketCandidates; });
    janus::ui::MainWindow window(&ctx, &pluginMgr);

    janus::app::AppPlatformBootstrap::setReopenHandler([&window]() {
        window.leaveResidencyAndShow();
    });
    const auto clearReopen = qScopeGuard([] {
        janus::app::AppPlatformBootstrap::setReopenHandler({});
    });

#ifdef Q_OS_MACOS
    // Parentless persistent menu bar on macOS keeps the global app menu alive
    // when all MainWindow instances are closed/hidden during tray residency.
    auto macPersistentMenuBar = std::make_unique<QMenuBar>(nullptr);
    {
        QMenu* fileMenu = macPersistentMenuBar->addMenu(qtTrId("文件(&F)"));
        QAction* openAct = fileMenu->addAction(qtTrId("打开(&O)..."));
        openAct->setShortcut(QKeySequence::Open);
        QObject::connect(openAct, &QAction::triggered, &window, [&window] {
            window.leaveResidencyAndShow();
            window.onActionOpen();
        });
        fileMenu->addSeparator();
        QAction* quitAct = fileMenu->addAction(qtTrId("退出(&X)"));
        quitAct->setMenuRole(QAction::QuitRole);
        QObject::connect(quitAct, &QAction::triggered, &window, &janus::ui::MainWindow::requestQuit);

        QMenu* settingsMenu = macPersistentMenuBar->addMenu(qtTrId("设置(&S)"));
        QAction* settingsAct = settingsMenu->addAction(qtTrId("设置..."));
        settingsAct->setShortcut(QKeySequence(QStringLiteral("Ctrl+,")));
        settingsAct->setMenuRole(QAction::PreferencesRole);
        QObject::connect(settingsAct, &QAction::triggered, &window, [&window] {
            window.leaveResidencyAndShow();
            QMetaObject::invokeMethod(&window, "onSettings", Qt::DirectConnection);
        });

        QMenu* helpMenu = macPersistentMenuBar->addMenu(qtTrId("帮助(&H)"));
        QAction* aboutAct = helpMenu->addAction(qtTrId("关于 JanusPic"));
        aboutAct->setMenuRole(QAction::AboutRole);
        QObject::connect(aboutAct, &QAction::triggered, &window, [&window] {
            window.leaveResidencyAndShow();
            QMetaObject::invokeMethod(&window, "onActionAbout", Qt::DirectConnection);
        });
    }
#endif

    if (auto* nav = ctx.navigator(); nav && (!cli.sortMode.isEmpty() || cli.descending))
        nav->setSortMode(cli.sortMode.isEmpty() ? nav->sortMode() : cli.sortMode,
                         cli.descending);

    const QStringList pluginDirs = janus::app::PlatformPaths::pluginSearchDirectories();
    bool scannedPlugins = false;
    for (const QString& dir : pluginDirs) {
        if (QDir(dir).exists()) {
            pluginMgr.scan(dir);
            scannedPlugins = true;
            if (!pluginMgr.entries().isEmpty()) {
                break;
            }
        }
    }
    if (!scannedPlugins && !pluginDirs.isEmpty()) {
        pluginMgr.scan(pluginDirs.first());
    }
    const int loaded = pluginMgr.loadAll();
    logger.info("janus.app", QStringLiteral("loaded %1 plugin(s)").arg(loaded));

    // 文件浏览窗：懒建,首次「浏览…」时创建。声明在 ctx/theme/window 之后,
    // 故其析构(会退订 ctx.eventBus())先于 ctx 销毁,顺序安全。
    std::unique_ptr<janus::ui::FileBrowserWindow> browser;
    // seedDefaultDir=false:调用方随即 revealPath,省掉默认目录那一次扫描。
    auto ensureBrowser = [&](bool seedDefaultDir = true) -> janus::ui::FileBrowserWindow* {
        if (browser) return browser.get();
        browser = std::make_unique<janus::ui::FileBrowserWindow>(&ctx);
        // 关浏览窗=隐藏,且永不令 app 退出（看图窗仍是唯一的 quit-on-close 窗口）。
        browser->setAttribute(Qt::WA_QuitOnClose, false);
        QObject::connect(browser.get(),
                         &janus::ui::FileBrowserWindow::openImageRequested,
                         &window, [&window](const QString& path) {
                             window.openImage(path);
                             window.leaveResidencyAndShow();
                         });
        QObject::connect(browser.get(),
                         &janus::ui::FileBrowserWindow::openImageInNewTabRequested,
                         &window, [&window](const QString& path) {
                             window.openImageInNewTab(path);
                             window.leaveResidencyAndShow();
                         });
        // F21 浏览器片4:归档内图片 → 看图窗以 archive 上下文打开并定位
        // (id+displayPath 双凭;两窗会话物理隔离,看图窗自抽自管)。
        QObject::connect(
            browser.get(),
            &janus::ui::FileBrowserWindow::openArchiveImageRequested, &window,
            [&window](const QString& archivePath, int naturalId,
                      const QString& displayPath) {
                window.openPathInArchive(archivePath, naturalId, displayPath);
                window.leaveResidencyAndShow();
            });
        // F27 片5:视频激活 → 系统默认播放器(设计 T6:看图窗不解视频)。
        QObject::connect(
            browser.get(),
            &janus::ui::FileBrowserWindow::openVideoExternallyRequested,
            browser.get(), [](const QString& path) {
                QDesktopServices::openUrl(QUrl::fromLocalFile(path));
            });
        if (!seedDefaultDir) return browser.get();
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
    // S16:资源管理器「使用 JanusPic 浏览」(--browse):进浏览窗并定位/选中,不在主窗打开。
    const auto browseTo = [&ensureBrowser](const QStringList& paths) {
        auto* b = ensureBrowser(paths.isEmpty());
        if (!paths.isEmpty()) b->revealPath(paths.first());
        b->show();
        b->raise();
        b->activateWindow();
    };

    // A3:主实例收到次实例转投的路径 → 先离驻留(恢复预算/动画,F14 顺序
    //     契约)再逐张打开;空列表 = 次实例无参启动,仅激活既有窗口。
    QObject::connect(&instanceGuard,
                     &janus::base::SingleInstanceGuard::requestReceived,
                     &window, [&window, &ctx, &browseTo](const janus::base::LaunchRequest& request) {
                         if (request.quit) {
                             QMetaObject::invokeMethod(&window,
                                                       &janus::ui::MainWindow::requestQuit,
                                                       Qt::QueuedConnection);
                             return;
                         }
                         // 先离驻留:驻留时浏览窗已销毁(residencyEntered),不在驻留态里留着它。
                         if (!request.activationToken.isEmpty()) {
                             qputenv("XDG_ACTIVATION_TOKEN", request.activationToken.toUtf8());
                         }
                         window.leaveResidencyAndShow();
                         if (request.browse) {
                             browseTo(request.paths);
                             return;
                         }
                         if (auto* nav = ctx.navigator(); nav
                             && (!request.sortMode.isEmpty() || request.descending))
                             nav->setSortMode(request.sortMode.isEmpty()
                                                  ? nav->sortMode()
                                                  : request.sortMode,
                                              request.descending);
                         const bool externalNewTab = !ctx.config()
                             || ctx.config()->get(QStringLiteral("ui/tabs/openExternalInNewTab"), true).toBool();
                         if (externalNewTab || request.paths.size() > 1) {
                             for (const QString& p : request.paths) window.openImageInNewTab(p);
                         } else {
                             for (const QString& p : request.paths) window.openImage(p);
                         }
                         if (request.slideshow)
                             QMetaObject::invokeMethod(&window, &janus::ui::MainWindow::onSlideshow,
                                                       Qt::QueuedConnection);
                         else if (request.fullscreen)
                             QMetaObject::invokeMethod(&window, &janus::ui::MainWindow::onActionFullScreen,
                                                       Qt::QueuedConnection);
                     });

    janus::ui::ApplicationTray tray(window, ctx);
    QObject::connect(&tray, &janus::ui::ApplicationTray::residencyEntered,
                     &window, [&browser] { browser.reset(); });

    // 命令行带图启动(资源管理器双击/「打开方式」):覆盖会话恢复的当前图。
    // 与转发到既有主实例的行为一致，按参数顺序交付全部目标；单窗口模式下
    // 最后一个目标成为最终的前台文档。
    if (!cli.browse) {
        window.noteLaunchPaths(cliPaths);   // B12 / U02:未选模式时图片先开,再弹不挡操作的模式提示
        if (cliPaths.size() == 1) {
            window.openImage(cliPaths.first());
        } else if (cliPaths.size() > 1) {
            window.openImage(cliPaths.first());
            for (qsizetype i = 1; i < cliPaths.size(); ++i)
                window.openImageInNewTab(cliPaths.at(i));
        }
    }

    if (cli.selfUiSmoke) {
#ifdef Q_OS_MACOS
        const int smokeRc = runSelfUiSmoke(window);
        // Mirror the normal exit teardown order: plugins must unload while the
        // main window is still alive (their shutdown touches window-parented UI).
        browser.reset();
        pluginMgr.unloadAll();
        ctx.services()->unregisterService<janus::plugin::IThemeService>();
        return smokeRc;
#else
        fprintf(stderr, "--self-ui-smoke is only supported on macOS\n");
        return 2;
#endif
    }

    // F14(二审高1):`--tray-start` 静默冷启——压制启动三选/更新检查/
    // 关联引导,不 show 直接驻留;托盘不可达则回落正常启动(防不可达)。
    const QStringList startupOpenEventPaths = fileOpenFilter.pendingPaths();
    const bool hasStartupFileOpen = !startupOpenEventPaths.isEmpty();
    if (!cli.browse && hasStartupFileOpen) {
        window.noteLaunchPaths(startupOpenEventPaths);
    }
    const bool silentTrayLaunch =
        trayStart && cliPaths.isEmpty() && !hasStartupFileOpen && tray.isAvailable();
    fileOpenFilter.bindWindow(&window, !cli.browse && !silentTrayLaunch);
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
        QMetaObject::invokeMethod(&window, &janus::ui::MainWindow::onSlideshow,
                                  Qt::QueuedConnection);
    if (cli.browse && !silentTrayLaunch) browseTo(cliPaths);   // 主窗之后显示,浏览窗在前

    const int rc = app.exec();
    relaunch = window.restartRequested();
    if (window.hasArmedSeamlessUpdate()) {
        exitSeamlessUpdateFn = window.takeArmedSeamlessUpdateExecutor();
    }

    browser.reset();   // 先于 ctx/插件销毁释放浏览窗（其析构会退订 ctx.eventBus()）
    pluginMgr.unloadAll();
    ctx.services()->unregisterService<janus::plugin::IThemeService>();
    logger.info("janus.app", QStringLiteral("JanusPic exited with %1").arg(rc));
    return rc;
}
