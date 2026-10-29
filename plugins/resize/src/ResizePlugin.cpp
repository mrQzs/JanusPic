#include <QCoreApplication>
#include "ResizeDialog.h"
#include "ResizeEngine.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/IResizeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IEditOperation.h"
#include "janus/ui/IImageEditUiService.h"
#include "ResizeOperation.h"
#include <QApplication>
#include <QFutureWatcher>
#include <QMessageBox>
#include <QImage>
#include <QMainWindow>
#include <QPointer>
#include <QThreadPool>
#include <QtConcurrentRun>
#include <memory>

namespace {

constexpr auto kResizeCommandId = "com.janus.resize.dialog";

QWidget* mainWindowParent() {
    if (QWidget* active = QApplication::activeWindow()) return active;
    const auto tops = QApplication::topLevelWidgets();
    for (QWidget* w : tops) {
        if (qobject_cast<QMainWindow*>(w)) return w;
    }
    return nullptr;
}

resize_engine::Algorithm toEngine(janus::plugin::IResizeService::Algorithm algo) {
    using A = janus::plugin::IResizeService::Algorithm;
    switch (algo) {
    case A::Nearest:  return resize_engine::Algorithm::Nearest;
    case A::Bilinear: return resize_engine::Algorithm::Bilinear;
    case A::Bicubic:  return resize_engine::Algorithm::Bicubic;
    case A::Lanczos:  return resize_engine::Algorithm::Lanczos;
    }
    return resize_engine::Algorithm::Bilinear;
}

// 跨插件缩放服务：薄包装 resize_engine，注册进 ServiceLocator。
class ResizeService final : public janus::plugin::IResizeService {
public:
    QImage resize(const QImage& src, const QSize& target,
                  Algorithm algo) const override {
        return resize_engine::resize(src, target, toEngine(algo));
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
        m_edit = m_ctx->services()->get<janus::ui::IImageEditUiService>();
        if (!m_edit) return false;
        m_pool.setMaxThreadCount(1);
        m_exportWorker = std::make_unique<resize_export::Worker>(&m_pool);

        m_service = std::make_unique<ResizeService>();
        m_ctx->services()->registerService<janus::plugin::IResizeService>(m_service.get());
        m_registry = m_ctx->services()->get<janus::ui::IEditOperationRegistry>();
        if (m_registry && !m_registry->registerOperation(&m_op)) m_registry = nullptr;

        janus::plugin::Command cmd;
        cmd.id       = QString::fromLatin1(kResizeCommandId);
        cmd.title    = qtTrId("调整尺寸(&R)...");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Alt+S");
        cmd.trigger  = [this]() { onResize(); };
        return m_ctx->commands()->registerCommand(cmd);
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kResizeCommandId));
        if (m_ctx && m_ctx->services())
            m_ctx->services()->unregisterService<janus::plugin::IResizeService>();
        if (m_registry) m_registry->unregisterOperation(m_op.id());
        m_registry = nullptr;
        // 同步销毁(勿 deleteLater):延迟删除晚于 unloadAll 的 DLL 卸载,残留
        // 对话框在宿主析构时会调用已卸载代码段的虚函数(偶发退崩)。先 hide 回青。
        for (const auto& dialog : m_dialogs) {
            if (dialog) { dialog->hide(); delete dialog; }
        }
        m_dialogs.clear();
        m_dialog = nullptr;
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
        const auto snapshot = m_edit->captureSnapshot();
        const QImage source = snapshot.image;
        if (source.isNull()) return;
        // 已隐藏的对话框是 accept/close 后等待 deleteLater 的尸体：丢弃重建。
        if (m_dialog && !m_dialog->isVisible()) {
            m_dialog->deleteLater();
            m_dialog = nullptr;
        }
        if (m_dialog) {   // 已开着：置前
            m_dialog->raise();
            m_dialog->activateWindow();
            return;
        }
        // 记录打开时的文档：accept 时校验未被切换，防止把 A 的缩放结果
        // 盖到 B 上（Codex review P2）。窗口模态再挡住用户层面的导航。
        // Keep the opening snapshot's ticket through the dialog lifetime.
        const QString openedFor = snapshot.path;
        const auto version = snapshot.version;
        m_dialog = new ResizeDialog(source, openedFor, mainWindowParent(), m_exportWorker.get());
        m_dialogs.removeIf([](const auto& dialog) { return dialog.isNull(); });
        m_dialogs.push_back(m_dialog);
        m_dialog->setAttribute(Qt::WA_DeleteOnClose, true);
        m_dialog->setWindowModality(Qt::WindowModal);
        // 片11b:「批量处理…」经命令注册表转发 batch 对话框;trigger 返回
        // false(插件未装载)时明确提示,不静默(Codex 片11b 中级项)。
        if (m_ctx->commands())
            m_dialog->setBatchLauncher([this]() {
                if (!m_ctx || !m_ctx->commands()) return;
                if (!m_ctx->commands()->trigger(
                        QStringLiteral("com.janus.batch.dialog")))
                    QMessageBox::information(
                        m_dialog, qtTrId("批量处理"),
                        qtTrId("批量处理插件不可用(未装载或已禁用)。"));
            });
        QObject::connect(m_dialog, &QDialog::accepted, m_dialog,
                         [this, source, version]() {
            if (!m_dialog || !m_edit || !m_ctx) return;
            if (!m_edit->isCurrent(version)) return;
            const QSize target = m_dialog->targetSize();
            const auto algorithm = m_dialog->algorithm();
            const int dpi = m_dialog->dpi();
            startResize(source, target, algorithm, dpi, version);
        });
        m_edit->adoptEditorDialog(m_dialog);   // 片2:可见期品红编辑态
        m_dialog->show();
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
            QImage out;
            try { out = watcher->future().takeResult(); } catch (...) {}
            if (m_watcher == watcher) m_watcher = nullptr;
            watcher->deleteLater();
            if (generation != m_jobGeneration || out.isNull() || !m_ctx || !m_edit)
                return;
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
    janus::ui::IImageEditUiService*  m_edit = nullptr;
    janus::ui::IEditOperationRegistry* m_registry = nullptr;
    resize_engine::ResizeOperation   m_op;   // B7-T4 可重调的调整尺寸
    std::unique_ptr<ResizeService>   m_service;
    QPointer<ResizeDialog>           m_dialog;
    QVector<QPointer<ResizeDialog>>  m_dialogs;
    QThreadPool                      m_pool;
    std::unique_ptr<resize_export::Worker> m_exportWorker;
    QFutureWatcher<QImage>*          m_watcher = nullptr;
    quint64                          m_jobGeneration = 0;
};

}  // namespace

JANUS_PLUGIN_EXPORT(ResizePlugin)
