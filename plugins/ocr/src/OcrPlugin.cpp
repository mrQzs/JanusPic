#include "OcrDialog.h"
#include "OcrEngine.h"
#include "TableOcrDialog.h"

#include "janus/core/ICoreContext.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/IOcrService.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/PluginDialogHost.h"

#include <QCoreApplication>
#include <QMessageBox>
#include <QStringList>

#include <algorithm>
#include <utility>

namespace {

constexpr auto kCommandId = "com.janus.ocr.extract";
constexpr auto kTableCommandId = "com.janus.ocr.table";

class OfflineOcrService final : public janus::plugin::IOcrService {
public:
    QVector<janus::plugin::OcrLanguageInfo> availableLanguages() const override {
        QVector<janus::plugin::OcrLanguageInfo> out;
        const auto langs = janus::ocr::OcrEngine::availableLanguages();
        out.reserve(langs.size());
        for (const auto& lang : langs)
            out.push_back({lang.tag, lang.displayName});
        return out;
    }

    janus::plugin::OcrServiceResult recognize(const QImage& image,
                                              const QString& languageTag,
                                              const std::atomic_bool* cancel) const override {
        janus::plugin::OcrServiceResult out;
        if (cancel && cancel->load(std::memory_order_acquire)) {
            out.cancelled = true;
            return out;
        }
        if (image.isNull()) {
            out.error = QStringLiteral("Input image is empty.");
            return out;
        }

        // Ultra-tall scroll long screenshots (> 2800 px and taller than wide): slice into overlapping
        // vertical strips (stride = 2352, overlap = 448) so platform OCR engines never crush text below
        // readable scale, anchor the final tile to full height when the tail is short, and combine a
        // ±64 px seam guard band with spatial/text deduplication so cross-tile bbox jitter never drops
        // or duplicates a seam line on Apple Vision or WinRT OCR.
        constexpr int   kTallThreshold = 2800;
        constexpr int   kTileHeight    = 2800;
        constexpr int   kTileOverlap   = 448;
        constexpr qreal kSeamGuardPx   = 64.0;

        if (image.height() <= kTallThreshold || image.height() <= image.width()) {
            const auto res = janus::ocr::OcrEngine::recognize(image, languageTag);
            out.text      = res.text;
            out.error     = res.error;
            out.cancelled = res.cancelled || (cancel && cancel->load(std::memory_order_acquire));
            out.lines.reserve(res.lines.size());
            for (const auto& srcLine : res.lines) {
                janus::plugin::OcrRecognizedLine dstLine;
                dstLine.text = srcLine.text;
                dstLine.words.reserve(srcLine.words.size());
                QRectF unionBounds;
                for (const auto& w : srcLine.words) {
                    dstLine.words.push_back({w.text, w.bounds});
                    unionBounds = unionBounds.isNull() ? w.bounds : unionBounds.united(w.bounds);
                }
                dstLine.bounds = unionBounds;
                out.lines.push_back(std::move(dstLine));
            }
            return out;
        }

        auto normalizeDedupText = [](const QString& s) {
            QString outNorm;
            outNorm.reserve(s.size());
            for (const QChar ch : s) {
                if (!ch.isSpace())
                    outNorm.append(ch.toCaseFolded());
            }
            return outNorm;
        };

        auto isSeamDuplicate = [&](const janus::plugin::OcrRecognizedLine& cand) {
            if (cand.bounds.isNull())
                return false;
            const QString candNorm = normalizeDedupText(cand.text);
            if (candNorm.isEmpty())
                return false;
            const qreal cy = cand.bounds.center().y();
            const qreal ch = std::max<qreal>(8.0, cand.bounds.height());
            const qreal cl = cand.bounds.left();
            const qreal cr = cand.bounds.right();
            for (int idx = int(out.lines.size()) - 1; idx >= 0; --idx) {
                const auto& prev = out.lines[idx];
                if (prev.bounds.isNull())
                    continue;
                const qreal py = prev.bounds.center().y();
                if (cy - py > kTileOverlap)
                    break;
                const qreal ph = std::max<qreal>(8.0, prev.bounds.height());
                if (std::abs(cy - py) > std::max<qreal>(22.0, 0.72 * std::min(ch, ph)))
                    continue;
                const qreal overlapX = std::min(cr, prev.bounds.right()) - std::max(cl, prev.bounds.left());
                const qreal minW = std::max<qreal>(1.0, std::min(cand.bounds.width(), prev.bounds.width()));
                if (overlapX / minW < 0.25)
                    continue;
                const QString prevNorm = normalizeDedupText(prev.text);
                if (prevNorm == candNorm
                    || (std::min(prevNorm.size(), candNorm.size()) >= 4
                        && (prevNorm.contains(candNorm) || candNorm.contains(prevNorm)))) {
                    return true;
                }
            }
            return false;
        };

        const int step = kTileHeight - kTileOverlap; // 2352 px
        QVector<int> tileStarts;
        for (int y = 0; y < image.height(); y += step) {
            const int rem = image.height() - y;
            if (y > 0 && rem < kTileHeight / 2) {
                const int anchoredY = std::max(0, image.height() - kTileHeight);
                if (anchoredY > tileStarts.back() + 32)
                    tileStarts.push_back(anchoredY);
                break;
            }
            tileStarts.push_back(y);
            if (y + kTileHeight >= image.height())
                break;
        }

        QStringList textChunks;
        for (int ti = 0; ti < tileStarts.size(); ++ti) {
            if (cancel && cancel->load(std::memory_order_acquire)) {
                out.cancelled = true;
                return out;
            }
            const int tileY = tileStarts[ti];
            const int sliceH = std::min(kTileHeight, image.height() - tileY);
            if (sliceH <= 8)
                break;

            const QImage strip = image.copy(0, tileY, image.width(), sliceH);
            const auto res = janus::ocr::OcrEngine::recognize(strip, languageTag);
            if (!res.ok()) {
                if (out.lines.isEmpty())
                    out.error = res.error;
                break;
            }

            const bool hasPrevTile = (ti > 0);
            const bool hasNextTile = (ti + 1 < tileStarts.size());
            const qreal topSeamSplitY = hasPrevTile
                ? 0.5 * (qreal(tileStarts[ti - 1] + kTileHeight) + qreal(tileY))
                : 0.0;
            const qreal nextTopSeamSplitY = hasNextTile
                ? 0.5 * (qreal(tileY + sliceH) + qreal(tileStarts[ti + 1]))
                : qreal(image.height());

            for (const auto& srcLine : res.lines) {
                janus::plugin::OcrRecognizedLine dstLine;
                dstLine.text = srcLine.text;
                dstLine.words.reserve(srcLine.words.size());
                QRectF unionBounds;
                for (const auto& w : srcLine.words) {
                    const QRectF shifted = w.bounds.translated(0.0, qreal(tileY));
                    dstLine.words.push_back({w.text, shifted});
                    unionBounds = unionBounds.isNull() ? shifted : unionBounds.united(shifted);
                }
                dstLine.bounds = unionBounds;
                if (!unionBounds.isNull()) {
                    const qreal cy = unionBounds.center().y();
                    if (hasPrevTile && cy < topSeamSplitY - kSeamGuardPx)
                        continue;
                    if (hasNextTile && cy >= nextTopSeamSplitY + kSeamGuardPx)
                        continue;
                    if (hasPrevTile && cy < topSeamSplitY + kSeamGuardPx && isSeamDuplicate(dstLine))
                        continue;
                }
                if (!dstLine.text.trimmed().isEmpty())
                    textChunks.push_back(dstLine.text.trimmed());
                out.lines.push_back(std::move(dstLine));
            }
        }
        out.text = textChunks.join(QLatin1Char('\n'));
        return out;
    }
};

class OcrPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata meta;
        meta.id = QStringLiteral("com.janus.ocr");
        meta.name = QStringLiteral("Offline OCR");
        meta.version = QStringLiteral("1.0.0");
        meta.author = QStringLiteral("JanusPic");
        meta.license = QStringLiteral("Apache-2.0");
        meta.abi = QStringLiteral("janus-plugin-2.3");
        meta.category = QStringLiteral("tool");
        meta.tier = 7;
        meta.lazy = true;
        meta.load_mode = QStringLiteral("in-process");
        meta.third_party = {QStringLiteral("Windows.Media.Ocr")};
        meta.ui_anchors = {QStringLiteral("main_menu/plugins")};
        meta.permissions = {QStringLiteral("current-image-read"),
                            QStringLiteral("clipboard-write"),
                            QStringLiteral("file-write")};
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
        if (!m_context->services()->get<janus::plugin::IOcrService>()) {
            m_context->services()->registerService<janus::plugin::IOcrService>(&m_ocrService);
            m_registeredService = true;
        }
        return true;
    }

    void deactivate() override {
        m_dialogHost.destroy();
        m_tableDialogHost.destroy();
    }

    void shutdown() override {
        if (m_registeredService && m_context && m_context->services()) {
            if (m_context->services()->get<janus::plugin::IOcrService>() == &m_ocrService)
                m_context->services()->unregisterService<janus::plugin::IOcrService>();
        }
        m_registeredService = false;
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
    OfflineOcrService m_ocrService;
    bool m_registeredService = false;
    janus::uikit::PluginDialogHost<janus::ocr::OcrDialog> m_dialogHost;
    janus::uikit::PluginDialogHost<janus::ocr::TableOcrDialog> m_tableDialogHost;
};

}  // namespace

JANUS_PLUGIN_EXPORT(OcrPlugin)
