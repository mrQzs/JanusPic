#pragma once

#include <QImage>
#include <QSize>

namespace janus::plugin {

// P12 缩放服务：resize 插件实现并注册进 ServiceLocator，批量处理等
// 其它插件按本接口调用，避免直接依赖 resize 插件内部实现。
// 纯接口（header-only），无导出符号。
class IResizeService {
public:
    static constexpr const char* kInterfaceId = "janus.plugin.IResizeService";

    virtual ~IResizeService() = default;

    enum class Algorithm { Nearest, Bilinear, Bicubic, Lanczos };

    // 目标尺寸缩放；src 为空或 target 任一边 <1 时返回空图。
    virtual QImage resize(const QImage& src, const QSize& target,
                          Algorithm algo) const = 0;
};

}  // namespace janus::plugin
