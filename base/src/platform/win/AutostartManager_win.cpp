#include "BasePlatformHooks.h"
#include "janus/base/AutostartManager.h"

#include <QSettings>

namespace janus::base::platform {
namespace {

constexpr const char* kRunKey =
    R"(HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run)";

class Win32AutostartService final : public janus::spi::IAutostartService {
public:
    Status status(std::string_view appId, std::string_view executablePath) const override {
        const QString name = QString::fromUtf8(appId.data(), qsizetype(appId.size()));
        const QString exe = QString::fromUtf8(executablePath.data(), qsizetype(executablePath.size()));
        const QSettings store(QString::fromLatin1(kRunKey), QSettings::NativeFormat);
        if (!store.contains(name)) return Status::Absent;
        const QString value = store.value(name).toString();
        return AutostartManager::commandsEquivalent(value, AutostartManager::buildCommand(exe))
            ? Status::EnabledHere
            : Status::StaleOrForeign;
    }

    bool setEnabled(std::string_view appId, std::string_view executablePath, bool on) override {
        const QString name = QString::fromUtf8(appId.data(), qsizetype(appId.size()));
        const QString exe = QString::fromUtf8(executablePath.data(), qsizetype(executablePath.size()));
        QSettings store(QString::fromLatin1(kRunKey), QSettings::NativeFormat);
        if (on) {
            store.setValue(name, AutostartManager::buildCommand(exe));
        } else {
            store.remove(name);
        }
        store.sync();
        if (store.status() != QSettings::NoError) return false;
        const QSettings check(QString::fromLatin1(kRunKey), QSettings::NativeFormat);
        return on
            ? AutostartManager::commandsEquivalent(check.value(name).toString(),
                                                   AutostartManager::buildCommand(exe))
            : !check.contains(name);
    }

    bool clearStaleEntry(std::string_view appId) override {
        const QString name = QString::fromUtf8(appId.data(), qsizetype(appId.size()));
        QSettings store(QString::fromLatin1(kRunKey), QSettings::NativeFormat);
        store.remove(name);
        store.sync();
        const QSettings check(QString::fromLatin1(kRunKey), QSettings::NativeFormat);
        return !check.contains(name);
    }

    std::string registeredCommand(std::string_view appId) const override {
        const QString name = QString::fromUtf8(appId.data(), qsizetype(appId.size()));
        const QSettings store(QString::fromLatin1(kRunKey), QSettings::NativeFormat);
        return store.value(name).toString().toUtf8().toStdString();
    }
};

}  // namespace

std::shared_ptr<janus::spi::IAutostartService> createDefaultAutostartService() {
    return std::make_shared<Win32AutostartService>();
}

}  // namespace janus::base::platform
