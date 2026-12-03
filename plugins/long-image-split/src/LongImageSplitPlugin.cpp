#include <QCoreApplication>
#include "LongImageSplitDialog.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/PluginDialogHost.h"
#include <QFileInfo>
#include <QImage>
#include <QMessageBox>

namespace {

constexpr auto kCommandId = "com.janus.long-image-split.split";

// F09/P26 长图分割:把当前长图(微博/公众号长截图)按等分或高度上限切成多片批量导出。
// 只读取当前显示图,不改图;导出复用 core QuickSaver。命令挂主看图窗「插件」菜单。
class LongImageSplitPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.long-image-split");
        m.name      = QStringLiteral("Long Image Split");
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
        if (!m_ctx || !m_ctx->commands() || !m_ctx->services()) return false;
        m_edit = m_ctx->services()->get<janus::uikit::IImageEditUiService>();
        if (!m_edit) return false;

        janus::plugin::Command cmd;
        cmd.id       = QString::fromLatin1(kCommandId);
        cmd.title    = qtTrId("长图分割…");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Alt+L");
        cmd.trigger  = [this]() { onSplit(); };
        return m_ctx->commands()->registerCommand(cmd);
    }

    void deactivate() override { m_dialogHost.destroy(); }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kCommandId));
        m_dialogHost.destroy();
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
    void onSplit() {
        if (!m_edit) return;
        const janus::uikit::PluginDialogHostOptions opts{};
        if (m_dialogHost.raiseIfOpen(opts)) return;
        const QImage source = m_edit->currentImage();
        if (source.isNull()) {
            QMessageBox::information(janus::uikit::hostWindowParent(m_ctx), qtTrId("长图分割"),
                                     qtTrId("请先打开一张图片。"));
            return;
        }
        // 导出主名取当前文件名(无扩展);无打开路径则对话框回退「长图」。
        QString base;
        if (m_ctx && m_ctx->document()) {
            const QString path = m_ctx->document()->currentPath();
            if (!path.isEmpty()) base = QFileInfo(path).completeBaseName();
        }
        m_dialogHost.open(m_ctx, opts, [source, base](QWidget* parent) {
            return new janus::longsplit::LongImageSplitDialog(source, base, parent);
        });
    }

    janus::core::ICoreContext*      m_ctx  = nullptr;
    janus::uikit::IImageEditUiService* m_edit = nullptr;
    janus::uikit::PluginDialogHost<janus::longsplit::LongImageSplitDialog> m_dialogHost;
};

}  // namespace

JANUS_PLUGIN_EXPORT(LongImageSplitPlugin)
