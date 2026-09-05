#pragma once

#include "janus/core/janus_core_export.h"

#include <QString>

class QImage;

namespace janus::core {

// P10 快速另存为：免对话框、按格式默认参数写盘。
// png/tif 无损；jpg quality=92；webp quality=85（规格 §P10）。
class JANUS_CORE_API QuickSaver {
public:
    // 在 dirPath 下为 "baseName.suffix" 找首个不存在的路径；
    // 命名冲突时在主名后追加 " (1)" / " (2)" …，返回绝对路径。
    static QString resolveOutputPath(const QString& dirPath,
                                     const QString& baseName,
                                     const QString& suffix);

    // 按 suffix（"png"/"jpg"/"webp"/"tif"）的默认参数保存，命名冲突自动让位。
    // 成功返回实际写入的绝对路径；图像为空/目录不存在/编码失败，或实际透明图
    // 选择了不保留 alpha 的格式时返回空串。
    static QString save(const QImage& image,
                        const QString& dirPath,
                        const QString& baseName,
                        const QString& suffix);

    // A5 覆盖前确认的「覆盖」分支:直接写指定绝对路径(存在即覆盖),
    // 格式与质量参数按后缀同 save()。成功返回该路径,失败（含透明度会丢失）
    // 返回空串。
    static QString saveTo(const QImage& image, const QString& absolutePath);
};

}  // namespace janus::core
