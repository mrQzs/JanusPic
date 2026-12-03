#include <QCoreApplication>
#include "FrameDialog.h"
#include "FrameEngine.h"
#include "FrameOperation.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/ImageMetadata.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IFrameService.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IEditOperation.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/PluginDialogHost.h"
#include <QImage>
#include <QStringList>
#include <memory>

namespace {

constexpr auto kCommandId = "com.janus.frame.dialog";

// 跨插件加框服务：薄包装 frame 引擎，注册进 ServiceLocator（批处理复用）。
class FrameService final : public janus::plugin::IFrameService {
public:
    QImage applyFrame(const QImage& src, const Spec& spec) const override {
        return frame::apply(src, frame::Spec(spec));
    }
};

class FramePlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.frame");
        m.name      = QStringLiteral("Frame");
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

        m_service = std::make_unique<FrameService>();
        m_ctx->services()->registerService<janus::plugin::IFrameService>(m_service.get());
        m_op.setDialogFactory([this](const QImage& source, QWidget* parent) {
            const auto captions = readFrameCaptions();
            return new FrameDialog(source, captions.line1, captions.line2, parent);
        });
        m_registry = m_ctx->services()->get<janus::uikit::IEditOperationRegistry>();
        if (m_registry && !m_registry->registerOperation(&m_op)) m_registry = nullptr;

        janus::plugin::Command cmd;
        cmd.id       = QString::fromLatin1(kCommandId);
        cmd.title    = qtTrId("加边框(&F)...");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Alt+B");
        cmd.trigger  = [this]() { onFrame(); };
        return m_ctx->commands()->registerCommand(cmd);
    }

    void deactivate() override { m_dialogHost.destroy(); }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kCommandId));
        if (m_ctx && m_ctx->services())
            m_ctx->services()->unregisterService<janus::plugin::IFrameService>();
        if (m_registry) m_registry->unregisterOperation(m_op.id());
        m_registry = nullptr;
        m_dialogHost.destroy();
        m_service.reset();
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
    janus::core::FrameExifCaptions readFrameCaptions() const {
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        if (!doc || !doc->isOpen()) return {};
        const janus::core::ImageMetadata meta =
            janus::core::readImageMetadata(doc->currentPath());
        return janus::core::formatFrameExifCaptions(meta);
    }

    void onFrame() {
        if (!m_edit || !m_ctx || !m_ctx->document()) return;
        const janus::uikit::PluginDialogHostOptions opts{
            true, true, false, Qt::WindowModal};
        if (m_dialogHost.raiseIfOpen(opts)) return;

        const auto snapshot = m_edit->captureSnapshot();
        const QImage source = snapshot.image;
        if (source.isNull()) return;
        // Keep the opening snapshot's ticket through the dialog lifetime.
        const auto version = snapshot.version;
        const auto captions = readFrameCaptions();
        m_dialogHost.open(m_ctx, opts, [this, source, version, captions](QWidget* parent) {
            auto* dlg = new FrameDialog(source, captions.line1, captions.line2, parent);
            QObject::connect(dlg, &QDialog::accepted, dlg,
                             [this, dlg, source, version]() {
                if (!m_edit || !m_ctx) return;
                if (!m_edit->isCurrent(version)) return;
                const QVariantMap params = frame::FrameOperation::toParams(dlg->spec(), dlg->widthStep(),
                                                                           source.size());
                const QImage out = m_op.apply(source, params, nullptr);
                // 内容比较:四边全 0 的纯圆角/投影尺寸不变但内容已变
                // (Codex review 高级项:尺寸判定会丢弃该路径)。
                if (!out.isNull() && out != source && !m_edit->applyOperation(m_op.id(), params, out, version)) return;
                // B6-08「应用并另存为…」:图像应用成功后再进入另存为。
                janus::uikit::publishSaveAsRequested(
                    m_ctx, m_edit, dlg->saveAsRequested());
            });
            return dlg;
        });
    }

    janus::core::ICoreContext*      m_ctx  = nullptr;
    janus::uikit::IImageEditUiService* m_edit = nullptr;
    std::unique_ptr<FrameService>   m_service;
    janus::uikit::PluginDialogHost<FrameDialog> m_dialogHost;
    janus::uikit::IEditOperationRegistry* m_registry = nullptr;
    frame::FrameOperation           m_op;   // B7-T4 可重调的边框
};

}  // namespace

JANUS_PLUGIN_EXPORT(FramePlugin)
