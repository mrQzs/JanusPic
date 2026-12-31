#include "QrCodeDialog.h"
#include "QrCodeEngine.h"

#include "janus/core/ICoreContext.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/IQrCodeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/PluginDialogHost.h"

#include <QCoreApplication>
#include <QMessageBox>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

constexpr auto kRecognizeCommand = "com.janus.qrcode.recognize";
constexpr auto kGenerateCommand = "com.janus.qrcode.generate";

class OfflineQrCodeService final : public janus::plugin::IQrCodeService {
public:
    janus::plugin::QrDecodeServiceResult decode(const QImage& image,
                                                const std::atomic_bool* cancel) const override {
        janus::plugin::QrDecodeServiceResult out;
        if (cancel && cancel->load(std::memory_order_acquire))
            return out;
        if (image.isNull()) {
            out.error = QStringLiteral("Input image is empty.");
            return out;
        }

        constexpr int kTallThreshold = 3200;
        constexpr int kTileHeight    = 2400;
        constexpr int kTileOverlap   = 360;

        if (image.height() <= kTallThreshold || image.height() <= image.width()) {
            const auto res = janus::qrcode::QrCodeEngine::decode(image);
            out.error = res.error;
            out.codes.reserve(res.codes.size());
            for (const auto& c : res.codes) {
                out.codes.push_back({c.payload, c.text, c.corners, c.validUtf8});
            }
            return out;
        }

        const int step = kTileHeight - kTileOverlap;
        for (int tileY = 0; tileY < image.height(); tileY += step) {
            if (cancel && cancel->load(std::memory_order_acquire))
                return out;
            const int sliceH = std::min(kTileHeight, image.height() - tileY);
            if (sliceH <= 32)
                break;

            const QImage strip = image.copy(0, tileY, image.width(), sliceH);
            const auto res = janus::qrcode::QrCodeEngine::decode(strip);
            if (!res.ok()) {
                if (out.codes.isEmpty())
                    out.error = res.error;
                break;
            }
            for (const auto& c : res.codes) {
                QPolygonF shifted = c.corners.translated(0.0, qreal(tileY));
                const QPointF center = shifted.boundingRect().center();
                bool duplicate = false;
                for (const auto& existing : out.codes) {
                    if (existing.payload == c.payload) {
                        const QPointF exCenter = existing.corners.boundingRect().center();
                        if (std::hypot(center.x() - exCenter.x(), center.y() - exCenter.y()) < 80.0) {
                            duplicate = true;
                            break;
                        }
                    }
                }
                if (!duplicate)
                    out.codes.push_back({c.payload, c.text, std::move(shifted), c.validUtf8});
            }
            if (tileY + sliceH >= image.height())
                break;
        }
        return out;
    }
};

class QrCodePlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata metadata;
        metadata.id = QStringLiteral("com.janus.qrcode");
        metadata.name = QStringLiteral("QR Code");
        metadata.version = QStringLiteral("1.0.0");
        metadata.author = QStringLiteral("JanusPic");
        metadata.license = QStringLiteral("Apache-2.0");
        metadata.abi = QStringLiteral("janus-plugin-2.3");
        metadata.category = QStringLiteral("tool");
        metadata.tier = 1;
        metadata.lazy = true;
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
        m_edit = m_context->services()->get<janus::uikit::IImageEditUiService>();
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
        if (!m_context->services()->get<janus::plugin::IQrCodeService>()) {
            m_context->services()->registerService<janus::plugin::IQrCodeService>(&m_qrService);
            m_registeredService = true;
        }
        return true;
    }

    void deactivate() override { m_dialogHost.destroy(); }

    void shutdown() override {
        if (m_registeredService && m_context && m_context->services()) {
            if (m_context->services()->get<janus::plugin::IQrCodeService>() == &m_qrService)
                m_context->services()->unregisterService<janus::plugin::IQrCodeService>();
        }
        m_registeredService = false;
        if (m_context && m_context->commands()) {
            m_context->commands()->unregisterCommand(
                QString::fromLatin1(kRecognizeCommand));
            m_context->commands()->unregisterCommand(
                QString::fromLatin1(kGenerateCommand));
        }
        m_dialogHost.destroy();
        m_edit = nullptr;
        m_context = nullptr;
    }

private:
    void openRecognize() {
        if (!m_edit) return;
        const QImage image = m_edit->currentImage();
        if (image.isNull()) {
            QMessageBox::information(janus::uikit::hostWindowParent(m_context),
                                     qtTrId("识别二维码"),
                                     qtTrId("请先打开一张图片。"));
            return;
        }
        openDialog(janus::qrcode::QrCodeDialog::Page::Recognize, image);
    }

    void openDialog(janus::qrcode::QrCodeDialog::Page page,
                    const QImage& image) {
        const janus::uikit::PluginDialogHostOptions opts{true, true, false, std::nullopt};
        m_dialogHost.open(
            m_context, opts,
            [page, image](QWidget* parent) {
                return new janus::qrcode::QrCodeDialog(image, page, parent);
            },
            [page, image](janus::qrcode::QrCodeDialog& dlg) {
                if (!image.isNull()) dlg.setSourceImage(image);
                dlg.setCurrentPage(page);
            });
    }

    janus::core::ICoreContext* m_context = nullptr;
    janus::uikit::IImageEditUiService* m_edit = nullptr;
    OfflineQrCodeService m_qrService;
    bool m_registeredService = false;
    janus::uikit::PluginDialogHost<janus::qrcode::QrCodeDialog> m_dialogHost;
};

}  // namespace

JANUS_PLUGIN_EXPORT(QrCodePlugin)
