#include <QCoreApplication>
#include "BatchDialog.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/PluginDialogHost.h"

namespace {

constexpr auto kBatchCommandId = "com.janus.batch.dialog";

// P20 批量处理：任务队列 + 处理流水线（复用跨插件服务）+ 输出设置。
// 非模态工作台（处理期间仍可浏览看图）；打开时预填当前目录清单。
class BatchPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.batch");
        m.name      = QStringLiteral("Batch");
        m.version   = QStringLiteral("1.0.0");
        m.author    = QStringLiteral("JanusPic");
        m.license   = QStringLiteral("Apache-2.0");
        m.abi       = QStringLiteral("janus-plugin-2.3");
        m.category  = QStringLiteral("tool");
        m.lazy      = false;
        m.load_mode = QStringLiteral("in-process");
        m.ui_anchors = {QStringLiteral("main_menu/plugins")};
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        m_ctx = ctx;
        if (!m_ctx || !m_ctx->commands()) return false;
        janus::plugin::Command cmd;
        cmd.id       = QString::fromLatin1(kBatchCommandId);
        cmd.title    = qtTrId("批量处理(&B)...");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Alt+T");
        cmd.trigger  = [this]() { onBatch(); };
        if (!m_ctx->commands()->registerCommand(cmd)) return false;
        // B9-09:文件浏览把选中集合带进来。
        if (auto* bus = m_ctx->eventBus()) {
            m_batchSub = bus->subscribe(QString::fromUtf8(janus::core::topics::kBatchRequested),
                                        [this](const QVariantMap& payload) {
                                            onBatchRequested(payload);
                                        });
        }
        return true;
    }

    // PluginManager 两阶段关停会先调用所有 deactivate；在任何兄弟服务进入
    // shutdown 前同步取消并排空批处理 worker，避免其服务裸指针跨越销毁。
    void deactivate() override { m_dialogHost.destroy(); }

    void shutdown() override {
        if (m_ctx && m_ctx->eventBus() && m_batchSub)
            m_ctx->eventBus()->unsubscribe(m_batchSub);
        m_batchSub = {};
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kBatchCommandId));
        m_dialogHost.destroy();
        m_ctx = nullptr;
    }

private:
    void onBatchRequested(const QVariantMap& payload) {
        const QStringList paths = payload.value(QStringLiteral("paths")).toStringList();
        if (!m_ctx || paths.isEmpty()) return;
        // 正在跑的那一批不打断:前置已有窗口即可。
        if (m_dialogHost.isVisible()) {
            auto* dlg = m_dialogHost.dialog();
            dlg->setSource(paths, payload.value(QStringLiteral("folderPaths")).toStringList(),
                           payload.value(QStringLiteral("folderName")).toString());
            dlg->raise();
            dlg->activateWindow();
            return;
        }
        onBatch(/*prefillFromNavigator=*/false);
        if (auto* dlg = m_dialogHost.dialog())
            dlg->setSource(paths, payload.value(QStringLiteral("folderPaths")).toStringList(),
                           payload.value(QStringLiteral("folderName")).toString());
    }

    void onBatch(bool prefillFromNavigator = true) {
        if (!m_ctx) return;
        const janus::uikit::PluginDialogHostOptions opts{
            true, true, true, std::nullopt};
        m_dialogHost.open(m_ctx, opts, [this, prefillFromNavigator](QWidget* parent) {
            auto* dlg = new BatchDialog(m_ctx, parent);
            // 预填当前浏览目录的清单（有打开目录时）。
            if (prefillFromNavigator && m_ctx->navigator()) {
                const QStringList entries = m_ctx->navigator()->entries();
                if (!entries.isEmpty()) dlg->addFiles(entries);
            }
            return dlg;
        });
    }

    janus::core::ICoreContext* m_ctx = nullptr;
    janus::uikit::PluginDialogHost<BatchDialog> m_dialogHost;
    janus::plugin::IEventBus::SubscriptionId m_batchSub = 0;
};

}  // namespace

JANUS_PLUGIN_EXPORT(BatchPlugin)
