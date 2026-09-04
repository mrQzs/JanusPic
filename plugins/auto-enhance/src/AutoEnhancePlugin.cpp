#include <QCoreApplication>
#include "AutoEnhanceEngine.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IAutoEnhanceService.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IImageEditUiService.h"
#include <QImage>
#include <QFutureWatcher>
#include <QStringList>
#include <QThreadPool>
#include <QtConcurrentRun>
#include <memory>

namespace {

auto_enhance::Strategy toEngine(janus::plugin::IAutoEnhanceService::Strategy s) {
    using S = janus::plugin::IAutoEnhanceService::Strategy;
    switch (s) {
    case S::GrayWorld: return auto_enhance::Strategy::GrayWorld;
    case S::Retinex:   return auto_enhance::Strategy::Retinex;
    case S::Clahe:     return auto_enhance::Strategy::Clahe;
    }
    return auto_enhance::Strategy::GrayWorld;
}

// 跨插件自动增强服务：薄包装 auto_enhance 引擎，注册进 ServiceLocator。
class AutoEnhanceService final : public janus::plugin::IAutoEnhanceService {
public:
    QImage enhance(const QImage& src, Strategy s) const override {
        return auto_enhance::enhance(src, toEngine(s));
    }
    bool strategyAvailable(Strategy s) const override {
        return auto_enhance::strategyAvailable(toEngine(s));
    }
};

class AutoEnhancePlugin final : public janus::plugin::IPlugin {
public:
    ~AutoEnhancePlugin() override { stopAsync(); }

    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.auto-enhance");
        m.name      = QStringLiteral("Auto Enhance");
        m.version   = QStringLiteral("1.0.0");
        m.author    = QStringLiteral("JanusPic");
        m.license   = QStringLiteral("Apache-2.0");
        m.abi       = QStringLiteral("janus-plugin-2.2");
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
        m_pool.setMaxThreadCount(1);

        m_service = std::make_unique<AutoEnhanceService>();
        m_ctx->services()->registerService<janus::plugin::IAutoEnhanceService>(m_service.get());

        // 仅注册本构建可用的策略命令（无 OpenCV 时只剩灰世界）。
        registerStrategy(QStringLiteral("com.janus.auto-enhance.gray-world"),
                         qtTrId("自动白平衡（灰世界）"),
                         QStringLiteral("Ctrl+Alt+W"),
                         auto_enhance::Strategy::GrayWorld);
        registerStrategy(QStringLiteral("com.janus.auto-enhance.retinex"),
                         qtTrId("自动增强（Retinex）"), QString(),
                         auto_enhance::Strategy::Retinex);
        registerStrategy(QStringLiteral("com.janus.auto-enhance.clahe"),
                         qtTrId("自动增强（CLAHE）"), QString(),
                         auto_enhance::Strategy::Clahe);
        return !m_commandIds.isEmpty();
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands()) {
            for (const QString& id : std::as_const(m_commandIds))
                m_ctx->commands()->unregisterCommand(id);
        }
        m_commandIds.clear();
        stopAsync();
        if (m_ctx && m_ctx->services())
            m_ctx->services()->unregisterService<janus::plugin::IAutoEnhanceService>();
        m_service.reset();
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
    void registerStrategy(const QString& id, const QString& title,
                          const QString& shortcut, auto_enhance::Strategy strategy) {
        if (!auto_enhance::strategyAvailable(strategy)) return;
        janus::plugin::Command cmd;
        cmd.id       = id;
        cmd.title    = title;
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = shortcut;
        cmd.trigger  = [this, strategy]() { applyStrategy(strategy); };
        if (m_ctx->commands()->registerCommand(cmd)) m_commandIds << id;
    }

    void applyStrategy(auto_enhance::Strategy strategy) {
        if (!m_edit || !m_ctx || m_watcher) return;
        auto* doc = m_ctx->document();
        if (!doc || !doc->isOpen()) return;
        const QImage source = m_edit->currentImage();
        if (source.isNull()) return;
        const QString path = doc->currentPath();
        const int page = doc->currentPage();
        const qint64 sourceKey = source.cacheKey();
        const quint64 generation = ++m_jobGeneration;

        auto* watcher = new QFutureWatcher<QImage>();
        m_watcher = watcher;
        QObject::connect(watcher, &QFutureWatcher<QImage>::finished, watcher,
                         [this, watcher, path, page, sourceKey, generation] {
            QImage out;
            try { out = watcher->future().takeResult(); } catch (...) {}
            if (m_watcher == watcher) m_watcher = nullptr;
            watcher->deleteLater();
            if (generation != m_jobGeneration || out.isNull() || !m_ctx || !m_edit)
                return;
            auto* currentDoc = m_ctx->document();
            if (!currentDoc || !currentDoc->isOpen() ||
                currentDoc->currentPath() != path ||
                currentDoc->currentPage() != page ||
                m_edit->currentImage().cacheKey() != sourceKey)
                return;
            m_edit->applyImage(out);
        });
        watcher->setFuture(QtConcurrent::run(&m_pool, [source, strategy] {
            janus::base::HeavyWorkPermit permit;
            return auto_enhance::enhance(source, strategy);
        }));
    }

    void stopAsync() noexcept {
        ++m_jobGeneration;
        if (m_watcher) {
            QObject::disconnect(m_watcher, nullptr, nullptr, nullptr);
            m_watcher->cancel();
            m_watcher->waitForFinished();
            delete m_watcher;
            m_watcher = nullptr;
        }
        m_pool.clear();
        m_pool.waitForDone();
    }

    janus::core::ICoreContext*       m_ctx  = nullptr;
    janus::ui::IImageEditUiService*  m_edit = nullptr;
    std::unique_ptr<AutoEnhanceService> m_service;
    QStringList                      m_commandIds;
    QThreadPool                      m_pool;
    QFutureWatcher<QImage>*          m_watcher = nullptr;
    quint64                          m_jobGeneration = 0;
};

}  // namespace

JANUS_PLUGIN_EXPORT(AutoEnhancePlugin)
