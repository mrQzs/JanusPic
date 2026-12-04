#pragma once

#include "janus/plugin/IEditOperationBase.h"

#include <functional>

class QWidget;

namespace janus::uikit {

// B7-T4 可重调的编辑操作(设计见 docs/design/B7-T4-edit-history.md §6)。插件把能参数化的
// 编辑注册进来;宿主把每次使用记成一步(操作 id + 完整参数),关掉重开仍能「调整…」。
class IEditOperation : public janus::plugin::IEditOperationBase {
public:
    ~IEditOperation() override = default;

    // 「调整…」:用这些参数打开插件自己的工具;用户确认后回调新参数,取消则不回调。
    virtual void edit(const QImage& input, const QVariantMap& params, QWidget* parent,
                      std::function<void(const QVariantMap&)> accepted) const = 0;
};

// 宿主提供(经 ServiceLocator 取)。插件在 initialize 里注册、shutdown 里注销;操作对象由插件持有。
class IEditOperationRegistry {
public:
    static constexpr const char* kInterfaceId = "janus.uikit.IEditOperationRegistry";

    virtual ~IEditOperationRegistry() = default;
    virtual bool registerOperation(IEditOperation* operation) = 0;
    virtual void unregisterOperation(const QString& id) = 0;
};

}  // namespace janus::uikit
