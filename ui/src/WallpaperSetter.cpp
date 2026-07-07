// 片F4(P31):设为桌面壁纸——纯逻辑(映射/降采样/落盘)与系统副作用
// (注册表 + SPI 广播)分层,前者由 WallpaperSetterTest 覆盖。
#include "WallpaperSetter.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>

#ifdef Q_OS_WIN
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

namespace janus::ui {

void WallpaperSetter::styleRegistryValues(WallpaperStyle style,
                                          QString* wallpaperStyle,
                                          QString* tileWallpaper) {
    if (!wallpaperStyle || !tileWallpaper) return;
    switch (style) {
    case WallpaperStyle::Center:
        *wallpaperStyle = QStringLiteral("0");
        *tileWallpaper  = QStringLiteral("0");
        break;
    case WallpaperStyle::Tile:
        *wallpaperStyle = QStringLiteral("0");
        *tileWallpaper  = QStringLiteral("1");
        break;
    case WallpaperStyle::Fill:
    default:
        *wallpaperStyle = QStringLiteral("10");
        *tileWallpaper  = QStringLiteral("0");
        break;
    }
}

bool WallpaperSetter::prepareImageFile(const QImage& src, const QSize& screenPx,
                                       const QString& targetPath, QString* err) {
    if (src.isNull()) {
        if (err) *err = QStringLiteral("当前没有可用图像");
        return false;
    }
    const QDir dir = QFileInfo(targetPath).absoluteDir();
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        if (err) *err = QStringLiteral("无法创建壁纸目录: %1").arg(dir.absolutePath());
        return false;
    }
    QImage out = src;
    if (screenPx.isValid() && !screenPx.isEmpty()) {
        const int maxW = screenPx.width() * 2;
        const int maxH = screenPx.height() * 2;
        if (out.width() > maxW || out.height() > maxH)
            out = out.scaled(maxW, maxH, Qt::KeepAspectRatio,
                             Qt::SmoothTransformation);
    }
    // 系统转码器按 8-bit 读取最稳;16-bit(A1 管线)在此收口降位深。
    if (out.depth() > 32)
        out = out.convertToFormat(out.hasAlphaChannel() ? QImage::Format_ARGB32
                                                        : QImage::Format_RGB32);
    if (!out.save(targetPath, "PNG")) {
        if (err) *err = QStringLiteral("无法写入壁纸文件: %1").arg(targetPath);
        return false;
    }
    return true;
}

bool WallpaperSetter::applySystem(const QString& absPath, WallpaperStyle style,
                                  QString* err) {
#ifdef Q_OS_WIN
    if (!QFileInfo::exists(absPath)) {
        if (err) *err = QStringLiteral("壁纸文件不存在: %1").arg(absPath);
        return false;
    }
    QString styleValue, tileValue;
    styleRegistryValues(style, &styleValue, &tileValue);
    // 样式键必须先于 SPI 落盘:SPI 广播触发系统按当前键值渲染。
    QSettings desktop(QStringLiteral("HKEY_CURRENT_USER\\Control Panel\\Desktop"),
                      QSettings::NativeFormat);
    desktop.setValue(QStringLiteral("WallpaperStyle"), styleValue);
    desktop.setValue(QStringLiteral("TileWallpaper"), tileValue);
    desktop.sync();

    const QString native = QDir::toNativeSeparators(QFileInfo(absPath).absoluteFilePath());
    const bool ok = SystemParametersInfoW(
        SPI_SETDESKWALLPAPER, 0,
        const_cast<wchar_t*>(reinterpret_cast<const wchar_t*>(native.utf16())),
        SPIF_UPDATEINIFILE | SPIF_SENDWININICHANGE) != 0;
    if (!ok && err)
        *err = QStringLiteral("系统拒绝设置壁纸(SystemParametersInfo 失败)");
    return ok;
#else
    Q_UNUSED(absPath);
    Q_UNUSED(style);
    if (err) *err = QStringLiteral("设为壁纸仅支持 Windows");
    return false;
#endif
}

}  // namespace janus::ui
