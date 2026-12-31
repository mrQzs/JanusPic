#pragma once

#include "janus/uikit/janus_uikit_export.h"

#include <QImage>
#include <QMimeData>
#include <QString>
#include <QStringList>

#include <memory>

namespace janus::uikit {

// Hot-exit PNG/RGBA compatibility bridge:
// 1) Writes straight 4-channel RGBA QImage + "image/png" + Windows "PNG" clipboard MIME
//    so external apps (WeChat, Browser, Docs, Figma) preserve rounded-corner transparency.
// 2) Materializes bit-exact .png files in a 7-day auto-expiring drag staging directory
//    when dragging .jxl archived screenshots out of the Screenshots Library.
class JANUS_UI_KIT_API PngClipboardExporter final {
public:
    // F-C3: Unified multi-exit non-destructive annotation compositor hook (for M2 VectorAnnotationDoc).
    // All external exits (viewer preview, clipboard copy, external drag-out, PNG/JPG/WebP export)
    // flow through loadCompositedRgba() and key drag staging on SHA-256(origSha256 | annotationJson).
    using AnnotationCompositorFn = QImage (*)(const QImage& rawBaseRgba, const QString& annotationJson);
    static void                   setAnnotationCompositor(AnnotationCompositorFn compositor) noexcept;
    static AnnotationCompositorFn annotationCompositor() noexcept;

    static QImage loadCompositedRgba(const QString& archivedOrigPath,
                                     const QString& annotationJson = {},
                                     QString* errorOut = nullptr);

    static bool exportCompositedRecordToFile(const QString& archivedOrigPath,
                                             const QString& annotationJson,
                                             const QString& targetExportPath,
                                             const char* formatName = "PNG",
                                             int quality = -1,
                                             QString* errorOut = nullptr);

    static bool copyRgbaImageToClipboard(const QImage& image);

    // Converts an archived .jxl (or .png) screenshot into a staged .png file suitable for
    // external drag-out (text/uri-list) and returns its absolute file path.
    static QString materializePngForExternalDrag(const QString& archivedOrigPath,
                                                 const QString& sha256Hex = {},
                                                 QString* errorOut = nullptr);
    static QString materializePngForExternalDrag(const QString& archivedOrigPath,
                                                 const QString& sha256Hex,
                                                 const QString& annotationJson,
                                                 QString* errorOut = nullptr);

    // Builds a ready-to-drag QMimeData containing file:// PNG URLs (and image/png for single selection).
    static std::unique_ptr<QMimeData> createExternalPngDragMimeData(
        const QStringList& archivedOrigPaths,
        const QStringList& sha256List = {},
        const QStringList& annotationJsonList = {});

    static QString dragStagingDirectory();
    static QString extractStagedDragOriginalStem(const QString& filePath);
    static int     cleanupExpiredDragStagingFiles(int maxAgeDays = 7);
};

}  // namespace janus::uikit
