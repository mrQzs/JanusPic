// 片F4(P31)/片F4a(Codex 复核修正):设为桌面壁纸——纯逻辑(映射/降采样/
// alpha 合成/落盘/命名清理)与系统副作用(注册表 + SPI 广播)分层,前者由
// WallpaperSetterTest 覆盖。
#include "WallpaperSetter.h"

#include <QDir>
#include <QFileInfo>
#include <QPainter>
#include <QSettings>

#include <algorithm>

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
                                       WallpaperStyle style,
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
    // 片F4a:仅 Fill 降采样,且按 cover 语义——缩放后任何一边都不低于屏幕
    // (系统填充无需再放大),上限 2×cover 给多屏/HiDPI 留余量。Center/Tile
    // 的原尺寸即语义,不动。
    if (style == WallpaperStyle::Fill && screenPx.isValid() && !screenPx.isEmpty()) {
        const double coverScale =
            std::max(double(screenPx.width()) / out.width(),
                     double(screenPx.height()) / out.height());
        const double maxScale = 2.0 * coverScale;   // 允许保留到 2×cover
        if (maxScale < 1.0)
            out = out.scaled(std::max(1, int(std::lround(out.width() * maxScale))),
                             std::max(1, int(std::lround(out.height() * maxScale))),
                             Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    // 片F4a:桌面壁纸无透明合成语义,带 alpha 的帧预合成到黑底(与系统
    // 转码器的默认表现一致且跨版本可预期)。
    if (out.hasAlphaChannel()) {
        QImage flat(out.size(), QImage::Format_RGB32);
        flat.fill(Qt::black);
        QPainter p(&flat);
        p.drawImage(0, 0, out);
        p.end();
        out = flat;
    } else if (out.depth() > 32) {
        out = out.convertToFormat(QImage::Format_RGB32);   // 16-bit 收口
    }
    if (!out.save(targetPath, "PNG")) {
        if (err) *err = QStringLiteral("无法写入壁纸文件: %1").arg(targetPath);
        return false;
    }
    return true;
}

QString WallpaperSetter::uniqueTargetPath(const QString& dirPath, const QDateTime& now) {
    const QDir dir(dirPath);
    const QString stamp = now.toString(QStringLiteral("yyyyMMdd_hhmmsszzz"));
    QString path = dir.absoluteFilePath(QStringLiteral("wallpaper_%1.png").arg(stamp));
    for (int n = 2; QFile::exists(path); ++n)
        path = dir.absoluteFilePath(QStringLiteral("wallpaper_%1_%2.png").arg(stamp).arg(n));
    return path;
}

void WallpaperSetter::cleanupOldWallpapers(const QString& dirPath,
                                           const QString& keepPath) {
    QDir dir(dirPath);
    const QString keepName = QFileInfo(keepPath).fileName();
    const QStringList old = dir.entryList({QStringLiteral("wallpaper_*.png")},
                                          QDir::Files);
    for (const QString& name : old) {
        if (name == keepName) continue;
        QFile::remove(dir.absoluteFilePath(name));   // 失败忽略:下轮再清
    }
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
    // 片F4a(Codex 中级修正):注册表写失败即止——继续广播会以旧样式渲染
    // 新图,用户看到的与所选样式不符且无从解释。
    if (desktop.status() != QSettings::NoError) {
        if (err) *err = QStringLiteral("无法写入壁纸样式注册表(HKCU\\Control Panel\\Desktop)");
        return false;
    }

    const QString native = QDir::toNativeSeparators(QFileInfo(absPath).absoluteFilePath());
    const bool ok = SystemParametersInfoW(
        SPI_SETDESKWALLPAPER, 0,
        const_cast<wchar_t*>(reinterpret_cast<const wchar_t*>(native.utf16())),
        SPIF_UPDATEINIFILE | SPIF_SENDWININICHANGE) != 0;
    if (!ok && err) {
        // 片F4a(Codex 低级修正):携带 Win32 错误码,便于区分策略禁用/
        // 路径不可读/系统拒绝。
        *err = QStringLiteral("系统拒绝设置壁纸(SystemParametersInfo 失败,"
                              "错误码 %1)").arg(GetLastError());
    }
    return ok;
#else
    Q_UNUSED(absPath);
    Q_UNUSED(style);
    if (err) *err = QStringLiteral("设为壁纸仅支持 Windows");
    return false;
#endif
}

}  // namespace janus::ui
