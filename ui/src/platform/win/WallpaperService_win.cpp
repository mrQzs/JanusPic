#include "UiShellBackend.h"
#include "Win32ApartmentSupport.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QString>

#include <qt_windows.h>
#include <roapi.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.System.UserProfile.h>
#include <winrt/base.h>

#include <string>

namespace janus::ui::platform {
namespace {

std::string hresultDetail(HRESULT result) {
    try {
        const auto error = winrt::hresult_error(result);
        const QString msg = QString::fromWCharArray(error.message().c_str()).trimmed();
        if (!msg.isEmpty()) {
            const QByteArray utf8 = msg.toUtf8();
            return std::string(utf8.constData(), size_t(utf8.size()));
        }
    } catch (...) {
    }
    const QByteArray utf8 = janus::ui::win32::hresultMessage(result).toUtf8();
    return std::string(utf8.constData(), size_t(utf8.size()));
}

class Win32WallpaperService final : public janus::spi::IWallpaperService {
public:
    Status setDesktopWallpaper(std::string_view imagePath,
                               FitStyle fit,
                               int32_t& outNativeError,
                               std::string& outDetail) override {
        outNativeError = 0;
        outDetail.clear();
        const QString absPath = QString::fromUtf8(imagePath.data(), qsizetype(imagePath.size()));
        if (!QFileInfo::exists(absPath)) {
            return Status::FileMissing;
        }
        QString styleValue = QStringLiteral("10");
        QString tileValue = QStringLiteral("0");
        switch (fit) {
        case FitStyle::Center:
            styleValue = QStringLiteral("0");
            tileValue = QStringLiteral("0");
            break;
        case FitStyle::Tile:
            styleValue = QStringLiteral("0");
            tileValue = QStringLiteral("1");
            break;
        case FitStyle::Fill:
        default:
            styleValue = QStringLiteral("10");
            tileValue = QStringLiteral("0");
            break;
        }

        QSettings desktop(QStringLiteral("HKEY_CURRENT_USER\\Control Panel\\Desktop"),
                          QSettings::NativeFormat);
        desktop.setValue(QStringLiteral("WallpaperStyle"), styleValue);
        desktop.setValue(QStringLiteral("TileWallpaper"), tileValue);
        desktop.sync();
        if (desktop.status() != QSettings::NoError) {
            return Status::RegistryWriteFailed;
        }

        const QString native = QDir::toNativeSeparators(QFileInfo(absPath).absoluteFilePath());
        const bool ok = SystemParametersInfoW(
            SPI_SETDESKWALLPAPER, 0,
            const_cast<wchar_t*>(reinterpret_cast<const wchar_t*>(native.utf16())),
            SPIF_UPDATEINIFILE | SPIF_SENDWININICHANGE) != 0;
        if (!ok) {
            outNativeError = int32_t(GetLastError());
            return Status::SystemRejected;
        }
        return Status::Ok;
    }

    bool supportsLockScreen() const noexcept override { return true; }

    Status setLockScreenWallpaper(std::string_view imagePath,
                                  int32_t& outNativeError,
                                  std::string& outDetail) override {
        outNativeError = 0;
        outDetail.clear();
        const janus::ui::win32::WinRtApartmentScope apartment(
            janus::ui::win32::WinRtApartmentModel::Mta);
        if (!apartment.usable()) {
            outNativeError = int32_t(apartment.result());
            outDetail = hresultDetail(HRESULT(apartment.result()));
            return Status::InitFailed;
        }
        try {
            const QString qPath = QString::fromUtf8(imagePath.data(), qsizetype(imagePath.size()));
            const std::wstring nativeImagePath =
                QDir::toNativeSeparators(QDir::cleanPath(qPath)).toStdWString();
            const auto imageFile =
                winrt::Windows::Storage::StorageFile::GetFileFromPathAsync(nativeImagePath).get();
            winrt::Windows::System::UserProfile::LockScreen::SetImageFileAsync(imageFile).get();
            return Status::Ok;
        } catch (const winrt::hresult_error& error) {
            outNativeError = int32_t(error.code());
            outDetail = hresultDetail(error.code());
            return Status::Failed;
        } catch (...) {
            return Status::Failed;
        }
    }
};

}  // namespace

std::shared_ptr<janus::spi::IWallpaperService> createDefaultWallpaperService() {
    return std::make_shared<Win32WallpaperService>();
}

}  // namespace janus::ui::platform
