#pragma once

#include <QImage>
#include <QString>
#include <QVariantMap>

#include <atomic>
#include <functional>

class QWidget;

namespace janus::uikit {

// B7-T4 可重调的编辑操作(设计见 docs/design/B7-T4-edit-history.md §6)。插件把能参数化的
// 编辑注册进来;宿主把每次使用记成一步(操作 id + 完整参数),关掉重开仍能「调整…」。
class IEditOperation {
public:
    virtual ~IEditOperation() = default;
    virtual QString id() const = 0;        // 稳定 id,写进编辑记录(如 "geometry.cropRotate")
    virtual int     version() const = 0;   // 参数格式版本;改了参数结构就加一
    virtual QString title() const = 0;     // 「裁剪」「基础调色」
    // 这组参数在编辑记录里的标题(同一操作可能是「裁剪 3:2」也可能是「旋转」);默认同 title()。
    virtual QString titleFor(const QVariantMap& params) const { (void)params; return title(); }
    // 卡片上的一行明细,如「3600 × 2400 · 起点 (216, 312)」。
    virtual QString summarize(const QVariantMap& params) const = 0;
    // 旧版本参数升级到 version();升级不了返回空 map(这一步会被标成读不懂)。
    virtual QVariantMap upgrade(const QVariantMap& params, int fromVersion) const = 0;
    // 纯函数:同一输入同一参数必须逐位相同(重开后导出一致靠它);可在工作线程调用,
    // 要不时看 cancel(置位就尽快返回空图)。
    virtual QImage apply(const QImage& input, const QVariantMap& params,
                         const std::atomic_bool* cancel) const = 0;
    // 「调整…」:用这些参数打开插件自己的工具;用户确认后回调新参数,取消则不回调。
    virtual void edit(const QImage& input, const QVariantMap& params, QWidget* parent,
                      std::function<void(const QVariantMap&)> accepted) const = 0;
    // 没有可调参数的一键操作(自动增强、去红眼)返回 false:卡片不给「调整…」,
    // 但仍按参数记录——改了前面的步骤时跟着重算,而不是被当成像素步骤丢掉。
    virtual bool canEdit() const { return true; }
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
