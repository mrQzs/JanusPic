#include <QCoreApplication>
#include "CollageDialog.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include "janus/uikit/PluginDialogHost.h"
#include <QFileInfo>
#include <QMessageBox>

namespace {

constexpr auto kCommandId = "com.janus.collage.create";

// F10/P27 图片拼接:把当前文件夹的图片(浏览清单)横/竖/网格拼成一张,间距与底色可调,
// 导出单张(晒单/对比图)。命令挂主看图窗「插件」菜单,打开时预填当前浏览清单。
class CollagePlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.collage");
        m.name      = QStringLiteral("Collage");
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
        cmd.title    = qtTrId("图片拼接…");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Alt+J");
        cmd.trigger  = [this]() { onCreate(); };
        return m_ctx->commands()->registerCommand(cmd);
    }

    // 先于全局服务拆除排空对话框自己的解码/合成 worker。
    void deactivate() override { m_dialogHost.destroy(); }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kCommandId));
        m_dialogHost.destroy();
        m_ctx = nullptr;
    }

private:
    void onCreate() {
        if (!m_ctx) return;
        const janus::uikit::PluginDialogHostOptions opts{};
        if (m_dialogHost.raiseIfOpen(opts)) return;
        const QStringList entries =
            m_ctx->navigator() ? m_ctx->navigator()->entries() : QStringList{};
        if (entries.isEmpty()) {
            QMessageBox::information(
                janus::uikit::hostWindowParent(m_ctx), qtTrId("图片拼接"),
                qtTrId("当前没有可拼接的图片，请先打开图片所在文件夹。"));
            return;
        }
        QString base;
        if (m_ctx->document()) {
            const QString path = m_ctx->document()->currentPath();
            if (!path.isEmpty()) base = QFileInfo(path).completeBaseName();
        }
        m_dialogHost.open(m_ctx, opts, [this, entries, base](QWidget* parent) {
            return new janus::collage::CollageDialog(m_ctx->imageSources(), entries, base, parent);
        });
    }

    janus::core::ICoreContext* m_ctx = nullptr;
    janus::uikit::PluginDialogHost<janus::collage::CollageDialog> m_dialogHost;
};

}  // namespace

JANUS_PLUGIN_EXPORT(CollagePlugin)
