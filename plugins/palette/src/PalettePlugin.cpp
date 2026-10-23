#include <QCoreApplication>
#include "PaletteDialog.h"
#include "janus/core/IDocumentSession.h"
#include <QFileInfo>
#include "janus/core/ICoreContext.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IImageEditUiService.h"
#include <QApplication>
#include <QImage>
#include <QMainWindow>
#include <QMessageBox>
#include <QPointer>

namespace {

constexpr auto kCommandId = "com.janus.palette.extract";

QWidget* mainWindowParent() {
    if (QWidget* active = QApplication::activeWindow()) return active;
    for (QWidget* w : QApplication::topLevelWidgets())
        if (qobject_cast<QMainWindow*>(w)) return w;
    return nullptr;
}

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
        m_edit = m_ctx->services()->get<janus::ui::IImageEditUiService>();
        if (!m_edit) return false;

        janus::plugin::Command cmd;
        cmd.id       = QString::fromLatin1(kCommandId);
        cmd.title    = qtTrId("调色板提取…");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Alt+P");
        cmd.trigger  = [this]() { onExtract(); };
        return m_ctx->commands()->registerCommand(cmd);
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kCommandId));
        // 同步销毁(勿 deleteLater):延迟删除晚于 DLL 卸载会调已卸载代码段(退崩)。
        if (m_dialog) { m_dialog->hide(); delete m_dialog; }
        m_dialog = nullptr;
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
    void onExtract() {
        if (!m_edit) return;
        const QImage source = m_edit->currentImage();
        if (source.isNull()) {   // 未开图:轻量提示,避免点了没反馈(Codex 复核低 1)
            QMessageBox::information(mainWindowParent(), qtTrId("调色板提取"),
                                     qtTrId("请先打开一张图片。"));
            return;
        }
        // 已关闭的旧对话框是待删尸体:丢弃重建。
        if (m_dialog && !m_dialog->isVisible()) {
            m_dialog->deleteLater();
            m_dialog = nullptr;
        }
        if (m_dialog) {
            m_dialog->raise();
            m_dialog->activateWindow();
            return;
        }
        const QString path = m_ctx->document() ? m_ctx->document()->currentPath() : QString();
        m_dialog = new PaletteDialog(source, mainWindowParent(), QFileInfo(path).fileName());
        m_dialog->setAttribute(Qt::WA_DeleteOnClose, true);
        m_edit->adoptEditorDialog(m_dialog);   // 可见期编辑态主题(品红)
        m_dialog->show();
    }

    janus::core::ICoreContext*      m_ctx  = nullptr;
    janus::ui::IImageEditUiService* m_edit = nullptr;
    QPointer<PaletteDialog>         m_dialog;
};

}  // namespace

JANUS_PLUGIN_EXPORT(PalettePlugin)
