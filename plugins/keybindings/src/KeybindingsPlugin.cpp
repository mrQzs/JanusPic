#include <QCoreApplication>
#include "KeybindingsDialog.h"
#include "KeybindingsStore.h"
#include "ShortcutUpdateDialog.h"
#include "janus/core/ICoreContext.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include "janus/uikit/PluginDialogHost.h"
#include <QDir>
#include <QStandardPaths>
#include <QTimer>
#include <memory>

namespace {

constexpr auto kManagerCommandId = "com.janus.keybindings.manager";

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
        if (!m_ctx->commands()->registerCommand(manager)) return false;
        // B11-T2:等所有插件装载完(事件循环开始后)再看升级有没有让新默认键撞上用户自定的键。
        // 只在正式程序里做:测试进程用的配置会残留,弹模态框会卡住测试。
        m_guard = std::make_unique<QObject>();
        if (QCoreApplication::applicationName() == QLatin1String("JanusPic"))
            QTimer::singleShot(0, m_guard.get(), [this] { checkDefaultsAfterUpdate(); });
        return true;
    }

    void deactivate() override { m_dialogHost.destroy(); }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kManagerCommandId));
        m_dialogHost.destroy();
        m_guard.reset();
        m_store.reset();
        m_ctx = nullptr;
    }

private:
    void checkDefaultsAfterUpdate() {
        if (!m_store || !m_ctx) return;
        const QString version = QCoreApplication::applicationVersion();
        const auto conflicts = m_store->defaultsConflicts();   // 第一次运行没有快照:不算冲突
        if (!conflicts.isEmpty()) {
            const QString old = m_store->defaultsSnapshotVersion();
            const QString backupName = QStringLiteral("shortcuts-%1.bak")
                                           .arg(old.isEmpty() ? QStringLiteral("previous") : old);
            const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
            QDir().mkpath(dir);
            m_store->exportJson(QDir(dir).filePath(backupName));
            ShortcutUpdateDialog dlg(conflicts, m_store.get(), m_ctx->commands(), version, backupName,
                                     janus::uikit::hostWindowParent(m_ctx));
            dlg.exec();
            dlg.applyChoices();   // 直接关窗 = 默认的「保留我的设置」
        }
        m_store->storeDefaultsSnapshot(version);
    }

    void onManager() {
        if (!m_store || !m_ctx) return;
        janus::uikit::PluginDialogHostOptions opts;
        opts.deleteOnClose = false;
        m_dialogHost.open(
            m_ctx, opts,
            [this](QWidget* parent) {
                auto* dlg = new KeybindingsDialog(m_store.get(), m_ctx->commands(), parent);
                dlg->reload();
                return dlg;
            },
            [](KeybindingsDialog& dlg) { dlg.reload(); });
    }

    janus::core::ICoreContext*        m_ctx = nullptr;
    std::unique_ptr<KeybindingsStore> m_store;
    std::unique_ptr<QObject>          m_guard;   // 启动检查的定时器挂在它上面,卸载时一起取消
    janus::uikit::PluginDialogHost<KeybindingsDialog> m_dialogHost;
};

}  // namespace

JANUS_PLUGIN_EXPORT(KeybindingsPlugin)
