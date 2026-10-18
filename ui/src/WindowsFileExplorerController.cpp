#include "janus/ui/WindowsFileExplorerController.h"

// Adapted from Snow Image Viewer platform/windows_file_explorer.cpp at
// mg-chao/snow-apps@4079db7160efcf9dff2c4ba413131dbe74659bb2.

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlobj.h>

#include <array>
#include <memory>
#include <string>
#endif

#include <utility>

namespace janus::ui {
namespace {

QString translated(const char* source) {
    return QCoreApplication::translate("WindowsShellActions", source);
}

#ifdef Q_OS_WIN
class ComApartment final {
public:
    ComApartment() : result_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {}
    ~ComApartment() {
        if (SUCCEEDED(result_)) CoUninitialize();
    }
    HRESULT result() const { return result_; }
    bool usable() const { return SUCCEEDED(result_) || result_ == RPC_E_CHANGED_MODE; }

private:
    HRESULT result_;
};

struct ItemIdListDeleter {
    using pointer = PIDLIST_ABSOLUTE;
    void operator()(pointer itemIdList) const noexcept { CoTaskMemFree(itemIdList); }
};
using ItemIdListPtr = std::unique_ptr<ITEMIDLIST_ABSOLUTE, ItemIdListDeleter>;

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

QString nativeError(HRESULT result, const QString& context) {
    const QString detail = hresultMessage(result);
    const QString code = hresultCode(result);
    return detail.isEmpty() ? translated("%1（%2）").arg(context, code)
                            : translated("%1：%2（%3）").arg(context, detail, code);
}

WindowsFileExplorerResult openInWorker(const QString& filePath) {
    WindowsFileExplorerResult result;
    const QFileInfo fileInfo(filePath);
    if (!fileInfo.isFile()) {
        result.errorMessage = translated("图片文件已不存在。");
        return result;
    }

    const ComApartment apartment;
    if (!apartment.usable()) {
        result.errorMessage = nativeError(apartment.result(), translated("Windows COM 初始化失败"));
        return result;
    }

    const QString nativePath =
        QDir::toNativeSeparators(QDir::cleanPath(fileInfo.absoluteFilePath()));
    const std::wstring shellPath = nativePath.toStdWString();
    PIDLIST_ABSOLUTE rawItemIdList = nullptr;
    const HRESULT parseResult =
        SHParseDisplayName(shellPath.c_str(), nullptr, &rawItemIdList, 0, nullptr);
    ItemIdListPtr itemIdList(rawItemIdList);
    if (FAILED(parseResult) || !itemIdList) {
        const HRESULT errorResult = FAILED(parseResult) ? parseResult : E_UNEXPECTED;
        result.errorMessage = nativeError(errorResult, translated("无法解析图片路径"));
        return result;
    }

    const HRESULT openResult = SHOpenFolderAndSelectItems(itemIdList.get(), 0, nullptr, 0);
    if (FAILED(openResult)) {
        result.errorMessage = nativeError(openResult, translated("无法打开文件资源管理器"));
        return result;
    }
    result.opened = true;
    return result;
}
#else
WindowsFileExplorerResult openInWorker(const QString& filePath) {
    WindowsFileExplorerResult result;
    const QFileInfo fileInfo(filePath);
    if (!fileInfo.isFile()) {
        result.errorMessage = translated("图片文件已不存在。");
        return result;
    }
    result.opened = QDesktopServices::openUrl(
        QUrl::fromLocalFile(fileInfo.absolutePath()));
    if (!result.opened)
        result.errorMessage = translated("文件资源管理器在此平台不可用。");
    return result;
}
#endif

} // namespace

QFuture<WindowsFileExplorerResult> WindowsFileExplorerController::open(QString filePath) {
    return QtConcurrent::run([filePath = std::move(filePath)]() {
        return openInWorker(filePath);
    });
}

} // namespace janus::ui
