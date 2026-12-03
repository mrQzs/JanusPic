#include <QCoreApplication>
#include "PaletteDialog.h"
#include "janus/core/IDocumentSession.h"
#include <QFileInfo>
#include "janus/core/ICoreContext.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/PluginDialogHost.h"
#include <QImage>
#include <QMessageBox>

namespace {

constexpr auto kCommandId = "com.janus.palette.extract";

// P29 调色板/色卡:从当前图提取主色,展示 + 复制 + 导出色卡。只读分析,不改图。
class PalettePlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.palette");
        m.name      = QStringLiteral("Palette");
        m.version   = QStringLiteral("1.0.0");
        m.author    = QStringLiteral("JanusPic");
        m.license   = QStringLiteral("Apache-2.0");
        m.abi       = QStringLiteral("janus-plugin-2.3");
        m.category  = QStringLiteral("edit");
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
        cmd.title    = qtTrId("调色板提取…");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Alt+P");
        cmd.trigger  = [this]() { onExtract(); };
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
    void onExtract() {
        if (!m_edit) return;
        const QImage source = m_edit->currentImage();
        if (source.isNull()) {   // 未开图:轻量提示,避免点了没反馈(Codex 复核低 1)
            QMessageBox::information(janus::uikit::hostWindowParent(m_ctx), qtTrId("调色板提取"),
                                     qtTrId("请先打开一张图片。"));
            return;
        }
        const janus::uikit::PluginDialogHostOptions opts{true, true, false, std::nullopt};
        m_dialogHost.open(m_ctx, opts, [this, source](QWidget* parent) {
            const QString path = m_ctx && m_ctx->document() ? m_ctx->document()->currentPath() : QString();
            return new PaletteDialog(source, parent, QFileInfo(path).fileName());
        });
    }

    janus::core::ICoreContext*      m_ctx  = nullptr;
    janus::uikit::IImageEditUiService* m_edit = nullptr;
    janus::uikit::PluginDialogHost<PaletteDialog> m_dialogHost;
};

}  // namespace

JANUS_PLUGIN_EXPORT(PalettePlugin)
