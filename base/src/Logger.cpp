#include "janus/base/Logger.h"

#include <QDebug>

namespace janus::base {

Logger& Logger::instance() noexcept {
    static Logger inst;
    return inst;
}

void Logger::log(Level level, const QString& category, const QString& message) {
    const QLoggingCategory cat(category.toUtf8().constData());
    switch (level) {
    case Level::Debug: qCDebug   (cat).noquote() << message; break;
    case Level::Info:  qCInfo    (cat).noquote() << message; break;
    case Level::Warn:  qCWarning (cat).noquote() << message; break;
    case Level::Error: qCCritical(cat).noquote() << message; break;
    }
}

}  // namespace janus::base
