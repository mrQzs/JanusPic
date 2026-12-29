#pragma once

#include "ArchiveExtractor.h"

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

namespace janus::core {

enum class ZipExtractOutcome {
    Handled,
    FallbackToLibArchive
};

// Memory-mapped ZIP/CBZ Central Directory reader (EOCD + ZIP64) with:
//   1. < 1 ms EOCD parse + upfront natural-order sorting (zero _raw_<N> files,
//      zero QFile::rename syscalls).
//   2. < 5 ms zero-disk single-page memory extraction (extractSinglePageBytes)
//      for instant comic cover/first-page decoding.
//   3. Multi-core parallel inflate/store direct materialization via
//      janus::base::parallelForStrips while strictly honoring ArchiveBudget,
//      CRC-32 integrity, cancellation, and seamless libarchive fallback for
//      encrypted, non-Store/Deflate (LZMA/BZip2/Zstd), multi-disk, or
//      truncated archives.
class JANUS_CORE_API ZipCentralDirectory final {
public:
    static ZipExtractOutcome tryExtractAll(const QString& archivePath,
                                           const QString& destDir,
                                           const QStringList& imageExtensionsLower,
                                           const ArchiveBudget& budget,
                                           const ExtractHooks& hooks,
                                           qint64 startMs,
                                           QVector<ArchiveEntry>& outEntries,
                                           ArchiveScanSummary& outSummary,
                                           ArchiveOpenStatus& outStatus);

    // Zero-disk fast path: parses EOCD, natural-sorts image entries, and
    // inflates only the requested naturalId (0-based, typically 0 for first
    // page) directly from read-only mmap into outBytes.
    static ArchiveOpenStatus extractSinglePageBytes(
        const QString& archivePath,
        const QStringList& imageExtensionsLower,
        int naturalId,
        QByteArray& outBytes,
        QString* outDisplayPath = nullptr,
        int* outTotalImages = nullptr,
        const ArchiveBudget& budget = {});
};

}  // namespace janus::core
