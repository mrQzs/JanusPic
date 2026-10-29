#include <QCoreApplication>
#include "FilterDialog.h"
#include "FilterPresets.h"
#include "Lut3D.h"
#include "janus/base/ConfigStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IFilterService.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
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

// 应用 cube 文本（空=原图）到图，带强度。解析失败/空 cube 返回原图。
QImage applyCubeText(const QImage& src, const QString& cubeText, double strength) {
    if (cubeText.isEmpty() || src.isNull()) return src;
    filters::Lut3D lut;
    if (!lut.loadFromCubeText(cubeText)) return src;
    return lut.apply(src, strength);
}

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
        // 同步销毁(勿 deleteLater):延迟删除晚于 unloadAll 的 DLL 卸载,残留
        // 对话框在宿主析构时会调用已卸载代码段的虚函数(偶发退崩)。先 hide 回青。
        if (m_dialog) { m_dialog->hide(); delete m_dialog; }
        m_dialog = nullptr;
        m_service.reset();
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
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
        m_dialog = new FilterDialog(
            source, filters::builtinPresetNames(),
            [](const QString& name) { return filters::buildPresetCube(name); },
            [](const QImage& s, const QString& cube, double str) {
                return applyCubeText(s, cube, str);
            },
            mainWindowParent());
        m_dialog->setAttribute(Qt::WA_DeleteOnClose, true);
        m_dialog->setWindowModality(Qt::WindowModal);
        // P19 收藏持久化(ConfigStore,注入读写)。
        if (auto* cfg = m_ctx->config()) {
            QStringList favs = cfg->get(
                QStringLiteral("plugins/filters/favorites"), QStringList{})
                .toStringList();
            for (QString& name : favs)
                name = filters::presetNameFromStorage(name);
            m_dialog->setFavorites(favs, [this](const QStringList& names) {
                if (auto* c = m_ctx ? m_ctx->config() : nullptr) {
                    QStringList stored = names;
                    for (QString& name : stored)
                        name = filters::presetStorageKey(name);
                    c->set(QStringLiteral("plugins/filters/favorites"), stored);
                }
            });
        }
        QObject::connect(m_dialog, &QDialog::accepted, m_dialog,
                         [this, source, version]() {
            if (!m_dialog || !m_edit || !m_ctx) return;
            if (!m_edit->isCurrent(version)) return;
            const QString cube = m_dialog->selectedCube();
            const int grain = m_dialog->grain();
            const int vignette = m_dialog->vignette();
            const bool identity = cube.isEmpty() && grain <= 0 && vignette <= 0;
            if (!identity) {
                QImage out = cube.isEmpty()
                    ? source : applyCubeText(source, cube, m_dialog->strength());
                if (grain > 0 || vignette > 0)
                    out = filters::applyGrainVignette(out, grain, vignette);
                if (out.isNull() || (out != source && !m_edit->applyRaster(out, qtTrId("滤镜"), QString(), version))) return;
            }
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
};

}  // namespace

JANUS_PLUGIN_EXPORT(FiltersPlugin)
