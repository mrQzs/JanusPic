#include "QrCodeDialog.h"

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

constexpr auto kRecognizeCommand = "com.janus.qrcode.recognize";
constexpr auto kGenerateCommand = "com.janus.qrcode.generate";

QWidget* mainWindowParent() {
    if (QWidget* active = QApplication::activeWindow()) return active;
    for (QWidget* widget : QApplication::topLevelWidgets())
        if (qobject_cast<QMainWindow*>(widget)) return widget;
    return nullptr;
}

class QrCodePlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata metadata;
        metadata.id = QStringLiteral("com.janus.qrcode");
        metadata.name = QStringLiteral("QR Code");
        metadata.version = QStringLiteral("1.0.0");
        metadata.author = QStringLiteral("JanusPic");
        metadata.license = QStringLiteral("Apache-2.0");
        metadata.abi = QStringLiteral("janus-plugin-2.2");
        metadata.category = QStringLiteral("tool");
        metadata.tier = 1;
        metadata.lazy = false;
        metadata.load_mode = QStringLiteral("in-process");
        metadata.third_party = {QStringLiteral("quirc (ISC)"),
                                QStringLiteral("QR-Code-generator (MIT)")};
        metadata.ui_anchors = {QStringLiteral("main_menu/plugins")};
        metadata.permissions = {QStringLiteral("current-image-read"),
                                QStringLiteral("clipboard-write"),
                                QStringLiteral("external-url"),
                                QStringLiteral("file-write")};
        return metadata;
    }

    bool initialize(janus::core::ICoreContext* context) override {
        m_context = context;
        if (!m_context || !m_context->commands() || !m_context->services())
            return false;
        m_edit = m_context->services()->get<janus::ui::IImageEditUiService>();
        if (!m_edit) return false;

        janus::plugin::Command recognize;
        recognize.id = QString::fromLatin1(kRecognizeCommand);
        recognize.title = qtTrId("识别二维码…");
        recognize.anchor = QStringLiteral("main_menu/plugins");
        recognize.shortcut = QStringLiteral("Ctrl+Shift+Q");
        recognize.trigger = [this]() { openRecognize(); };
        if (!m_context->commands()->registerCommand(std::move(recognize)))
            return false;

        janus::plugin::Command generate;
        generate.id = QString::fromLatin1(kGenerateCommand);
        generate.title = qtTrId("生成二维码…");
        generate.anchor = QStringLiteral("main_menu/plugins");
        generate.trigger = [this]() {
            openDialog(janus::qrcode::QrCodeDialog::Page::Generate, {});
        };
        if (!m_context->commands()->registerCommand(std::move(generate))) {
            m_context->commands()->unregisterCommand(
                QString::fromLatin1(kRecognizeCommand));
            return false;
        }
        return true;
    }

    void shutdown() override {
        if (m_context && m_context->commands()) {
            m_context->commands()->unregisterCommand(
                QString::fromLatin1(kRecognizeCommand));
            m_context->commands()->unregisterCommand(
                QString::fromLatin1(kGenerateCommand));
        }
        if (m_dialog) {
            m_dialog->hide();
            delete m_dialog;
        }
        m_dialog = nullptr;
        m_edit = nullptr;
        m_context = nullptr;
    }

private:
    void openRecognize() {
        if (!m_edit) return;
        const QImage image = m_edit->currentImage();
        if (image.isNull()) {
            QMessageBox::information(mainWindowParent(), qtTrId("识别二维码"),
                                     qtTrId("请先打开一张图片。"));
            return;
        }
        openDialog(janus::qrcode::QrCodeDialog::Page::Recognize, image);
    }

    void openDialog(janus::qrcode::QrCodeDialog::Page page,
                    const QImage& image) {
        if (m_dialog && !m_dialog->isVisible()) {
            // Never leave a deferred QObject destructor pointing into a DLL
            // that the plugin manager is allowed to unload immediately.
            delete m_dialog;
            m_dialog = nullptr;
        }
        if (m_dialog) {
            if (!image.isNull()) m_dialog->setSourceImage(image);
            m_dialog->setCurrentPage(page);
            m_dialog->raise();
            m_dialog->activateWindow();
            return;
        }
        m_dialog = new janus::qrcode::QrCodeDialog(image, page,
                                                   mainWindowParent());
        m_dialog->setAttribute(Qt::WA_DeleteOnClose, true);
        m_edit->adoptEditorDialog(m_dialog);
        m_dialog->show();
    }

    janus::core::ICoreContext* m_context = nullptr;
    janus::ui::IImageEditUiService* m_edit = nullptr;
    QPointer<janus::qrcode::QrCodeDialog> m_dialog;
};

}  // namespace

JANUS_PLUGIN_EXPORT(QrCodePlugin)
