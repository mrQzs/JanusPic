#include <QCoreApplication>
#include "FilterDialog.h"
#include "FilterOperation.h"
#include "FilterPresets.h"
#include "janus/base/ConfigStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IFilterService.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IEditOperation.h"
#include "janus/ui/IImageEditUiService.h"
#include <QApplication>
#include <QHash>
#include <QImage>
#include <QMainWindow>
#include <QPointer>
#include <memory>

namespace {

constexpr auto kCommandId = "com.janus.filters.dialog";

QWidget* mainWindowParent() {
    if (QWidget* active = QApplication::activeWindow()) return active;
    const auto tops = QApplication::topLevelWidgets();
    for (QWidget* w : tops)
        if (qobject_cast<QMainWindow*>(w)) return w;
    return nullptr;
}

using filters::applyCubeText;

// 跨插件滤镜服务：内置预设走过程化 cube，自定义走 .cube 文本。
class FilterService final : public janus::plugin::IFilterService {
public:
    QStringList builtinFilters() const override { return filters::builtinPresetNames(); }

    QImage applyBuiltin(const QImage& src, const QString& name,
                        double strength) const override {
        const QString cube = filters::buildPresetCube(name);
        if (cube.isEmpty()) return src;
        return applyCubeText(src, cube, strength);
    }

    QImage applyCube(const QImage& src, const QString& cubeText,
                     double strength) const override {
        return applyCubeText(src, cubeText, strength);
    }
};

class FiltersPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.filters");
        m.name      = QStringLiteral("Filters");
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
        m_edit = m_ctx->services()->get<janus::ui::IImageEditUiService>();
        if (!m_edit) return false;

        m_service = std::make_unique<FilterService>();
        m_ctx->services()->registerService<janus::plugin::IFilterService>(m_service.get());
        m_op.setDialogFactory([this](const QImage& source, QWidget* parent) { return createDialog(source, parent); });
        m_registry = m_ctx->services()->get<janus::ui::IEditOperationRegistry>();
        if (m_registry && !m_registry->registerOperation(&m_op)) m_registry = nullptr;

        janus::plugin::Command cmd;
        cmd.id       = QString::fromLatin1(kCommandId);
        cmd.title    = qtTrId("滤镜库(&L)...");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Alt+F");
        cmd.trigger  = [this]() { onFilters(); };
        return m_ctx->commands()->registerCommand(cmd);
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kCommandId));
        if (m_ctx && m_ctx->services())
            m_ctx->services()->unregisterService<janus::plugin::IFilterService>();
        if (m_registry) m_registry->unregisterOperation(m_op.id());
        m_registry = nullptr;
        // 同步销毁(勿 deleteLater):延迟删除晚于 unloadAll 的 DLL 卸载,残留
        // 对话框在宿主析构时会调用已卸载代码段的虚函数(偶发退崩)。先 hide 回青。
        if (m_dialog) { m_dialog->hide(); delete m_dialog; }
        m_dialog = nullptr;
        m_service.reset();
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
    FilterDialog* createDialog(const QImage& source, QWidget* parent) {
        auto* dlg = new FilterDialog(
            source, filters::builtinPresetNames(),
            [](const QString& name) { return filters::buildPresetCube(name); },
            [](const QImage& s, const QString& cube, double str) {
                return applyCubeText(s, cube, str);
            },
            parent);
        // P19 收藏持久化(ConfigStore,注入读写)。
        if (auto* cfg = m_ctx ? m_ctx->config() : nullptr) {
            QStringList favs = cfg->get(
                QStringLiteral("plugins/filters/favorites"), QStringList{})
                .toStringList();
            for (QString& name : favs)
                name = filters::presetNameFromStorage(name);
            dlg->setFavorites(favs, [this](const QStringList& names) {
                if (auto* c = m_ctx ? m_ctx->config() : nullptr) {
                    QStringList stored = names;
                    for (QString& name : stored)
                        name = filters::presetStorageKey(name);
                    c->set(QStringLiteral("plugins/filters/favorites"), stored);
                }
            });
        }
        return dlg;
    }

    // 内置预设(或只有颗粒 / 暗角)记成可重调的一步;导入的 .cube 记像素步骤。
    bool applyLook(const QImage& source, const QString& cube, int grain, int vignette,
                   const janus::core::EditorVersion& version) {
        const QString preset = m_dialog->selectedPreset();
        if (cube.isEmpty() || !preset.isEmpty()) {
            const QVariantMap params = filters::FilterOperation::toParams(
                preset, qRound(m_dialog->strength() * 100), grain, vignette);
            const QImage out = m_op.apply(source, params, nullptr);
            return !out.isNull() && (out == source || m_edit->applyOperation(m_op.id(), params, out, version));
        }
        QImage out = applyCubeText(source, cube, m_dialog->strength());
        if (grain > 0 || vignette > 0) out = filters::applyGrainVignette(out, grain, vignette);
        return !out.isNull() && (out == source || m_edit->applyRaster(out, qtTrId("滤镜"), QString(), version));
    }

    void onFilters() {
        if (!m_edit || !m_ctx || !m_ctx->document()) return;
        const auto snapshot = m_edit->captureSnapshot();
        const QImage source = snapshot.image;
        if (source.isNull()) return;
        if (m_dialog && !m_dialog->isVisible()) {
            m_dialog->deleteLater();
            m_dialog = nullptr;
        }
        if (m_dialog) {
            m_dialog->raise();
            m_dialog->activateWindow();
            return;
        }
        // Keep the opening snapshot's ticket through the dialog lifetime.
        const auto version = snapshot.version;
        m_dialog = createDialog(source, mainWindowParent());
        m_dialog->setAttribute(Qt::WA_DeleteOnClose, true);
        m_dialog->setWindowModality(Qt::WindowModal);
        QObject::connect(m_dialog, &QDialog::accepted, m_dialog,
                         [this, source, version]() {
            if (!m_dialog || !m_edit || !m_ctx) return;
            if (!m_edit->isCurrent(version)) return;
            const QString cube = m_dialog->selectedCube();
            const int grain = m_dialog->grain();
            const int vignette = m_dialog->vignette();
            const bool identity = cube.isEmpty() && grain <= 0 && vignette <= 0;
            if (!identity && !applyLook(source, cube, grain, vignette, version)) return;
            // 片5 B3:恒等参数(仅另存当前图)也尊重另存意图——调色同语义。
            if (m_dialog->saveAsRequested() && m_ctx->eventBus())
                m_ctx->eventBus()->publish(
                    QString::fromUtf8(janus::core::topics::kSaveAsRequested),
                    {{QStringLiteral("editorVersion"),
                      QVariant::fromValue(m_edit->captureSnapshot().version)}});
        });
        m_edit->adoptEditorDialog(m_dialog);   // 片2:可见期品红编辑态
        m_dialog->show();
    }

    janus::core::ICoreContext*      m_ctx  = nullptr;
    janus::ui::IImageEditUiService* m_edit = nullptr;
    std::unique_ptr<FilterService>  m_service;
    QPointer<FilterDialog>          m_dialog;
    janus::ui::IEditOperationRegistry* m_registry = nullptr;
    filters::FilterOperation        m_op;   // B7-T4 可重调的滤镜
};

}  // namespace

JANUS_PLUGIN_EXPORT(FiltersPlugin)
