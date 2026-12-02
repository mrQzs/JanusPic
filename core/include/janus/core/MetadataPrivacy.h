#pragma once

#include "janus/core/ImageMetadata.h"
#include "janus/core/janus_core_export.h"

#include <QByteArray>
#include <QString>

#include <optional>

namespace janus::core {

enum class PrivacyStripMode {
    StripGpsOnly = 0,     // Remove GPS IFD (and XMP GPS tags), keep shooting EXIF intact
    StripAllPrivacy,      // Remove EXIF (except minimal Orientation if 2..8), XMP, IPTC, comments, PNG text/time
};

struct JANUS_CORE_API ExifEditableFields {
    QString dateTimeOriginal;   // "YYYY:MM:DD HH:MM:SS"
    int     orientation = 0;    // 0 = unset, 1..8 = EXIF Orientation
    QString artist;             // IFD0 0x013B
    QString copyright;          // IFD0 0x8298
    QString description;        // IFD0 0x010E
    bool    hasGps = false;
    bool    supported = false;  // true if container is JPEG / PNG / WebP
};

struct JANUS_CORE_API ExifEditRequest {
    std::optional<QString> dateTimeOriginal;   // nullopt = unchanged; empty = remove
    std::optional<int>     orientation;        // nullopt = unchanged; 1..8 = set; 0 = remove
    std::optional<QString> artist;             // nullopt = unchanged; empty = remove
    std::optional<QString> copyright;          // nullopt = unchanged; empty = remove
    std::optional<QString> description;        // nullopt = unchanged; empty = remove
    bool                   removeGps = false;
};

struct JANUS_CORE_API MetadataWriteResult {
    bool    ok = false;
    bool    lossless = true;
    bool    modified = false;
    bool    removedGps = false;
    int     removedSegments = 0;
    QString error;
};

// Detects whether the file header is a container supported for lossless metadata rewrite (JPEG/PNG/WebP).
JANUS_CORE_API bool isLosslessMetadataFormat(const QString& filePath);

// Validates strict EXIF timestamp syntax and calendar date: "YYYY:MM:DD HH:MM:SS".
JANUS_CORE_API bool isValidExifDateTime(const QString& text);

// Reads editable EXIF fields and GPS presence directly from JPEG/PNG/WebP containers without external libraries.
JANUS_CORE_API ExifEditableFields readEditableExif(const QString& filePath);

// Pure TIFF/EXIF snapshot parser for JPEG APP1, PNG eXIf, and WebP EXIF (used as fallback when libexif is absent
// or for non-JPEG containers).
JANUS_CORE_API ImageMetadata readContainerImageMetadata(const QString& filePath);

// Losslessly strips privacy metadata from JPEG, PNG, or WebP without re-encoding image pixels.
// Writes atomically via QSaveFile (supports both targetPath == sourcePath and saving a clean copy).
JANUS_CORE_API MetadataWriteResult stripPrivacyMetadata(const QString& sourcePath,
                                                        const QString& targetPath,
                                                        PrivacyStripMode mode);

// Losslessly edits common EXIF fields (DateTimeOriginal, Orientation, Artist, Copyright, Description)
// and optionally removes GPS metadata in JPEG, PNG, or WebP without re-encoding pixels.
JANUS_CORE_API MetadataWriteResult editExifMetadata(const QString& sourcePath,
                                                    const QString& targetPath,
                                                    const ExifEditRequest& request);

}  // namespace janus::core
