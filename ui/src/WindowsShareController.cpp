// Adapted from Snow Image Viewer platform/windows_share.cpp at
// mg-chao/snow-apps@4079db7160efcf9dff2c4ba413131dbe74659bb2.
// JanusPic changes: namespace/API names, product strings, and Qt integration.
#include "janus/ui/WindowsShareController.h"
#include "janus/ui/UiShellRegistry.h"
#include "UiShellBackend.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#if !defined(Q_OS_WIN)
namespace {
// Keep the Windows-only error strings in the shared catalog when lupdate runs
// on a non-Windows host. The real calls live in the platform implementation.
[[maybe_unused]] void keepShareTranslationsInCatalog() {
    (void)QCoreApplication::translate("WindowsShareController", "Windows 分享失败（%1）。");
    (void)QCoreApplication::translate("WindowsShareController", "%1（%2）");
    (void)QCoreApplication::translate("WindowsShareController", "Windows 运行时初始化失败");
    (void)QCoreApplication::translate("WindowsShareController", "查看器窗口不可用。");
    (void)QCoreApplication::translate("WindowsShareController", "图片文件已不存在。");
    (void)QCoreApplication::translate("WindowsShareController", "Windows 分享失败：%1");
    (void)QCoreApplication::translate("WindowsShareController", "Windows 分享意外失败。");
}
} // namespace
#endif

// Platform share delegation via janus::spi::IShareService.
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
//
//
//
//
//
//
//

namespace janus::ui {
namespace {

QString shareTr(const char* sourceText) {
    return QCoreApplication::translate("WindowsShareController", sourceText);
}

QString formatShareError(int32_t result, const QString& detail) {
    const QString message = detail.trimmed();
    const QString code = QStringLiteral("0x%1")
                             .arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0'));
    return message.isEmpty() ? shareTr("Windows 分享失败（%1）。").arg(code)
                             : shareTr("%1（%2）").arg(message, code);
}

} // namespace

class WindowsShareController::Impl final {
  public:
    bool showShareUI(quintptr ownerWindowId, const QString& filePath, QString* errorMessage) {
        if (errorMessage) errorMessage->clear();

        const auto svc = platform::resolveShellService<janus::spi::IShareService>(
            &UiShellRegistry::shareService,
            &UiShellRegistry::setShareService,
            &platform::createDefaultShareService);
        if (!svc || !svc->isSupported()) {
            return setUnsupported(errorMessage);
        }

        if (ownerWindowId == 0) {
            if (errorMessage) *errorMessage = shareTr("查看器窗口不可用。");
            return false;
        }
        const QFileInfo fileInfo(filePath);
        if (!fileInfo.isFile()) {
            if (errorMessage) *errorMessage = shareTr("图片文件已不存在。");
            return false;
        }

        janus::spi::NativeWindowHandle owner;
        owner.kind = janus::spi::NativeWindowHandle::Kind::Win32Hwnd;
        owner.handle = uint64_t(ownerWindowId);
        const QByteArray pathUtf8 = fileInfo.absoluteFilePath().toUtf8();
        int32_t nativeErr = 0;
        std::string detail;
        const auto status = svc->shareFiles(
            owner,
            {std::string(pathUtf8.constData(), size_t(pathUtf8.size()))},
            nativeErr, detail);

        switch (status) {
        case janus::spi::IShareService::Status::Ok:
            return true;
        case janus::spi::IShareService::Status::NotSupported:
            return setUnsupported(errorMessage);
        case janus::spi::IShareService::Status::InitFailed:
            if (errorMessage) {
                *errorMessage = formatShareError(nativeErr, shareTr("Windows 运行时初始化失败"));
            }
            return false;
        case janus::spi::IShareService::Status::InvalidOwner:
            if (errorMessage) *errorMessage = shareTr("查看器窗口不可用。");
            return false;
        case janus::spi::IShareService::Status::FileMissing:
            if (errorMessage) *errorMessage = shareTr("图片文件已不存在。");
            return false;
        case janus::spi::IShareService::Status::Failed:
        default:
            if (errorMessage) {
                const QString qDetail = QString::fromUtf8(detail.data(), qsizetype(detail.size()));
                if (nativeErr != 0) {
                    *errorMessage = formatShareError(nativeErr, qDetail);
                } else if (!qDetail.isEmpty()) {
                    *errorMessage = shareTr("Windows 分享失败：%1").arg(qDetail);
                } else {
                    *errorMessage = shareTr("Windows 分享意外失败。");
                }
            }
            return false;
        }
    }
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
//
//
//
    static bool setUnsupported(QString* errorMessage) {
        if (errorMessage) {
            *errorMessage = QCoreApplication::translate(
                "WindowsShareController", "Windows 分享在此平台不可用。");
        }
        return false;
    }
};

WindowsShareController::WindowsShareController() : impl_(std::make_unique<Impl>()) {}

WindowsShareController::~WindowsShareController() = default;

bool WindowsShareController::showShareUI(quintptr ownerWindowId, const QString& filePath,
                                         QString* errorMessage) {
    return impl_->showShareUI(ownerWindowId, filePath, errorMessage);
}

} // namespace janus::ui
