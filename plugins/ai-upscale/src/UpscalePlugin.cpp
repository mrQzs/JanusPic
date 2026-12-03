#include "janus/core/IDocumentSession.h"
#include "janus/plugin/EventBus.h"
#include "UpscaleDialog.h"
#include "UpscaleEngine.h"
#include "UpscalePrecheckDialog.h"

#include "janus/core/ICoreContext.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/PluginDialogHost.h"

#include <QCoreApplication>

#include <utility>

namespace {

constexpr auto kCommand = "com.janus.ai-upscale.dialog";

class UpscalePlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata value;
        value.id = QStringLiteral("com.janus.ai-upscale");
        value.name = QStringLiteral("AI Super Resolution");
        value.version = QStringLiteral("1.0.0");
        value.author = QStringLiteral("JanusPic");
        value.license = QStringLiteral("Apache-2.0");
        value.abi = QStringLiteral("janus-plugin-2.3");
        value.category = QStringLiteral("edit");
        value.tier = 7;
        value.lazy = false;
        value.load_mode = QStringLiteral("in-process");
        value.ui_anchors = {QStringLiteral("main_menu/plugins")};
        value.third_party = {QStringLiteral("ONNX Runtime (optional)"),
                             QStringLiteral("Real-ESRGAN (optional)"),
                             QStringLiteral("miniz")};
        value.permissions = {QStringLiteral("current-image-read"),
                             QStringLiteral("model-download"),
                             QStringLiteral("model-storage"),
                             QStringLiteral("child-process")};
        return value;
    }

    bool initialize(janus::core::ICoreContext* context) override {
        m_context = context;
        if (!context || !context->commands() || !context->services()) return false;
        m_edit = context->services()->get<janus::uikit::IImageEditUiService>();
        if (!m_edit) return false;
        janus::plugin::Command command;
        command.id = QString::fromLatin1(kCommand);
        command.title = qtTrId("AI 超分辨率…");
        command.anchor = QStringLiteral("main_menu/plugins");
        command.trigger = [this] { openDialog(); };
        return context->commands()->registerCommand(std::move(command));
    }

    void deactivate() override { m_dialogHost.destroy(); }

    void shutdown() override {
        if (m_context && m_context->commands())
            m_context->commands()->unregisterCommand(QString::fromLatin1(kCommand));
        m_dialogHost.destroy();
        m_edit = nullptr;
        m_context = nullptr;
    }

private:
    void openDialog() {
        if (!m_edit || !m_context) return;
        const janus::uikit::PluginDialogHostOptions opts{
            true, true, false, Qt::WindowModal};
        if (m_dialogHost.raiseIfOpen(opts)) return;
        const auto snapshot = m_edit->captureSnapshot();
        if (snapshot.image.isNull()) return;
        // B7-T2:整张 2× 都超限时先做处理前检查,用户选区域或先缩小。
        if (!upscale::plan(snapshot.image, {2}).allowed()) {
            precheck(snapshot.image);
            return;
        }
        showDialog(snapshot.image, snapshot.version);
    }

    void precheck(const QImage& source) {
        upscale::UpscalePrecheckDialog check(source, 2, janus::uikit::hostWindowParent(m_context));
        if (check.exec() != QDialog::Accepted || !m_edit) return;
        if (check.choice() == upscale::UpscalePrecheckDialog::Choice::Downscale) {
            const auto snapshot = m_edit->captureSnapshot();
            if (snapshot.image.isNull()) return;
            showDialog(snapshot.image.scaled(check.downscaledSize(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation),
                       snapshot.version);
            return;
        }
        m_edit->setRegionSelectionHint(qtTrId("AI 超分辨率"), qtTrId("框选要放大的区域，松开后打开超分"),
                                       QStringLiteral("ai"), 1);
        m_edit->beginRegionSelection(0.0, [this](const QRect& rect) {
            if (!rect.isValid() || !m_edit) return;   // Esc 取消
            const auto snapshot = m_edit->captureSnapshot();
            const QRect fitted = upscale::fitRegion(snapshot.image, rect, 2);
            if (fitted.isEmpty()) return;
            showDialog(snapshot.image.copy(fitted), snapshot.version);
        });
    }

    void showDialog(const QImage& source, const janus::core::EditorVersion& version) {
        const janus::uikit::PluginDialogHostOptions opts{
            true, true, false, Qt::WindowModal};
        m_dialogHost.open(m_context, opts, [this, source, version](QWidget* parent) {
            auto* dlg = new upscale::UpscaleDialog(source, parent);
            dlg->setCommitHandler([this, version](const QImage& image) {
                return m_edit && m_context
                    && m_edit->applyRaster(image, qtTrId("超分辨率"),
                                           QStringLiteral("%1 × %2").arg(image.width()).arg(image.height()), version);
            });
            // B7「应用并另存为…」:提交成功(accepted)后再进入另存为。
            QObject::connect(dlg, &QDialog::accepted, dlg, [this, dlg] {
                janus::uikit::publishSaveAsRequested(
                    m_context, m_edit, dlg->saveAsRequested());
            });
            return dlg;
        });
    }

    janus::core::ICoreContext* m_context = nullptr;
    janus::uikit::IImageEditUiService* m_edit = nullptr;
    janus::uikit::PluginDialogHost<upscale::UpscaleDialog> m_dialogHost;
};

} // namespace

JANUS_PLUGIN_EXPORT(UpscalePlugin)
