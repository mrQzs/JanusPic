#pragma once

#include <QImage>

namespace janus::plugin {

// P14 自动色彩增强服务：auto-enhance 插件实现并注册进 ServiceLocator，
// 批量处理等插件按本接口调用，避免直接依赖 auto-enhance 内部实现。
// 纯接口（header-only），无导出符号。
//
// 说明：基线规格 §P14 写作"走 IColorAdjustService"，但 P13 调色为对话框驱动、
// 未导出服务；本项目沿 IResizeService 的"每个引擎插件自带服务"模式落地为
// 专用 IAutoEnhanceService，语义一致（可被批处理调用）。
class IAutoEnhanceService {
public:
    static constexpr const char* kInterfaceId = "janus.plugin.IAutoEnhanceService";

    virtual ~IAutoEnhanceService() = default;

    enum class Strategy { GrayWorld, Retinex, Clahe };

    // 应用增强；src 为空返回空图。
    virtual QImage enhance(const QImage& src, Strategy strategy) const = 0;

    // 本构建是否支持该策略。T11 起三策略全配置恒真(算法由自研
    // janus::imgkernel 提供,OpenCV 已退场);探针保留防接口面变动。
    virtual bool strategyAvailable(Strategy strategy) const = 0;
};

}  // namespace janus::plugin
