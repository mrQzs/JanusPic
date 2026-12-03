#pragma once

#include <QColor>
#include <QImage>
#include <QString>

namespace janus::plugin {

// P18 加边框服务：frame 插件实现并注册进 ServiceLocator，批处理按本接口
// 调用相同的加框逻辑（规格 §P18 IFrameService）。header-only 自包含。
class IFrameService {
public:
    static constexpr const char* kInterfaceId = "janus.plugin.IFrameService";

    virtual ~IFrameService() = default;

    enum class Fill { Solid, VerticalGradient };

    struct Spec {
        int     left = 0, top = 0, right = 0, bottom = 0;
        Fill    fill = Fill::Solid;
        QColor  color = Qt::white;
        QColor  color2 = QColor(200, 200, 200);
        QString caption;
        QColor  captionColor = QColor(60, 60, 60);
    };

    // 返回带边框的新图；src 为空返回空图；四边全 0 返回原图拷贝。
    virtual QImage applyFrame(const QImage& src, const Spec& spec) const = 0;
};

}  // namespace janus::plugin
