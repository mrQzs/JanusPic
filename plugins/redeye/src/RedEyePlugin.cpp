#include "RedEyeEngine.h"

#include "janus/base/ConfigStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IImageEditUiService.h"

#include <QImage>
#include <QRect>
#include <QStringList>
#include <QUndoCommand>
#include <QUndoStack>

#include <algorithm>
#include <utility>

namespace {

// 一次红眼修正的撤销单元（前后整图快照）。
class RedEyeCommand final : public QUndoCommand {
public:
    RedEyeCommand(janus::ui::IImageEditUiService* edit, QImage before, QImage after)
        : m_edit(edit), m_before(std::move(before)), m_after(std::move(after)) {
        setText(QStringLiteral("红眼消除"));
    }
    void undo() override { if (m_edit) m_edit->applyImage(m_before); }
    void redo() override { if (m_edit) m_edit->applyImage(m_after); }

private:
    janus::ui::IImageEditUiService* m_edit;
    QImage m_before;
    QImage m_after;
};

class RedEyePlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.redeye");
        m.name      = QStringLiteral("Red-Eye Removal");
        m.version   = QStringLiteral("1.0.0");
        m.author    = QStringLiteral("JanusPic");
        m.license   = QStringLiteral("Apache-2.0");
        m.abi       = QStringLiteral("janus-plugin-1.x");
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

        registerSimple(QStringLiteral("com.janus.redeye.fix"),
                       QStringLiteral("红眼消除（框选眼睛）"),
                       QStringLiteral("Ctrl+Alt+E"), [this]() { beginFix(); });
        registerSimple(QStringLiteral("com.janus.redeye.undo"),
                       QStringLiteral("撤销红眼消除"), QString(),
                       [this]() { m_undo.undo(); });
        registerSimple(QStringLiteral("com.janus.redeye.redo"),
                       QStringLiteral("重做红眼消除"), QString(),
                       [this]() { m_undo.redo(); });

        if (auto* bus = m_ctx->eventBus()) {
            const auto clear = [this](const QVariantMap&) { m_undo.clear(); };
            m_subs << bus->subscribe(
                QString::fromUtf8(janus::core::topics::kDocumentOpened), clear);
            m_subs << bus->subscribe(
                QString::fromUtf8(janus::core::topics::kDocumentClosed), clear);
        }
        return !m_commandIds.isEmpty();
    }

    void shutdown() override {
        if (m_ctx && m_ctx->eventBus())
            for (auto id : std::as_const(m_subs)) m_ctx->eventBus()->unsubscribe(id);
        m_subs.clear();
        if (m_ctx && m_ctx->commands())
            for (const QString& id : std::as_const(m_commandIds))
                m_ctx->commands()->unregisterCommand(id);
        m_commandIds.clear();
        m_undo.clear();
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
    int strengthPercent() const {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        const int v = cfg ? cfg->get(QStringLiteral("plugins/redeye/strength"), 100).toInt() : 100;
        return std::clamp(v, 0, 100);
    }

    void registerSimple(const QString& id, const QString& title,
                        const QString& shortcut, std::function<void()> fn) {
        janus::plugin::Command cmd;
        cmd.id       = id;
        cmd.title    = title;
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = shortcut;
        cmd.trigger  = std::move(fn);
        if (m_ctx->commands()->registerCommand(cmd)) m_commandIds << id;
    }

    void beginFix() {
        if (!m_edit || m_edit->currentImage().isNull()) return;
        m_edit->beginRegionSelection(0.0, [this](const QRect& rect) {
            if (!rect.isValid()) return;   // Esc 取消
            const QImage before = m_edit->currentImage();
            if (before.isNull()) return;
            // 框选区域的内切圆为红眼范围。
            const QPoint center = rect.center();
            const int radius = std::max(1, std::min(rect.width(), rect.height()) / 2);
            QImage after = redeye::correct(before, center, radius,
                                           strengthPercent() / 100.0);
            if (after.isNull() || after == before) return;   // 无红眼可改
            m_undo.push(new RedEyeCommand(m_edit, before, std::move(after)));
        });
    }

    janus::core::ICoreContext*      m_ctx  = nullptr;
    janus::ui::IImageEditUiService* m_edit = nullptr;
    QUndoStack                      m_undo;
    QStringList                     m_commandIds;
    QList<janus::plugin::IEventBus::SubscriptionId> m_subs;
};

}  // namespace

JANUS_PLUGIN_EXPORT(RedEyePlugin)
