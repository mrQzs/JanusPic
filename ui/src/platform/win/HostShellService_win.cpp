#include "UiShellBackend.h"
#include "Win32ApartmentSupport.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QOperatingSystemVersion>
#include <QSettings>
#include <QString>
#include <QUrl>

#include <qt_windows.h>
#include <shlobj.h>

#include <memory>
#include <string>

namespace janus::ui::platform {
namespace {

struct ItemIdListDeleter {
    using pointer = PIDLIST_ABSOLUTE;
    void operator()(pointer itemIdList) const noexcept { CoTaskMemFree(itemIdList); }
};
using ItemIdListPtr = std::unique_ptr<ITEMIDLIST_ABSOLUTE, ItemIdListDeleter>;

class Win32HostShellService final : public janus::spi::IHostShellService {
public:
    janus::spi::ShellActionResult revealInFileManager(std::string_view filePath) override {
        janus::spi::ShellActionResult out;
        const QFileInfo fileInfo(QString::fromUtf8(filePath.data(), qsizetype(filePath.size())));
        if (!fileInfo.isFile()) {
            out.detail = "missing";
            return out;
        }
        const janus::ui::win32::ComApartmentScope apartment;
        if (!apartment.usable()) {
            out.nativeError = int32_t(apartment.result());
            out.detail = "com_init_failed";
            return out;
        }
        const QString nativePath = QDir::toNativeSeparators(QDir::cleanPath(fileInfo.absoluteFilePath()));
        const std::wstring shellPath = nativePath.toStdWString();
        PIDLIST_ABSOLUTE rawItemIdList = nullptr;
        const HRESULT parseResult =
            SHParseDisplayName(shellPath.c_str(), nullptr, &rawItemIdList, 0, nullptr);
        ItemIdListPtr itemIdList(rawItemIdList);
        if (FAILED(parseResult) || !itemIdList) {
            out.nativeError = int32_t(FAILED(parseResult) ? parseResult : E_UNEXPECTED);
            out.detail = "parse_failed";
            return out;
        }
        const HRESULT openResult = SHOpenFolderAndSelectItems(itemIdList.get(), 0, nullptr, 0);
        if (FAILED(openResult)) {
            out.nativeError = int32_t(openResult);
            out.detail = "select_failed";
            return out;
        }
        out.ok = true;
        return out;
    }

    janus::spi::ShellActionResult showOpenWithDialog(const janus::spi::NativeWindowHandle& owner,
                                                     std::string_view filePath) override {
        janus::spi::ShellActionResult out;
        const QFileInfo fileInfo(QString::fromUtf8(filePath.data(), qsizetype(filePath.size())));
        if (!fileInfo.isFile()) {
            out.detail = "missing";
            return out;
        }
        const QString nativeFilePath = QDir::toNativeSeparators(fileInfo.absoluteFilePath());
        OPENASINFO openAsInfo{};
        openAsInfo.pcszFile = reinterpret_cast<LPCWSTR>(nativeFilePath.utf16());
        openAsInfo.pcszClass = nullptr;
        openAsInfo.oaifInFlags = OAIF_EXEC;
        HWND hwnd = nullptr;
        if (owner.kind == janus::spi::NativeWindowHandle::Kind::Win32Hwnd && owner.handle != 0) {
            hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(owner.handle));
        }
        const HRESULT result = SHOpenWithDialog(hwnd, &openAsInfo);
        if (FAILED(result)) {
            out.nativeError = int32_t(result);
            const QByteArray msgUtf8 = janus::ui::win32::hresultMessage(result).toUtf8();
            out.detail.assign(msgUtf8.constData(), size_t(msgUtf8.size()));
            return out;
        }
        out.ok = true;
        return out;
    }

    bool openDefaultAppsSettings(std::string_view fallbackUri) override {
        const int ubr = QSettings(
                            QStringLiteral("HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft"
                                           "\\Windows NT\\CurrentVersion"),
                            QSettings::NativeFormat)
                            .value(QStringLiteral("UBR"), 0)
                            .toInt();
        const int winBuild = QOperatingSystemVersion::current().microVersion();
        const bool deep = winBuild > 22621
                       || (winBuild == 22621 && ubr >= 1555)
                       || (winBuild == 22000 && ubr >= 1817);
        QString uri = deep
            ? QStringLiteral("ms-settings:defaultapps?registeredAppUser=JanusPic")
            : QStringLiteral("ms-settings:defaultapps");
        if (!fallbackUri.empty()) {
            uri = QString::fromUtf8(fallbackUri.data(), qsizetype(fallbackUri.size()));
        }
        return QDesktopServices::openUrl(QUrl(uri));
    }

    bool openExternalUri(std::string_view uri) override {
        return QDesktopServices::openUrl(
            QUrl::fromUserInput(QString::fromUtf8(uri.data(), qsizetype(uri.size()))));
    }

    bool isInstallerManaged(std::string_view appDirUtf8) const override {
        return isInstallerManagedInstall(
            QString::fromUtf8(appDirUtf8.data(), qsizetype(appDirUtf8.size())));
    }
};

}  // namespace

std::shared_ptr<janus::spi::IHostShellService> createDefaultHostShellService() {
    return std::make_shared<Win32HostShellService>();
}

}  // namespace janus::ui::platform
