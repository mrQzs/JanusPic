#include <QCoreApplication>
#include "WatermarkDialog.h"
#include "WatermarkEngine.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/IWatermarkService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IEditOperation.h"
#include "janus/ui/IImageEditUiService.h"
#include "WatermarkOperation.h"
#include <QApplication>
#include <QImage>
#include <QMainWindow>
#include <QPointer>
#include <memory>

namespace {

constexpr auto kCommandId = "com.janus.watermark.dialog";

QWidget* mainWindowParent() {
    if (QWidget* active = QApplication::activeWindow()) return active;
    const auto tops = QApplication::topLevelWidgets();
    for (QWidget* w : tops) {
        if (qobject_cast<QMainWindow*>(w)) return w;
    }
    return nullptr;
}

watermark::Anchor toEngineAnchor(janus::plugin::IWatermarkService::Anchor a) {
    return watermark::Anchor(int(a));   // 枚举顺序一致
}

watermark::Placement toEnginePlacement(
    const janus::plugin::IWatermarkService::Placement& p) {
    watermark::Placement e;
    e.anchor  = toEngineAnchor(p.anchor);
    e.offset  = p.offset;
    e.opacity = p.opacity;
    e.tile    = p.tile;
    e.tileGap = p.tileGap;
    e.rotationDeg = p.rotationDeg;   // P16 透传(服务级同能力)
    e.margin = p.margin;
    return e;
}

// 跨插件水印服务：薄包装 watermark 引擎，注册进 ServiceLocator（批处理复用）。
class WatermarkService final : public janus::plugin::IWatermarkService {
public:
    QImage applyImageWatermark(const QImage& base, const QImage& mark,
                               const Placement& p) const override {
        return watermark::applyImageWatermark(base, mark, toEnginePlacement(p));
    }
    QImage applyTextWatermark(const QImage& base, const TextSpec& t,
                              const Placement& p) const override {
        watermark::TextStyle s;
        s.text = t.text; s.font = t.font; s.color = t.color;
        s.strokeWidth = t.strokeWidth; s.strokeColor = t.strokeColor;
        s.shadow = t.shadow; s.shadowOffset = t.shadowOffset; s.shadowColor = t.shadowColor;
        s.backplate = t.backplate; s.backplateColor = t.backplateColor;
        return watermark::applyTextWatermark(base, s, toEnginePlacement(p));
    }
};

class WatermarkPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.watermark");
        m.name      = QStringLiteral("Watermark");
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

        m_service = std::make_unique<WatermarkService>();
        m_ctx->services()->registerService<janus::plugin::IWatermarkService>(m_service.get());
        m_registry = m_ctx->services()->get<janus::ui::IEditOperationRegistry>();
        if (m_registry && !m_registry->registerOperation(&m_op)) m_registry = nullptr;

        janus::plugin::Command cmd;
        cmd.id       = QString::fromLatin1(kCommandId);
        cmd.title    = qtTrId("添加水印(&W)...");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Alt+K");
        cmd.trigger  = [this]() { onWatermark(); };
        return m_ctx->commands()->registerCommand(cmd);
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kCommandId));
        if (m_ctx && m_ctx->services())
            m_ctx->services()->unregisterService<janus::plugin::IWatermarkService>();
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
    void onWatermark() {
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
        m_dialog = new WatermarkDialog(source, mainWindowParent());
        m_dialog->setAttribute(Qt::WA_DeleteOnClose, true);
        m_dialog->setWindowModality(Qt::WindowModal);
        QObject::connect(m_dialog, &QDialog::accepted, m_dialog,
                         [this, source, version]() {
            if (!m_dialog || !m_edit || !m_ctx) return;
            if (!m_edit->isCurrent(version)) return;
            // 有 Logo 走图片水印(引擎已就绪,P16 补 UI 接线)。
            const QImage logo = m_dialog->logoImage();
            if (logo.isNull()) {
                const QVariantMap params = watermark::WatermarkOperation::toParams(m_dialog->textStyle(),
                                                                                   m_dialog->placement());
                const QImage out = m_op.apply(source, params, nullptr);
                if (!out.isNull() && out != source && !m_edit->applyOperation(m_op.id(), params, out, version))
                    return;
            } else {
                const QImage out = watermark::applyImageWatermark(source, logo, m_dialog->placement());
                if (!out.isNull() && out != source && !m_edit->applyRaster(out, qtTrId("添加水印"), QString(), version))
                    return;
            }
            // B6-07「应用并另存为…」:图像应用成功后再进入另存为。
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
    std::unique_ptr<WatermarkService> m_service;
    janus::ui::IEditOperationRegistry* m_registry = nullptr;
    watermark::WatermarkOperation   m_op;   // B7-T4 可重调的文字水印
    QPointer<WatermarkDialog>       m_dialog;
};

}  // namespace

JANUS_PLUGIN_EXPORT(WatermarkPlugin)
