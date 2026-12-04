#include "janus/ui/WindowsOpenWithController.h"
#include "janus/ui/UiShellRegistry.h"
#include "UiShellBackend.h"

// Adapted from Snow Image Viewer platform/windows_open_with.cpp at
// mg-chao/snow-apps@4079db7160efcf9dff2c4ba413131dbe74659bb2.

#include <QCoreApplication>
#include <QFileInfo>
#include <QString>
//
//
//
//
//
//
//
//

namespace janus::ui {
namespace {

QString translated(const char* source) {
    return QCoreApplication::translate("WindowsShellActions", source);
}

QString formatNativeError(int32_t result, const QString& detail) {
    const QString code = QStringLiteral("0x%1")
                             .arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0'));
    return detail.isEmpty() ? translated("Windows 打开方式失败（%1）。").arg(code)
                            : translated("%1（%2）").arg(detail, code);
}

} // namespace

bool WindowsOpenWithController::show(quintptr ownerWindowId, const QString& filePath,
                                     QString* errorMessage) {
    if (errorMessage) errorMessage->clear();

    const QFileInfo fileInfo(filePath);
    if (!fileInfo.isFile()) {
        if (errorMessage) *errorMessage = translated("图片文件已不存在。");
        return false;
    }

    const auto svc = platform::resolveShellService<janus::spi::IHostShellService>(
        &UiShellRegistry::hostShellService,
        &UiShellRegistry::setHostShellService,
        &platform::createDefaultHostShellService);
    if (!svc) {
        if (errorMessage) *errorMessage = translated("Windows 打开方式在此平台不可用。");
        return false;
    }

    janus::spi::NativeWindowHandle owner;
    if (ownerWindowId != 0) {
        owner.kind = janus::spi::NativeWindowHandle::Kind::Win32Hwnd;
        owner.handle = uint64_t(ownerWindowId);
    }
    const QByteArray pathUtf8 = fileInfo.absoluteFilePath().toUtf8();
    const auto res = svc->showOpenWithDialog(
        owner, std::string_view(pathUtf8.constData(), size_t(pathUtf8.size())));
    if (!res.ok) {
        if (errorMessage) {
            if (res.nativeError != 0) {
                *errorMessage = formatNativeError(
                    res.nativeError, QString::fromUtf8(res.detail.data(), qsizetype(res.detail.size())));
            } else {
                *errorMessage = translated("Windows 打开方式在此平台不可用。");
            }
        }
        return false;
    }
    return true;
}

// Keep platform-only strings in the translation catalog on non-Windows builds
// too; the actual Shell branch is resolved via IHostShellService.
#if !defined(Q_OS_WIN)
namespace {
[[maybe_unused]] const auto kWindowsShellTranslationAnchor = [] {
    (void)translated("Windows 打开方式失败（%1）。");
    (void)translated("%1（%2）");
    (void)translated("Windows 打开方式在此平台不可用。");
    return 0;
}();
} // namespace
#endif

} // namespace janus::ui
