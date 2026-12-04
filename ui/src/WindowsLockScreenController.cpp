// Adapted from Snow Image Viewer platform/windows_background.cpp at
// mg-chao/snow-apps@4079db7160efcf9dff2c4ba413131dbe74659bb2.
// JanusPic changes: use QImage/QSaveFile instead of Snow's image service,
// retain only the lock-screen target, and return a Qt future result.
#include "janus/ui/WindowsLockScreenController.h"
#include "janus/ui/UiShellRegistry.h"
#include "UiShellBackend.h"

#include <QColorSpace>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QImageWriter>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>
#include <QtConcurrent>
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

QString lockScreenTr(const char* sourceText) {
    return QCoreApplication::translate("WindowsLockScreenController", sourceText);
}

void setNativeError(QString* errorMessage, const QString& operation,
                    int32_t result, const QString& detail) {
    if (!errorMessage) return;
    const QString code = QStringLiteral("0x%1")
                             .arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0'))
                             .toUpper();
    const QString trimmed = detail.trimmed();
    *errorMessage = trimmed.isEmpty()
        ? QStringLiteral("%1 (%2)。").arg(operation, code)
        : QStringLiteral("%1：%2 (%3)。").arg(operation, trimmed, code);
}

//
//
//
//
//
//

QString saveCompatibleImage(const QImage& image,
                            const janus::spi::IWallpaperService* svc,
                            QString* errorMessage) {
    if (image.isNull() || !image.size().isValid()) {
        if (errorMessage) *errorMessage = lockScreenTr("当前图片不可用。");
        return {};
    }

    if (!svc || !svc->supportsLockScreen()) {
        if (errorMessage) *errorMessage = lockScreenTr("Windows 个性化功能在此平台不可用。");
        return {};
    }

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
}

WindowsLockScreenResult setImageInWorker(const QImage& image) {
    WindowsLockScreenResult result;
    const auto svc = platform::resolveShellService<janus::spi::IWallpaperService>(
        &UiShellRegistry::wallpaperService,
        &UiShellRegistry::setWallpaperService,
        &platform::createDefaultWallpaperService);
    const QString imagePath = saveCompatibleImage(image, svc.get(), &result.errorMessage);
    if (imagePath.isEmpty()) return result;

    if (!svc || !svc->supportsLockScreen()) {
        QFile::remove(imagePath);
        result.errorMessage = lockScreenTr("Windows 个性化功能在此平台不可用。");
        return result;
    }

    const QByteArray pathUtf8 = imagePath.toUtf8();
    int32_t nativeErr = 0;
    std::string detail;
    const auto status = svc->setLockScreenWallpaper(
        std::string_view(pathUtf8.constData(), size_t(pathUtf8.size())),
        nativeErr, detail);
    if (status == janus::spi::IWallpaperService::Status::Ok) {
        result.changed = true;
    } else if (status == janus::spi::IWallpaperService::Status::NotSupported) {
        result.errorMessage = lockScreenTr("Windows 个性化功能在此平台不可用。");
    } else if (status == janus::spi::IWallpaperService::Status::InitFailed) {
        setNativeError(&result.errorMessage, lockScreenTr("Windows Runtime 初始化失败"),
                       nativeErr, QString::fromUtf8(detail.data(), qsizetype(detail.size())));
    } else if (nativeErr != 0) {
        setNativeError(&result.errorMessage, lockScreenTr("无法设置 Windows 锁屏背景"),
                       nativeErr, QString::fromUtf8(detail.data(), qsizetype(detail.size())));
    } else {
        result.errorMessage = lockScreenTr("设置 Windows 锁屏背景时发生未知错误。");
    }
    if (!result.changed) QFile::remove(imagePath);
    return result;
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
