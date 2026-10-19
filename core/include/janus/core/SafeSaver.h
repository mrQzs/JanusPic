#pragma once

#include "janus/core/janus_core_export.h"

#include <QString>

class QImage;

namespace janus::core {

// P07 安全另存为：擦除隐私元数据后原子写盘（临时文件 + 提交，
// 任何失败都不触碰既有目标文件）。
// - EraseAll：清除 QImage 文本/偏移和源文件隐私元数据后重编码；保留像素
//   解释所需的 ICC/调色板及物理比例。输入图不变，清理属性不额外复制整图像素。
// - KeepShooting：仅 JPEG 输出时从原文件回填拍摄参数白名单（机身/镜头型号、
//   拍摄时间、曝光/光圈/ISO/焦距）；GPS、序列号、MakerNote 等一律不复制。
//   非 JPEG 输出或原文件无 EXIF 时退化为 EraseAll（Qt 无法向 PNG/BMP 嵌入 EXIF）。
class JANUS_CORE_API SafeSaver {
public:
    enum class Strategy { EraseAll, KeepShooting };

    // 实际写盘结果——KeepShooting 在非 JPEG 输出、源无 EXIF 或无 libexif 时
    // 会退化为全擦除，调用方必须按真实结果提示用户，不能按请求的策略提示。
    enum class Result {
        Failed,             // 未写盘（含透明度会丢失/编码失败/目标不可写），既有目标保持原样
        SavedClean,         // 已写盘，无文本/源文件隐私元数据，保留色彩和物理比例
        SavedKeptShooting,  // 已写盘，拍摄参数白名单已回填（仅 JPEG）
    };

    // 本构建是否支持"保留拍摄参数"（依赖 libexif）。false 时 KeepShooting
    // 一律退化为 EraseAll——UI 应据此禁用该选项，避免误报"已保留"。
    static bool keepShootingSupported() noexcept;

    // image：要写盘的像素（已应用显示朝向，故不回填 Orientation tag）；
    // sourcePath：原文件路径（KeepShooting 时读取其 EXIF）；
    // targetPath：目标完整路径，后缀决定输出格式；
    // quality：有损编码质量 1..100，<=0 取编码器默认（批处理质量滑杆经此生效）。
    // 实际透明图写往 JPEG/JPG/BMP 等不保留 alpha 的后缀时直接返回 Failed。
    static Result save(const QImage& image, const QString& sourcePath,
                       const QString& targetPath, Strategy strategy,
                       int quality = -1);
};

}  // namespace janus::core
