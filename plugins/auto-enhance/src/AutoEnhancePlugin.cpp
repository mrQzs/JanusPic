#include <QCoreApplication>
#include "AutoEnhanceEngine.h"
#include "janus/base/FutureResult.h"
#include "janus/base/Logger.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IAutoEnhanceService.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IEditOperation.h"
#include "janus/uikit/IHostUiService.h"
#include "janus/uikit/IImageEditUiService.h"
#include <QImage>
#include <QFutureWatcher>
#include <QTimer>
#include <QStringList>
#include <QThreadPool>
#include <QtConcurrentRun>
#include <memory>

namespace {

// B6-09:把一键命令的结果交给主窗口画布顶部的反馈条(没有该入口时静默)。
void editFeedback(janus::core::ICoreContext* ctx, const char* kind, const QString& title,
                  const QString& detail = {}, const QString& commandId = {}) {
    if (!ctx || !ctx->services()) return;
    if (auto* host = ctx->services()->get<janus::uikit::IHostUiService>())
        host->showEditFeedback(QString::fromLatin1(kind), title, detail, commandId);
}

// 跨插件自动增强服务：薄包装 auto_enhance 引擎，注册进 ServiceLocator。
class AutoEnhanceService final : public janus::plugin::IAutoEnhanceService {
public:
    QImage enhance(const QImage& src, Strategy s) const override {
        return auto_enhance::enhance(src, s);
    }
    bool strategyAvailable(Strategy s) const override {
        return auto_enhance::strategyAvailable(s);
    }
};

// B7-T4:自动增强记成参数步骤(只有策略),改了前面的步骤时按新输入重算。
class AutoEnhanceOperation final : public janus::uikit::IEditOperation {
public:
    static QVariantMap toParams(auto_enhance::Strategy s) {
        return {{QStringLiteral("strategy"), strategyKey(s)}};
    }
    QString id() const override { return QStringLiteral("autoEnhance.strategy"); }
    int version() const override { return 1; }
    QString title() const override { return qtTrId("自动增强"); }
    QString titleFor(const QVariantMap& params) const override {
        switch (strategyOf(params)) {
        case auto_enhance::Strategy::GrayWorld: return qtTrId("自动白平衡（灰世界）");
        case auto_enhance::Strategy::Retinex:   return qtTrId("自动增强（Retinex）");
        case auto_enhance::Strategy::Clahe:     return qtTrId("自动增强（CLAHE）");
        }
        return title();
    }
    QString summarize(const QVariantMap&) const override { return {}; }
    QVariantMap upgrade(const QVariantMap& params, int fromVersion) const override {
        return fromVersion == version() ? params : QVariantMap{};
    }
    QImage apply(const QImage& input, const QVariantMap& params, const std::atomic_bool*) const override {
        return auto_enhance::enhance(input, strategyOf(params));
    }
    void edit(const QImage&, const QVariantMap&, QWidget*, std::function<void(const QVariantMap&)>) const override {}
    bool canEdit() const override { return false; }

private:
    // 记录里存字符串而不是枚举值:以后调整枚举顺序不会读错旧记录。
    static QString strategyKey(auto_enhance::Strategy s) {
        switch (s) {
        case auto_enhance::Strategy::GrayWorld: return QStringLiteral("grayWorld");
        case auto_enhance::Strategy::Retinex:   return QStringLiteral("retinex");
        case auto_enhance::Strategy::Clahe:     return QStringLiteral("clahe");
        }
        return QStringLiteral("grayWorld");
    }
    static auto_enhance::Strategy strategyOf(const QVariantMap& params) {
        const QString key = params.value(QStringLiteral("strategy")).toString();
        if (key == QLatin1String("retinex")) return auto_enhance::Strategy::Retinex;
        if (key == QLatin1String("clahe")) return auto_enhance::Strategy::Clahe;
        return auto_enhance::Strategy::GrayWorld;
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
        m_edit = m_ctx->services()->get<janus::uikit::IImageEditUiService>();
        if (!m_edit) return false;
        m_pool.setMaxThreadCount(1);

        m_service = std::make_unique<AutoEnhanceService>();
        m_ctx->services()->registerService<janus::plugin::IAutoEnhanceService>(m_service.get());
        m_registry = m_ctx->services()->get<janus::uikit::IEditOperationRegistry>();
        if (m_registry && !m_registry->registerOperation(&m_op)) m_registry = nullptr;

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
        if (m_registry) m_registry->unregisterOperation(m_op.id());
        m_registry = nullptr;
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
        cmd.trigger  = [this, strategy, title]() { applyStrategy(strategy, title); };
        if (m_ctx->commands()->registerCommand(cmd)) m_commandIds << id;
    }

    void applyStrategy(auto_enhance::Strategy strategy, const QString& title) {
        if (!m_edit || !m_ctx || m_watcher) return;
        auto* doc = m_ctx->document();
        if (!doc || !doc->isOpen()) return;
        const auto snapshot = m_edit->captureSnapshot();
        const QImage source = snapshot.image;
        if (source.isNull()) return;
        const auto version = snapshot.version;
        const quint64 generation = ++m_jobGeneration;

        auto* watcher = new QFutureWatcher<QImage>();
        m_watcher = watcher;
        // B6-09:超过 300ms 才显示「正在应用 …」(定时器挂在 watcher 上,完成即作废)。
        auto* busyTimer = new QTimer(watcher);
        busyTimer->setSingleShot(true);
        QObject::connect(busyTimer, &QTimer::timeout, watcher,
                         [this, title] { editFeedback(m_ctx, "busy", title); });
        busyTimer->start(300);
        QObject::connect(watcher, &QFutureWatcher<QImage>::finished, watcher,
                         [this, watcher, busyTimer, version, generation, title, strategy] {
            busyTimer->stop();
            auto future = watcher->future();
            auto outcome = janus::base::takeFutureResult(
                future, m_ctx ? m_ctx->logger() : nullptr,
                "janus.plugin.auto-enhance", title);
            if (m_watcher == watcher) m_watcher = nullptr;
            watcher->deleteLater();
            if (outcome.status == janus::base::FutureTakeOutcome<QImage>::Status::Canceled
                || generation != m_jobGeneration || !m_ctx || !m_edit) {
                editFeedback(m_ctx, "clear", QString());
                return;
            }
            if (outcome.status == janus::base::FutureTakeOutcome<QImage>::Status::Failed
                || !outcome.value || outcome.value->isNull()) {
                if (outcome.status == janus::base::FutureTakeOutcome<QImage>::Status::Ok) {
                    const QString msg = QStringLiteral("%1 produced null image").arg(title);
                    if (m_ctx->logger()) m_ctx->logger()->warn(QStringLiteral("janus.plugin.auto-enhance"), msg);
                    else qWarning("janus.plugin.auto-enhance: %s", qPrintable(msg));
                }
                editFeedback(m_ctx, "error", qtTrId("%1失败").arg(title), outcome.errorDetail);
                return;
            }
            const QImage out = std::move(*outcome.value);
            if (m_edit->applyOperation(m_op.id(), AutoEnhanceOperation::toParams(strategy), out, version))
                editFeedback(m_ctx, "applied", title);
            else editFeedback(m_ctx, "clear", QString());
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
    janus::uikit::IImageEditUiService*  m_edit = nullptr;
    std::unique_ptr<AutoEnhanceService> m_service;
    janus::uikit::IEditOperationRegistry* m_registry = nullptr;
    AutoEnhanceOperation             m_op;
    QStringList                      m_commandIds;
    QThreadPool                      m_pool;
    QFutureWatcher<QImage>*          m_watcher = nullptr;
    quint64                          m_jobGeneration = 0;
};

}  // namespace

JANUS_PLUGIN_EXPORT(AutoEnhancePlugin)
