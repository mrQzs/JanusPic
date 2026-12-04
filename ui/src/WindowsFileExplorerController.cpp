#include "janus/ui/WindowsFileExplorerController.h"
#include "janus/ui/UiShellRegistry.h"
#include "UiShellBackend.h"

// Adapted from Snow Image Viewer platform/windows_file_explorer.cpp at
// mg-chao/snow-apps@4079db7160efcf9dff2c4ba413131dbe74659bb2.

#include <QCoreApplication>
#include <QFileInfo>
#include <QString>
#include <QtConcurrent/QtConcurrentRun>
//
//
//
//
//
//
//
//
//
//

#include <utility>

namespace janus::ui {
namespace {

QString translated(const char* source) {
    return QCoreApplication::translate("WindowsShellActions", source);
}

QString formatNativeError(int32_t result, const QString& detail, const QString& context) {
    const QString code = QStringLiteral("0x%1")
                             .arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0'));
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

    const auto svc = platform::resolveShellService<janus::spi::IHostShellService>(
        &UiShellRegistry::hostShellService,
        &UiShellRegistry::setHostShellService,
        &platform::createDefaultHostShellService);
    if (!svc) {
        result.errorMessage = translated("文件资源管理器在此平台不可用。");
        return result;
    }

    const QByteArray pathUtf8 = fileInfo.absoluteFilePath().toUtf8();
    const auto res = svc->revealInFileManager(
        std::string_view(pathUtf8.constData(), size_t(pathUtf8.size())));
    if (res.ok) {
        result.opened = true;
        return result;
    }
    const QString detail = QString::fromUtf8(res.detail.data(), qsizetype(res.detail.size()));
    if (res.detail == "com_init_failed") {
        result.errorMessage = formatNativeError(res.nativeError, {}, translated("Windows COM 初始化失败"));
    } else if (res.detail == "parse_failed") {
        result.errorMessage = formatNativeError(res.nativeError, {}, translated("无法解析图片路径"));
    } else if (res.detail == "select_failed") {
        result.errorMessage = formatNativeError(res.nativeError, {}, translated("无法打开文件资源管理器"));
    } else if (res.detail == "missing") {
        result.errorMessage = translated("图片文件已不存在。");
    } else {
        result.errorMessage = detail.isEmpty()
            ? translated("文件资源管理器在此平台不可用。")
            : detail;
    }
    return result;
}

} // namespace

QFuture<WindowsFileExplorerResult> WindowsFileExplorerController::open(QString filePath) {
    return QtConcurrent::run([filePath = std::move(filePath)]() {
        return openInWorker(filePath);
    });
}

} // namespace janus::ui
