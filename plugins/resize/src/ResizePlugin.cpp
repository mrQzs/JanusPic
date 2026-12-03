#include <QCoreApplication>
#include "ResizeDialog.h"
#include "ResizeEngine.h"
#include "janus/base/FutureResult.h"
#include "janus/base/Logger.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/IResizeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IEditOperation.h"
#include "janus/uikit/IHostUiService.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/PluginDialogHost.h"
#include "ResizeOperation.h"
#include <QFutureWatcher>
#include <QMessageBox>
#include <QImage>
#include <QThreadPool>
#include <QtConcurrentRun>
#include <memory>

namespace {

constexpr auto kResizeCommandId = "com.janus.resize.dialog";

void editFeedback(janus::core::ICoreContext* ctx, const char* kind, const QString& title,
                  const QString& detail = {}, const QString& commandId = {}) {
    if (!ctx || !ctx->services()) return;
    if (auto* host = ctx->services()->get<janus::uikit::IHostUiService>())
        host->showEditFeedback(QString::fromLatin1(kind), title, detail, commandId);
}

// 跨插件缩放服务：薄包装 resize_engine，注册进 ServiceLocator。
class ResizeService final : public janus::plugin::IResizeService {
public:
    QImage resize(const QImage& src, const QSize& target,
                  Algorithm algo) const override {
        return resize_engine::resize(src, target, algo);
    }
};

class ResizePlugin final : public janus::plugin::IPlugin {
public:
    ~ResizePlugin() override { stopAsync(); }

    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.resize");
        m.name      = QStringLiteral("Resize");
        m.version   = QStringLiteral("1.0.0");
        m.author    = QStringLiteral("JanusPic");
        m.license   = QStringLiteral("GPL-3.0-or-later");
        m.third_party = {QStringLiteral("Snow Image Viewer EncodedArtifact (GPL-3.0-or-later)")};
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
        m_exportWorker = std::make_unique<resize_export::Worker>(&m_pool);

        m_service = std::make_unique<ResizeService>();
        m_ctx->services()->registerService<janus::plugin::IResizeService>(m_service.get());
        m_registry = m_ctx->services()->get<janus::uikit::IEditOperationRegistry>();
        if (m_registry && !m_registry->registerOperation(&m_op)) m_registry = nullptr;

        janus::plugin::Command cmd;
        cmd.id       = QString::fromLatin1(kResizeCommandId);
        cmd.title    = qtTrId("调整尺寸(&R)...");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Alt+S");
        cmd.trigger  = [this]() { onResize(); };
        return m_ctx->commands()->registerCommand(cmd);
    }

    void deactivate() override {
        m_dialogHost.destroy();
        if (m_exportWorker) m_exportWorker->cancelAndWait();
        stopAsync();
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kResizeCommandId));
        if (m_ctx && m_ctx->services())
            m_ctx->services()->unregisterService<janus::plugin::IResizeService>();
        if (m_registry) m_registry->unregisterOperation(m_op.id());
        m_registry = nullptr;
        m_dialogHost.destroy();
        if (m_exportWorker) m_exportWorker->cancelAndWait();
        stopAsync();
        m_exportWorker.reset();
        m_service.reset();
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
    void onResize() {
        if (!m_edit || !m_ctx || !m_ctx->document()) return;
        const janus::uikit::PluginDialogHostOptions opts{
            true, true, false, Qt::WindowModal};
        if (m_dialogHost.raiseIfOpen(opts)) return;

        const auto snapshot = m_edit->captureSnapshot();
        const QImage source = snapshot.image;
        if (source.isNull()) return;
        // 记录打开时的文档：accept 时校验未被切换，防止把 A 的缩放结果
        // 盖到 B 上（Codex review P2）。窗口模态再挡住用户层面的导航。
        // Keep the opening snapshot's ticket through the dialog lifetime.
        const QString openedFor = snapshot.path;
        const auto version = snapshot.version;
        m_dialogHost.open(m_ctx, opts, [this, source, openedFor, version](QWidget* parent) {
            auto* dlg = new ResizeDialog(source, openedFor, parent, m_exportWorker.get());
            // 片11b:「批量处理…」经命令注册表转发 batch 对话框;trigger 返回
            // false(插件未装载)时明确提示,不静默(Codex 片11b 中级项)。
            if (m_ctx->commands())
                dlg->setBatchLauncher([this, dlg]() {
                    if (!m_ctx || !m_ctx->commands()) return;
                    if (!m_ctx->commands()->trigger(
                            QStringLiteral("com.janus.batch.dialog")))
                        QMessageBox::information(
                            dlg, qtTrId("批量处理"),
                            qtTrId("批量处理插件不可用(未装载或已禁用)。"));
                });
            QObject::connect(dlg, &QDialog::accepted, dlg,
                             [this, dlg, source, version]() {
                if (!m_edit || !m_ctx) return;
                if (!m_edit->isCurrent(version)) return;
                const QSize target = dlg->targetSize();
                const auto algorithm = dlg->algorithm();
                const int dpi = dlg->dpi();
                startResize(source, target, algorithm, dpi, version);
            });
            return dlg;
        });
    }

    void startResize(const QImage& source, const QSize& target,
                     resize_engine::Algorithm algorithm, int dpi,
                     const janus::core::EditorVersion& version) {
        if (m_watcher || !m_ctx || !m_edit || target.isEmpty()) return;
        const quint64 generation = ++m_jobGeneration;
        auto* watcher = new QFutureWatcher<QImage>(m_exportWorker.get());
        m_watcher = watcher;
        const QVariantMap params = resize_engine::ResizeOperation::toParams(target, algorithm, dpi, source.size());
        QObject::connect(watcher, &QFutureWatcher<QImage>::finished, watcher,
                         [this, watcher, version, generation, params] {
            auto future = watcher->future();
            auto outcome = janus::base::takeFutureResult(
                future, m_ctx ? m_ctx->logger() : nullptr,
                "janus.plugin.resize", qtTrId("调整尺寸"));
            if (m_watcher == watcher) m_watcher = nullptr;
            watcher->deleteLater();
            if (outcome.status == janus::base::FutureTakeOutcome<QImage>::Status::Canceled
                || generation != m_jobGeneration || !m_ctx || !m_edit) {
                return;
            }
            if (outcome.status == janus::base::FutureTakeOutcome<QImage>::Status::Failed
                || !outcome.value || outcome.value->isNull()) {
                if (outcome.status == janus::base::FutureTakeOutcome<QImage>::Status::Ok) {
                    const QString msg = QStringLiteral("Resize produced null image");
                    if (m_ctx->logger()) m_ctx->logger()->warn(QStringLiteral("janus.plugin.resize"), msg);
                    else qWarning("janus.plugin.resize: %s", qPrintable(msg));
                }
                editFeedback(m_ctx, "error", qtTrId("调整尺寸失败"), outcome.errorDetail);
                return;
            }
            const QImage out = std::move(*outcome.value);
            m_edit->applyOperation(m_op.id(), params, out, version);
        });
        // B7-T4:经操作本身算图,与重开后按记录重算走同一条路。
        const resize_engine::ResizeOperation* op = &m_op;
        watcher->setFuture(QtConcurrent::run(
            &m_pool, [source, params, op] {
                janus::base::HeavyWorkPermit permit;
                return op->apply(source, params, nullptr);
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
    janus::uikit::IEditOperationRegistry* m_registry = nullptr;
    resize_engine::ResizeOperation   m_op;   // B7-T4 可重调的调整尺寸
    std::unique_ptr<ResizeService>   m_service;
    QThreadPool                      m_pool;
    std::unique_ptr<resize_export::Worker> m_exportWorker;
    janus::uikit::PluginDialogHost<ResizeDialog> m_dialogHost;
    QFutureWatcher<QImage>*          m_watcher = nullptr;
    quint64                          m_jobGeneration = 0;
};

}  // namespace

JANUS_PLUGIN_EXPORT(ResizePlugin)
