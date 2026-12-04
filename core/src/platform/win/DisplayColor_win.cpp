#include "CorePlatformBackend.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QScreen>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <icm.h>

#include <string>

namespace janus::core::platform {
namespace {

QString queryWindowsMonitorIccPath(const std::wstring& gdiDeviceName) {
    if (gdiDeviceName.empty()) return {};

    // 1. Prefer Windows Color System (WCS) per-user/system default monitor profile.
    DISPLAY_DEVICEW dd{};
    dd.cb = sizeof(dd);
    if (EnumDisplayDevicesW(gdiDeviceName.c_str(), 0, &dd, 0) && dd.DeviceKey[0] != L'\0') {
        BOOL usePerUser = FALSE;
        WcsGetUsePerUserProfiles(dd.DeviceKey, CLASS_MONITOR, &usePerUser);
        const WCS_PROFILE_MANAGEMENT_SCOPE scope = usePerUser
            ? WCS_PROFILE_MANAGEMENT_SCOPE_CURRENT_USER
            : WCS_PROFILE_MANAGEMENT_SCOPE_SYSTEM_WIDE;
        DWORD profBytes = 0;
        if (WcsGetDefaultColorProfileSize(scope, dd.DeviceKey, CPT_ICC, CPST_NONE, 0, &profBytes)
            && profBytes >= sizeof(wchar_t) && profBytes <= 8192) {
            std::wstring profName(profBytes / sizeof(wchar_t), L'\0');
            if (WcsGetDefaultColorProfile(scope, dd.DeviceKey, CPT_ICC, CPST_NONE, 0,
                                          profBytes, profName.data())) {
                QString path = QString::fromWCharArray(profName.c_str()).trimmed();
                if (!path.isEmpty()) {
                    if (QFileInfo(path).isAbsolute()) return path;
                    wchar_t sysDir[MAX_PATH] = {};
                    const UINT sysLen = GetSystemDirectoryW(sysDir, MAX_PATH);
                    if (sysLen > 0 && sysLen < MAX_PATH) {
                        const QString colorDir = QDir(QString::fromWCharArray(sysDir, int(sysLen)))
                                                     .filePath(QStringLiteral("spool/drivers/color"));
                        return QDir(colorDir).filePath(path);
                    }
                }
            }
        }
    }

    // 2. Fallback to legacy GDI GetICMProfileW on the GDI display device (\\.\DISPLAYn).
    HDC hdc = CreateDCW(L"DISPLAY", gdiDeviceName.c_str(), nullptr, nullptr);
    if (!hdc) return {};
    QString iccPath;
    DWORD bufChars = 0;
    GetICMProfileW(hdc, &bufChars, nullptr);
    if (bufChars > 1 && bufChars <= 4096) {
        std::wstring buf(bufChars, L'\0');
        if (GetICMProfileW(hdc, &bufChars, buf.data()))
            iccPath = QString::fromWCharArray(buf.c_str());
    }
    DeleteDC(hdc);
    return iccPath;
}

class Win32MonitorColorProfileProvider final : public janus::spi::IMonitorColorProfileProvider {
public:
    janus::spi::MonitorIccResult queryProfile(std::string_view screenId) const override {
        janus::spi::MonitorQuery q;
        q.screenId = screenId;
        return queryProfileForScreen(q);
    }

    janus::spi::MonitorIccResult queryProfileForScreen(const janus::spi::MonitorQuery& q) const override {
        janus::spi::MonitorIccResult result;
        const QString trimmed = QString::fromUtf8(q.screenId.data(), qsizetype(q.screenId.size())).trimmed();
        result.screenId = trimmed.toUtf8().toStdString();

        std::wstring gdiDevice;
        if (q.nativeDisplayHandle != 0) {
            auto hmon = reinterpret_cast<HMONITOR>(static_cast<uintptr_t>(q.nativeDisplayHandle));
            MONITORINFOEXW mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(hmon, &mi) && mi.szDevice[0] != L'\0') {
                gdiDevice = mi.szDevice;
            }
        }
        if (gdiDevice.empty()) {
            if (trimmed.isEmpty()) return result;
            if (trimmed.startsWith(QLatin1String("\\\\.\\"))) {
                gdiDevice = trimmed.toStdWString();
            } else {
                for (const QScreen* scr : QGuiApplication::screens()) {
                    if (scr && scr->name() == trimmed) {
                        if (auto* winScreen = const_cast<QScreen*>(scr)
                                                  ->nativeInterface<QNativeInterface::QWindowsScreen>()) {
                            if (HMONITOR hmon = winScreen->handle()) {
                                MONITORINFOEXW mi{};
                                mi.cbSize = sizeof(mi);
                                if (GetMonitorInfoW(hmon, &mi) && mi.szDevice[0] != L'\0') {
                                    gdiDevice = mi.szDevice;
                                }
                            }
                        }
                        break;
                    }
                }
                if (gdiDevice.empty()) {
                    gdiDevice = trimmed.toStdWString();
                }
            }
        }

        const QString iccPath = queryWindowsMonitorIccPath(gdiDevice);
        if (!iccPath.isEmpty()) {
            result.profilePath = iccPath.toUtf8().toStdString();
            QFile f(iccPath);
            if (f.open(QIODevice::ReadOnly)) {
                constexpr qint64 kMaxIccBytes = 16LL * 1024 * 1024;
                const QByteArray bytes = f.read(kMaxIccBytes + 1);
                if (!bytes.isEmpty() && bytes.size() <= kMaxIccBytes) {
                    result.iccBytes.assign(
                        reinterpret_cast<const uint8_t*>(bytes.constData()),
                        reinterpret_cast<const uint8_t*>(bytes.constData()) + bytes.size());
                }
            }
        }
        return result;
    }
};

}  // namespace

std::shared_ptr<janus::spi::IMonitorColorProfileProvider> createDefaultMonitorColorProfileProvider() {
    return std::make_shared<Win32MonitorColorProfileProvider>();
}

}  // namespace janus::core::platform
