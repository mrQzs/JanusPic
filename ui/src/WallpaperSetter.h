#pragma once

#include <QImage>
#include <QSize>
#include <QString>

namespace janus::ui {

// 片F4(P31):壁纸样式。Fill=填充(等比放大裁边铺满) Center=居中原尺寸
// Tile=平铺重复。底层由系统按注册表样式键渲染,应用侧不做样式合成。
enum class WallpaperStyle : int { Fill = 0, Center = 1, Tile = 2 };

// 片F4:设为桌面壁纸的可测核心。降采样/落盘/注册表值映射是纯逻辑,
// 单元测试覆盖;真正的系统副作用(HKCU 样式键 + SystemParametersInfoW)
// 集中在 applySystem,自动化不触发(避免测试机壁纸被改),留手测矩阵。
class WallpaperSetter {
public:
    // 注册表值映射(HKCU\Control Panel\Desktop,REG_SZ 字符串):
    // 填充 {WallpaperStyle=10, TileWallpaper=0}(Win7+ Fill)
    // 居中 {0, 0} / 平铺 {0, 1}(平铺仅在 Style=0 时生效)。
    static void styleRegistryValues(WallpaperStyle style,
                                    QString* wallpaperStyle,
                                    QString* tileWallpaper);

    // 显示帧 → 壁纸源文件:线性尺寸超过 2×屏幕物理像素时等比降采样到
    // 2× 以内(平滑插值;系统转码器对超大位图慢且可能失败,2× 为 HiDPI
    // 留余量),16-bit 帧 8-bit 化(系统组件对 PNG16 兼容性差),写 PNG 到
    // targetPath(父目录自动创建)。screenPx 传物理像素;无效屏幕尺寸时
    // 跳过降采样。失败返回 false 并置 *err。
    static bool prepareImageFile(const QImage& src, const QSize& screenPx,
                                 const QString& targetPath, QString* err = nullptr);

    // 写注册表样式键并以 SPI_SETDESKWALLPAPER 广播(SPIF_UPDATEINIFILE|
    // SPIF_SENDWININICHANGE)。系统会自行转码持久副本,absPath 原文件其后
    // 可被覆盖/删除。仅 Windows;其它平台返回 false。
    static bool applySystem(const QString& absPath, WallpaperStyle style,
                            QString* err = nullptr);
};

}  // namespace janus::ui
