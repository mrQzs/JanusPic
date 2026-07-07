#pragma once

#include <QDateTime>
#include <QImage>
#include <QSize>
#include <QString>

namespace janus::ui {

// 片F4(P31):壁纸样式。Fill=填充(等比放大裁边铺满) Center=居中原尺寸
// Tile=平铺重复。底层由系统按注册表样式键渲染,应用侧不做样式合成。
enum class WallpaperStyle : int { Fill = 0, Center = 1, Tile = 2 };

// 片F4:设为桌面壁纸的可测核心。降采样/落盘/注册表值映射/命名清理是
// 纯逻辑,单元测试覆盖;真正的系统副作用(HKCU 样式键 + SystemParametersInfoW)
// 集中在 applySystem,自动化不触发(避免测试机壁纸被改),留手测矩阵。
class WallpaperSetter {
public:
    // 注册表值映射(HKCU\Control Panel\Desktop,REG_SZ 字符串):
    // 填充 {WallpaperStyle=10, TileWallpaper=0}(Win7+ Fill)
    // 居中 {0, 0} / 平铺 {0, 1}(平铺仅在 Style=0 时生效)。
    static void styleRegistryValues(WallpaperStyle style,
                                    QString* wallpaperStyle,
                                    QString* tileWallpaper);

    // 显示帧 → 壁纸源文件(片F4a Codex 中级修正:按样式区分降采样语义):
    // - Fill:线性尺寸超过「覆盖屏幕的 2 倍」时等比降到 2×cover——任何一边
    //   都不会低于屏幕,系统填充不再二次放大糊图;极端长宽比(全景图)只要
    //   贴屏边不足 2× 就原样保留。
    // - Center/Tile:原尺寸即语义(1:1 居中/重复单元),不降采样。
    // 带 alpha 的帧预合成到黑底 RGB32(桌面无透明合成语义,交系统转码会
    // 黑边不一致);16-bit 帧 8-bit 化。写 PNG 到 targetPath(父目录自动
    // 创建)。screenPx 传物理像素,无效时跳过降采样。失败置 *err。
    static bool prepareImageFile(const QImage& src, const QSize& screenPx,
                                 WallpaperStyle style, const QString& targetPath,
                                 QString* err = nullptr);

    // 片F4a(Codex 中级修正):壁纸产物用时间戳唯一名而非固定名覆盖——
    // 当前系统壁纸源可能仍指向旧文件,就地覆盖非原子且有破坏窗口。
    // 返回 dirPath 下 wallpaper_yyyyMMdd_hhmmsszzz[_n].png 的不存在路径。
    static QString uniqueTargetPath(const QString& dirPath, const QDateTime& now);

    // 新壁纸设置成功后清理目录下其它 wallpaper_*.png(此时系统已转码持久
    // 副本,旧源可删;keepPath 保留)。删除失败静默忽略(下轮再清)。
    static void cleanupOldWallpapers(const QString& dirPath, const QString& keepPath);

    // 写注册表样式键(sync 后校验状态,失败即止)并以 SPI_SETDESKWALLPAPER
    // 广播(SPIF_UPDATEINIFILE|SPIF_SENDWININICHANGE)。系统会自行转码持久
    // 副本。仅 Windows;其它平台返回 false。失败时 *err 携带 Win32 错误码。
    static bool applySystem(const QString& absPath, WallpaperStyle style,
                            QString* err = nullptr);
};

}  // namespace janus::ui
