#include "FavoritesDialog.h"
#include "FavoritesStore.h"

#include "janus/base/ConfigStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IPlugin.h"

#include <QApplication>
#include <QMainWindow>
#include <QPointer>
#include <QStandardPaths>
#include <QString>
#include <QVariantMap>

#include <memory>

namespace {

constexpr auto kToggleCommandId = "com.janus.favorites.toggle";
constexpr auto kPanelCommandId  = "com.janus.favorites.panel";
constexpr auto kChangedTopic    = "favorites.changed";

// 收藏夹面板的父窗口：优先活动窗口，退而求其次取首个顶层 QMainWindow。
QWidget* mainWindowParent() {
    if (QWidget* active = QApplication::activeWindow()) return active;
    const auto tops = QApplication::topLevelWidgets();
    for (QWidget* w : tops) {
        if (qobject_cast<QMainWindow*>(w)) return w;
    }
    return nullptr;
}

class FavoritesPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.favorites");
        m.name      = QStringLiteral("Favorites");
        m.version   = QStringLiteral("1.0.0");
        m.author    = QStringLiteral("JanusPic");
        m.license   = QStringLiteral("Apache-2.0");
        m.abi       = QStringLiteral("janus-plugin-1.x");
        m.category  = QStringLiteral("experience");
        m.lazy      = false;
        m.load_mode = QStringLiteral("in-process");
        m.ui_anchors = {QStringLiteral("main_menu/file")};
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        m_ctx = ctx;
        if (!m_ctx || !m_ctx->commands() || !m_ctx->document()) return false;

        m_store = std::make_unique<FavoritesStore>(dbPath());
        if (!m_store->isValid()) return false;

        janus::plugin::Command toggle;
        toggle.id       = QString::fromLatin1(kToggleCommandId);
        toggle.title    = QStringLiteral("收藏/取消收藏(&F)");
        toggle.anchor   = QStringLiteral("main_menu/file");
        toggle.shortcut = QStringLiteral("F");
        toggle.trigger  = [this]() { onToggle(); };
        if (!m_ctx->commands()->registerCommand(toggle)) return false;

        janus::plugin::Command panel;
        panel.id       = QString::fromLatin1(kPanelCommandId);
        panel.title    = QStringLiteral("收藏夹(&B)...");
        panel.anchor   = QStringLiteral("main_menu/file");
        panel.shortcut = QStringLiteral("Ctrl+Shift+B");
        panel.trigger  = [this]() { onPanel(); };
        if (!m_ctx->commands()->registerCommand(panel)) return false;
        return true;
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands()) {
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kToggleCommandId));
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kPanelCommandId));
        }
        if (m_dialog) m_dialog->deleteLater();
        m_dialog = nullptr;
        m_store.reset();
        m_ctx = nullptr;
    }

private:
    QString dbPath() const {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        const QString override = cfg
            ? cfg->get(QStringLiteral("plugins/favorites/dbPath"), QString{}).toString()
            : QString{};
        if (!override.isEmpty()) return override;
        return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
               + QStringLiteral("/favorites.db");
    }

    void onToggle() {
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        if (!doc || !doc->isOpen() || !m_store) return;
        const QString path = doc->currentPath();
        if (path.isEmpty()) return;

        const bool favorited = m_store->toggle(path);
        if (auto* bus = m_ctx->eventBus()) {
            QVariantMap payload;
            payload.insert(QStringLiteral("path"), path);
            payload.insert(QStringLiteral("favorited"), favorited);
            bus->publish(QString::fromLatin1(kChangedTopic), payload);
        }
        if (m_dialog) m_dialog->reload();
    }

    void onPanel() {
        if (!m_store) return;
        if (!m_dialog) {
            m_dialog = new FavoritesDialog(m_store.get(), m_ctx, mainWindowParent());
            m_dialog->setAttribute(Qt::WA_DeleteOnClose, false);
        }
        m_dialog->reload();
        m_dialog->show();
        m_dialog->raise();
        m_dialog->activateWindow();
    }

    janus::core::ICoreContext*      m_ctx = nullptr;
    std::unique_ptr<FavoritesStore> m_store;
    QPointer<FavoritesDialog>       m_dialog;
};

}  // namespace

JANUS_PLUGIN_EXPORT(FavoritesPlugin)
