#include "MattingDialog.h"
#include "janus/plugin/EventBus.h"
#include "MattingEngine.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IMattingService.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IImageEditUiService.h"

#include <QApplication>
#include <QCoreApplication>
#include <QImage>
#include <QMainWindow>
#include <QPointer>

#include <memory>
#include <utility>

namespace {

constexpr auto kCommandId = "com.janus.ai-matting.remove-background";

QWidget* mainWindowParent() {
    if (QWidget* active = QApplication::activeWindow()) return active;
    for (QWidget* widget : QApplication::topLevelWidgets())
        if (qobject_cast<QMainWindow*>(widget)) return widget;
    return nullptr;
}

class MattingService final : public janus::plugin::IMattingService {
public:
    QImage apply(const QImage& source, const Options& options,
                 const std::atomic_bool* cancel) const override {
        // Enforce the global budget at the public service boundary. The permit
        // is thread-locally reentrant, so dialog/batch callers that already own
        // one neither consume another slot nor deadlock.
        janus::base::HeavyWorkPermit permit;
        return matting::apply(source, options, cancel);
    }
};

class MattingPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata metadata;
        metadata.id = QStringLiteral("com.janus.ai-matting");
        metadata.name = QStringLiteral("Background Removal");
        metadata.version = QStringLiteral("1.1.0");
        metadata.author = QStringLiteral("JanusPic");
        metadata.license = QStringLiteral("Apache-2.0");
        metadata.abi = QStringLiteral("janus-plugin-2.3");
        metadata.category = QStringLiteral("edit");
        metadata.tier = 7;
        metadata.lazy = false;
        metadata.load_mode = QStringLiteral("in-process");
        metadata.ui_anchors = {QStringLiteral("main_menu/plugins")};
        metadata.third_party = {QStringLiteral("ONNX Runtime (optional)"),
            QStringLiteral("BiRefNet Lite (optional)"), QStringLiteral("MODNet (optional)"),
            QStringLiteral("miniz")};
        metadata.permissions = {QStringLiteral("current-image-read"),
            QStringLiteral("model-download"), QStringLiteral("model-storage"),
            QStringLiteral("child-process")};
        return metadata;
    }

    bool initialize(janus::core::ICoreContext* context) override {
        m_context = context;
        if (!m_context || !m_context->commands() || !m_context->services())
            return false;
        m_edit = m_context->services()->get<janus::ui::IImageEditUiService>();
        if (!m_edit) return false;

        m_service = std::make_unique<MattingService>();
        m_context->services()->registerService<janus::plugin::IMattingService>(
            m_service.get());

        janus::plugin::Command command;
        command.id = QString::fromLatin1(kCommandId);
        command.title = qtTrId("抠图 / 移除背景…");
        command.anchor = QStringLiteral("main_menu/plugins");
        command.trigger = [this]() { openDialog(); };
        if (!m_context->commands()->registerCommand(std::move(command))) {
            m_context->services()->unregisterService<
                janus::plugin::IMattingService>();
            m_service.reset();
            return false;
        }
        return true;
    }

    void shutdown() override {
        if (m_context && m_context->commands())
            m_context->commands()->unregisterCommand(QString::fromLatin1(kCommandId));
        // 对话框析构会合作取消并排空私有线程池；必须在 DLL 卸载前同步完成。
        if (m_dialog) {
            m_dialog->hide();
            delete m_dialog;
        }
        m_dialog = nullptr;
        if (m_context && m_context->services())
            m_context->services()->unregisterService<
                janus::plugin::IMattingService>();
        m_service.reset();
        m_edit = nullptr;
        m_context = nullptr;
    }

private:
    void openDialog() {
        if (!m_context || !m_edit || !m_context->document()) return;
        const auto snapshot = m_edit->captureSnapshot();
        const QImage source = snapshot.image;
        if (source.isNull()) return;
        if (m_dialog && !m_dialog->isVisible()) {
            delete m_dialog;
            m_dialog = nullptr;
        }
        if (m_dialog) {
            m_dialog->raise();
            m_dialog->activateWindow();
            return;
        }

        const auto version = snapshot.version;
        m_dialog = new matting::MattingDialog(source, mainWindowParent());
        m_dialog->setAttribute(Qt::WA_DeleteOnClose, true);
        m_dialog->setWindowModality(Qt::WindowModal);
        QObject::connect(m_dialog, &QDialog::accepted, m_dialog,
                         [this, version] {
            if (!m_dialog || !m_context || !m_edit) return;
            const QImage result = m_dialog->resultImage();
            if (result.isNull() || !m_edit->applyRaster(result, qtTrId("抠图 / 移除背景"), QString(), version)) return;
            // B7-01「应用并另存为…」:抠图结果应用成功后再进入另存为。
            if (m_dialog->saveAsRequested() && m_context->eventBus())
                m_context->eventBus()->publish(
                    QString::fromUtf8(janus::core::topics::kSaveAsRequested),
                    {{QStringLiteral("editorVersion"),
                      QVariant::fromValue(m_edit->captureSnapshot().version)}});
        });
        m_edit->adoptEditorDialog(m_dialog);
        m_dialog->show();
    }

    janus::core::ICoreContext* m_context = nullptr;
    janus::ui::IImageEditUiService* m_edit = nullptr;
    std::unique_ptr<MattingService> m_service;
    QPointer<matting::MattingDialog> m_dialog;
};

}  // namespace

JANUS_PLUGIN_EXPORT(MattingPlugin)
