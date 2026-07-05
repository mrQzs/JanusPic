#include "ConvertDialog.h"
#include "ConvertEngine.h"

#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IImageEditUiService.h"

#include <QApplication>
#include <QImage>
#include <QMainWindow>
#include <QPointer>

namespace {

constexpr auto kConvertCommandId = "com.janus.convert.dialog";

QWidget* mainWindowParent() {
    if (QWidget* active = QApplication::activeWindow()) return active;
    const auto tops = QApplication::topLevelWidgets();
    for (QWidget* w : tops) {
        if (qobject_cast<QMainWindow*>(w)) return w;
    }
    return nullptr;
}

// P22 格式转换 / RAW 冲洗：非破坏导出（原文件不动），对话框内直接写盘，
// 不走 applyImage 替换显示图。RAW 源在打开对话框时全尺寸解码作为冲洗基底。
class ConvertPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.convert");
        m.name      = QStringLiteral("Convert");
        m.version   = QStringLiteral("1.0.0");
        m.author    = QStringLiteral("JanusPic");
        m.license   = QStringLiteral("Apache-2.0");
        m.abi       = QStringLiteral("janus-plugin-1.x");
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

        janus::plugin::Command cmd;
        cmd.id       = QString::fromLatin1(kConvertCommandId);
        cmd.title    = QStringLiteral("格式转换 / RAW 冲洗(&V)...");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Alt+V");
        cmd.trigger  = [this]() { onConvert(); };
        return m_ctx->commands()->registerCommand(cmd);
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kConvertCommandId));
        // 同步销毁(勿 deleteLater):延迟删除晚于 unloadAll 的 DLL 卸载,残留
        // 对话框在宿主析构时会调用已卸载代码段的虚函数(偶发退崩)。先 hide 回青。
        if (m_dialog) { m_dialog->hide(); delete m_dialog; }
        m_dialog = nullptr;
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
    void onConvert() {
        if (!m_edit || !m_ctx || !m_ctx->document()) return;
        auto* doc = m_ctx->document();
        if (!doc->isOpen()) return;
        const QString path = doc->currentPath();

        // 冲洗基底：RAW 全尺寸解码（导出精度）；失败或非 RAW 用当前显示图。
        QImage source;
        if (convert_engine::isRawFile(path)) {
            QGuiApplication::setOverrideCursor(Qt::WaitCursor);
            source = convert_engine::loadRawFullSize(path);
            QGuiApplication::restoreOverrideCursor();
        }
        if (source.isNull()) source = m_edit->currentImage();
        if (source.isNull()) return;

        // 已隐藏的对话框是等待 deleteLater 的尸体：丢弃重建（resize 同款）。
        if (m_dialog && !m_dialog->isVisible()) {
            m_dialog->deleteLater();
            m_dialog = nullptr;
        }
        if (m_dialog) {
            m_dialog->raise();
            m_dialog->activateWindow();
            return;
        }
        const QStringList entries = m_ctx->navigator()
            ? m_ctx->navigator()->entries() : QStringList{};
        m_dialog = new ConvertDialog(source, path, entries, mainWindowParent());
        m_dialog->setAttribute(Qt::WA_DeleteOnClose, true);
        m_dialog->setWindowModality(Qt::WindowModal);
        m_edit->adoptEditorDialog(m_dialog);   // 片2:可见期品红编辑态
        m_dialog->show();
    }

    janus::core::ICoreContext*      m_ctx  = nullptr;
    janus::ui::IImageEditUiService* m_edit = nullptr;
    QPointer<ConvertDialog>         m_dialog;
};

}  // namespace

JANUS_PLUGIN_EXPORT(ConvertPlugin)
