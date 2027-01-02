#pragma once

#include <QString>
#include <QStringList>

namespace janus::app {

struct CommandLineOptions {
    enum class Result { Run, Help, Version, Error };

    Result result = Result::Run;
    QString message;
    QStringList paths;
    QStringList missingPaths;
    QString sortMode;       // name / mtime / size / type; empty keeps config
    QString language;       // system / zh_CN / en_US; empty keeps config
    bool descending = false;
    bool slideshow = false;
    bool fullscreen = false;
    bool trayStart = false;
    bool browse = false;    // S16:资源管理器「使用 JanusPic 浏览」——进文件浏览窗,不在主窗打开
    bool newInstance = false;
    bool quit = false;
    bool selfUiSmoke = false;   // macOS: in-process UI smoke, then exit (e2e fallback)
};

CommandLineOptions parseCommandLine(const QStringList& arguments,
                                    const QString& workingDirectory = {});

}  // namespace janus::app
