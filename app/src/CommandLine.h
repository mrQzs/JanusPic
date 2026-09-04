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
    bool newInstance = false;
};

CommandLineOptions parseCommandLine(const QStringList& arguments,
                                    const QString& workingDirectory = {});

}  // namespace janus::app
