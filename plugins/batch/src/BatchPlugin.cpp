#include <QCoreApplication>
#include "BatchDialog.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IImageEditUiService.h"
#include <QApplication>
#include <QMainWindow>
#include <QPointer>

namespace {

constexpr auto kBatchCommandId = "com.janus.batch.dialog";

QWidget* mainWindowParent() {
    if (QWidget* active = QApplication::activeWindow()) return active;
    const auto tops = QApplication::topLevelWidgets();
    for (QWidget* w : tops) {
        if (qobject_cast<QMainWindow*>(w)) return w;
    }
    return nullptr;
}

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
    void deactivate() override { destroyDialog(); }

    void shutdown() override {
        if (m_ctx && m_ctx->eventBus() && m_batchSub)
            m_ctx->eventBus()->unsubscribe(m_batchSub);
        m_batchSub = {};
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kBatchCommandId));
        destroyDialog();
        m_ctx = nullptr;
    }

private:
    void destroyDialog() {
        // 同步销毁(勿 deleteLater)：析构会取消并 waitForDone，确保后台 lambda
        // 不越过插件/服务生命周期。先清 QPointer，防 destroyed 回调重入。
        if (auto* dialog = m_dialog.data()) {
            m_dialog = nullptr;
            dialog->hide();
            delete dialog;
        }
        m_archiveLease.reset();
    }

    void onBatchRequested(const QVariantMap& payload) {
        const QStringList paths = payload.value(QStringLiteral("paths")).toStringList();
        if (!m_ctx || paths.isEmpty()) return;
        // 正在跑的那一批不打断:前置已有窗口即可。
        if (m_dialog && m_dialog->isVisible()) {
            m_dialog->setSource(paths, payload.value(QStringLiteral("folderPaths")).toStringList(),
                                payload.value(QStringLiteral("folderName")).toString());
            m_dialog->raise();
            m_dialog->activateWindow();
            return;
        }
        onBatch(/*prefillFromNavigator=*/false);
        if (m_dialog)
            m_dialog->setSource(paths, payload.value(QStringLiteral("folderPaths")).toStringList(),
                                payload.value(QStringLiteral("folderName")).toString());
    }

    void onBatch(bool prefillFromNavigator = true) {
        if (!m_ctx) return;
        if (m_dialog && !m_dialog->isVisible()) {
            destroyDialog();
        }
        if (m_dialog) {
            m_dialog->raise();
            m_dialog->activateWindow();
            return;
        }
        m_dialog = new BatchDialog(m_ctx, mainWindowParent());
        m_dialog->setAttribute(Qt::WA_DeleteOnClose, true);
        // 预填当前浏览目录的清单（有打开目录时）。
        if (prefillFromNavigator && m_ctx->navigator()) {
            const QStringList entries = m_ctx->navigator()->entries();
            if (!entries.isEmpty()) m_dialog->addFiles(entries);
        }
        // F21:archive 上下文 → 持会话 lease(临时路径清单不悬空),对话框关闭即释放。
        m_archiveLease.reset();
        if (auto* nav = m_ctx->navigator(); nav && nav->isArchiveContext())
            m_archiveLease = nav->archiveSessionHandle();
        QObject::connect(m_dialog.data(), &QObject::destroyed,
                         [this]() { m_archiveLease.reset(); });
        // 片2:可见期品红编辑态(batch 不持 m_edit,现查服务)。
        if (auto* edit = m_ctx->services()
                             ? m_ctx->services()->get<janus::ui::IImageEditUiService>()
                             : nullptr)
            edit->adoptEditorDialog(m_dialog);
        m_dialog->show();
    }

    janus::core::ICoreContext* m_ctx = nullptr;
    QPointer<BatchDialog>      m_dialog;
    janus::plugin::IEventBus::SubscriptionId m_batchSub = 0;
    // F21(工作流复审中):从压缩包上下文启动时持会话 lease,令临时目录存活至对话框
    // 关闭——否则主 navigator 切走后 batch 懒消费读已删临时文件。
    std::shared_ptr<void>      m_archiveLease;
};

}  // namespace

JANUS_PLUGIN_EXPORT(BatchPlugin)
