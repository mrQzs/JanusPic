#include <QCoreApplication>
#include "ColorAdjustDialog.h"
#include "ColorAdjustEngine.h"
#include "ColorAdjustOperation.h"
#include "janus/base/ConfigStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IEditOperation.h"
#include "janus/uikit/IGpuGradingPreviewService.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/PluginDialogHost.h"
#include <QImage>
#include <QStringList>

namespace {

constexpr auto kCommandId    = "com.janus.color-adjust.dialog";
constexpr auto kPresetPrefix = "plugins/color-adjust/presets/";
constexpr auto kPresetIndex  = "plugins/color-adjust/presetNames";

class ColorAdjustPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.color-adjust");
        m.name      = QStringLiteral("Color Adjust");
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
        // B7-T4:调色记成可重调的一步;「调整…」用同一个对话框(带插件的预设读写)。
        m_op.setDialogFactory([this](const QImage& source, QWidget* parent) -> QDialog* {
            auto* gpuSvc = (m_ctx && m_ctx->services())
                ? m_ctx->services()->get<janus::uikit::IGpuGradingPreviewService>()
                : nullptr;
            return new ColorAdjustDialog(
                source,
                [this](const QString& name, const QString& json) { savePreset(name, json); },
                [this]() { return listPresets(); },
                [this](const QString& name) { return readPreset(name); },
                parent,
                gpuSvc);
        });
        m_registry = m_ctx->services()->get<janus::uikit::IEditOperationRegistry>();
        if (m_registry && !m_registry->registerOperation(&m_op)) m_registry = nullptr;

        janus::plugin::Command cmd;
        cmd.id       = QString::fromLatin1(kCommandId);
        cmd.title    = qtTrId("调色(&C)...");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Alt+C");
        cmd.trigger  = [this]() { onColorAdjust(); };
        return m_ctx->commands()->registerCommand(cmd);
    }

    void deactivate() override { m_dialogHost.destroy(); }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kCommandId));
        m_dialogHost.destroy();
        if (m_registry) m_registry->unregisterOperation(m_op.id());
        m_registry = nullptr;
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
    // 预设持久化：JSON 串存 ConfigStore，名称列表单独维护（QSettings 无法按前缀枚举）。
    void savePreset(const QString& name, const QString& json) {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        if (!cfg) return;
        cfg->set(QString::fromLatin1(kPresetPrefix) + name, json);
        QStringList names =
            cfg->get(QString::fromLatin1(kPresetIndex), QStringList{}).toStringList();
        if (!names.contains(name)) {
            names << name;
            cfg->set(QString::fromLatin1(kPresetIndex), names);
        }
        cfg->sync();
    }

    QStringList listPresets() const {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        return cfg ? cfg->get(QString::fromLatin1(kPresetIndex), QStringList{}).toStringList()
                   : QStringList{};
    }

    QString readPreset(const QString& name) const {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        return cfg ? cfg->get(QString::fromLatin1(kPresetPrefix) + name, QString{}).toString()
                   : QString{};
    }

    void onColorAdjust() {
        if (!m_edit || !m_ctx || !m_ctx->document()) return;
        const janus::uikit::PluginDialogHostOptions opts{
            true, true, false, Qt::WindowModal};
        if (m_dialogHost.raiseIfOpen(opts)) return;

        const auto snapshot = m_edit->captureSnapshot();
        const QImage source = snapshot.image;
        if (source.isNull()) return;
        // Versioned commit also rejects same-path reopen and intervening edits.
        const auto version = snapshot.version;
        m_dialogHost.open(m_ctx, opts, [this, source, version](QWidget* parent) {
            auto* gpuSvc = (m_ctx && m_ctx->services())
                ? m_ctx->services()->get<janus::uikit::IGpuGradingPreviewService>()
                : nullptr;
            auto* dlg = new ColorAdjustDialog(
                source,
                [this](const QString& name, const QString& json) { savePreset(name, json); },
                [this]() { return listPresets(); },
                [this](const QString& name) { return readPreset(name); },
                parent,
                gpuSvc);
            QObject::connect(dlg, &QDialog::accepted, dlg,
                             [this, dlg, source, version]() {
                if (!m_edit || !m_ctx) return;
                if (!m_edit->isCurrent(version)) return;
                const color_adjust::Params p = dlg->params();
                if (!p.isIdentity()) {
                    // 经操作本身算图:与重开后按记录重算走同一条路,结果逐位一致。
                    const QVariantMap params = color_adjust::ColorAdjustOperation::toParams(p);
                    const QImage out = m_op.apply(source, params, nullptr);
                    if (out.isNull() || !m_edit->applyOperation(m_op.id(), params, out, version)) return;
                }
                // B3「应用并另存为…」:即便参数为恒等(仅另存当前图)也尊重意图。
                janus::uikit::publishSaveAsRequested(
                    m_ctx, m_edit, dlg->saveAsRequested());
            });
            return dlg;
        });
    }

    janus::core::ICoreContext*      m_ctx  = nullptr;
    janus::uikit::IImageEditUiService* m_edit = nullptr;
    janus::uikit::IEditOperationRegistry* m_registry = nullptr;
    color_adjust::ColorAdjustOperation m_op;
    janus::uikit::PluginDialogHost<ColorAdjustDialog> m_dialogHost;
};

}  // namespace

JANUS_PLUGIN_EXPORT(ColorAdjustPlugin)
