#include "OcrDialog.h"
#include "TableOcrDialog.h"

#include "janus/core/ICoreContext.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/PluginDialogHost.h"

#include <QCoreApplication>
#include <QMessageBox>

#include <utility>

namespace {

constexpr auto kCommandId = "com.janus.ocr.extract";
constexpr auto kTableCommandId = "com.janus.ocr.table";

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
        m_edit = m_context->services()->get<janus::uikit::IImageEditUiService>();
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

    void deactivate() override {
        m_dialogHost.destroy();
        m_tableDialogHost.destroy();
    }

    void shutdown() override {
        if (m_context && m_context->commands()) {
            m_context->commands()->unregisterCommand(QString::fromLatin1(kCommandId));
            m_context->commands()->unregisterCommand(QString::fromLatin1(kTableCommandId));
        }
        m_dialogHost.destroy();
        m_tableDialogHost.destroy();
        m_edit = nullptr;
        m_context = nullptr;
    }

private:
    void openDialog() {
        if (!m_edit) return;
        const QImage image = m_edit->currentImage();
        if (image.isNull()) {
            QMessageBox::information(janus::uikit::hostWindowParent(m_context),
                                     qtTrId("提取文字（OCR）"),
                                     qtTrId("请先打开一张图片。"));
            return;
        }
        const janus::uikit::PluginDialogHostOptions opts{true, true, false, std::nullopt};
        m_dialogHost.open(m_context, opts, [image](QWidget* parent) {
            return new janus::ocr::OcrDialog(image, parent);
        });
    }

    void openTableDialog() {
        if (!m_edit) return;
        const QImage image = m_edit->currentImage();
        if (image.isNull()) {
            QMessageBox::information(janus::uikit::hostWindowParent(m_context),
                                     qtTrId("表格识别（联网）"),
                                     qtTrId("请先打开一张图片。"));
            return;
        }
        const janus::uikit::PluginDialogHostOptions opts{true, true, false, std::nullopt};
        m_tableDialogHost.open(m_context, opts, [this, image](QWidget* parent) {
            return new janus::ocr::TableOcrDialog(
                image, m_context ? m_context->config() : nullptr, parent);
        });
    }

    janus::core::ICoreContext* m_context = nullptr;
    janus::uikit::IImageEditUiService* m_edit = nullptr;
    janus::uikit::PluginDialogHost<janus::ocr::OcrDialog> m_dialogHost;
    janus::uikit::PluginDialogHost<janus::ocr::TableOcrDialog> m_tableDialogHost;
};

}  // namespace

JANUS_PLUGIN_EXPORT(OcrPlugin)
