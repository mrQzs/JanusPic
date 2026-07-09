#include "MosaicEngine.h"
#include "MosaicDialog.h"

#include "janus/base/ConfigStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IImageEditUiService.h"

#include <QApplication>
#include <QDialog>
#include <QImage>
#include <QRect>
#include <QStringList>
#include <QUndoCommand>
#include <QUndoStack>

#include <utility>

namespace {

constexpr auto kStrengthKey = "plugins/mosaic/strength";

// 一次涂抹的撤销单元：保存前后整图（Tier 1 图幅内存可接受）。
class MosaicCommand final : public QUndoCommand {
public:
    MosaicCommand(janus::ui::IImageEditUiService* edit, QImage before, QImage after)
        : m_edit(edit), m_before(std::move(before)), m_after(std::move(after)) {
        setText(QStringLiteral("马赛克"));
    }
    void undo() override { if (m_edit) m_edit->applyImage(m_before); }
    void redo() override { if (m_edit) m_edit->applyImage(m_after); }

private:
    janus::ui::IImageEditUiService* m_edit;
    QImage m_before;
    QImage m_after;
};

class MosaicPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.mosaic");
        m.name      = QStringLiteral("Mosaic");
        m.version   = QStringLiteral("1.0.0");
        m.author    = QStringLiteral("JanusPic");
        m.license   = QStringLiteral("Apache-2.0");
        m.abi       = QStringLiteral("janus-plugin-2.1");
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

        // 矩形选区一次性应用三风格（规格 §P15）。
        registerStyle(QStringLiteral("com.janus.mosaic.pixel"),
                      QStringLiteral("马赛克：像素块（框选）"),
                      QStringLiteral("Ctrl+Alt+M"), mosaic::Style::PixelBlock);
        registerStyle(QStringLiteral("com.janus.mosaic.blur"),
                      QStringLiteral("马赛克：高斯模糊（框选）"), QString(),
                      mosaic::Style::GaussianBlur);
        registerStyle(QStringLiteral("com.janus.mosaic.black"),
                      QStringLiteral("马赛克：黑块（框选）"), QString(),
                      // 旧"黑块"快捷命令 = 纯色(默认黑)快速路径,
                      // 与工作台"纯色"口径统一(Codex review 中级项)。
                      mosaic::Style::SolidColor);
        // 马赛克工作台：多选区可视化打码（像素块/高斯/黑块 + 强度），一次合成应用。
        {
            janus::plugin::Command cmd;
            cmd.id      = QStringLiteral("com.janus.mosaic.workbench");
            cmd.title   = QStringLiteral("马赛克工作台...");
            cmd.anchor  = QStringLiteral("main_menu/plugins");
            cmd.trigger = [this]() { onMosaicWorkbench(); };
            if (m_ctx->commands()->registerCommand(cmd)) m_commandIds << cmd.id;
        }

        registerSimple(QStringLiteral("com.janus.mosaic.undo"),
                       QStringLiteral("撤销马赛克"), QStringLiteral("Ctrl+Alt+Shift+Z"),
                       [this]() { m_undo.undo(); });
        registerSimple(QStringLiteral("com.janus.mosaic.redo"),
                       QStringLiteral("重做马赛克"), QString(),
                       [this]() { m_undo.redo(); });

        // 文档切换/关闭后清空撤销栈（前后图属于旧文档）。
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
    int strength() const {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        const int v = cfg ? cfg->get(QString::fromLatin1(kStrengthKey), 12).toInt() : 12;
        return v > 0 ? v : 12;
    }

    void registerStyle(const QString& id, const QString& title,
                       const QString& shortcut, mosaic::Style style) {
        janus::plugin::Command cmd;
        cmd.id       = id;
        cmd.title    = title;
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = shortcut;
        cmd.trigger  = [this, style]() { beginMosaic(style); };
        if (m_ctx->commands()->registerCommand(cmd)) m_commandIds << id;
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

    // 打开马赛克工作台对话框；用户应用后把合成图作为一个撤销单元压栈。
    void onMosaicWorkbench() {
        if (!m_edit) return;
        const QImage before = m_edit->currentImage();
        if (before.isNull()) return;
        mosaic::MosaicDialog dlg(before, strength(), QApplication::activeWindow());
        m_edit->adoptEditorDialog(&dlg);   // 片2:可见期品红,exec 返回析构自动回青
        if (dlg.exec() != QDialog::Accepted) return;
        const QImage after = dlg.result();
        if (!after.isNull() && after != before)
            m_undo.push(new MosaicCommand(m_edit, before, after));
        // 片5 B3:无区域恒等(仅另存当前图)也尊重另存意图——调色同语义。
        if (dlg.saveAsRequested() && m_ctx && m_ctx->eventBus())
            m_ctx->eventBus()->publish(
                QString::fromUtf8(janus::core::topics::kSaveAsRequested));
    }

    void beginMosaic(mosaic::Style style) {
        if (!m_edit || m_edit->currentImage().isNull()) return;
        const int s = strength();
        m_edit->beginRegionSelection(0.0, [this, style, s](const QRect& rect) {
            if (!rect.isValid() || !m_edit) return;   // Esc 取消
            const QImage before = m_edit->currentImage();
            if (before.isNull()) return;
            QImage after = mosaic::applyRegion(before, rect, style, s);
            if (after.isNull() || after == before) return;
            m_undo.push(new MosaicCommand(m_edit, before, std::move(after)));
        });
    }

    janus::core::ICoreContext*      m_ctx  = nullptr;
    janus::ui::IImageEditUiService* m_edit = nullptr;
    QUndoStack                      m_undo;
    QStringList                     m_commandIds;
    QList<janus::plugin::IEventBus::SubscriptionId> m_subs;
};

}  // namespace

JANUS_PLUGIN_EXPORT(MosaicPlugin)
