#include "BatchDialog.h"

#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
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
        m.abi       = QStringLiteral("janus-plugin-2.2");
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
        cmd.title    = QStringLiteral("批量处理(&B)...");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Alt+T");
        cmd.trigger  = [this]() { onBatch(); };
        return m_ctx->commands()->registerCommand(cmd);
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kBatchCommandId));
        // 同步销毁(勿 deleteLater):延迟删除晚于 unloadAll 的 DLL 卸载,残留
        // 对话框在宿主析构时会调用已卸载代码段的虚函数(偶发退崩)。先 hide 回青。
        if (m_dialog) { m_dialog->hide(); delete m_dialog; }
        m_dialog = nullptr;
        m_ctx = nullptr;
    }

private:
    void onBatch() {
        if (!m_ctx) return;
        if (m_dialog && !m_dialog->isVisible()) {
            m_dialog->deleteLater();
            m_dialog = nullptr;
        }
        if (m_dialog) {
            m_dialog->raise();
            m_dialog->activateWindow();
            return;
        }
        m_dialog = new BatchDialog(m_ctx, mainWindowParent());
        m_dialog->setAttribute(Qt::WA_DeleteOnClose, true);
        // 预填当前浏览目录的清单（有打开目录时）。
        if (m_ctx->navigator()) {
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
    // F21(工作流复审中):从压缩包上下文启动时持会话 lease,令临时目录存活至对话框
    // 关闭——否则主 navigator 切走后 batch 懒消费读已删临时文件。
    std::shared_ptr<void>      m_archiveLease;
};

}  // namespace

JANUS_PLUGIN_EXPORT(BatchPlugin)
