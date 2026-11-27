#pragma once

#include "janus/core/janus_core_export.h"

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace janus::core {

struct XmpMetadata {
    int         rating = 0;                 // 0..5
    QString     title;                      // dc:title (x-default)
    QString     description;                // dc:description (x-default)
    QStringList keywords;                   // dc:subject (flat)
    QStringList hierarchicalKeywords;       // lr:hierarchicalSubject ("Parent|Child")
};

struct XmpSnapshot {
    bool       existed = false;
    qint64     mtimeMs = 0;
    qint64     size = 0;
    QByteArray sha256;

    bool matches(const XmpSnapshot& other) const noexcept {
        if (existed != other.existed) return false;
        if (!existed) return true;
        return sha256 == other.sha256;
    }
};

enum class XmpReadStatus {
    Ok,
    NotFound,
    ParseError,
    IoError,
    UnsupportedTarget,
};

struct XmpReadResult {
    XmpReadStatus status = XmpReadStatus::NotFound;
    QString       sidecarPath;
    XmpMetadata   metadata;
    XmpSnapshot   snapshot;
    QString       error;

    bool ok() const noexcept {
        return status == XmpReadStatus::Ok || status == XmpReadStatus::NotFound;
    }
};

enum class XmpWritePolicy {
    CheckConflict,
    ForceOverwrite,
};

enum class XmpWriteStatus {
    Ok,
    Conflict,
    ParseError,
    IoError,
    UnsupportedTarget,
};

struct XmpWriteResult {
    XmpWriteStatus status = XmpWriteStatus::Ok;
    QString        sidecarPath;
    XmpSnapshot    newSnapshot;
    QString        error;

    bool ok() const noexcept { return status == XmpWriteStatus::Ok; }
};

// Returns canonical write sidecar path "<imagePath>.xmp".
JANUS_CORE_API QString sidecarPathForImage(const QString& imagePath);
// Returns existing "<imagePath>.xmp" if present, else Lightroom-style "<stem>.xmp" if present,
// otherwise canonical "<imagePath>.xmp".
JANUS_CORE_API QString resolveSidecarPathForImage(const QString& imagePath);

// Captures current disk existence + SHA-256 snapshot of a sidecar file.
JANUS_CORE_API XmpSnapshot captureXmpSnapshot(const QString& sidecarPath,
                                              QString* errorOut = nullptr);

// Reads XMP sidecar for imagePath, preserving snapshot for subsequent conflict-checked writes.
JANUS_CORE_API XmpReadResult readXmpSidecar(const QString& imagePath);

// Atomically writes XMP metadata to the image's sidecar using QSaveFile.
// Unknown namespaces, attributes, and elements in an existing sidecar are preserved verbatim.
// Under CheckConflict, refuses to overwrite if the sidecar changed externally since expectedSnapshot.
JANUS_CORE_API XmpWriteResult writeXmpSidecar(
    const QString& imagePath,
    const XmpMetadata& metadata,
    const XmpSnapshot& expectedSnapshot,
    XmpWritePolicy policy = XmpWritePolicy::CheckConflict);

}  // namespace janus::core
