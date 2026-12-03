#pragma once

#include <QImage>
#include <QString>
#include <QStringList>

namespace janus::plugin {

// P19 滤镜服务：filters 插件实现并注册进 ServiceLocator，批处理按本接口
// 套用内置滤镜或自定义 .cube（规格 §P19 走相同 LUT 逻辑）。header-only。
class IFilterService {
public:
    static constexpr const char* kInterfaceId = "janus.plugin.IFilterService";

    virtual ~IFilterService() = default;

    virtual QStringList builtinFilters() const = 0;

    // 套用内置滤镜（按名）；strength∈[0,1]。未知名或空图返回 src 拷贝。
    virtual QImage applyBuiltin(const QImage& src, const QString& name,
                                double strength) const = 0;

    // 套用自定义 .cube 文本；解析失败返回 src 拷贝。
    virtual QImage applyCube(const QImage& src, const QString& cubeText,
                             double strength) const = 0;
};

}  // namespace janus::plugin
