#include <QCoreApplication>
#include "CommandLine.h"
#include "janus/base/TranslationManager.h"
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>

namespace janus::app {

CommandLineOptions parseCommandLine(const QStringList& arguments,
                                    const QString& workingDirectory) {
    CommandLineOptions out;
    QCommandLineParser parser;
    parser.setApplicationDescription(qtTrId(
        "快速、安全的本地图像查看器与批处理工具。"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(
        QStringLiteral("path"),
        qtTrId("要打开的图片、压缩包或文件夹。可指定多个。"),
        QStringLiteral("[path...]"));

    const QCommandLineOption trayStart(
        QStringLiteral("tray-start"), qtTrId("静默启动到系统托盘。"));
    const QCommandLineOption slideshow(
        {QStringLiteral("s"), QStringLiteral("slideshow")},
        qtTrId("以幻灯片模式打开目标。"));
    const QCommandLineOption fullscreen(
        {QStringLiteral("f"), QStringLiteral("fullscreen")},
        qtTrId("以全屏看图模式启动。"));
    const QCommandLineOption sort(
        QStringLiteral("sort"),
        qtTrId("设置目录排序：name、date、size 或 type。"),
        QStringLiteral("mode"));
    const QCommandLineOption descending(
        QStringLiteral("descending"), qtTrId("按降序排列目录内容。"));
    const QCommandLineOption language(
        QStringLiteral("language"),
        qtTrId("本次运行的界面语言：system、zh_CN 或 en_US。"),
        QStringLiteral("locale"));
    const QCommandLineOption newInstance(
        QStringLiteral("new-instance"), qtTrId("绕过单实例设置，启动独立窗口。"));
    const QCommandLineOption browse(
        QStringLiteral("browse"),
        qtTrId("在文件浏览窗中打开：文件夹直接进入，文件则进入所在文件夹并选中它。"));
    const QCommandLineOption quit(
        QStringLiteral("quit"), qtTrId("请求已运行的 JanusPic 实例退出。"));
    const QCommandLineOption selfUiSmoke(
        QStringLiteral("self-ui-smoke"),
        qtTrId("macOS 内置 UI 自检：显示主窗、验证融合顶栏拖拽后退出。"));
    parser.addOptions({trayStart, slideshow, fullscreen, sort, descending,
                       language, newInstance, browse, quit, selfUiSmoke});

    if (!parser.parse(arguments)) {
        out.result = CommandLineOptions::Result::Error;
        out.message = parser.errorText() + QLatin1String("\n\n")
                    + parser.helpText();
        return out;
    }
    if (parser.isSet(QStringLiteral("help"))) {
        out.result = CommandLineOptions::Result::Help;
        out.message = parser.helpText();
        return out;
    }
    if (parser.isSet(QStringLiteral("version"))) {
        out.result = CommandLineOptions::Result::Version;
        out.message = QStringLiteral("%1 %2")
            .arg(QCoreApplication::applicationName(),
                 QCoreApplication::applicationVersion());
        return out;
    }

    out.trayStart = parser.isSet(trayStart);
    out.slideshow = parser.isSet(slideshow);
    out.fullscreen = parser.isSet(fullscreen);
    out.descending = parser.isSet(descending);
    out.newInstance = parser.isSet(newInstance);
    out.browse = parser.isSet(browse);
    out.quit = parser.isSet(quit);
    out.selfUiSmoke = parser.isSet(selfUiSmoke);
    if (out.quit && (out.newInstance || out.slideshow || out.fullscreen
                     || out.browse || out.trayStart)) {
        out.result = CommandLineOptions::Result::Error;
        out.message = qtTrId("--quit 不能与其他启动模式选项同时使用。");
        return out;
    }
    if (out.slideshow && out.fullscreen) {
        out.result = CommandLineOptions::Result::Error;
        out.message = qtTrId("--slideshow 与 --fullscreen 不能同时使用。");
        return out;
    }
    if (out.browse && (out.slideshow || out.fullscreen)) {
        out.result = CommandLineOptions::Result::Error;
        out.message = qtTrId("--browse 不能与 --slideshow 或 --fullscreen 同时使用。");
        return out;
    }

    if (parser.isSet(sort)) {
        QString mode = parser.value(sort).trimmed().toLower();
        if (mode == QLatin1String("date") || mode == QLatin1String("modified"))
            mode = QStringLiteral("mtime");
        if (mode != QLatin1String("name") && mode != QLatin1String("mtime")
            && mode != QLatin1String("size") && mode != QLatin1String("type")) {
            out.result = CommandLineOptions::Result::Error;
            out.message = qtTrId("无效的排序方式“%1”；应为 name、date、size 或 type。")
                              .arg(parser.value(sort));
            return out;
        }
        out.sortMode = mode;
    }

    if (parser.isSet(language)) {
        const auto locale =
            janus::base::TranslationManager::tryNormalizePreference(
                parser.value(language));
        if (!locale) {
            out.result = CommandLineOptions::Result::Error;
            out.message = qtTrId("不支持的界面语言“%1”。").arg(parser.value(language));
            return out;
        }
        out.language = *locale;
    }

    const QDir base(workingDirectory.isEmpty()
                        ? QDir::currentPath() : workingDirectory);
    for (const QString& rawPath : parser.positionalArguments()) {
        const QFileInfo info(base.absoluteFilePath(rawPath));
        if (info.isFile() || info.isDir())
            out.paths << QDir::cleanPath(info.absoluteFilePath());
        else
            out.missingPaths << rawPath;
    }
    return out;
}

}  // namespace janus::app
