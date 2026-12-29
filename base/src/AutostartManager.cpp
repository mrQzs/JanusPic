#include "janus/base/AutostartManager.h"

#include "janus/base/BasePlatformRegistry.h"
#include "janus/base/PathSemantics.h"

#include <QDir>
#include <QSettings>
#include <QStringList>

namespace janus::base {

namespace {

constexpr const char* kTrayStartArgs = "--tray-start";

struct ParsedCommand {
    QString exe;    // 引号解包后的 exe 路径原文
    QString args;   // 余下参数(trim 后)
};

// 头部带引号→取引号内为 exe;否则到第一个空格。注册表 Run 值的通行格式。
ParsedCommand parseCommand(const QString& command) {
    const QString t = command.trimmed();
    ParsedCommand out;
    if (t.startsWith(QLatin1Char('"'))) {
        const qsizetype close = t.indexOf(QLatin1Char('"'), 1);
        if (close < 0) { out.exe = t.mid(1); return out; }
        out.exe  = t.mid(1, close - 1);
        out.args = t.mid(close + 1).trimmed();
    } else {
        qsizetype sp = -1;
        for (qsizetype i = 0; i < t.size(); ++i) {
            if (t.at(i) == QLatin1Char(' ') || t.at(i) == QLatin1Char('\t')) {
                sp = i;
                break;
            }
        }
        if (sp < 0) { out.exe = t; return out; }
        out.exe  = t.left(sp);
        out.args = t.mid(sp + 1).trimmed();
    }
    return out;
}

// 参数等价口径:空白折叠成单空格。
QString normalizedArgs(const QString& args) {
    return args.simplified();
}

}  // namespace

AutostartManager::AutostartManager(QString valueName, QString appPath,
                                   SettingsFactory factory)
    : m_valueName(std::move(valueName)),
      m_appPath(std::move(appPath)),
      m_factory(std::move(factory)) {}

std::unique_ptr<QSettings> AutostartManager::openStore() const {
    if (m_factory) return m_factory();
    return {};
}

QString AutostartManager::buildCommand(const QString& exePath) {
    QString formatted = QDir::toNativeSeparators(exePath);
    if (exePath.size() >= 3 && exePath.at(0).isLetter() && exePath.at(1) == QLatin1Char(':')
        && (exePath.at(2) == QLatin1Char('/') || exePath.at(2) == QLatin1Char('\\'))) {
        formatted = exePath;
        formatted.replace(QLatin1Char('/'), QLatin1Char('\\'));
    }
    return QLatin1Char('"') + formatted
        + QStringLiteral("\" ") + QLatin1String(kTrayStartArgs);
}

bool AutostartManager::commandsEquivalent(const QString& a, const QString& b) {
    const ParsedCommand pa = parseCommand(a);
    const ParsedCommand pb = parseCommand(b);
    return PathSemantics::samePath(pa.exe, pb.exe)
        && normalizedArgs(pa.args) == normalizedArgs(pb.args);
}

AutostartManager::Status AutostartManager::status() const {
    if (!m_factory) {
        const auto service = BasePlatformRegistry::autostartService();
        if (!service) return Status::Absent;
        const QByteArray idUtf8 = m_valueName.toUtf8();
        const QByteArray exeUtf8 = m_appPath.toUtf8();
        switch (service->status(std::string_view(idUtf8.constData(), size_t(idUtf8.size())),
                                std::string_view(exeUtf8.constData(), size_t(exeUtf8.size())))) {
        case janus::spi::IAutostartService::Status::EnabledHere:
            return Status::EnabledHere;
        case janus::spi::IAutostartService::Status::StaleOrForeign:
            return Status::StaleOrForeign;
        case janus::spi::IAutostartService::Status::Absent:
        case janus::spi::IAutostartService::Status::Unsupported:
        default:
            return Status::Absent;
        }
    }
    auto store = openStore();
    if (!store || !store->contains(m_valueName)) return Status::Absent;
    const QString value = store->value(m_valueName).toString();
    return commandsEquivalent(value, buildCommand(m_appPath))
        ? Status::EnabledHere
        : Status::StaleOrForeign;
}

QString AutostartManager::registeredCommand() const {
    if (!m_factory) {
        const auto service = BasePlatformRegistry::autostartService();
        if (!service) return {};
        const QByteArray idUtf8 = m_valueName.toUtf8();
        const std::string cmd =
            service->registeredCommand(std::string_view(idUtf8.constData(), size_t(idUtf8.size())));
        return QString::fromUtf8(cmd.data(), qsizetype(cmd.size()));
    }
    auto store = openStore();
    if (!store) return {};
    return store->value(m_valueName).toString();
}

bool AutostartManager::setEnabled(bool on) {
    if (!m_factory) {
        const auto service = BasePlatformRegistry::autostartService();
        if (!service) return false;
        const QByteArray idUtf8 = m_valueName.toUtf8();
        const QByteArray exeUtf8 = m_appPath.toUtf8();
        return service->setEnabled(std::string_view(idUtf8.constData(), size_t(idUtf8.size())),
                                   std::string_view(exeUtf8.constData(), size_t(exeUtf8.size())),
                                   on);
    }
    auto store = openStore();
    if (!store) return false;
    if (on) {
        store->setValue(m_valueName, buildCommand(m_appPath));
    } else {
        store->remove(m_valueName);
    }
    store->sync();
    if (store->status() != QSettings::NoError) return false;
    auto check = openStore();
    if (!check) return false;
    return on ? commandsEquivalent(check->value(m_valueName).toString(),
                                   buildCommand(m_appPath))
              : !check->contains(m_valueName);
}

bool AutostartManager::clearStaleEntry() {
    if (!m_factory) {
        const auto service = BasePlatformRegistry::autostartService();
        if (!service) return false;
        const QByteArray idUtf8 = m_valueName.toUtf8();
        return service->clearStaleEntry(std::string_view(idUtf8.constData(), size_t(idUtf8.size())));
    }
    auto store = openStore();
    if (!store) return false;
    store->remove(m_valueName);
    store->sync();
    auto check = openStore();
    return check && !check->contains(m_valueName);
}

}  // namespace janus::base
