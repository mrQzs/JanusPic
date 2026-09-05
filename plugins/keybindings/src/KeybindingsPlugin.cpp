#include <QCoreApplication>
#include "KeybindingsDialog.h"
#include "KeybindingsStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include <QApplication>
#include <QMainWindow>
#include <QPointer>
#include <memory>

namespace {

constexpr auto kManagerCommandId = "com.janus.keybindings.manager";

QWidget* mainWindowParent() {
    if (QWidget* active = QApplication::activeWindow()) return active;
    const auto tops = QApplication::topLevelWidgets();
    for (QWidget* w : tops) {
        if (qobject_cast<QMainWindow*>(w)) return w;
    }
    return nullptr;
}

class KeybindingsPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.keybindings");
        m.name      = QStringLiteral("Keybindings Manager");
        m.version   = QStringLiteral("1.0.0");
        m.author    = QStringLiteral("JanusPic");
        m.license   = QStringLiteral("Apache-2.0");
        m.abi       = QStringLiteral("janus-plugin-2.3");
        m.category  = QStringLiteral("experience");
        m.lazy      = false;
        m.load_mode = QStringLiteral("in-process");
        m.ui_anchors = {QStringLiteral("main_menu/plugins")};
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        m_ctx = ctx;
        if (!m_ctx || !m_ctx->commands() || !m_ctx->config()) return false;
        m_store = std::make_unique<KeybindingsStore>(
            m_ctx->config(), m_ctx->commands(), m_ctx->eventBus());

        janus::plugin::Command manager;
        manager.id       = QString::fromLatin1(kManagerCommandId);
        manager.title    = qtTrId("快捷键管理器(&K)...");
        manager.anchor   = QStringLiteral("main_menu/plugins");
        manager.shortcut = QStringLiteral("Ctrl+Alt+K");
        manager.trigger  = [this]() { onManager(); };
        return m_ctx->commands()->registerCommand(manager);
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kManagerCommandId));
        // 同步销毁(勿 deleteLater):延迟删除晚于 unloadAll 的 DLL 卸载,残留
        // 对话框在宿主析构时会调用已卸载代码段的虚函数(偶发退崩)。
        if (m_dialog) delete m_dialog;
        m_dialog = nullptr;
        m_store.reset();
        m_ctx = nullptr;
    }

private:
    void onManager() {
        if (!m_store || !m_ctx) return;
        if (!m_dialog) {
            m_dialog = new KeybindingsDialog(m_store.get(), m_ctx->commands(),
                                             mainWindowParent());
            m_dialog->setAttribute(Qt::WA_DeleteOnClose, false);
        }
        m_dialog->reload();
        m_dialog->show();
        m_dialog->raise();
        m_dialog->activateWindow();
    }

    janus::core::ICoreContext*        m_ctx = nullptr;
    std::unique_ptr<KeybindingsStore> m_store;
    QPointer<KeybindingsDialog>       m_dialog;
};

}  // namespace

JANUS_PLUGIN_EXPORT(KeybindingsPlugin)
