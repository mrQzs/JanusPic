// Adapted from Snow Image Viewer platform/windows_background.cpp at
// mg-chao/snow-apps@4079db7160efcf9dff2c4ba413131dbe74659bb2.
// JanusPic changes: use QImage/QSaveFile instead of Snow's image service,
// retain only the lock-screen target, and return a Qt future result.
#include "janus/ui/WindowsLockScreenController.h"

#include <QColorSpace>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QImageWriter>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>
#include <QtConcurrent>

#if defined(Q_OS_WIN)
#  include <qt_windows.h>
#  include <roapi.h>
#  include <winrt/Windows.Foundation.h>
#  include <winrt/Windows.Storage.h>
#  include <winrt/Windows.System.UserProfile.h>
#  include <winrt/base.h>
#  include <string>
#endif

namespace janus::ui {
namespace {

QString lockScreenTr(const char* sourceText) {
    return QCoreApplication::translate("WindowsLockScreenController", sourceText);
}

#if defined(Q_OS_WIN)
QString hresultCode(HRESULT result) {
    return QStringLiteral("0x%1")
        .arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0')).toUpper();
}

QString hresultMessage(HRESULT result) {
    try {
        const auto error = winrt::hresult_error(result);
        return QString::fromWCharArray(error.message().c_str()).trimmed();
    } catch (...) {
        return {};
    }
}

void setHresultError(QString* errorMessage, const QString& operation, HRESULT result) {
    if (!errorMessage) return;
    const QString detail = hresultMessage(result);
    *errorMessage = detail.isEmpty()
        ? QStringLiteral("%1 (%2)。").arg(operation, hresultCode(result))
        : QStringLiteral("%1：%2 (%3)。").arg(operation, detail, hresultCode(result));
}

class WindowsRuntimeApartment final {
public:
    WindowsRuntimeApartment() : result_(RoInitialize(RO_INIT_MULTITHREADED)) {}
    ~WindowsRuntimeApartment() {
        if (SUCCEEDED(result_)) RoUninitialize();
    }
    HRESULT result() const { return result_; }
private:
    HRESULT result_ = E_UNEXPECTED;
};
#endif

QString saveCompatibleImage(const QImage& image, QString* errorMessage) {
    if (image.isNull() || !image.size().isValid()) {
        if (errorMessage) *errorMessage = lockScreenTr("当前图片不可用。");
        return {};
    }

#if !defined(Q_OS_WIN)
    Q_UNUSED(image);
    if (errorMessage) *errorMessage = lockScreenTr("Windows 个性化功能在此平台不可用。");
    return {};
#else
    const QString appDataPath =
        QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (appDataPath.isEmpty()) {
        if (errorMessage) *errorMessage = lockScreenTr("无法定位应用数据目录。");
        return {};
    }

    QDir outputDirectory(QDir(appDataPath).filePath(QStringLiteral("backgrounds")));
    if (!outputDirectory.mkpath(QStringLiteral("."))) {
        if (errorMessage) *errorMessage = lockScreenTr("无法创建锁屏背景目录。");
        return {};
    }

    // Windows personalization consumes an opaque image. Convert to sRGB and
    // drop alpha explicitly so transparent PNGs do not acquire an undefined
    // compositor background.
    const QColorSpace srgb(QColorSpace::SRgb);
    QImage compatibleImage;
    if (image.colorSpace().isValid()) {
        compatibleImage = image.convertedToColorSpace(srgb, QImage::Format_RGBX8888,
                                                        Qt::AutoColor);
    }
    if (compatibleImage.isNull()) {
        compatibleImage = image.convertToFormat(QImage::Format_RGBX8888);
        compatibleImage.setColorSpace(srgb);
    }
    if (compatibleImage.isNull()) {
        if (errorMessage) *errorMessage = lockScreenTr("无法将图片转换为 Windows 锁屏格式。");
        return {};
    }

    const QString outputPath = outputDirectory.absoluteFilePath(
        QStringLiteral("janus-lock-screen-%1.png")
            .arg(QUuid::createUuid().toString(QUuid::WithoutBraces)));
    QSaveFile outputFile(outputPath);
    if (!outputFile.open(QIODevice::WriteOnly)) {
        if (errorMessage) {
            *errorMessage = lockScreenTr("无法创建锁屏背景文件：%1").arg(outputFile.errorString());
        }
        return {};
    }
    QImageWriter writer(&outputFile, QByteArrayLiteral("png"));
    writer.setQuality(100);
    if (!writer.write(compatibleImage)) {
        outputFile.cancelWriting();
        if (errorMessage) *errorMessage = lockScreenTr("无法编码锁屏背景 PNG：%1").arg(writer.errorString());
        return {};
    }
    if (!outputFile.commit()) {
        if (errorMessage) *errorMessage = lockScreenTr("无法保存锁屏背景文件：%1").arg(outputFile.errorString());
        return {};
    }
    return outputPath;
#endif
}

WindowsLockScreenResult setImageInWorker(const QImage& image) {
    WindowsLockScreenResult result;
    const QString imagePath = saveCompatibleImage(image, &result.errorMessage);
    if (imagePath.isEmpty()) return result;

#if defined(Q_OS_WIN)
    const WindowsRuntimeApartment apartment;
    if (FAILED(apartment.result())) {
        setHresultError(&result.errorMessage, lockScreenTr("Windows Runtime 初始化失败"), apartment.result());
        QFile::remove(imagePath);
        return result;
    }

    try {
        const std::wstring nativeImagePath =
            QDir::toNativeSeparators(QDir::cleanPath(imagePath)).toStdWString();
        const auto imageFile =
            winrt::Windows::Storage::StorageFile::GetFileFromPathAsync(nativeImagePath).get();
        winrt::Windows::System::UserProfile::LockScreen::SetImageFileAsync(imageFile).get();
        result.changed = true;
    } catch (const winrt::hresult_error& error) {
        setHresultError(&result.errorMessage, lockScreenTr("无法设置 Windows 锁屏背景"), error.code());
    } catch (...) {
        result.errorMessage = lockScreenTr("设置 Windows 锁屏背景时发生未知错误。");
    }
    if (!result.changed) QFile::remove(imagePath);
    return result;
#else
    Q_UNUSED(imagePath);
    result.errorMessage = lockScreenTr("Windows 个性化功能在此平台不可用。");
    return result;
#endif
}

#if !defined(Q_OS_WIN)
// Keep Windows-only strings in the translation catalog on non-Windows builds.
[[maybe_unused]] void keepTranslationsInCatalog() {
    (void)QT_TRANSLATE_NOOP("WindowsLockScreenController", "当前图片不可用。");
    (void)QT_TRANSLATE_NOOP("WindowsLockScreenController", "Windows 个性化功能在此平台不可用。");
    (void)QT_TRANSLATE_NOOP("WindowsLockScreenController", "无法定位应用数据目录。");
    (void)QT_TRANSLATE_NOOP("WindowsLockScreenController", "无法创建锁屏背景目录。");
    (void)QT_TRANSLATE_NOOP("WindowsLockScreenController", "无法将图片转换为 Windows 锁屏格式。");
    (void)QT_TRANSLATE_NOOP("WindowsLockScreenController", "无法创建锁屏背景文件：%1");
    (void)QT_TRANSLATE_NOOP("WindowsLockScreenController", "无法编码锁屏背景 PNG：%1");
    (void)QT_TRANSLATE_NOOP("WindowsLockScreenController", "无法保存锁屏背景文件：%1");
    (void)QT_TRANSLATE_NOOP("WindowsLockScreenController", "Windows Runtime 初始化失败");
    (void)QT_TRANSLATE_NOOP("WindowsLockScreenController", "无法设置 Windows 锁屏背景");
    (void)QT_TRANSLATE_NOOP("WindowsLockScreenController", "设置 Windows 锁屏背景时发生未知错误。");
}
#endif

} // namespace

QFuture<WindowsLockScreenResult> WindowsLockScreenController::setImage(QImage image) {
    return QtConcurrent::run([image = std::move(image)]() { return setImageInWorker(image); });
}

} // namespace janus::ui
