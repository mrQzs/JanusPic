#include "ZipCentralDirectory.h"

#include "CodecFileAdapters.h"
#include "janus/base/ParallelStrips.h"

#include <QCollator>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QThread>
#include <QTime>
#include <QTimeZone>

#if defined(JANUS_HAS_ZLIB) && JANUS_HAS_ZLIB && defined(JANUS_HAS_LIBARCHIVE)
#include <zlib.h>
#endif

#include <algorithm>
#include <atomic>
#include <cstring>

namespace janus::core {

#if defined(JANUS_HAS_ZLIB) && JANUS_HAS_ZLIB && defined(JANUS_HAS_LIBARCHIVE)

namespace {

constexpr quint32 kSigLocalFileHeader = 0x04034B50u;
constexpr quint32 kSigCentralDirFile  = 0x02014B50u;
constexpr quint32 kSigEocd            = 0x06054B50u;
constexpr quint32 kSigZip64EocdRecord = 0x06064B50u;
constexpr quint32 kSigZip64Locator    = 0x07064B50u;

inline quint16 readLe16(const uchar* p) noexcept {
    return quint16(quint16(p[0]) | (quint16(p[1]) << 8));
}

inline quint32 readLe32(const uchar* p) noexcept {
    return quint32(p[0])
         | (quint32(p[1]) << 8)
         | (quint32(p[2]) << 16)
         | (quint32(p[3]) << 24);
}

inline quint64 readLe64(const uchar* p) noexcept {
    return quint64(readLe32(p)) | (quint64(readLe32(p + 4)) << 32);
}

qint64 dosDateTimeToSecs(quint16 dosTime, quint16 dosDate) noexcept {
    if (dosDate == 0) return 0;
    const int year  = int((dosDate >> 9) & 0x7Fu) + 1980;
    const int month = int((dosDate >> 5) & 0x0Fu);
    const int day   = int(dosDate & 0x1Fu);
    const int hour  = int((dosTime >> 11) & 0x1Fu);
    const int min   = int((dosTime >> 5) & 0x3Fu);
    const int sec   = int(dosTime & 0x1Fu) * 2;
    const QDate d(year, month, day);
    const QTime t(hour, min, std::min(sec, 59));
    if (!d.isValid() || !t.isValid()) return 0;
    return QDateTime(d, t, QTimeZone::UTC).toSecsSinceEpoch();
}

struct ZipImageRecord {
    int     physOrder        = 0;
    int     naturalId        = -1;
    quint16 method           = 0;   // 0 = Store, 8 = Deflate
    quint32 expectedCrc32    = 0;
    quint64 compressedSize   = 0;
    quint64 uncompressedSize = 0;
    quint64 dataOffset       = 0;
    qint64  mtimeSecs        = 0;
    QString displayPath;
    QString sortKey;
    QString suffix;
    QString finalFilePath;
};

struct ParsedCentralDir {
    QVector<ZipImageRecord> images;
    ArchiveScanSummary      summary;
};

enum class ParseCdResult {
    Ok,
    PolicyAbort,
    FallbackToLibArchive
};

ParseCdResult parseCentralDirectory(
    const uchar* map,
    quint64 fileSize,
    const QStringList& imageExtensionsLower,
    const ArchiveBudget& budget,
    const std::function<bool()>& cancelled,
    const std::function<bool()>& overTime,
    ParsedCentralDir& out,
    ArchiveOpenStatus& outAbortStatus) {
    out = {};
    outAbortStatus = ArchiveOpenStatus::Ok;

    if (!map || fileSize < 22) return ParseCdResult::FallbackToLibArchive;

    // Locate End of Central Directory (EOCD) within the trailing 65,557 bytes.
    const quint64 maxBack = std::min<quint64>(fileSize, 22ull + 65535ull);
    const quint64 minPos  = fileSize - maxBack;
    qint64 eocdPos = -1;
    for (qint64 pos = qint64(fileSize) - 22; pos >= qint64(minPos); --pos) {
        const uchar* p = map + pos;
        if (p[0] == 'P' && p[1] == 'K' && p[2] == 0x05 && p[3] == 0x06) {
            const quint16 commentLen = readLe16(p + 20);
            if (quint64(pos) + 22ull + quint64(commentLen) == fileSize) {
                eocdPos = pos;
                break;
            }
        }
    }
    if (eocdPos < 0) return ParseCdResult::FallbackToLibArchive;

    const uchar* eocd = map + eocdPos;
    const quint16 diskNum      = readLe16(eocd + 4);
    const quint16 cdDiskNum    = readLe16(eocd + 6);
    const quint16 diskEntries  = readLe16(eocd + 8);
    const quint16 totalEntries16 = readLe16(eocd + 10);
    const quint32 cdSize32     = readLe32(eocd + 12);
    const quint32 cdOffset32   = readLe32(eocd + 16);

    quint64 totalEntries = totalEntries16;
    quint64 cdSize       = cdSize32;
    quint64 cdOffset     = cdOffset32;

    // Check ZIP64 EOCD Locator (20 bytes immediately preceding EOCD).
    if (eocdPos >= 20 && readLe32(map + eocdPos - 20) == kSigZip64Locator) {
        const uchar* loc = map + eocdPos - 20;
        const quint32 z64CdDisk    = readLe32(loc + 4);
        const quint64 z64EocdOff   = readLe64(loc + 8);
        const quint32 z64TotalDisk = readLe32(loc + 16);
        const quint64 locatorPos   = quint64(eocdPos) - 20ull;
        if (z64CdDisk != 0 || z64TotalDisk > 1 || locatorPos < 56ull || z64EocdOff > locatorPos - 56ull)
            return ParseCdResult::FallbackToLibArchive;

        const uchar* z64 = map + z64EocdOff;
        if (readLe32(z64) != kSigZip64EocdRecord)
            return ParseCdResult::FallbackToLibArchive;
        const quint32 z64DiskNum   = readLe32(z64 + 16);
        const quint32 z64CdDiskNum = readLe32(z64 + 20);
        const quint64 z64DiskEnt   = readLe64(z64 + 24);
        const quint64 z64TotalEnt  = readLe64(z64 + 32);
        if (z64DiskNum != 0 || z64CdDiskNum != 0 || z64DiskEnt != z64TotalEnt)
            return ParseCdResult::FallbackToLibArchive;
        totalEntries = z64TotalEnt;
        cdSize       = readLe64(z64 + 40);
        cdOffset     = readLe64(z64 + 48);
    } else {
        if (diskNum != 0 || cdDiskNum != 0 || diskEntries != totalEntries16)
            return ParseCdResult::FallbackToLibArchive;
        if (totalEntries16 == 0xFFFFu || cdSize32 == 0xFFFFFFFFu || cdOffset32 == 0xFFFFFFFFu)
            return ParseCdResult::FallbackToLibArchive;
    }

    if (cdOffset > fileSize || cdSize > fileSize - cdOffset)
        return ParseCdResult::FallbackToLibArchive;

    quint64 cursor = cdOffset;
    const quint64 cdEnd = cdOffset + cdSize;
    int entryCount = 0;

    while (cursor < cdEnd) {
        if (cancelled && cancelled()) {
            outAbortStatus = ArchiveOpenStatus::Cancelled;
            return ParseCdResult::PolicyAbort;
        }
        if (overTime && overTime()) {
            outAbortStatus = ArchiveOpenStatus::BudgetExceeded;
            return ParseCdResult::PolicyAbort;
        }
        if (cdEnd - cursor < 46ull)
            return ParseCdResult::FallbackToLibArchive;

        const uchar* cdfh = map + cursor;
        if (readLe32(cdfh) != kSigCentralDirFile)
            return ParseCdResult::FallbackToLibArchive;

        if (++entryCount > budget.maxEntryCount) {
            outAbortStatus = ArchiveOpenStatus::BudgetExceeded;
            return ParseCdResult::PolicyAbort;
        }

        const quint16 versionMadeBy = readLe16(cdfh + 4);
        const quint16 gpbf          = readLe16(cdfh + 8);
        const quint16 method        = readLe16(cdfh + 10);
        const quint16 dosTime       = readLe16(cdfh + 12);
        const quint16 dosDate       = readLe16(cdfh + 14);
        const quint32 crc           = readLe32(cdfh + 16);
        const quint32 comp32        = readLe32(cdfh + 20);
        const quint32 uncomp32      = readLe32(cdfh + 24);
        const quint16 nameLen       = readLe16(cdfh + 28);
        const quint16 extraLen      = readLe16(cdfh + 30);
        const quint16 commentLen    = readLe16(cdfh + 32);
        const quint16 diskStart16   = readLe16(cdfh + 34);
        const quint32 externalAttr  = readLe32(cdfh + 38);
        const quint32 localOff32    = readLe32(cdfh + 42);

        const quint64 recordLen = 46ull + quint64(nameLen) + quint64(extraLen) + quint64(commentLen);
        if (cdEnd - cursor < recordLen)
            return ParseCdResult::FallbackToLibArchive;

        // Encrypted entries (traditional PKWARE / strong / WinZip AES): delegate to
        // libarchive so its authoritative pure/mixed encryption state machine runs.
        if ((gpbf & 0x0001u) != 0 || (gpbf & 0x0040u) != 0 || method == 99u)
            return ParseCdResult::FallbackToLibArchive;

        quint64 uncompSize = uncomp32;
        quint64 compSize   = comp32;
        quint64 localOff   = localOff32;
        quint32 diskStart  = diskStart16;
        qint64  mtimeSecs  = dosDateTimeToSecs(dosTime, dosDate);

        // Parse extra fields (ZIP64 0x0001 & Extended Timestamp 0x5455).
        const uchar* extraBase = cdfh + 46 + nameLen;
        quint64 extraPos = 0;
        while (extraPos + 4ull <= extraLen) {
            const quint16 tag  = readLe16(extraBase + extraPos);
            const quint16 dlen = readLe16(extraBase + extraPos + 2);
            if (extraPos + 4ull + dlen > extraLen) break;
            const uchar* dptr = extraBase + extraPos + 4;
            if (tag == 0x0001u) {
                quint64 zpos = 0;
                if (uncomp32 == 0xFFFFFFFFu) {
                    if (zpos + 8ull > dlen) return ParseCdResult::FallbackToLibArchive;
                    uncompSize = readLe64(dptr + zpos);
                    zpos += 8ull;
                }
                if (comp32 == 0xFFFFFFFFu) {
                    if (zpos + 8ull > dlen) return ParseCdResult::FallbackToLibArchive;
                    compSize = readLe64(dptr + zpos);
                    zpos += 8ull;
                }
                if (localOff32 == 0xFFFFFFFFu) {
                    if (zpos + 8ull > dlen) return ParseCdResult::FallbackToLibArchive;
                    localOff = readLe64(dptr + zpos);
                    zpos += 8ull;
                }
                if (diskStart16 == 0xFFFFu && zpos + 4ull <= dlen) {
                    diskStart = readLe32(dptr + zpos);
                }
            } else if (tag == 0x5455u && dlen >= 5u && (dptr[0] & 0x01u) != 0) {
                mtimeSecs = qint64(qint32(readLe32(dptr + 1)));
            }
            extraPos += 4ull + dlen;
        }
        if (diskStart != 0) return ParseCdResult::FallbackToLibArchive;

        const QByteArray rawName(reinterpret_cast<const char*>(cdfh + 46), int(nameLen));
        const bool isUtf8Flag = (gpbf & 0x0800u) != 0;
        const QString displayPath = ArchiveExtractor::decodePathname(
            isUtf8Flag ? rawName.constData() : nullptr,
            rawName.constData());

        cursor += recordLen;

        // Classify directory / symlink / non-regular entries.
        const quint8 hostOs = quint8(versionMadeBy >> 8);
        const quint32 posixType = (hostOs == 3u || hostOs == 19u)
            ? ((externalAttr >> 16) & 0170000u)
            : 0u;
        const bool trailingSlash =
            rawName.endsWith('/') || rawName.endsWith('\\') ||
            displayPath.endsWith(QLatin1Char('/')) || displayPath.endsWith(QLatin1Char('\\'));
        const bool isDosDir = (posixType == 0u) && ((externalAttr & 0x10u) != 0u);

        if (posixType == 0040000u || trailingSlash || isDosDir) {
            ++out.summary.folders;
            continue;
        }
        if (posixType != 0u && posixType != 0100000u) {
            // Symlink (0120000) or special file (FIFO/device/socket): skip safely.
            continue;
        }

        const QString suffix = QFileInfo(displayPath).suffix().toLower();
        if (suffix.isEmpty() || !imageExtensionsLower.contains(suffix)) {
            ++out.summary.otherFiles;
            continue;
        }

        // Only Store (0) and Deflate (8) are handled here; LZMA/BZip2/Zstd/Deflate64
        // seamlessly fall back to libarchive.
        if (method != 0u && method != 8u)
            return ParseCdResult::FallbackToLibArchive;

        if (uncompSize > budget.maxEntryBytes) {
            outAbortStatus = ArchiveOpenStatus::BudgetExceeded;
            return ParseCdResult::PolicyAbort;
        }

        // Validate Local File Header upfront so truncated archives immediately
        // fall back to libarchive's salvage path before touching destDir.
        if (localOff > fileSize || fileSize - localOff < 30ull)
            return ParseCdResult::FallbackToLibArchive;
        const uchar* lfh = map + localOff;
        if (readLe32(lfh) != kSigLocalFileHeader)
            return ParseCdResult::FallbackToLibArchive;
        const quint16 lfhNameLen  = readLe16(lfh + 26);
        const quint16 lfhExtraLen = readLe16(lfh + 28);
        const quint64 lfhTotal    = 30ull + quint64(lfhNameLen) + quint64(lfhExtraLen);
        if (fileSize - localOff < lfhTotal)
            return ParseCdResult::FallbackToLibArchive;
        const quint64 dataOff = localOff + lfhTotal;
        if (compSize > fileSize - dataOff)
            return ParseCdResult::FallbackToLibArchive;

        ZipImageRecord rec;
        rec.physOrder        = int(out.images.size());
        rec.method           = method;
        rec.expectedCrc32    = crc;
        rec.compressedSize   = compSize;
        rec.uncompressedSize = uncompSize;
        rec.dataOffset       = dataOff;
        rec.mtimeSecs        = mtimeSecs;
        rec.displayPath      = displayPath;
        rec.sortKey          = displayPath;
        rec.sortKey.replace(QLatin1Char('\\'), QLatin1Char('/'));
        rec.suffix           = suffix;
        out.images.append(std::move(rec));
    }

    // If EOCD declared entries but CD was empty/mismatched, fall back to libarchive.
    if (quint64(entryCount) != totalEntries)
        return ParseCdResult::FallbackToLibArchive;

    out.summary.entries = entryCount;
    return ParseCdResult::Ok;
}

void sortRecordsNatural(QVector<ZipImageRecord>& records, const QString& destDir) {
    const QCollator collator = detail::makeNaturalCollator();
    std::stable_sort(records.begin(), records.end(),
                     [&collator](const ZipImageRecord& a, const ZipImageRecord& b) {
                         return collator.compare(a.sortKey, b.sortKey) < 0;
                     });
    const QDir dir(destDir);
    for (int i = 0; i < records.size(); ++i) {
        records[i].naturalId = i;
        if (!destDir.isEmpty()) {
            const QString finalName = QStringLiteral("%1_%2")
                .arg(i, 5, 10, QLatin1Char('0'))
                .arg(ArchiveExtractor::safeBaseName(records[i].displayPath));
            records[i].finalFilePath = dir.absoluteFilePath(finalName);
        }
    }
}

enum class InflateSinkStatus {
    Ok,
    Cancelled,
    BudgetExceeded,
    DiskFull,
    CorruptData
};

template <typename WriteChunkFn>
InflateSinkStatus decompressRecordStream(
    const uchar* srcBase,
    const ZipImageRecord& rec,
    const ArchiveBudget& budget,
    const std::function<bool()>& cancelled,
    const std::function<bool()>& overTime,
    std::atomic<quint64>& totalWritten,
    std::atomic<quint64>& totalInputConsumed,
    std::atomic<int>& sharedAbortCode,
    quint64& outActualWritten,
    WriteChunkFn&& writeChunk) {
    outActualWritten = 0;
    constexpr size_t kChunkBytes = 64u * 1024u;
    uchar outBuf[kChunkBytes];
    uLong runningCrc = ::crc32(0L, Z_NULL, 0);

    const auto checkGuards = [&]() -> InflateSinkStatus {
        const int existing = sharedAbortCode.load(std::memory_order_relaxed);
        if (existing != 0) return static_cast<InflateSinkStatus>(existing);
        if (cancelled && cancelled()) return InflateSinkStatus::Cancelled;
        if (overTime && overTime())   return InflateSinkStatus::BudgetExceeded;
        return InflateSinkStatus::Ok;
    };

    if (const auto g = checkGuards(); g != InflateSinkStatus::Ok) return g;

    if (rec.method == 0u) {
        // Store (uncompressed): stream in 64 KiB chunks so per-block cancellation,
        // budget checks, and CRC-32 verification run identically to Deflate.
        if (rec.compressedSize != rec.uncompressedSize)
            return InflateSinkStatus::CorruptData;
        quint64 pos = 0;
        if (rec.compressedSize == 0) {
            if (rec.expectedCrc32 != 0u) return InflateSinkStatus::CorruptData;
            return InflateSinkStatus::Ok;
        }
        while (pos < rec.compressedSize) {
            if (const auto g = checkGuards(); g != InflateSinkStatus::Ok) return g;
            const size_t chunk = size_t(std::min<quint64>(kChunkBytes, rec.compressedSize - pos));
            const quint64 prevIn = totalInputConsumed.fetch_add(chunk, std::memory_order_relaxed);
            if (prevIn + chunk > budget.maxInputBytes)
                return InflateSinkStatus::BudgetExceeded;
            if (outActualWritten + chunk > budget.maxEntryBytes)
                return InflateSinkStatus::BudgetExceeded;
            const quint64 prevOut = totalWritten.fetch_add(chunk, std::memory_order_relaxed);
            if (prevOut + chunk > budget.maxSessionBytes)
                return InflateSinkStatus::BudgetExceeded;

            const uchar* slice = srcBase + rec.dataOffset + pos;
            runningCrc = ::crc32(runningCrc, slice, uInt(chunk));
            const InflateSinkStatus ws = writeChunk(slice, chunk, outActualWritten);
            if (ws != InflateSinkStatus::Ok) return ws;
            outActualWritten += chunk;
            pos += chunk;
        }
        if (quint32(runningCrc) != rec.expectedCrc32)
            return InflateSinkStatus::CorruptData;
        return InflateSinkStatus::Ok;
    }

    // Deflate (raw RFC 1951 stream, windowBits = -MAX_WBITS).
    z_stream zs{};
    if (::inflateInit2(&zs, -MAX_WBITS) != Z_OK)
        return InflateSinkStatus::CorruptData;
    struct ZStreamGuard {
        z_stream* s;
        ~ZStreamGuard() { ::inflateEnd(s); }
    } zguard{&zs};

    quint64 inRemaining = rec.compressedSize;
    const uchar* inCursor = srcBase + rec.dataOffset;
    int zret = Z_OK;

    while (zret != Z_STREAM_END) {
        if (const auto g = checkGuards(); g != InflateSinkStatus::Ok) return g;

        if (zs.avail_in == 0 && inRemaining > 0) {
            const uInt feed = uInt(std::min<quint64>(inRemaining, kChunkBytes));
            const quint64 prevIn = totalInputConsumed.fetch_add(feed, std::memory_order_relaxed);
            if (prevIn + feed > budget.maxInputBytes)
                return InflateSinkStatus::BudgetExceeded;
            zs.next_in  = const_cast<Bytef*>(inCursor);
            zs.avail_in = feed;
            inCursor    += feed;
            inRemaining -= feed;
        }

        zs.next_out  = outBuf;
        zs.avail_out = uInt(kChunkBytes);
        const uInt availInBefore = zs.avail_in;
        zret = ::inflate(&zs, Z_NO_FLUSH);
        if (zret != Z_OK && zret != Z_STREAM_END && zret != Z_BUF_ERROR)
            return InflateSinkStatus::CorruptData;

        const size_t have = kChunkBytes - zs.avail_out;
        if (have == 0 && zret == Z_BUF_ERROR && inRemaining == 0 && zs.avail_in == availInBefore)
            return InflateSinkStatus::CorruptData;

        if (have > 0) {
            if (outActualWritten + have > budget.maxEntryBytes)
                return InflateSinkStatus::BudgetExceeded;
            const quint64 prevOut = totalWritten.fetch_add(have, std::memory_order_relaxed);
            if (prevOut + have > budget.maxSessionBytes)
                return InflateSinkStatus::BudgetExceeded;

            runningCrc = ::crc32(runningCrc, outBuf, uInt(have));
            const InflateSinkStatus ws = writeChunk(outBuf, have, outActualWritten);
            if (ws != InflateSinkStatus::Ok) return ws;
            outActualWritten += have;
        }
    }

    if (outActualWritten != rec.uncompressedSize || quint32(runningCrc) != rec.expectedCrc32)
        return InflateSinkStatus::CorruptData;

    return InflateSinkStatus::Ok;
}

ArchiveOpenStatus sinkStatusToArchiveStatus(InflateSinkStatus s) noexcept {
    switch (s) {
    case InflateSinkStatus::Ok:             return ArchiveOpenStatus::Ok;
    case InflateSinkStatus::Cancelled:      return ArchiveOpenStatus::Cancelled;
    case InflateSinkStatus::BudgetExceeded: return ArchiveOpenStatus::BudgetExceeded;
    case InflateSinkStatus::DiskFull:       return ArchiveOpenStatus::DiskFull;
    case InflateSinkStatus::CorruptData:    return ArchiveOpenStatus::Corrupt;
    }
    return ArchiveOpenStatus::Corrupt;
}

}  // namespace

ZipExtractOutcome ZipCentralDirectory::tryExtractAll(
    const QString& archivePath,
    const QString& destDir,
    const QStringList& imageExtensionsLower,
    const ArchiveBudget& budget,
    const ExtractHooks& hooks,
    qint64 startMs,
    QVector<ArchiveEntry>& outEntries,
    ArchiveScanSummary& outSummary,
    ArchiveOpenStatus& outStatus) {
    outEntries.clear();
    outSummary = {};
    outStatus = ArchiveOpenStatus::Ok;

    QElapsedTimer timer;
    timer.start();
    const auto nowMs = [&]() -> qint64 {
        return hooks.nowMs ? hooks.nowMs() : (startMs + timer.elapsed());
    };
    const auto overTime = [&]() -> bool {
        return (nowMs() - startMs) > budget.maxElapsedMs;
    };
    const auto cancelled = [&]() -> bool {
        return hooks.shouldCancel && hooks.shouldCancel();
    };

    QFile file(archivePath);
    if (!file.open(QIODevice::ReadOnly))
        return ZipExtractOutcome::FallbackToLibArchive;

    const qint64 signedSize = file.size();
    if (signedSize < 22)
        return ZipExtractOutcome::FallbackToLibArchive;
    const quint64 fileSize = quint64(signedSize);

    uchar* mapped = file.map(0, signedSize);
    if (!mapped)
        return ZipExtractOutcome::FallbackToLibArchive;

    ParsedCentralDir parsed;
    ArchiveOpenStatus abortStatus = ArchiveOpenStatus::Ok;
    const ParseCdResult cdRes = parseCentralDirectory(
        mapped, fileSize, imageExtensionsLower, budget, cancelled, overTime,
        parsed, abortStatus);
    if (cdRes == ParseCdResult::FallbackToLibArchive)
        return ZipExtractOutcome::FallbackToLibArchive;
    outSummary = parsed.summary;
    if (cdRes == ParseCdResult::PolicyAbort) {
        outStatus = abortStatus;
        return ZipExtractOutcome::Handled;
    }

    if (parsed.images.isEmpty()) {
        outStatus = (parsed.summary.entries == 0)
            ? ArchiveOpenStatus::Empty
            : ArchiveOpenStatus::NoImages;
        return ZipExtractOutcome::Handled;
    }

    // Natural-sort upfront so every entry is written once directly to its final
    // <00000>_<safeBaseName> destination without any _raw_ -> final rename pass!
    sortRecordsNatural(parsed.images, destDir);

    const int count = int(parsed.images.size());
    outEntries.resize(count);

    std::atomic<quint64> totalWritten{0};
    std::atomic<quint64> totalInputConsumed{0};
    std::atomic<int> sharedAbortCode{0};
    std::atomic<bool> ioOpenFailed{false};

    auto extractRange = [&](int begin, int end) noexcept {
        for (int i = begin; i < end; ++i) {
            if (sharedAbortCode.load(std::memory_order_relaxed) != 0 ||
                ioOpenFailed.load(std::memory_order_relaxed))
                break;

            const ZipImageRecord& rec = parsed.images[i];
            QFile outF(rec.finalFilePath);
            if (!outF.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
                ioOpenFailed.store(true, std::memory_order_relaxed);
                break;
            }

            quint64 actualBytes = 0;
            const InflateSinkStatus st = decompressRecordStream(
                mapped, rec, budget, cancelled, overTime,
                totalWritten, totalInputConsumed, sharedAbortCode,
                actualBytes,
                [&](const uchar* chunkPtr, size_t chunkLen, quint64 writtenSoFar) -> InflateSinkStatus {
                    if (hooks.faultBeforeWrite &&
                        hooks.faultBeforeWrite(rec.physOrder, qint64(writtenSoFar))) {
                        return InflateSinkStatus::DiskFull;
                    }
                    if (outF.write(reinterpret_cast<const char*>(chunkPtr),
                                   qint64(chunkLen)) != qint64(chunkLen)) {
                        return InflateSinkStatus::DiskFull;
                    }
                    return InflateSinkStatus::Ok;
                });

            outF.close();
            if (st != InflateSinkStatus::Ok) {
                outF.remove();
                int expected = 0;
                sharedAbortCode.compare_exchange_strong(
                    expected, int(st), std::memory_order_relaxed);
                break;
            }

            ArchiveEntry ent;
            ent.id           = rec.naturalId;
            ent.displayPath  = rec.displayPath;
            ent.sortKey      = rec.sortKey;
            ent.suffix       = rec.suffix;
            ent.declaredSize = rec.uncompressedSize;
            ent.actualSize   = actualBytes;
            ent.tempFilePath = rec.finalFilePath;
            ent.mtimeSecs    = rec.mtimeSecs;
            ent.state        = EntryState::Materialized;
            outEntries[i]    = std::move(ent);
            if (hooks.onEntryReady) hooks.onEntryReady(outEntries[i]);
        }
    };

    // Keep fault-injection & small archives deterministic on the calling thread;
    // fan out multi-page ZIP/CBZ archives across pre-warmed ParallelStrips workers.
    const bool useParallel = (hooks.faultBeforeWrite == nullptr) && (count >= 4);
    if (useParallel) {
        const int maxWorkers = std::clamp(QThread::idealThreadCount(), 2, 16);
        janus::base::parallelForStrips(count, std::min(count, maxWorkers), extractRange);
    } else {
        extractRange(0, count);
    }

    const int finalAbort = sharedAbortCode.load(std::memory_order_relaxed);
    if (ioOpenFailed.load(std::memory_order_relaxed) || finalAbort != 0) {
        for (const ZipImageRecord& rec : parsed.images) {
            if (QFileInfo::exists(rec.finalFilePath))
                QFile::remove(rec.finalFilePath);
        }
        outEntries.clear();

        if (ioOpenFailed.load(std::memory_order_relaxed)) {
            outStatus = ArchiveOpenStatus::IoError;
            return ZipExtractOutcome::Handled;
        }
        const auto sinkSt = static_cast<InflateSinkStatus>(finalAbort);
        if (sinkSt == InflateSinkStatus::CorruptData) {
            // Delegate corrupt mid-stream ZIPs to libarchive so its salvage &
            // brokenAt summary rules remain the single source of truth.
            outSummary = {};
            return ZipExtractOutcome::FallbackToLibArchive;
        }
        outStatus = sinkStatusToArchiveStatus(sinkSt);
        return ZipExtractOutcome::Handled;
    }

    outStatus = ArchiveOpenStatus::Ok;
    return ZipExtractOutcome::Handled;
}

ArchiveOpenStatus ZipCentralDirectory::extractSinglePageBytes(
    const QString& archivePath,
    const QStringList& imageExtensionsLower,
    int naturalId,
    QByteArray& outBytes,
    QString* outDisplayPath,
    int* outTotalImages,
    const ArchiveBudget& budget) {
    outBytes.clear();
    if (outDisplayPath) outDisplayPath->clear();
    if (outTotalImages) *outTotalImages = 0;

    if (!QFileInfo::exists(archivePath))
        return ArchiveOpenStatus::IoError;

    QElapsedTimer timer;
    timer.start();
    const auto overTime = [&]() -> bool {
        return timer.elapsed() > budget.maxElapsedMs;
    };

    QFile file(archivePath);
    if (!file.open(QIODevice::ReadOnly))
        return ArchiveOpenStatus::IoError;
    const qint64 signedSize = file.size();
    if (signedSize < 22)
        return ArchiveOpenStatus::NotAnArchive;

    uchar* mapped = file.map(0, signedSize);
    if (!mapped)
        return ArchiveOpenStatus::IoError;

    ParsedCentralDir parsed;
    ArchiveOpenStatus abortStatus = ArchiveOpenStatus::Ok;
    const ParseCdResult cdRes = parseCentralDirectory(
        mapped, quint64(signedSize), imageExtensionsLower, budget,
        {}, overTime, parsed, abortStatus);
    if (cdRes == ParseCdResult::PolicyAbort) return abortStatus;
    if (cdRes != ParseCdResult::Ok) return ArchiveOpenStatus::NotAnArchive;

    if (outTotalImages) *outTotalImages = int(parsed.images.size());
    if (parsed.images.isEmpty()) {
        return (parsed.summary.entries == 0)
            ? ArchiveOpenStatus::Empty
            : ArchiveOpenStatus::NoImages;
    }

    sortRecordsNatural(parsed.images, QString());
    const int targetIdx = std::clamp(naturalId, 0, int(parsed.images.size()) - 1);
    const ZipImageRecord& rec = parsed.images[targetIdx];
    if (outDisplayPath) *outDisplayPath = rec.displayPath;
    if (rec.uncompressedSize > quint64((std::numeric_limits<qsizetype>::max)()))
        return ArchiveOpenStatus::BudgetExceeded;

    outBytes.reserve(qsizetype(rec.uncompressedSize));
    std::atomic<quint64> totalWritten{0};
    std::atomic<quint64> totalInputConsumed{0};
    std::atomic<int> sharedAbortCode{0};
    quint64 actualBytes = 0;

    const InflateSinkStatus st = decompressRecordStream(
        mapped, rec, budget, {}, overTime,
        totalWritten, totalInputConsumed, sharedAbortCode,
        actualBytes,
        [&](const uchar* chunkPtr, size_t chunkLen, quint64) -> InflateSinkStatus {
            outBytes.append(reinterpret_cast<const char*>(chunkPtr), qsizetype(chunkLen));
            return InflateSinkStatus::Ok;
        });

    if (st != InflateSinkStatus::Ok) {
        outBytes.clear();
        return sinkStatusToArchiveStatus(st);
    }
    return ArchiveOpenStatus::Ok;
}

#else  // !JANUS_HAS_ZLIB

ZipExtractOutcome ZipCentralDirectory::tryExtractAll(
    const QString&, const QString&, const QStringList&,
    const ArchiveBudget&, const ExtractHooks&, qint64,
    QVector<ArchiveEntry>&, ArchiveScanSummary&, ArchiveOpenStatus&) {
    return ZipExtractOutcome::FallbackToLibArchive;
}

ArchiveOpenStatus ZipCentralDirectory::extractSinglePageBytes(
    const QString&, const QStringList&, int, QByteArray&,
    QString*, int*, const ArchiveBudget&) {
    return ArchiveOpenStatus::NotAnArchive;
}

#endif  // JANUS_HAS_ZLIB

}  // namespace janus::core
