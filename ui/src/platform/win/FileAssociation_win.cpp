#include "UiShellBackend.h"
#include "Win32ApartmentSupport.h"

#include <QScopeGuard>
#include <QSet>
#include <QSettings>
#include <QString>
#include <QStringList>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>

#include <iterator>

namespace janus::ui::platform {
namespace {

QString toQ(std::string_view sv) {
    return QString::fromUtf8(sv.data(), qsizetype(sv.size()));
}

std::string toStd(const QString& s) {
    const QByteArray utf8 = s.toUtf8();
    return std::string(utf8.constData(), size_t(utf8.size()));
}

QString defaultProgId() {
    return QStringLiteral("JanusPic.Image");
}

bool userChoiceIsOurs(const QString& extLower) {
    QSettings fe(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows"
                                "\\CurrentVersion\\Explorer\\FileExts"),
                 QSettings::NativeFormat);
    const QString pid =
        fe.value(QStringLiteral(".%1/UserChoice/ProgId").arg(extLower)).toString();
    return pid == defaultProgId();
}

bool queryDefaultWithInterface(IApplicationAssociationRegistration* reg,
                               const QString& extLower) {
    if (!reg) return userChoiceIsOurs(extLower);
    LPWSTR cur = nullptr;
    const QString dot = QStringLiteral(".") + extLower;
    const HRESULT hr = reg->QueryCurrentDefault(
        reinterpret_cast<const wchar_t*>(dot.utf16()),
        AT_FILEEXTENSION, AL_EFFECTIVE, &cur);
    if (SUCCEEDED(hr) && cur) {
        const bool ours = (QString::fromWCharArray(cur) == defaultProgId());
        CoTaskMemFree(cur);
        return ours;
    }
    return userChoiceIsOurs(extLower);
}

bool winValueDefinitelyAbsent(const QString& softwareRoot, const QString& subKey,
                              const QString& valueName) {
    HKEY hive = nullptr;
    if (softwareRoot.startsWith(QLatin1String("HKEY_CURRENT_USER")))
        hive = HKEY_CURRENT_USER;
    else if (softwareRoot.startsWith(QLatin1String("HKEY_LOCAL_MACHINE")))
        hive = HKEY_LOCAL_MACHINE;
    else
        return false;
    QString path = softwareRoot.section(QLatin1Char('\\'), 1);
    if (!path.isEmpty()) path += QLatin1Char('\\');
    path += subKey;
    HKEY h = nullptr;
    const LSTATUS open = RegOpenKeyExW(
        hive, reinterpret_cast<const wchar_t*>(path.utf16()), 0, KEY_QUERY_VALUE, &h);
    if (open == ERROR_FILE_NOT_FOUND) return true;
    if (open != ERROR_SUCCESS) return false;
    const LSTATUS q = RegQueryValueExW(
        h, reinterpret_cast<const wchar_t*>(valueName.utf16()), nullptr, nullptr,
        nullptr, nullptr);
    RegCloseKey(h);
    return q == ERROR_FILE_NOT_FOUND;
}

bool winKeyDefinitelyAbsent(const QString& softwareRoot, const QString& subKey) {
    HKEY hive = nullptr;
    if (softwareRoot.startsWith(QLatin1String("HKEY_CURRENT_USER")))
        hive = HKEY_CURRENT_USER;
    else if (softwareRoot.startsWith(QLatin1String("HKEY_LOCAL_MACHINE")))
        hive = HKEY_LOCAL_MACHINE;
    else
        return false;
    QString path = softwareRoot.section(QLatin1Char('\\'), 1);
    if (!path.isEmpty()) path += QLatin1Char('\\');
    path += subKey;
    HKEY h = nullptr;
    const LSTATUS open = RegOpenKeyExW(
        hive, reinterpret_cast<const wchar_t*>(path.utf16()), 0, KEY_QUERY_VALUE, &h);
    if (open == ERROR_FILE_NOT_FOUND) return true;
    if (open == ERROR_SUCCESS) {
        RegCloseKey(h);
        return false;
    }
    return false;
}

class Win32FileAssociationService final : public janus::spi::IFileAssociationService {
public:
    bool canMutateAtRuntime() const noexcept override { return true; }

    std::string queryDefaultAppName(std::string_view extension) const override {
        const QString ext = toQ(extension).trimmed().toLower();
        if (ext.isEmpty()) return {};
        const QString dot = QStringLiteral(".") + ext;
        wchar_t name[512];
        DWORD len = DWORD(std::size(name));
        const HRESULT hr = AssocQueryStringW(
            ASSOCF_INIT_IGNOREUNKNOWN, ASSOCSTR_FRIENDLYAPPNAME,
            reinterpret_cast<const wchar_t*>(dot.utf16()), nullptr, name, &len);
        return SUCCEEDED(hr) ? toStd(QString::fromWCharArray(name).trimmed()) : std::string{};
    }

    bool isRegisteredDefault(std::string_view extension) const override {
        const QString e = toQ(extension).trimmed().toLower();
        if (e.isEmpty()) return false;
        const janus::ui::win32::ComApartmentScope com;
        IApplicationAssociationRegistration* reg = nullptr;
        if (com.usable()) {
            const HRESULT hr = CoCreateInstance(
                CLSID_ApplicationAssociationRegistration,
                nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&reg));
            if (FAILED(hr)) reg = nullptr;
        }
        const auto guard = qScopeGuard([&] {
            if (reg) reg->Release();
        });
        return queryDefaultWithInterface(reg, e);
    }

    std::vector<std::string> defaultExtensions(
        const std::vector<std::string>& extensions) const override {
        std::vector<std::string> out;
        if (extensions.empty()) return out;
        const janus::ui::win32::ComApartmentScope com;
        IApplicationAssociationRegistration* reg = nullptr;
        if (com.usable()) {
            const HRESULT hr = CoCreateInstance(
                CLSID_ApplicationAssociationRegistration,
                nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&reg));
            if (FAILED(hr)) reg = nullptr;
        }
        const auto guard = qScopeGuard([&] {
            if (reg) reg->Release();
        });
        for (const std::string& raw : extensions) {
            const QString e = toQ(raw).trimmed().toLower();
            if (e.isEmpty()) continue;
            if (queryDefaultWithInterface(reg, e)) {
                out.push_back(raw);
            }
        }
        return out;
    }

    std::vector<std::string> registeredExtensions(
        std::string_view progId,
        const std::vector<std::string>& allExtensions,
        std::string_view scopeRoot) const override {
        const QString softwareRoot = toQ(scopeRoot);
        const QString pid = toQ(progId);
        QSettings sw(softwareRoot, QSettings::NativeFormat);
        QString rel = softwareRoot;
        rel.remove(0, rel.indexOf(QLatin1Char('\\')) + 1);
        const QString capPath = rel + QStringLiteral("\\JanusPic\\Capabilities");
        if (sw.value(QStringLiteral("Classes/%1/shell/open/command/.").arg(pid))
                .toString().isEmpty()
            || sw.value(QStringLiteral("JanusPic/Capabilities/ApplicationDescription"))
                   .toString().isEmpty()
            || sw.value(QStringLiteral("RegisteredApplications/JanusPic"))
                   .toString().compare(capPath, Qt::CaseInsensitive) != 0) {
            return {};
        }
        std::vector<std::string> out;
        for (const std::string& rawExt : allExtensions) {
            const QString ext = toQ(rawExt);
            if (sw.contains(QStringLiteral("Classes/.%1/OpenWithProgids/%2").arg(ext, pid))
                && sw.value(QStringLiteral("JanusPic/Capabilities/FileAssociations/.%1").arg(ext))
                       .toString() == pid) {
                out.push_back(rawExt);
            }
        }
        return out;
    }

    std::string registeredExecutablePath(std::string_view progId,
                                         std::string_view scopeRoot) const override {
        const QSettings sw(toQ(scopeRoot), QSettings::NativeFormat);
        const QString cmd = sw.value(QStringLiteral("Classes/%1/shell/open/command/.").arg(toQ(progId)))
                                .toString().trimmed();
        if (!cmd.startsWith(QLatin1Char('"'))) return toStd(cmd.section(QLatin1Char(' '), 0, 0));
        const qsizetype end = cmd.indexOf(QLatin1Char('"'), 1);
        return end > 1 ? toStd(cmd.mid(1, end - 1)) : std::string{};
    }

    bool registerExtensions(std::string_view progId,
                            std::string_view typeDisplayName,
                            std::string_view appDescription,
                            const std::vector<std::string>& selectedExtensions,
                            const std::vector<std::string>& allExtensions,
                            std::string_view exePath,
                            std::string_view scopeRoot) override {
        const QString softwareRoot = toQ(scopeRoot);
        const QString pid = toQ(progId);
        const QString typeText = toQ(typeDisplayName);
        const QString descText = toQ(appDescription);
        const QString exe = toQ(exePath);

        QSet<QString> selectedSet;
        for (const std::string& s : selectedExtensions) {
            selectedSet.insert(toQ(s));
        }

        QSettings sw(softwareRoot, QSettings::NativeFormat);
        sw.setValue(QStringLiteral("Classes/%1/.").arg(pid), typeText);
        const QString typeIcon = QStringLiteral("\"%1\",1").arg(exe);
        sw.setValue(QStringLiteral("Classes/%1/DefaultIcon/.").arg(pid), typeIcon);
        const QString cmd = QStringLiteral("\"%1\" \"%2\"").arg(exe, QStringLiteral("%1"));
        sw.setValue(QStringLiteral("Classes/%1/shell/open/command/.").arg(pid), cmd);

        const QString appIcon = QStringLiteral("\"%1\",0").arg(exe);
        sw.setValue(QStringLiteral("JanusPic/Capabilities/ApplicationName"),
                    QStringLiteral("JanusPic"));
        sw.setValue(QStringLiteral("JanusPic/Capabilities/ApplicationDescription"), descText);
        sw.setValue(QStringLiteral("JanusPic/Capabilities/ApplicationIcon"), appIcon);

        const auto openWithKey = [&pid](const QString& ext) {
            return QStringLiteral("Classes/.%1/OpenWithProgids/%2").arg(ext, pid);
        };
        const auto capKey = [](const QString& ext) {
            return QStringLiteral("JanusPic/Capabilities/FileAssociations/.%1").arg(ext);
        };
        for (const std::string& rawExt : allExtensions) {
            const QString ext = toQ(rawExt);
            if (selectedSet.contains(ext)) {
                sw.setValue(openWithKey(ext), QString());
                sw.setValue(capKey(ext), pid);
            } else {
                sw.remove(openWithKey(ext));
                sw.remove(capKey(ext));
            }
        }
        QString rel = softwareRoot;
        rel.remove(0, rel.indexOf(QLatin1Char('\\')) + 1);
        const QString regVal = rel + QStringLiteral("\\JanusPic\\Capabilities");
        sw.setValue(QStringLiteral("RegisteredApplications/JanusPic"), regVal);
        sw.sync();

        bool ok = sw.status() == QSettings::NoError;
        if (ok) {
            ok = sw.value(QStringLiteral("Classes/%1/.").arg(pid)).toString() == typeText
              && sw.value(QStringLiteral("Classes/%1/DefaultIcon/.").arg(pid)).toString() == typeIcon
              && sw.value(QStringLiteral("Classes/%1/shell/open/command/.").arg(pid)).toString() == cmd
              && sw.value(QStringLiteral("JanusPic/Capabilities/ApplicationName")).toString() == QLatin1String("JanusPic")
              && !sw.value(QStringLiteral("JanusPic/Capabilities/ApplicationDescription")).toString().isEmpty()
              && sw.value(QStringLiteral("JanusPic/Capabilities/ApplicationIcon")).toString() == appIcon
              && sw.value(QStringLiteral("RegisteredApplications/JanusPic")).toString() == regVal;
        }
        for (const std::string& rawExt : allExtensions) {
            if (!ok) break;
            const QString ext = toQ(rawExt);
            if (selectedSet.contains(ext)) {
                ok = sw.contains(openWithKey(ext))
                  && sw.value(capKey(ext)).toString() == pid;
            } else {
                ok = winValueDefinitelyAbsent(softwareRoot,
                         QStringLiteral("Classes\\.%1\\OpenWithProgids").arg(ext), pid)
                  && winValueDefinitelyAbsent(softwareRoot,
                         QStringLiteral("JanusPic\\Capabilities\\FileAssociations"),
                         QStringLiteral(".%1").arg(ext));
            }
        }
        if (softwareRoot == QLatin1String("HKEY_CURRENT_USER\\Software")) {
            SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        }
        return ok;
    }

    bool unregisterAll(std::string_view progId,
                       const std::vector<std::string>& allExtensions,
                       std::string_view scopeRoot) override {
        const QString softwareRoot = toQ(scopeRoot);
        const QString pid = toQ(progId);
        QSettings sw(softwareRoot, QSettings::NativeFormat);
        sw.remove(QStringLiteral("Classes/JanusPic.Image"));
        sw.remove(QStringLiteral("JanusPic/Capabilities"));
        sw.remove(QStringLiteral("RegisteredApplications/JanusPic"));
        for (const std::string& rawExt : allExtensions) {
            sw.remove(QStringLiteral("Classes/.%1/OpenWithProgids/%2").arg(toQ(rawExt), pid));
        }
        sw.sync();

        bool ok = sw.status() == QSettings::NoError;
        if (ok) {
            ok = winKeyDefinitelyAbsent(softwareRoot, QStringLiteral("Classes\\JanusPic.Image"))
              && winKeyDefinitelyAbsent(softwareRoot, QStringLiteral("JanusPic\\Capabilities"))
              && winValueDefinitelyAbsent(softwareRoot,
                     QStringLiteral("RegisteredApplications"), QStringLiteral("JanusPic"));
        }
        for (const std::string& rawExt : allExtensions) {
            if (!ok) break;
            ok = winValueDefinitelyAbsent(softwareRoot,
                     QStringLiteral("Classes\\.%1\\OpenWithProgids").arg(toQ(rawExt)), pid);
        }
        if (softwareRoot == QLatin1String("HKEY_CURRENT_USER\\Software")) {
            SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        }
        return ok;
    }
};

}  // namespace

std::shared_ptr<janus::spi::IFileAssociationService> createDefaultFileAssociationService() {
    return std::make_shared<Win32FileAssociationService>();
}

}  // namespace janus::ui::platform
