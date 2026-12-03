#pragma once

#include <QString>
#include <QStringList>

namespace janus::plugin {

// B1 收藏查询服务:favorites 插件实现并注册进 ServiceLocator,浏览器
// star 角标/信息面板/幻灯片收藏等宿主侧 UI 按本接口查询与切换,不依赖
// 插件内部实现;插件未装载时服务缺席,调用方按"无收藏"优雅降级。
// 纯接口(header-only),无导出符号。收藏变化经 EventBus 主题
// "favorites.changed"(payload {"path": QString, "favorited": bool})广播。
class IFavoritesService {
public:
    static constexpr const char* kInterfaceId = "janus.plugin.IFavoritesService";

    virtual ~IFavoritesService() = default;

    virtual bool contains(const QString& filePath) const = 0;
    // 切换收藏态,返回切换后是否处于收藏;实现方负责广播 favorites.changed。
    virtual bool toggle(const QString& filePath) = 0;
    virtual QStringList allPaths() const = 0;   // 按加入时间倒序
};

}  // namespace janus::plugin
