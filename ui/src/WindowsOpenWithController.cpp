#include "janus/ui/WindowsOpenWithController.h"

// Adapted from Snow Image Viewer platform/windows_open_with.cpp at
// mg-chao/snow-apps@4079db7160efcf9dff2c4ba413131dbe74659bb2.

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QUrl>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlobj.h>

#include <array>
#endif

namespace janus::ui {
namespace {

QString translated(const char* source) {
    return QCoreApplication::translate("WindowsShellActions", source);
}

#ifdef Q_OS_WIN
QString hresultCode(HRESULT result) {
    return QStringLiteral("0x%1").arg(static_cast<quint32>(result), 8, 16,
                                        QLatin1Char('0'));
}

QString hresultMessage(HRESULT result) {
    std::array<wchar_t, 512> buffer{};
    DWORD messageId = static_cast<DWORD>(result);
    if (HRESULT_FACILITY(result) == FACILITY_WIN32)
        messageId = HRESULT_CODE(result);
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, messageId, 0,
        buffer.data(), static_cast<DWORD>(buffer.size()), nullptr);
    return length == 0 ? QString() : QString::fromWCharArray(buffer.data(), length).trimmed();
}

QString nativeError(HRESULT result) {
    const QString code = hresultCode(result);
    const QString detail = hresultMessage(result);
    return detail.isEmpty() ? translated("Windows 打开方式失败（%1）。").arg(code)
                            : translated("%1（%2）").arg(detail, code);
}
#endif

} // namespace

bool WindowsOpenWithController::show(quintptr ownerWindowId, const QString& filePath,
                                     QString* errorMessage) {
    if (errorMessage) errorMessage->clear();

    const QFileInfo fileInfo(filePath);
    if (!fileInfo.isFile()) {
        if (errorMessage) *errorMessage = translated("图片文件已不存在。");
        return false;
    }

#ifdef Q_OS_WIN
    const QString nativeFilePath = QDir::toNativeSeparators(fileInfo.absoluteFilePath());
    OPENASINFO openAsInfo{};
    openAsInfo.pcszFile = reinterpret_cast<LPCWSTR>(nativeFilePath.utf16());
    openAsInfo.pcszClass = nullptr;
    // OAIF_EXEC asks the selected application to open the file immediately.
    openAsInfo.oaifInFlags = OAIF_EXEC;
    const HWND owner = reinterpret_cast<HWND>(ownerWindowId);
    const HRESULT result = SHOpenWithDialog(owner, &openAsInfo);
    if (FAILED(result)) {
        if (errorMessage) *errorMessage = nativeError(result);
        return false;
    }
    return true;
#else
    Q_UNUSED(ownerWindowId)
    const bool opened = QDesktopServices::openUrl(
        QUrl::fromLocalFile(fileInfo.absoluteFilePath()));
    if (!opened && errorMessage)
        *errorMessage = translated("Windows 打开方式在此平台不可用。");
    return opened;
#endif
}

// Keep platform-only strings in the translation catalog on non-Windows builds
// too; the actual Shell branch is compiled out in those configurations.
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
