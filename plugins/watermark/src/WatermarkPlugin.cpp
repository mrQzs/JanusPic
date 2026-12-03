#include <QCoreApplication>
#include "WatermarkDialog.h"
#include "WatermarkEngine.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/IWatermarkService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IEditOperation.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/PluginDialogHost.h"
#include "WatermarkOperation.h"
#include <QImage>
#include <memory>

namespace {

constexpr auto kCommandId = "com.janus.watermark.dialog";

// 跨插件水印服务：薄包装 watermark 引擎，注册进 ServiceLocator（批处理复用）。
class WatermarkService final : public janus::plugin::IWatermarkService {
public:
    QImage applyImageWatermark(const QImage& base, const QImage& mark,
                               const Placement& p) const override {
        return watermark::applyImageWatermark(base, mark, p);
    }
    QImage applyTextWatermark(const QImage& base, const TextSpec& t,
                              const Placement& p) const override {
        return watermark::applyTextWatermark(base, t, p);
    }
};

class WatermarkPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.watermark");
        m.name      = QStringLiteral("Watermark");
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

        m_service = std::make_unique<WatermarkService>();
        m_ctx->services()->registerService<janus::plugin::IWatermarkService>(m_service.get());
        m_registry = m_ctx->services()->get<janus::uikit::IEditOperationRegistry>();
        if (m_registry && !m_registry->registerOperation(&m_op)) m_registry = nullptr;

        janus::plugin::Command cmd;
        cmd.id       = QString::fromLatin1(kCommandId);
        cmd.title    = qtTrId("添加水印(&W)...");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Alt+K");
        cmd.trigger  = [this]() { onWatermark(); };
        return m_ctx->commands()->registerCommand(cmd);
    }

    void deactivate() override { m_dialogHost.destroy(); }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kCommandId));
        if (m_ctx && m_ctx->services())
            m_ctx->services()->unregisterService<janus::plugin::IWatermarkService>();
        if (m_registry) m_registry->unregisterOperation(m_op.id());
        m_registry = nullptr;
        m_dialogHost.destroy();
        m_service.reset();
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
    void onWatermark() {
        if (!m_edit || !m_ctx || !m_ctx->document()) return;
        const janus::uikit::PluginDialogHostOptions opts{
            true, true, false, Qt::WindowModal};
        if (m_dialogHost.raiseIfOpen(opts)) return;

        const auto snapshot = m_edit->captureSnapshot();
        const QImage source = snapshot.image;
        if (source.isNull()) return;
        // Keep the opening snapshot's ticket through the dialog lifetime.
        const auto version = snapshot.version;
        m_dialogHost.open(m_ctx, opts, [this, source, version](QWidget* parent) {
            auto* dlg = new WatermarkDialog(source, parent);
            QObject::connect(dlg, &QDialog::accepted, dlg,
                             [this, dlg, source, version]() {
                if (!m_edit || !m_ctx) return;
                if (!m_edit->isCurrent(version)) return;
                // 有 Logo 走图片水印(引擎已就绪,P16 补 UI 接线)。
                const QImage logo = dlg->logoImage();
                if (logo.isNull()) {
                    const QVariantMap params = watermark::WatermarkOperation::toParams(dlg->textStyle(),
                                                                                       dlg->placement());
                    const QImage out = m_op.apply(source, params, nullptr);
                    if (!out.isNull() && out != source && !m_edit->applyOperation(m_op.id(), params, out, version))
                        return;
                } else {
                    const QImage out = watermark::applyImageWatermark(source, logo, dlg->placement());
                    if (!out.isNull() && out != source && !m_edit->applyRaster(out, qtTrId("添加水印"), QString(), version))
                        return;
                }
                // B6-07「应用并另存为…」:图像应用成功后再进入另存为。
                janus::uikit::publishSaveAsRequested(
                    m_ctx, m_edit, dlg->saveAsRequested());
            });
            return dlg;
        });
    }

    janus::core::ICoreContext*      m_ctx  = nullptr;
    janus::uikit::IImageEditUiService* m_edit = nullptr;
    std::unique_ptr<WatermarkService> m_service;
    janus::uikit::IEditOperationRegistry* m_registry = nullptr;
    watermark::WatermarkOperation   m_op;   // B7-T4 可重调的文字水印
    janus::uikit::PluginDialogHost<WatermarkDialog> m_dialogHost;
};

}  // namespace

JANUS_PLUGIN_EXPORT(WatermarkPlugin)
