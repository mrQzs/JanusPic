#include "janus/base/Logger.h"
#include "BasePlatformHooks.h"

#include <QDebug>

namespace janus::base {

Logger& Logger::instance() noexcept {
    static Logger inst;
    return inst;
}

void Logger::log(Level level, const QString& category, const QString& message) {
    // QLoggingCategory borrows this pointer; a temporary QByteArray expires
    // before qCInfo/qCWarning reads it (visible as corrupted Debug CI logs).
    const QByteArray categoryUtf8 = category.toUtf8();
    const QLoggingCategory cat(categoryUtf8.constData());
    switch (level) {
    case Level::Debug: qCDebug   (cat).noquote() << message; break;
    case Level::Info:  qCInfo    (cat).noquote() << message; break;
    case Level::Warn:  qCWarning (cat).noquote() << message; break;
    case Level::Error: qCCritical(cat).noquote() << message; break;
    }
    platform::platformEmitLog(static_cast<int>(level), category, message);
}

}  // namespace janus::base
