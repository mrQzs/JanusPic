#include <QCoreApplication>
#include "FrameDialog.h"
#include "FrameEngine.h"
#include "FrameOperation.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/ImageMetadata.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IFrameService.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IEditOperation.h"
#include "janus/ui/IImageEditUiService.h"
#include <QApplication>
#include <QImage>
#include <QMainWindow>
#include <QPointer>
#include <QStringList>
#include <memory>

namespace {

constexpr auto kCommandId = "com.janus.frame.dialog";

QWidget* mainWindowParent() {
    if (QWidget* active = QApplication::activeWindow()) return active;
    const auto tops = QApplication::topLevelWidgets();
    for (QWidget* w : tops)
        if (qobject_cast<QMainWindow*>(w)) return w;
    return nullptr;
}

frame::Spec toEngine(const janus::plugin::IFrameService::Spec& s) {
    frame::Spec e;
    e.left = s.left; e.top = s.top; e.right = s.right; e.bottom = s.bottom;
    e.fill = s.fill == janus::plugin::IFrameService::Fill::VerticalGradient
                 ? frame::Fill::VerticalGradient : frame::Fill::Solid;
    e.color = s.color; e.color2 = s.color2;
    e.caption = s.caption; e.captionColor = s.captionColor;
    return e;
}

// 跨插件加框服务：薄包装 frame 引擎，注册进 ServiceLocator（批处理复用）。
class FrameService final : public janus::plugin::IFrameService {
public:
    QImage applyFrame(const QImage& src, const Spec& spec) const override {
        return frame::apply(src, toEngine(spec));
    }
};

class FramePlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.frame");
        m.name      = QStringLiteral("Frame");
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

        m_service = std::make_unique<FrameService>();
        m_ctx->services()->registerService<janus::plugin::IFrameService>(m_service.get());
        m_op.setDialogFactory([this](const QImage& source, QWidget* parent) {
            return new FrameDialog(source, exifCaption(), exifLine2(), parent);
        });
        m_registry = m_ctx->services()->get<janus::ui::IEditOperationRegistry>();
        if (m_registry && !m_registry->registerOperation(&m_op)) m_registry = nullptr;

        janus::plugin::Command cmd;
        cmd.id       = QString::fromLatin1(kCommandId);
        cmd.title    = qtTrId("加边框(&F)...");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Alt+B");
        cmd.trigger  = [this]() { onFrame(); };
        return m_ctx->commands()->registerCommand(cmd);
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kCommandId));
        if (m_ctx && m_ctx->services())
            m_ctx->services()->unregisterService<janus::plugin::IFrameService>();
        if (m_registry) m_registry->unregisterOperation(m_op.id());
        m_registry = nullptr;
        // 同步销毁(勿 deleteLater):延迟删除晚于 unloadAll 的 DLL 卸载,残留
        // 对话框在宿主析构时会调用已卸载代码段的虚函数(偶发退崩)。先 hide 回青。
        if (m_dialog) { m_dialog->hide(); delete m_dialog; }
        m_dialog = nullptr;
        m_service.reset();
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
    // 从当前文档 EXIF 拼一行摘要（型号 · 光圈 · 快门 · ISO），无则空串。
    QString exifCaption() const {
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        if (!doc || !doc->isOpen()) return {};
        const janus::core::ImageMetadata meta =
            janus::core::readImageMetadata(doc->currentPath());
        if (!meta.hasExif) return {};
        QStringList parts;
        if (!meta.cameraModel.isEmpty()) parts << meta.cameraModel;
        else if (!meta.cameraMake.isEmpty()) parts << meta.cameraMake;
        if (!meta.fNumber.isEmpty())      parts << meta.fNumber;
        if (!meta.exposureTime.isEmpty()) parts << meta.exposureTime;
        if (!meta.isoSpeed.isEmpty())     parts << (QStringLiteral("ISO ") + meta.isoSpeed);
        return parts.join(QStringLiteral("  ·  "));
    }

    // 详细布局第二行:焦距 + 镜头(P18 EXIF 卡)。
    QString exifLine2() const {
        auto* doc = m_ctx ? m_ctx->document() : nullptr;
        if (!doc || !doc->isOpen()) return {};
        const janus::core::ImageMetadata meta =
            janus::core::readImageMetadata(doc->currentPath());
        if (!meta.hasExif) return {};
        QStringList parts;
        if (!meta.focalLength.isEmpty()) parts << meta.focalLength;
        if (!meta.lens.isEmpty())        parts << meta.lens;
        return parts.join(QStringLiteral("  ·  "));
    }

    void onFrame() {
        if (!m_edit || !m_ctx || !m_ctx->document()) return;
        const auto snapshot = m_edit->captureSnapshot();
        const QImage source = snapshot.image;
        if (source.isNull()) return;
        if (m_dialog && !m_dialog->isVisible()) {
            m_dialog->deleteLater();
            m_dialog = nullptr;
        }
        if (m_dialog) {
            m_dialog->raise();
            m_dialog->activateWindow();
            return;
        }
        // Keep the opening snapshot's ticket through the dialog lifetime.
        const auto version = snapshot.version;
        m_dialog = new FrameDialog(source, exifCaption(), exifLine2(), mainWindowParent());
        m_dialog->setAttribute(Qt::WA_DeleteOnClose, true);
        m_dialog->setWindowModality(Qt::WindowModal);
        QObject::connect(m_dialog, &QDialog::accepted, m_dialog,
                         [this, source, version]() {
            if (!m_dialog || !m_edit || !m_ctx) return;
            if (!m_edit->isCurrent(version)) return;
            const QVariantMap params = frame::FrameOperation::toParams(m_dialog->spec(), m_dialog->widthStep(),
                                                                       source.size());
            const QImage out = m_op.apply(source, params, nullptr);
            // 内容比较:四边全 0 的纯圆角/投影尺寸不变但内容已变
            // (Codex review 高级项:尺寸判定会丢弃该路径)。
            if (!out.isNull() && out != source && !m_edit->applyOperation(m_op.id(), params, out, version)) return;
            // B6-08「应用并另存为…」:图像应用成功后再进入另存为。
            if (m_dialog->saveAsRequested() && m_ctx->eventBus())
                m_ctx->eventBus()->publish(
                    QString::fromUtf8(janus::core::topics::kSaveAsRequested),
                    {{QStringLiteral("editorVersion"),
                      QVariant::fromValue(m_edit->captureSnapshot().version)}});
        });
        m_edit->adoptEditorDialog(m_dialog);   // 片2:可见期品红编辑态
        m_dialog->show();
    }

    janus::core::ICoreContext*      m_ctx  = nullptr;
    janus::ui::IImageEditUiService* m_edit = nullptr;
    std::unique_ptr<FrameService>   m_service;
    QPointer<FrameDialog>           m_dialog;
    janus::ui::IEditOperationRegistry* m_registry = nullptr;
    frame::FrameOperation           m_op;   // B7-T4 可重调的边框
};

}  // namespace

JANUS_PLUGIN_EXPORT(FramePlugin)
