#pragma once

#include "janus/base/janus_base_export.h"

#include <QLoggingCategory>
#include <QString>

namespace janus::base {

class JANUS_BASE_API ILogger {
public:
    enum class Level { Debug, Info, Warn, Error };

    virtual ~ILogger() = default;
    virtual void log(Level level, const QString& category, const QString& message) = 0;

    void debug(const QString& cat, const QString& msg) { log(Level::Debug, cat, msg); }
    void info (const QString& cat, const QString& msg) { log(Level::Info,  cat, msg); }
    void warn (const QString& cat, const QString& msg) { log(Level::Warn,  cat, msg); }
    void error(const QString& cat, const QString& msg) { log(Level::Error, cat, msg); }
};

class JANUS_BASE_API Logger final : public ILogger {
public:
    static Logger& instance() noexcept;

    void log(Level level, const QString& category, const QString& message) override;

private:
    Logger() = default;
};

}  // namespace janus::base
