#include "OcrDialog.h"
#include "TableOcrDialog.h"

#include "janus/core/ICoreContext.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IImageEditUiService.h"

#include <QApplication>
#include <QCoreApplication>
#include <QMainWindow>
#include <QMessageBox>
#include <QPointer>

#include <utility>

namespace {

constexpr auto kCommandId = "com.janus.ocr.extract";
constexpr auto kTableCommandId = "com.janus.ocr.table";

QWidget* mainWindowParent() {
    if (QWidget* active = QApplication::activeWindow()) return active;
    for (QWidget* widget : QApplication::topLevelWidgets())
        if (qobject_cast<QMainWindow*>(widget)) return widget;
    return nullptr;
}

class OcrPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata meta;
        meta.id = QStringLiteral("com.janus.ocr");
        meta.name = QStringLiteral("OCR & Table Recognition");
        meta.version = QStringLiteral("1.0.0");
        meta.author = QStringLiteral("JanusPic");
        meta.license = QStringLiteral("Apache-2.0");
        meta.abi = QStringLiteral("janus-plugin-2.3");
        meta.category = QStringLiteral("tool");
        meta.tier = 7;
        meta.lazy = false;
        meta.load_mode = QStringLiteral("in-process");
        meta.third_party = {QStringLiteral("Windows.Media.Ocr"),
                            QStringLiteral("PaddleOCR PP-OCRv4 ONNX")};
        meta.ui_anchors = {QStringLiteral("main_menu/plugins")};
        meta.permissions = {QStringLiteral("current-image-read"),
                            QStringLiteral("clipboard-write"),
                            QStringLiteral("file-write"),
                            QStringLiteral("network-opt-in")};
        return meta;
    }

    bool initialize(janus::core::ICoreContext* context) override {
        m_context = context;
        if (!m_context || !m_context->commands() || !m_context->services())
            return false;
        m_edit = m_context->services()->get<janus::ui::IImageEditUiService>();
        if (!m_edit) return false;

        janus::plugin::Command command;
        command.id = QString::fromLatin1(kCommandId);
        command.title = qtTrId("提取文字（OCR）…");
        command.anchor = QStringLiteral("main_menu/plugins");
        // Ctrl+Shift+O is the host's "Open folder" action. Keep the OCR
        // accelerator unique so Qt never marks both actions ambiguous.
        command.shortcut = QStringLiteral("Ctrl+Alt+O");
        command.trigger = [this]() { openDialog(); };
        if (!m_context->commands()->registerCommand(std::move(command)))
            return false;

        janus::plugin::Command tableCmd;
        tableCmd.id = QString::fromLatin1(kTableCommandId);
        tableCmd.title = qtTrId("表格识别（联网）…");
        tableCmd.anchor = QStringLiteral("main_menu/plugins");
        tableCmd.trigger = [this]() { openTableDialog(); };
        if (!m_context->commands()->registerCommand(std::move(tableCmd))) {
            m_context->commands()->unregisterCommand(QString::fromLatin1(kCommandId));
            return false;
        }
        return true;
    }

    void shutdown() override {
        if (m_context && m_context->commands()) {
            m_context->commands()->unregisterCommand(QString::fromLatin1(kCommandId));
            m_context->commands()->unregisterCommand(QString::fromLatin1(kTableCommandId));
        }
        if (m_dialog) {
            m_dialog->hide();
            delete m_dialog;
        }
        if (m_tableDialog) {
            m_tableDialog->hide();
            delete m_tableDialog;
        }
        m_dialog = nullptr;
        m_tableDialog = nullptr;
        m_edit = nullptr;
        m_context = nullptr;
    }

private:
    void openDialog() {
        if (!m_edit) return;
        const QImage image = m_edit->currentImage();
        if (image.isNull()) {
            QMessageBox::information(mainWindowParent(), qtTrId("提取文字（OCR）"),
                                     qtTrId("请先打开一张图片。"));
            return;
        }
        if (m_dialog && !m_dialog->isVisible()) {
            // The plugin may be unloaded before a deferred delete is drained;
            // synchronously destroy stale plugin-owned widgets while its code
            // is guaranteed to remain mapped.
            delete m_dialog;
            m_dialog = nullptr;
        }
        if (m_dialog) {
            m_dialog->raise();
            m_dialog->activateWindow();
            return;
        }

        m_dialog = new janus::ocr::OcrDialog(image, mainWindowParent());
        m_dialog->setAttribute(Qt::WA_DeleteOnClose, true);
        m_edit->adoptEditorDialog(m_dialog);
        m_dialog->show();
    }

    void openTableDialog() {
        if (!m_edit) return;
        const QImage image = m_edit->currentImage();
        if (image.isNull()) {
            QMessageBox::information(mainWindowParent(), qtTrId("表格识别（联网）"),
                                     qtTrId("请先打开一张图片。"));
            return;
        }
        if (m_tableDialog && !m_tableDialog->isVisible()) {
            delete m_tableDialog;
            m_tableDialog = nullptr;
        }
        if (m_tableDialog) {
            m_tableDialog->raise();
            m_tableDialog->activateWindow();
            return;
        }
        m_tableDialog = new janus::ocr::TableOcrDialog(
            image, m_context ? m_context->config() : nullptr, mainWindowParent());
        m_tableDialog->setAttribute(Qt::WA_DeleteOnClose, true);
        m_edit->adoptEditorDialog(m_tableDialog);
        m_tableDialog->show();
    }

    janus::core::ICoreContext* m_context = nullptr;
    janus::ui::IImageEditUiService* m_edit = nullptr;
    QPointer<janus::ocr::OcrDialog> m_dialog;
    QPointer<janus::ocr::TableOcrDialog> m_tableDialog;
};

}  // namespace

JANUS_PLUGIN_EXPORT(OcrPlugin)
