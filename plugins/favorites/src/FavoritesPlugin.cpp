#include <QCoreApplication>
#include "FavoritesDialog.h"
#include "FavoritesStore.h"
#include "janus/base/ConfigStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IFavoritesService.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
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

// B1:IFavoritesService 实现——包装插件私有 FavoritesStore,宿主侧 UI
// (浏览器星标/幻灯片收藏)经 ServiceLocator 查询与切换;toggle 负责
// 广播 favorites.changed,与命令路径 onToggle 的语义一致。
class FavoritesService final : public janus::plugin::IFavoritesService {
public:
    FavoritesService(FavoritesStore* store, janus::core::ICoreContext* ctx)
        : m_store(store), m_ctx(ctx) {}

    bool contains(const QString& filePath) const override {
        return m_store && m_store->contains(filePath);
    }
    bool toggle(const QString& filePath) override {
        if (!m_store || filePath.isEmpty()) return false;
        const bool favorited = m_store->toggle(filePath);
        if (auto* bus = m_ctx ? m_ctx->eventBus() : nullptr) {
            QVariantMap payload;
            payload.insert(QStringLiteral("path"), filePath);
            payload.insert(QStringLiteral("favorited"), favorited);
            bus->publish(QString::fromLatin1(kChangedTopic), payload);
        }
        return favorited;
    }
    QStringList allPaths() const override {
        return m_store ? m_store->allPaths() : QStringList{};
    }

private:
    FavoritesStore*            m_store = nullptr;   // 插件拥有,生命周期同步
    janus::core::ICoreContext* m_ctx   = nullptr;
};

class FavoritesPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.favorites");
        m.name      = QStringLiteral("Favorites");
        m.version   = QStringLiteral("1.0.0");
        m.author    = QStringLiteral("JanusPic");
        m.license   = QStringLiteral("Apache-2.0");
        m.abi       = QStringLiteral("janus-plugin-2.2");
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

        m_service = std::make_unique<FavoritesService>(m_store.get(), m_ctx);

        janus::plugin::Command toggle;
        toggle.id       = QString::fromLatin1(kToggleCommandId);
        toggle.title    = qtTrId("收藏/取消收藏(&F)");
        toggle.anchor   = QStringLiteral("main_menu/file");
        toggle.shortcut = QStringLiteral("F");
        toggle.trigger  = [this]() { onToggle(); };
        if (!m_ctx->commands()->registerCommand(toggle)) return false;

        janus::plugin::Command panel;
        panel.id       = QString::fromLatin1(kPanelCommandId);
        panel.title    = qtTrId("收藏夹(&B)...");
        panel.anchor   = QStringLiteral("main_menu/file");
        panel.shortcut = QStringLiteral("Ctrl+Shift+B");
        panel.trigger  = [this]() { onPanel(); };
        if (!m_ctx->commands()->registerCommand(panel)) return false;

        // B1:注册收藏查询服务(IResizeService 同模式),宿主 UI 跨层取用;
        // 服务同时是插件内 toggle 的单一实现(落库+广播)。放在全部命令
        // 注册成功之后:任何前序失败路径不会给 ServiceLocator 留悬空指针
        // (PluginManager 对 initialize 失败不调 shutdown,Codex 审核中级项)。
        if (m_ctx->services())
            m_ctx->services()->registerService<janus::plugin::IFavoritesService>(
                m_service.get());
        return true;
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands()) {
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kToggleCommandId));
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kPanelCommandId));
        }
        if (m_ctx && m_ctx->services())
            m_ctx->services()->unregisterService<janus::plugin::IFavoritesService>();
        // 服务已注销:广播一次变化,让已开的浏览器窗口重查(得到空集)
        // 清掉残留星标(Codex 审核中级项)。
        if (m_ctx && m_ctx->eventBus())
            m_ctx->eventBus()->publish(QString::fromLatin1(kChangedTopic));
        // 同步销毁(勿 deleteLater):延迟删除晚于 unloadAll 的 DLL 卸载,残留
        // 对话框在宿主析构时会调用已卸载代码段的虚函数(偶发退崩根因,
        // FavoritesPluginUi 偶发 SIGSEGV:~MainWindow → deleteChildren → 悬空 vtable)。
        if (m_dialog) delete m_dialog;
        m_dialog = nullptr;
        m_service.reset();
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
        if (!doc || !doc->isOpen() || !m_service) return;
        // F21(工作流复审中):archive 模式当前是临时抽取页,收藏其临时路径会写进
        // 持久 favorites.db 成跨会话死收藏;压缩包内页暂不支持收藏。
        if (auto* nav = m_ctx->navigator(); nav && nav->isArchiveContext()) return;
        const QString path = doc->currentPath();
        if (path.isEmpty()) return;

        m_service->toggle(path);   // 落库 + 广播 favorites.changed(单一来源)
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

    janus::core::ICoreContext*        m_ctx = nullptr;
    std::unique_ptr<FavoritesStore>   m_store;
    std::unique_ptr<FavoritesService> m_service;   // B1:注册进 ServiceLocator
    QPointer<FavoritesDialog>         m_dialog;
};

}  // namespace

JANUS_PLUGIN_EXPORT(FavoritesPlugin)
