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
    static bool copyRgbaImageToClipboard(const QImage& image);

    // Converts an archived .jxl (or .png) screenshot into a staged .png file suitable for
    // external drag-out (text/uri-list) and returns its absolute file path.
    static QString materializePngForExternalDrag(const QString& archivedOrigPath,
                                                 const QString& sha256Hex = {},
                                                 QString* errorOut = nullptr);

    // Builds a ready-to-drag QMimeData containing file:// PNG URLs (and image/png for single selection).
    static std::unique_ptr<QMimeData> createExternalPngDragMimeData(
        const QStringList& archivedOrigPaths,
        const QStringList& sha256List = {});

    static QString dragStagingDirectory();
    static int     cleanupExpiredDragStagingFiles(int maxAgeDays = 7);
};

}  // namespace janus::uikit
