#include <QCoreApplication>
#include "ImageToPdfDialog.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include "janus/uikit/PluginDialogHost.h"

namespace {

constexpr auto kCommandId = "com.janus.image-to-pdf.export";

// F07 图片转 PDF：多选/排序图片合并为 PDF（每图一页，支持贴合图片尺寸的
// 扫描件场景）。命令入口挂主看图窗「插件」菜单，打开时预填当前浏览清单，
// 用户在对话框内增删/拖拽排序后导出。
class ImageToPdfPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.image-to-pdf");
        m.name      = QStringLiteral("Image to PDF");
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
        cmd.id       = QString::fromLatin1(kCommandId);
        cmd.title    = qtTrId("图片转 PDF(&P)...");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Alt+D");
        cmd.trigger  = [this]() { onExport(); };
        return m_ctx->commands()->registerCommand(cmd);
    }

    void deactivate() override { m_dialogHost.destroy(); }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kCommandId));
        m_dialogHost.destroy();
        m_ctx = nullptr;
    }

private:
    void onExport() {
        if (!m_ctx) return;
        const janus::uikit::PluginDialogHostOptions opts{
            true, false, true, std::nullopt};
        if (m_dialogHost.raiseIfOpen(opts)) return;
        const QStringList entries = m_ctx->navigator()
            ? m_ctx->navigator()->entries() : QStringList{};
        m_dialogHost.open(m_ctx, opts, [entries](QWidget* parent) {
            return new janus::imagetopdf::ImageToPdfDialog(entries, parent);
        });
    }

    janus::core::ICoreContext* m_ctx = nullptr;
    janus::uikit::PluginDialogHost<janus::imagetopdf::ImageToPdfDialog> m_dialogHost;
};

}  // namespace

JANUS_PLUGIN_EXPORT(ImageToPdfPlugin)
