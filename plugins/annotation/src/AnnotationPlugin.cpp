#include <QCoreApplication>
#include "AnnotationDoc.h"
#include "AnnotationDialog.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/JxlLosslessCodec.h"
#include "janus/core/Precision.h"
#include "janus/core/ScreenshotLibraryStore.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IPlugin.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/PluginDialogHost.h"
#include "janus/uikit/PngClipboardExporter.h"
#include "janus/uikit/ScreenshotPostPipeline.h"
#include "janus/uikit/VectorAnnotationDoc.h"
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QInputDialog>
#include <QRect>
#include <QSaveFile>
#include <QStringList>
#include <QVariantMap>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <utility>

namespace {

annotation::Document toPluginDocument(const janus::uikit::VectorAnnotationDoc& src) {
    using namespace janus::uikit;
    annotation::Document out;
    for (const int id : src.idsByZ()) {
        const VectorAnnotationItem* sit = src.item(id);
        if (!sit)
            continue;
        annotation::Item dit;
        switch (sit->type) {
        case VectorAnnotationType::Line:       dit.type = annotation::Type::Line; break;
        case VectorAnnotationType::Arrow:      dit.type = annotation::Type::Arrow; break;
        case VectorAnnotationType::Rect:       dit.type = annotation::Type::Rect; break;
        case VectorAnnotationType::Ellipse:    dit.type = annotation::Type::Ellipse; break;
        case VectorAnnotationType::Freehand:   dit.type = annotation::Type::Freehand; break;
        case VectorAnnotationType::Text:       dit.type = annotation::Type::Text; break;
        case VectorAnnotationType::Highlight:  dit.type = annotation::Type::Highlight; break;
        case VectorAnnotationType::Callout:    dit.type = annotation::Type::Callout; break;
        case VectorAnnotationType::StepNumber: dit.type = annotation::Type::StepNumber; break;
        case VectorAnnotationType::Mosaic:
            dit.type = annotation::Type::Blur;
            dit.blurMode = annotation::BlurMode::Mosaic;
            break;
        case VectorAnnotationType::GaussianBlur:
            dit.type = annotation::Type::Blur;
            if (sit->blurMode == VectorBlurMode::Cover)
                dit.blurMode = annotation::BlurMode::Cover;
            else if (sit->blurMode == VectorBlurMode::Mosaic)
                dit.blurMode = annotation::BlurMode::Mosaic;
            else
                dit.blurMode = annotation::BlurMode::Blur;
            break;
        }
        dit.points        = sit->points;
        dit.color         = sit->color;
        dit.lineWidth     = sit->lineWidth;
        dit.opacity       = sit->opacity;
        switch (sit->fillMode) {
        case VectorFillMode::None:        dit.fillMode = annotation::FillMode::None; break;
        case VectorFillMode::Translucent: dit.fillMode = annotation::FillMode::Translucent; break;
        case VectorFillMode::Solid:       dit.fillMode = annotation::FillMode::Solid; break;
        }
        switch (sit->arrowCap) {
        case VectorArrowCap::Single: dit.arrowCap = annotation::ArrowCap::Single; break;
        case VectorArrowCap::Both:   dit.arrowCap = annotation::ArrowCap::Both; break;
        case VectorArrowCap::None:   dit.arrowCap = annotation::ArrowCap::None; break;
        }
        dit.text            = sit->text;
        dit.text2           = sit->text2;
        dit.fontPointSize   = sit->fontPointSize;
        dit.textBackplate   = sit->textBackplate;
        dit.number          = sit->number;
        dit.blurStrength    = sit->blurStrength;
        dit.smooth          = sit->smooth;
        dit.highlightStroke = sit->highlightStroke;
        dit.visible         = sit->visible;
        out.add(dit);
    }
    return out;
}

janus::uikit::VectorAnnotationDoc toSharedVectorDocument(const annotation::Document& src) {
    using namespace janus::uikit;
    VectorAnnotationDoc out;
    for (const int id : src.idsByZ()) {
        const annotation::Item* sit = src.item(id);
        if (!sit)
            continue;
        VectorAnnotationItem dit;
        switch (sit->type) {
        case annotation::Type::Line:       dit.type = VectorAnnotationType::Line; break;
        case annotation::Type::Arrow:      dit.type = VectorAnnotationType::Arrow; break;
        case annotation::Type::Rect:       dit.type = VectorAnnotationType::Rect; break;
        case annotation::Type::Ellipse:    dit.type = VectorAnnotationType::Ellipse; break;
        case annotation::Type::Freehand:   dit.type = VectorAnnotationType::Freehand; break;
        case annotation::Type::Text:       dit.type = VectorAnnotationType::Text; break;
        case annotation::Type::Highlight:  dit.type = VectorAnnotationType::Highlight; break;
        case annotation::Type::Callout:    dit.type = VectorAnnotationType::Callout; break;
        case annotation::Type::StepNumber: dit.type = VectorAnnotationType::StepNumber; break;
        case annotation::Type::Blur:
            if (sit->blurMode == annotation::BlurMode::Mosaic) {
                dit.type = VectorAnnotationType::Mosaic;
                dit.blurMode = VectorBlurMode::Mosaic;
            } else if (sit->blurMode == annotation::BlurMode::Cover) {
                dit.type = VectorAnnotationType::GaussianBlur;
                dit.blurMode = VectorBlurMode::Cover;
            } else {
                dit.type = VectorAnnotationType::GaussianBlur;
                dit.blurMode = VectorBlurMode::Gaussian;
            }
            break;
        }
        dit.points        = sit->points;
        dit.color         = sit->color;
        dit.lineWidth     = sit->lineWidth;
        dit.opacity       = sit->opacity;
        switch (sit->fillMode) {
        case annotation::FillMode::None:        dit.fillMode = VectorFillMode::None; break;
        case annotation::FillMode::Translucent: dit.fillMode = VectorFillMode::Translucent; break;
        case annotation::FillMode::Solid:       dit.fillMode = VectorFillMode::Solid; break;
        }
        switch (sit->arrowCap) {
        case annotation::ArrowCap::Single: dit.arrowCap = VectorArrowCap::Single; break;
        case annotation::ArrowCap::Both:   dit.arrowCap = VectorArrowCap::Both; break;
        case annotation::ArrowCap::None:   dit.arrowCap = VectorArrowCap::None; break;
        }
        dit.text            = sit->text;
        dit.text2           = sit->text2;
        dit.fontPointSize   = sit->fontPointSize;
        dit.textBackplate   = sit->textBackplate;
        dit.number          = sit->number;
        dit.blurStrength    = sit->blurStrength;
        dit.smooth          = sit->smooth;
        dit.highlightStroke = sit->highlightStroke;
        dit.visible         = sit->visible;
        out.addItem(dit);
    }
    return out;
}

std::optional<janus::core::ScreenshotRecord> tryFindLibraryRecord(
    janus::core::ICoreContext* ctx,
    const QString& openPath,
    QString* libRootOut = nullptr,
    QString* dbPathOut = nullptr) {
    if (!ctx || openPath.trimmed().isEmpty())
        return std::nullopt;

    const QString libRoot = janus::core::ScreenshotLibraryStore::defaultLibraryRootDir(ctx->config());
    const QString dbPath = janus::core::ScreenshotLibraryStore::defaultDatabasePath(libRoot);
    if (!QFileInfo::exists(dbPath))
        return std::nullopt;

    janus::core::ScreenshotLibraryStore store(dbPath);
    if (!store.open())
        return std::nullopt;

    if (libRootOut) *libRootOut = libRoot;
    if (dbPathOut)  *dbPathOut  = dbPath;

    if (const auto direct = store.recordByOrigPath(openPath))
        return direct;

    const QString stagedStem = janus::uikit::PngClipboardExporter::extractStagedDragOriginalStem(openPath);
    if (stagedStem.isEmpty())
        return std::nullopt;

    return store.recordByOrigStem(stagedStem);
}

bool imagesMatchVisiblePremul(const QImage& a, const QImage& b) {
    if (a.size() != b.size() || a.isNull() || b.isNull())
        return false;
    const QImage pa = a.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    const QImage pb = b.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    if (pa.size() != pb.size())
        return false;
    const int rowBytes = pa.width() * 4;
    for (int y = 0; y < pa.height(); ++y) {
        const uchar* ra = pa.constScanLine(y);
        const uchar* rb = pb.constScanLine(y);
        for (int i = 0; i < rowBytes; ++i) {
            if (std::abs(int(ra[i]) - int(rb[i])) > 2)
                return false;
        }
    }
    return true;
}

bool imagesExactPremulEqual(const QImage& a, const QImage& b) {
    if (a.size() != b.size() || a.isNull() || b.isNull())
        return false;
    const bool deep = janus::core::isDeepColor(a) || janus::core::isDeepColor(b);
    const QImage::Format fmt = deep ? QImage::Format_RGBA64_Premultiplied
                                    : QImage::Format_RGBA8888_Premultiplied;
    const QImage pa = a.convertToFormat(fmt);
    const QImage pb = b.convertToFormat(fmt);
    if (pa.size() != pb.size())
        return false;
    const size_t rowBytes = static_cast<size_t>(pa.width()) * (deep ? 8u : 4u);
    for (int y = 0; y < pa.height(); ++y) {
        if (std::memcmp(pa.constScanLine(y), pb.constScanLine(y), rowBytes) != 0)
            return false;
    }
    return true;
}

bool isTempScreenshotCaptureFile(const QString& filePath) {
    if (filePath.trimmed().isEmpty())
        return false;
    const QFileInfo fi(filePath);
    if (!fi.fileName().startsWith(QStringLiteral("screenshot_"), Qt::CaseInsensitive)
        || fi.suffix().compare(QStringLiteral("png"), Qt::CaseInsensitive) != 0) {
        return false;
    }
    const QString expectedDir = QDir::cleanPath(
        QDir::tempPath() + QStringLiteral("/JanusPic/screenshots"));
    return QDir::cleanPath(fi.absolutePath()).compare(
               expectedDir, Qt::CaseInsensitive) == 0;
}

bool writeLosslessPngAtomically(const QString& targetPath, const QImage& image) {
    QByteArray pngBytes;
    if (janus::core::JxlLosslessCodec::encodeLosslessPng(image, pngBytes, 60)
            != janus::core::JxlCodecStatus::Ok
        || pngBytes.isEmpty()) {
        return false;
    }
    QSaveFile save(targetPath);
    if (!save.open(QIODevice::WriteOnly))
        return false;
    if (save.write(pngBytes) != pngBytes.size() || !save.commit()) {
        save.cancelWriting();
        return false;
    }
    return true;
}

class AnnotationPlugin final : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override {
        janus::plugin::PluginMetadata m;
        m.id        = QStringLiteral("com.janus.annotation");
        m.name      = QStringLiteral("Annotation");
        m.version   = QStringLiteral("1.0.0");
        m.author    = QStringLiteral("JanusPic");
        m.license   = QStringLiteral("Apache-2.0");
        m.abi       = QStringLiteral("janus-plugin-2.3");
        m.category  = QStringLiteral("edit");
        m.lazy      = true;
        m.load_mode = QStringLiteral("in-process");
        m.ui_anchors = {QStringLiteral("main_menu/plugins")};
        return m;
    }

    bool initialize(janus::core::ICoreContext* ctx) override {
        m_ctx = ctx;
        if (!m_ctx || !m_ctx->commands() || !m_ctx->services()) return false;
        m_edit = m_ctx->services()->get<janus::uikit::IImageEditUiService>();
        if (!m_edit) return false;

        registerShape(QStringLiteral("com.janus.annotation.rect"),
                      qtTrId("标注：矩形（框选）"),
                      QStringLiteral("Ctrl+Alt+1"), annotation::Type::Rect);
        registerShape(QStringLiteral("com.janus.annotation.ellipse"),
                      qtTrId("标注：椭圆（框选）"),
                      QStringLiteral("Ctrl+Alt+2"), annotation::Type::Ellipse);
        registerShape(QStringLiteral("com.janus.annotation.arrow"),
                      qtTrId("标注：箭头（框选）"),
                      QStringLiteral("Ctrl+Alt+3"), annotation::Type::Arrow);
        registerShape(QStringLiteral("com.janus.annotation.line"),
                      qtTrId("标注：直线（框选）"), QString(),
                      annotation::Type::Line);
        registerText();

        // 标注工作台：可视化多工具标注（矩形/椭圆/箭头/直线/画笔/文字 + 颜色/线宽/填充）。
        {
            janus::plugin::Command cmd;
            cmd.id      = QStringLiteral("com.janus.annotation.workbench");
            cmd.title   = qtTrId("标注工作台...");
            cmd.anchor  = QStringLiteral("main_menu/plugins");
            cmd.trigger = [this]() { onWorkbench(); };
            if (m_ctx->commands()->registerCommand(cmd)) m_commandIds << cmd.id;
        }

        registerSimple(QStringLiteral("com.janus.annotation.undo"),
                       qtTrId("撤销编辑"), QStringLiteral("Ctrl+Alt+Shift+Z"),
                       [this]() { if (m_edit) m_edit->undo(); });
        registerSimple(QStringLiteral("com.janus.annotation.redo"),
                       qtTrId("重做编辑"), QString(),
                       [this]() { if (m_edit) m_edit->redo(); });

        // The workbench owns vector undo; applied pixels use EditorSession.
        return !m_commandIds.isEmpty();
    }

    void shutdown() override {
        if (m_ctx && m_ctx->commands())
            for (const QString& id : std::as_const(m_commandIds))
                m_ctx->commands()->unregisterCommand(id);
        m_commandIds.clear();
        m_edit = nullptr;
        m_ctx = nullptr;
    }

private:
    void registerShape(const QString& id, const QString& title,
                       const QString& shortcut, annotation::Type type) {
        janus::plugin::Command cmd;
        cmd.id       = id;
        cmd.title    = title;
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = shortcut;
        cmd.trigger  = [this, type]() { beginShape(type); };
        if (m_ctx->commands()->registerCommand(cmd)) m_commandIds << id;
    }

    void registerText() {
        janus::plugin::Command cmd;
        cmd.id      = QStringLiteral("com.janus.annotation.text");
        cmd.title   = qtTrId("标注：文字（框选定位）");
        cmd.anchor  = QStringLiteral("main_menu/plugins");
        cmd.trigger = [this]() { beginText(); };
        if (m_ctx->commands()->registerCommand(cmd))
            m_commandIds << cmd.id;
    }

    void registerSimple(const QString& id, const QString& title,
                        const QString& shortcut, std::function<void()> fn) {
        janus::plugin::Command cmd;
        cmd.id       = id;
        cmd.title    = title;
        cmd.anchor   = QStringLiteral("main_menu/plugins");
        cmd.shortcut = shortcut;
        cmd.trigger  = std::move(fn);
        if (m_ctx->commands()->registerCommand(cmd)) m_commandIds << id;
    }

    void commitAdd(const annotation::Item& item) {
        const auto snapshot = m_edit->captureSnapshot();
        if (!snapshot.isValid()) return;
        annotation::Document after;
        after.add(item);
        m_edit->applyRaster(after.flatten(snapshot.image), qtTrId("标注"), QString(), snapshot.version);
    }

    // 打开标注工作台对话框；若当前图片源自截屏专栏，则从无损净底原图 + annotation_json
    // 完整恢复可移动/修改/删除的矢量图层，并在应用时同步写回截屏专栏索引。
    void onWorkbench() {
        if (!m_edit) return;
        const auto snapshot = m_edit->captureSnapshot();
        const QImage before = snapshot.image;
        if (before.isNull()) return;

        const QString openPath = (m_ctx && m_ctx->document() && m_ctx->document()->isOpen())
            ? m_ctx->document()->currentPath()
            : QString{};
        QString libRoot;
        QString dbPath;
        auto libRec = tryFindLibraryRecord(m_ctx, openPath, &libRoot, &dbPath);
        std::optional<janus::uikit::ScreenshotWorkbenchHandoff> handoff;
        if (!libRec.has_value() && !openPath.trimmed().isEmpty()) {
            handoff = janus::uikit::ScreenshotPostPipeline::findWorkbenchHandoff(openPath);
        }

        QImage baseForWorkbench = before;
        QString initialAnnotationJson;
        if (libRec.has_value()) {
            const QImage cleanOrig = janus::uikit::PngClipboardExporter::loadCompositedRgba(
                libRec->origPath, QString{});
            const QImage expectedViewerImg = libRec->annotationJson.trimmed().isEmpty()
                ? cleanOrig
                : janus::uikit::PngClipboardExporter::loadCompositedRgba(
                      libRec->origPath, libRec->annotationJson);
            if (!cleanOrig.isNull() && imagesMatchVisiblePremul(before, expectedViewerImg)) {
                baseForWorkbench = cleanOrig;
                initialAnnotationJson = libRec->annotationJson;
            } else {
                // User already cropped/edited the image in EditorSession before opening workbench;
                // annotate the current raster snapshot instead of clobbering the un-cropped library item.
                libRec.reset();
            }
        } else if (handoff.has_value()) {
            if (!handoff->rawBaseImage.isNull()
                && imagesMatchVisiblePremul(before, handoff->expectedDisplayImage)) {
                baseForWorkbench = handoff->rawBaseImage;
                initialAnnotationJson = handoff->annotationJson;
            } else {
                janus::uikit::ScreenshotPostPipeline::discardWorkbenchHandoffForPath(openPath);
                handoff.reset();
            }
        }

        annotation::AnnotationDialog dlg(baseForWorkbench, janus::uikit::hostWindowParent(m_ctx));
        if (!initialAnnotationJson.trimmed().isEmpty()) {
            janus::uikit::VectorAnnotationDoc restoredVec;
            if (restoredVec.fromJson(initialAnnotationJson)) {
                dlg.setInitialDocument(toPluginDocument(restoredVec));
            }
        }

        m_edit->adoptEditorDialog(&dlg);   // 片2:可见期品红,exec 返回析构自动回青
        if (dlg.exec() != QDialog::Accepted) return;

        if (handoff.has_value()) {
            const janus::uikit::VectorAnnotationDoc afterVec = toSharedVectorDocument(*dlg.document());
            const QString newJson = afterVec.isEmpty() ? QString{} : afterVec.toJson();
            QImage afterImg = afterVec.isEmpty() ? baseForWorkbench : afterVec.flatten(baseForWorkbench);

            janus::core::ScreenshotRecord settledRec;
            QString settledLibRoot;
            QString settledDbPath;
            const auto commitSt = janus::uikit::ScreenshotPostPipeline::commitWorkbenchHandoffUpdate(
                openPath, newJson, afterImg, &settledRec, &settledLibRoot, &settledDbPath);

            if (commitSt == janus::uikit::ScreenshotWorkbenchCommitStatus::SyncedToLibrary) {
                if (m_ctx && m_ctx->eventBus()) {
                    QVariantMap payload;
                    payload.insert(QStringLiteral("id"), settledRec.id);
                    payload.insert(QStringLiteral("origPath"), settledRec.origPath);
                    m_ctx->eventBus()->publish(
                        QString::fromLatin1(janus::uikit::screenshot_topics::kScreenshotArchived), payload);
                }
                const QString nextViewerPath = newJson.isEmpty()
                    ? settledRec.origPath
                    : janus::uikit::PngClipboardExporter::materializePngForExternalDrag(
                          settledRec.origPath, settledRec.sha256, newJson);
                if (!nextViewerPath.isEmpty() && QFileInfo::exists(nextViewerPath)
                    && m_ctx && m_ctx->document()
                    && QDir::cleanPath(nextViewerPath).compare(
                           QDir::cleanPath(openPath), Qt::CaseInsensitive) != 0) {
                    if (m_ctx->navigator())
                        m_ctx->navigator()->setCurrent(nextViewerPath);
                    if (m_ctx->document()->open(nextViewerPath)) {
                        janus::uikit::ScreenshotPostPipeline::discardWorkbenchHandoffForPath(openPath);
                        if (isTempScreenshotCaptureFile(openPath))
                            QFile::remove(openPath);
                        return;
                    }
                }
            } else if (commitSt == janus::uikit::ScreenshotWorkbenchCommitStatus::DeferredPendingArchive
                       || commitSt == janus::uikit::ScreenshotWorkbenchCommitStatus::UpdatedLocalOnly) {
                if (!afterImg.isNull() && !imagesExactPremulEqual(afterImg, before)) {
                    if (isTempScreenshotCaptureFile(openPath)
                        && writeLosslessPngAtomically(openPath, afterImg)
                        && m_ctx && m_ctx->document()) {
                        m_ctx->document()->invalidate(openPath);
                        if (m_ctx->document()->open(openPath))
                            return;
                    }
                    afterImg.setDevicePixelRatio(before.devicePixelRatio());
                    m_edit->applyRaster(afterImg,
                                        qtTrId("标注 · %1 个图层").arg(dlg.document()->count()),
                                        QString(), snapshot.version);
                }
                return;
            }

            if (!afterImg.isNull() && !imagesExactPremulEqual(afterImg, before)) {
                afterImg.setDevicePixelRatio(before.devicePixelRatio());
                m_edit->applyRaster(afterImg,
                                    qtTrId("标注 · %1 个图层").arg(dlg.document()->count()),
                                    QString(), snapshot.version);
            }
            return;
        }

        if (libRec.has_value() && !dbPath.isEmpty()) {
            const janus::uikit::VectorAnnotationDoc afterVec = toSharedVectorDocument(*dlg.document());
            const QString newJson = afterVec.isEmpty() ? QString{} : afterVec.toJson();
            QImage afterImg = afterVec.isEmpty() ? baseForWorkbench : afterVec.flatten(baseForWorkbench);

            janus::core::ScreenshotLibraryStore store(dbPath);
            if (store.open()) {
                const QString stem = QFileInfo(libRec->origPath).completeBaseName();
                const QString newThumb = janus::uikit::ScreenshotPostPipeline::generateThumbnailFile(
                    afterImg, libRoot, stem);
                store.updateAnnotation(libRec->id, newJson, newThumb);
            }
            if (m_ctx && m_ctx->eventBus()) {
                QVariantMap payload;
                payload.insert(QStringLiteral("id"), libRec->id);
                payload.insert(QStringLiteral("origPath"), libRec->origPath);
                m_ctx->eventBus()->publish(
                    QString::fromLatin1(janus::uikit::screenshot_topics::kScreenshotArchived), payload);
            }

            const QString nextViewerPath = newJson.isEmpty()
                ? libRec->origPath
                : janus::uikit::PngClipboardExporter::materializePngForExternalDrag(
                      libRec->origPath, libRec->sha256, newJson);
            if (!nextViewerPath.isEmpty() && QFileInfo::exists(nextViewerPath)
                && m_ctx && m_ctx->document()
                && QDir::cleanPath(nextViewerPath).compare(
                       QDir::cleanPath(openPath), Qt::CaseInsensitive) != 0) {
                if (newJson.isEmpty() && m_ctx->navigator())
                    m_ctx->navigator()->setCurrent(nextViewerPath);
                if (m_ctx->document()->open(nextViewerPath))
                    return;
            }

            if (!afterImg.isNull() && !imagesExactPremulEqual(afterImg, before)) {
                afterImg.setDevicePixelRatio(before.devicePixelRatio());
                m_edit->applyRaster(afterImg,
                                    qtTrId("标注 · %1 个图层").arg(dlg.document()->count()),
                                    QString(), snapshot.version);
            }
            return;
        }

        const QImage after = dlg.result();
        if (after.isNull() || after == before) return;
        m_edit->applyRaster(after, qtTrId("标注 · %1 个图层").arg(dlg.document()->count()), QString(),
                            snapshot.version);
    }

    void beginShape(annotation::Type type) {
        if (!m_edit || m_edit->currentImage().isNull()) return;
        m_edit->setRegionSelectionHint(qtTrId("标注"), qtTrId("拖动绘制，松开即放下"),
                                       QStringLiteral("annotate"), 2);
        m_edit->beginRegionSelection(0.0, [this, type](const QRect& rect) {
            if (!rect.isValid()) return;   // Esc 取消
            annotation::Item it;
            it.type = type;
            it.color = QColor(220, 30, 30);
            it.lineWidth = 3;
            if (type == annotation::Type::Arrow || type == annotation::Type::Line)
                it.points = {rect.topLeft(), rect.bottomRight()};   // 对角线为线段
            else
                it.points = {rect.topLeft(), rect.bottomRight()};   // 矩形/椭圆为对角框
            commitAdd(it);
        });
    }

    void beginText() {
        if (!m_edit) return;
        const auto snapshot = m_edit->captureSnapshot();
        if (!snapshot.isValid()) return;
        bool ok = false;
        const QString text = QInputDialog::getText(
            janus::uikit::hostWindowParent(m_ctx), qtTrId("文字标注"), qtTrId("内容:"),
            QLineEdit::Normal, QString(), &ok);
        if (!ok || text.isEmpty() || !m_edit->isCurrent(snapshot.version)) return;
        m_edit->setRegionSelectionHint(qtTrId("文字标注"), qtTrId("框高决定字号，松开即放下"),
                                       QStringLiteral("type"), 2);
        m_edit->beginRegionSelection(0.0, [this, text](const QRect& rect) {
            if (!rect.isValid()) return;
            annotation::Item it;
            it.type = annotation::Type::Text;
            it.text = text;
            it.color = QColor(220, 30, 30);
            it.fontPointSize = qMax(8, rect.height());   // 框高决定字号
            it.points = {QPoint(rect.left(), rect.bottom())};   // 基线左端
            commitAdd(it);
        });
    }

    janus::core::ICoreContext*      m_ctx  = nullptr;
    janus::uikit::IImageEditUiService* m_edit = nullptr;
    QStringList                     m_commandIds;
};

}  // namespace

JANUS_PLUGIN_EXPORT(AnnotationPlugin)
