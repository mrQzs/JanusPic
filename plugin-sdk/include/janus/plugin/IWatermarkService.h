#pragma once

#include <QColor>
#include <QFont>
#include <QImage>
#include <QPoint>
#include <QString>

namespace janus::plugin {

// P16 水印服务：watermark 插件实现并注册进 ServiceLocator，批处理等插件
// 按本接口调用相同的水印合成逻辑（规格 §P16 IWatermarkService）。
// 纯接口（header-only），无导出符号。参数为 SDK 自包含 POD，不依赖插件内部类型。
class IWatermarkService {
public:
    static constexpr const char* kInterfaceId = "janus.plugin.IWatermarkService";

    virtual ~IWatermarkService() = default;

    enum class Anchor {
        TopLeft, TopCenter, TopRight,
        MiddleLeft, Center, MiddleRight,
        BottomLeft, BottomCenter, BottomRight,
    };

    struct Placement {
        Anchor anchor  = Anchor::BottomRight;
        QPoint offset;
        double opacity = 1.0;
        bool   tile    = false;
        int    tileGap = 0;
        int    rotationDeg = 0;   // P16:旋转 -90..90(绕水印中心)
        int    margin = 0;        // P16:锚点内缩边距(像素;tile 模式无效)
    };

    struct TextSpec {
        QString text;
        QFont   font;
        QColor  color       = Qt::white;
        int     strokeWidth = 0;
        QColor  strokeColor = Qt::black;
        bool    shadow      = false;
        QPoint  shadowOffset{2, 2};
        QColor  shadowColor = QColor(0, 0, 0, 160);
        bool    backplate   = false;                    // P16:圆角底板
        QColor  backplateColor = QColor(0, 0, 0, 110);
    };

    // base/mark 为空或 text 为空时返回 base 拷贝（base 空返回空图）。
    virtual QImage applyImageWatermark(const QImage& base, const QImage& mark,
                                       const Placement& placement) const = 0;
    virtual QImage applyTextWatermark(const QImage& base, const TextSpec& text,
                                      const Placement& placement) const = 0;
};

}  // namespace janus::plugin
