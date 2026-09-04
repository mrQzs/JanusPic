#include <QCoreApplication>
#include "ImageToPdfDialog.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include <QApplication>
#include <QMainWindow>
#include <QPointer>

namespace {

constexpr auto kCommandId = "com.janus.image-to-pdf.export";

QWidget* mainWindowParent() {
    if (QWidget* active = QApplication::activeWindow()) return active;
    const auto tops = QApplication::topLevelWidgets();
    for (QWidget* w : tops)
        if (qobject_cast<QMainWindow*>(w)) return w;
    return nullptr;
}

// F07 图片转 PDF：多选/排序图片合并为 PDF（每图一页，支持贴合图片尺寸的
// 扫描件场景）。命令入口挂主看图窗「插件」菜单，打开时预填当前浏览清单，
// 用户在对话框内增删/拖拽排序后导出。
class ImageToPdfPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.image-to-pdf");
        m.name      = QStringLiteral("Image to PDF");
        m.version   = QStringLiteral("1.0.0");
        m.author    = QStringLiteral("JanusPic");
        m.license   = QStringLiteral("Apache-2.0");
        m.abi       = QStringLiteral("janus-plugin-2.2");
        m.category  = QStringLiteral("tool");
        m.lazy      = false;
        m.load_mode = QStringLiteral("in-process");
        m.ui_anchors = {QStringLiteral("main_menu/plugins")};
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        m_ctx = ctx;
        if (!m_ctx || !m_ctx->commands()) return false;

        janus::plugin::Command cmd;
        cmd.id       = QString::fromLatin1(kCommandId);
        cmd.title    = qtTrId("图片转 PDF(&P)...");
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = QStringLiteral("Ctrl+Alt+D");
        cmd.trigger  = [this]() { onExport(); };
        return m_ctx->commands()->registerCommand(cmd);
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->unregisterCommand(QString::fromLatin1(kCommandId));
        // 同步销毁（勿 deleteLater）：延迟删除晚于 DLL 卸载，残留对话框在宿主
        // 析构时会调用已卸载代码段的虚函数（偶发退崩）。先 hide 回青。
        if (m_dialog) { m_dialog->hide(); delete m_dialog; }
        m_dialog = nullptr;
        m_ctx = nullptr;
    }

private:
    void onExport() {
        if (!m_ctx) return;
        // 已隐藏的对话框是等待 deleteLater 的尸体：丢弃重建。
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
        m_dialog = new janus::imagetopdf::ImageToPdfDialog(
            entries, mainWindowParent());
        m_dialog->setAttribute(Qt::WA_DeleteOnClose, true);
        m_dialog->show();
        // F21(工作流复审中):archive 上下文 → 持会话 lease(临时路径清单不悬空,
        // 主 navigator 切走后仍可读),对话框关闭即释放。
        m_archiveLease.reset();
        if (auto* nav = m_ctx->navigator(); nav && nav->isArchiveContext())
            m_archiveLease = nav->archiveSessionHandle();
        QObject::connect(m_dialog.data(), &QObject::destroyed,
                         [this]() { m_archiveLease.reset(); });
    }

    janus::core::ICoreContext* m_ctx = nullptr;
    QPointer<janus::imagetopdf::ImageToPdfDialog> m_dialog;
    std::shared_ptr<void> m_archiveLease;   // F21 会话 lease(见 onExport)
};

}  // namespace

JANUS_PLUGIN_EXPORT(ImageToPdfPlugin)
