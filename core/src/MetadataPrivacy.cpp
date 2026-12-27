#include "janus/core/MetadataPrivacy.h"

#include "BinaryCodecUtils.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

namespace janus::core {
namespace {

constexpr qint64 kMaxMetadataRewriteBytes = 256LL * 1024 * 1024;  // 256 MiB cap
constexpr int    kMaxIfdEntries           = 512;
constexpr int    kMaxJpegApp1Payload      = 65533;  // 0xFFFF - 2 length bytes

// TIFF/EXIF tag constants
constexpr quint16 kTagImageDescription = 0x010E;
constexpr quint16 kTagMake             = 0x010F;
constexpr quint16 kTagModel            = 0x0110;
constexpr quint16 kTagOrientation      = 0x0112;
constexpr quint16 kTagDateTime         = 0x0132;
constexpr quint16 kTagArtist           = 0x013B;
constexpr quint16 kTagCopyright        = 0x8298;
constexpr quint16 kTagExifIfdPointer   = 0x8769;
constexpr quint16 kTagGpsIfdPointer    = 0x8825;

constexpr quint16 kTagExposureTime     = 0x829A;
constexpr quint16 kTagFNumber          = 0x829D;
constexpr quint16 kTagIsoSpeed         = 0x8827;
constexpr quint16 kTagDateTimeOriginal = 0x9003;
constexpr quint16 kTagDateTimeDigitized = 0x9004;
constexpr quint16 kTagFocalLength      = 0x920A;
constexpr quint16 kTagMakerNote        = 0x927C;
constexpr quint16 kTagInteropPointer   = 0xA005;
constexpr quint16 kTagLensMake         = 0xA433;
constexpr quint16 kTagLensModel        = 0xA434;

constexpr quint16 kTagGpsLatRef        = 0x0001;
constexpr quint16 kTagGpsLat           = 0x0002;
constexpr quint16 kTagGpsLonRef        = 0x0003;
constexpr quint16 kTagGpsLon           = 0x0004;

constexpr quint16 kTiffByte      = 1;
constexpr quint16 kTiffAscii     = 2;
constexpr quint16 kTiffShort     = 3;
constexpr quint16 kTiffLong      = 4;
constexpr quint16 kTiffRational  = 5;
constexpr quint16 kTiffSByte     = 6;
constexpr quint16 kTiffUndefined = 7;
constexpr quint16 kTiffSShort    = 8;
constexpr quint16 kTiffSLong     = 9;
constexpr quint16 kTiffSRational = 10;
constexpr quint16 kTiffFloat     = 11;
constexpr quint16 kTiffDouble    = 12;

enum class ContainerKind { Unknown, Jpeg, Png, WebP };

using detail::appendBe32;
using detail::appendLe16;
using detail::appendLe32;
using detail::readU16;
using detail::readU32;
using detail::writeU16;
using detail::writeU32;

quint32 tiffTypeSize(quint16 type) noexcept {
    switch (type) {
    case kTiffByte:
    case kTiffAscii:
    case kTiffSByte:
    case kTiffUndefined: return 1;
    case kTiffShort:
    case kTiffSShort:    return 2;
    case kTiffLong:
    case kTiffSLong:
    case kTiffFloat:     return 4;
    case kTiffRational:
    case kTiffSRational:
    case kTiffDouble:    return 8;
    default:             return 0;
    }
}

ContainerKind detectContainer(const QByteArray& data) noexcept {
    if (data.size() >= 2
        && static_cast<unsigned char>(data[0]) == 0xFFU
        && static_cast<unsigned char>(data[1]) == 0xD8U) {
        return ContainerKind::Jpeg;
    }
    static constexpr unsigned char kPngSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (data.size() >= 8 && std::memcmp(data.constData(), kPngSig, 8) == 0) {
        return ContainerKind::Png;
    }
    if (data.size() >= 12
        && std::memcmp(data.constData(), "RIFF", 4) == 0
        && std::memcmp(data.constData() + 8, "WEBP", 4) == 0) {
        return ContainerKind::WebP;
    }
    return ContainerKind::Unknown;
}

quint32 crc32Update(quint32 crc, const unsigned char* data, size_t len) noexcept {
    static const std::array<quint32, 256> kTable = [] {
        std::array<quint32, 256> t{};
        for (quint32 i = 0; i < 256; ++i) {
            quint32 c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1U) ? (0xEDB88320U ^ (c >> 1)) : (c >> 1);
            }
            t[i] = c;
        }
        return t;
    }();
    quint32 c = crc ^ 0xFFFFFFFFU;
    for (size_t i = 0; i < len; ++i) {
        c = kTable[(c ^ data[i]) & 0xFFU] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFU;
}

bool hasExifPrefix(const QByteArray& blob) noexcept {
    return blob.size() >= 6 && std::memcmp(blob.constData(), "Exif\0\0", 6) == 0;
}

bool hasXmpPrefix(const QByteArray& blob) noexcept {
    static constexpr char kXmpHdr[] = "http://ns.adobe.com/xap/1.0/";
    const int n = int(sizeof(kXmpHdr));  // includes trailing NUL
    return blob.size() >= n && std::memcmp(blob.constData(), kXmpHdr, size_t(n)) == 0;
}

// ---------------- TIFF / EXIF Parsing & Serialization ----------------

struct TiffEntry {
    quint16    tag = 0;
    quint16    type = 0;
    quint32    count = 0;
    QByteArray raw;  // normalized to little-endian when rebuilding
};

struct ParsedExif {
    bool valid = false;
    bool littleEndian = true;
    std::vector<TiffEntry> ifd0;
    std::vector<TiffEntry> exifIfd;
    std::vector<TiffEntry> gpsIfd;
};

QByteArray normalizeEndiannessToLe(const unsigned char* src, quint16 type, quint32 count, bool srcLe) {
    const quint32 elemSize = tiffTypeSize(type);
    const quint64 total = quint64(elemSize) * quint64(count);
    QByteArray out(int(total), Qt::Uninitialized);
    if (total == 0) return out;
    if (srcLe || elemSize <= 1) {
        std::memcpy(out.data(), src, size_t(total));
        return out;
    }
    auto* dst = reinterpret_cast<unsigned char*>(out.data());
    if (type == kTiffRational || type == kTiffSRational) {
        for (quint32 i = 0; i < count; ++i) {
            writeU32(dst + i * 8 + 0, readU32(src + i * 8 + 0, false), true);
            writeU32(dst + i * 8 + 4, readU32(src + i * 8 + 4, false), true);
        }
    } else if (elemSize == 2) {
        for (quint32 i = 0; i < count; ++i) {
            writeU16(dst + i * 2, readU16(src + i * 2, false), true);
        }
    } else if (elemSize == 4) {
        for (quint32 i = 0; i < count; ++i) {
            writeU32(dst + i * 4, readU32(src + i * 4, false), true);
        }
    } else if (elemSize == 8) {
        for (quint32 i = 0; i < count; ++i) {
            for (int b = 0; b < 8; ++b) dst[i * 8 + b] = src[i * 8 + (7 - b)];
        }
    }
    return out;
}

bool parseTiffHeader(const QByteArray& tiff, bool& le, quint32& ifd0Offset) noexcept {
    if (tiff.size() < 8) return false;
    const auto* p = reinterpret_cast<const unsigned char*>(tiff.constData());
    if (p[0] == 'I' && p[1] == 'I') le = true;
    else if (p[0] == 'M' && p[1] == 'M') le = false;
    else return false;
    if (readU16(p + 2, le) != 0x002AU) return false;
    ifd0Offset = readU32(p + 4, le);
    return ifd0Offset >= 8 && quint64(ifd0Offset) + 2ULL <= quint64(tiff.size());
}

bool parseIfd(const QByteArray& tiff, bool le, quint32 offset,
              std::vector<TiffEntry>& outEntries,
              quint32* exifPtrOut = nullptr,
              quint32* gpsPtrOut = nullptr) {
    if (offset < 8 || quint64(offset) + 2ULL > quint64(tiff.size())) return false;
    const auto* base = reinterpret_cast<const unsigned char*>(tiff.constData());
    const quint16 num = readU16(base + offset, le);
    if (num > kMaxIfdEntries) return false;
    if (quint64(offset) + 2ULL + quint64(num) * 12ULL > quint64(tiff.size())) return false;

    outEntries.reserve(num);
    for (quint16 i = 0; i < num; ++i) {
        const unsigned char* ep = base + offset + 2 + size_t(i) * 12;
        const quint16 tag = readU16(ep + 0, le);
        const quint16 type = readU16(ep + 2, le);
        const quint32 count = readU32(ep + 4, le);
        const quint32 elemSize = tiffTypeSize(type);
        if (elemSize == 0) continue;
        const quint64 byteLen = quint64(elemSize) * quint64(count);
        if (byteLen > quint64(tiff.size())) continue;

        const unsigned char* valPtr = nullptr;
        if (byteLen <= 4) {
            valPtr = ep + 8;
        } else {
            const quint32 valOff = readU32(ep + 8, le);
            if (quint64(valOff) + byteLen > quint64(tiff.size())) continue;
            valPtr = base + valOff;
        }

        if (exifPtrOut && tag == kTagExifIfdPointer && type == kTiffLong && count == 1) {
            *exifPtrOut = readU32(valPtr, le);
            continue;
        }
        if (gpsPtrOut && tag == kTagGpsIfdPointer && type == kTiffLong && count == 1) {
            *gpsPtrOut = readU32(valPtr, le);
            continue;
        }
        if (tag == kTagInteropPointer) continue;

        TiffEntry entry;
        entry.tag = tag;
        entry.type = type;
        entry.count = count;
        entry.raw = normalizeEndiannessToLe(valPtr, type, count, le);
        outEntries.push_back(std::move(entry));
    }
    return true;
}

ParsedExif parseExifTiff(const QByteArray& tiff) {
    ParsedExif parsed;
    quint32 ifd0Offset = 0;
    if (!parseTiffHeader(tiff, parsed.littleEndian, ifd0Offset)) return parsed;
    quint32 exifPtr = 0;
    quint32 gpsPtr = 0;
    if (!parseIfd(tiff, parsed.littleEndian, ifd0Offset, parsed.ifd0, &exifPtr, &gpsPtr)) {
        return parsed;
    }
    parsed.valid = true;
    if (exifPtr >= 8 && exifPtr != ifd0Offset) {
        parseIfd(tiff, parsed.littleEndian, exifPtr, parsed.exifIfd);
    }
    if (gpsPtr >= 8 && gpsPtr != ifd0Offset && gpsPtr != exifPtr) {
        parseIfd(tiff, parsed.littleEndian, gpsPtr, parsed.gpsIfd);
    }
    return parsed;
}

QString decodeEntryText(const TiffEntry& e) {
    if (e.raw.isEmpty()) return {};
    int len = int(e.raw.size());
    while (len > 0 && e.raw[len - 1] == '\0') --len;
    if (len <= 0) return {};
    const QByteArray trimmed(e.raw.constData(), len);
    const QString utf8 = QString::fromUtf8(trimmed);
    if (utf8.contains(QChar(0xFFFD))) return QString::fromLatin1(trimmed).trimmed();
    return utf8.trimmed();
}

const TiffEntry* findEntry(const std::vector<TiffEntry>& ifd, quint16 tag) noexcept {
    for (const auto& e : ifd) {
        if (e.tag == tag) return &e;
    }
    return nullptr;
}

void removeEntry(std::vector<TiffEntry>& ifd, quint16 tag) {
    ifd.erase(std::remove_if(ifd.begin(), ifd.end(),
                             [tag](const TiffEntry& e) { return e.tag == tag; }),
              ifd.end());
}

void upsertAsciiEntry(std::vector<TiffEntry>& ifd, quint16 tag, const QString& text) {
    removeEntry(ifd, tag);
    if (text.isEmpty()) return;
    QByteArray utf8 = text.toUtf8();
    utf8.append('\0');
    TiffEntry e;
    e.tag = tag;
    e.type = kTiffAscii;
    e.count = quint32(utf8.size());
    e.raw = std::move(utf8);
    ifd.push_back(std::move(e));
}

void upsertShortEntry(std::vector<TiffEntry>& ifd, quint16 tag, quint16 value) {
    removeEntry(ifd, tag);
    TiffEntry e;
    e.tag = tag;
    e.type = kTiffShort;
    e.count = 1;
    e.raw.resize(2);
    writeU16(reinterpret_cast<unsigned char*>(e.raw.data()), value, true);
    ifd.push_back(std::move(e));
}

// Serializes IFD0 + optional ExifIFD + optional GPSIFD as a valid little-endian TIFF block.
QByteArray serializeExifTiff(std::vector<TiffEntry> ifd0,
                             std::vector<TiffEntry> exifIfd,
                             std::vector<TiffEntry> gpsIfd) {
    // Drop MakerNote on rebuild because proprietary MakerNotes carry internal TIFF-relative offsets.
    removeEntry(exifIfd, kTagMakerNote);
    removeEntry(ifd0, kTagExifIfdPointer);
    removeEntry(ifd0, kTagGpsIfdPointer);

    const bool hasExifSub = !exifIfd.empty();
    const bool hasGpsSub  = !gpsIfd.empty();

    auto makePointerPlaceholder = [](quint16 tag) {
        TiffEntry e;
        e.tag = tag;
        e.type = kTiffLong;
        e.count = 1;
        e.raw = QByteArray(4, '\0');
        return e;
    };
    if (hasExifSub) ifd0.push_back(makePointerPlaceholder(kTagExifIfdPointer));
    if (hasGpsSub)  ifd0.push_back(makePointerPlaceholder(kTagGpsIfdPointer));

    if (ifd0.empty()) return {};

    auto sortEntries = [](std::vector<TiffEntry>& v) {
        std::sort(v.begin(), v.end(), [](const TiffEntry& a, const TiffEntry& b) {
            return a.tag < b.tag;
        });
    };
    sortEntries(ifd0);
    sortEntries(exifIfd);
    sortEntries(gpsIfd);

    QByteArray out;
    out.append("II", 2);
    appendLe16(out, 0x002AU);
    appendLe32(out, 8U);  // IFD0 offset

    int exifPtrPatchPos = -1;
    int gpsPtrPatchPos  = -1;

    auto emitIfd = [&](const std::vector<TiffEntry>& entries, bool trackPtrs) -> quint32 {
        if ((out.size() & 1) != 0) out.append('\0');
        const quint32 ifdStart = quint32(out.size());
        appendLe16(out, quint16(entries.size()));

        const int tableBase = int(out.size());
        out.append(QByteArray(int(entries.size()) * 12 + 4, '\0'));  // entries + nextIFD=0

        for (size_t i = 0; i < entries.size(); ++i) {
            const auto& e = entries[i];
            const int entryPos = tableBase + int(i) * 12;
            writeU16(reinterpret_cast<unsigned char*>(out.data() + entryPos + 0), e.tag, true);
            writeU16(reinterpret_cast<unsigned char*>(out.data() + entryPos + 2), e.type, true);
            writeU32(reinterpret_cast<unsigned char*>(out.data() + entryPos + 4), e.count, true);

            if (trackPtrs && e.tag == kTagExifIfdPointer) exifPtrPatchPos = entryPos + 8;
            if (trackPtrs && e.tag == kTagGpsIfdPointer)  gpsPtrPatchPos  = entryPos + 8;

            if (e.raw.size() <= 4) {
                if (!e.raw.isEmpty()) {
                    std::memcpy(out.data() + entryPos + 8, e.raw.constData(), size_t(e.raw.size()));
                }
            } else {
                if ((out.size() & 1) != 0) out.append('\0');
                const quint32 valOff = quint32(out.size());
                writeU32(reinterpret_cast<unsigned char*>(out.data() + entryPos + 8), valOff, true);
                out.append(e.raw);
            }
        }
        return ifdStart;
    };

    emitIfd(ifd0, true);
    if (hasExifSub) {
        const quint32 off = emitIfd(exifIfd, false);
        if (exifPtrPatchPos >= 0) {
            writeU32(reinterpret_cast<unsigned char*>(out.data() + exifPtrPatchPos), off, true);
        }
    }
    if (hasGpsSub) {
        const quint32 off = emitIfd(gpsIfd, false);
        if (gpsPtrPatchPos >= 0) {
            writeU32(reinterpret_cast<unsigned char*>(out.data() + gpsPtrPatchPos), off, true);
        }
    }
    return out;
}

QByteArray buildOrientationOnlyTiff(int orientation) {
    std::vector<TiffEntry> ifd0;
    upsertShortEntry(ifd0, kTagOrientation, quint16(orientation));
    return serializeExifTiff(std::move(ifd0), {}, {});
}

// Offset-preserving in-place GPS removal: deletes tag 0x8825 from IFD0 and zeroes the GPS IFD
// and all its out-of-line payloads without shifting any other EXIF/MakerNote offsets.
bool scrubGpsInPlace(QByteArray& tiff, bool& removedGps) {
    bool le = true;
    quint32 ifd0Offset = 0;
    if (!parseTiffHeader(tiff, le, ifd0Offset)) return false;

    auto* base = reinterpret_cast<unsigned char*>(tiff.data());
    const quint16 num = readU16(base + ifd0Offset, le);
    if (num > kMaxIfdEntries) return false;
    const quint64 ifdEnd = quint64(ifd0Offset) + 2ULL + quint64(num) * 12ULL + 4ULL;
    if (ifdEnd > quint64(tiff.size())) return false;

    int gpsIdx = -1;
    quint32 gpsIfdOffset = 0;
    for (quint16 i = 0; i < num; ++i) {
        const unsigned char* ep = base + ifd0Offset + 2 + size_t(i) * 12;
        if (readU16(ep, le) == kTagGpsIfdPointer) {
            gpsIdx = int(i);
            if (readU16(ep + 2, le) == kTiffLong && readU32(ep + 4, le) == 1) {
                gpsIfdOffset = readU32(ep + 8, le);
            }
            break;
        }
    }
    if (gpsIdx < 0) return true;  // Valid TIFF without GPS

    // Zero GPS IFD and all its out-of-line value payloads first.
    if (gpsIfdOffset >= 8 && quint64(gpsIfdOffset) + 2ULL <= quint64(tiff.size())) {
        const quint16 gNum = readU16(base + gpsIfdOffset, le);
        if (gNum <= kMaxIfdEntries
            && quint64(gpsIfdOffset) + 2ULL + quint64(gNum) * 12ULL <= quint64(tiff.size())) {
            for (quint16 i = 0; i < gNum; ++i) {
                const unsigned char* gp = base + gpsIfdOffset + 2 + size_t(i) * 12;
                const quint16 gType = readU16(gp + 2, le);
                const quint32 gCount = readU32(gp + 4, le);
                const quint32 gElem = tiffTypeSize(gType);
                const quint64 gLen = quint64(gElem) * quint64(gCount);
                if (gLen > 4) {
                    const quint32 gOff = readU32(gp + 8, le);
                    if (gOff >= 8 && quint64(gOff) + gLen <= quint64(tiff.size())) {
                        std::memset(base + gOff, 0, size_t(gLen));
                    }
                }
            }
            const quint64 gTableBytes =
                std::min<quint64>(2ULL + quint64(gNum) * 12ULL + 4ULL,
                                  quint64(tiff.size()) - quint64(gpsIfdOffset));
            std::memset(base + gpsIfdOffset, 0, size_t(gTableBytes));
        }
    }

    // Shift remaining IFD0 entries + nextIFD pointer left by 12 bytes and zero the trailing 12 bytes.
    const size_t entryOff = size_t(ifd0Offset) + 2 + size_t(gpsIdx) * 12;
    const size_t tailBytes = size_t(num - 1 - gpsIdx) * 12 + 4;
    if (tailBytes > 0) {
        std::memmove(base + entryOff, base + entryOff + 12, tailBytes);
    }
    std::memset(base + entryOff + tailBytes, 0, 12);
    writeU16(base + ifd0Offset, quint16(num - 1), le);
    removedGps = true;
    return true;
}

bool xmpContainsGps(const QByteArray& xmpBytes) {
    const QString s = QString::fromUtf8(xmpBytes);
    static const QRegularExpression kGpsCheck(QStringLiteral(R"(exif:GPS[A-Za-z0-9_]+)"));
    return kGpsCheck.match(s).hasMatch();
}

QByteArray scrubXmpGps(const QByteArray& xmpBytes, bool& removedGps) {
    QString s = QString::fromUtf8(xmpBytes);
    const QString orig = s;
    static const QRegularExpression kAttrRx(
        QStringLiteral(R"(\s+exif:GPS[A-Za-z0-9_]*\s*=\s*(?:"[^"]*"|'[^']*'))"));
    static const QRegularExpression kElemRx(
        QStringLiteral(R"(<exif:GPS[A-Za-z0-9_]*\b[^>]*>.*?</exif:GPS[A-Za-z0-9_]*>)"),
        QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression kSelfCloseRx(
        QStringLiteral(R"(<exif:GPS[A-Za-z0-9_]*\b[^>]*/>)"));
    s.remove(kElemRx);
    s.remove(kSelfCloseRx);
    s.remove(kAttrRx);
    if (s != orig) {
        removedGps = true;
        return s.toUtf8();
    }
    return xmpBytes;
}

QByteArray scrubPngItxtXmpGps(const QByteArray& chunkData, bool& removedGps) {
    // PNG iTXt: "XML:com.adobe.xmp\0" + compFlag(1) + compMethod(1) + lang\0 + translated\0 + UTF-8 XML.
    static constexpr char kKey[] = "XML:com.adobe.xmp";
    const int keyEnd = int(sizeof(kKey));  // includes NUL at index 17
    if (chunkData.size() <= keyEnd + 4 || std::memcmp(chunkData.constData(), kKey, size_t(keyEnd)) != 0) {
        return chunkData;
    }
    if (chunkData[keyEnd] != '\0') return chunkData;  // compressed iTXt: do not treat binary zlib as UTF-8
    const int langEnd = chunkData.indexOf('\0', keyEnd + 2);
    if (langEnd < 0) return chunkData;
    const int transEnd = chunkData.indexOf('\0', langEnd + 1);
    if (transEnd < 0 || transEnd + 1 >= chunkData.size()) return chunkData;
    const QByteArray cleanedXml = scrubXmpGps(chunkData.mid(transEnd + 1), removedGps);
    if (!removedGps) return chunkData;
    QByteArray rebuilt = chunkData.left(transEnd + 1);
    rebuilt.append(cleanedXml);
    return rebuilt;
}

// ---------------- Format-specific Segment Parsing ----------------

struct JpegSegment {
    unsigned char marker = 0;
    QByteArray    payload;  // excludes 2-byte length field
};

bool parseJpegSegments(const QByteArray& fileBytes,
                       std::vector<JpegSegment>& segments,
                       QByteArray& entropyTail) {
    if (fileBytes.size() < 4) return false;
    const auto* d = reinterpret_cast<const unsigned char*>(fileBytes.constData());
    if (d[0] != 0xFFU || d[1] != 0xD8U) return false;

    size_t pos = 2;
    const size_t n = size_t(fileBytes.size());
    while (pos < n) {
        if (d[pos] != 0xFFU) return false;
        while (pos < n && d[pos] == 0xFFU) ++pos;
        if (pos >= n) return false;
        const unsigned char marker = d[pos++];

        if (marker == 0xD9U) {  // EOI before SOS (degenerate)
            entropyTail = QByteArray("\xFF\xD9", 2);
            return true;
        }
        if (marker == 0xDAU) {  // SOS: preserve exact compressed scan + EOI byte-for-byte
            entropyTail = fileBytes.mid(qsizetype(pos - 2));
            return !entropyTail.isEmpty();
        }
        if (marker == 0x01U || (marker >= 0xD0U && marker <= 0xD7U)) {
            segments.push_back({marker, {}});
            continue;
        }
        if (pos + 2 > n) return false;
        const quint16 segLen = readU16(d + pos, false);
        if (segLen < 2 || pos + segLen > n) return false;
        JpegSegment seg;
        seg.marker = marker;
        seg.payload = fileBytes.mid(qsizetype(pos + 2), qsizetype(segLen - 2));
        segments.push_back(std::move(seg));
        pos += segLen;
    }
    return false;
}

QByteArray buildJpegBytes(const std::vector<JpegSegment>& segments, const QByteArray& entropyTail) {
    QByteArray out;
    out.reserve(entropyTail.size() + 4096);
    out.append("\xFF\xD8", 2);
    for (const auto& s : segments) {
        out.append(static_cast<char>(0xFFU));
        out.append(static_cast<char>(s.marker));
        if (s.marker == 0x01U || (s.marker >= 0xD0U && s.marker <= 0xD7U)) continue;
        const quint16 segLen = quint16(s.payload.size() + 2);
        out.append(static_cast<char>((segLen >> 8) & 0xFFU));
        out.append(static_cast<char>(segLen & 0xFFU));
        out.append(s.payload);
    }
    out.append(entropyTail);
    return out;
}

struct PngChunk {
    char       type[4]{};
    QByteArray data;
};

bool parsePngChunks(const QByteArray& fileBytes, std::vector<PngChunk>& chunks) {
    if (detectContainer(fileBytes) != ContainerKind::Png) return false;
    const auto* d = reinterpret_cast<const unsigned char*>(fileBytes.constData());
    const size_t n = size_t(fileBytes.size());
    size_t pos = 8;
    bool sawIhdr = false;
    bool sawIend = false;
    while (pos < n) {
        if (pos + 12 > n) return false;
        const quint32 len = readU32(d + pos, false);
        if (quint64(pos) + 12ULL + quint64(len) > quint64(n)) return false;
        PngChunk c;
        std::memcpy(c.type, d + pos + 4, 4);
        c.data = fileBytes.mid(qsizetype(pos + 8), qsizetype(len));
        if (std::memcmp(c.type, "IHDR", 4) == 0) sawIhdr = true;
        if (std::memcmp(c.type, "IEND", 4) == 0) sawIend = true;
        chunks.push_back(std::move(c));
        pos += 12 + size_t(len);
        if (sawIend) break;
    }
    return sawIhdr && sawIend;
}

QByteArray buildPngBytes(const std::vector<PngChunk>& chunks) {
    static constexpr unsigned char kPngSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    QByteArray out;
    out.append(reinterpret_cast<const char*>(kPngSig), 8);
    for (const auto& c : chunks) {
        appendBe32(out, quint32(c.data.size()));
        out.append(c.type, 4);
        out.append(c.data);
        quint32 crc = crc32Update(0, reinterpret_cast<const unsigned char*>(c.type), 4);
        if (!c.data.isEmpty()) {
            crc = crc32Update(crc, reinterpret_cast<const unsigned char*>(c.data.constData()),
                              size_t(c.data.size()));
        }
        appendBe32(out, crc);
    }
    return out;
}

struct WebPChunk {
    char       fourCc[4]{};
    QByteArray data;
};

bool parseWebPChunks(const QByteArray& fileBytes, std::vector<WebPChunk>& chunks) {
    if (detectContainer(fileBytes) != ContainerKind::WebP) return false;
    const auto* d = reinterpret_cast<const unsigned char*>(fileBytes.constData());
    const size_t n = size_t(fileBytes.size());
    const quint32 declaredRiff = readU32(d + 4, true);
    if (quint64(declaredRiff) + 8ULL > quint64(n)) return false;
    const size_t end = std::min<size_t>(n, size_t(declaredRiff) + 8);
    size_t pos = 12;
    while (pos < end) {
        if (pos + 8 > end) return false;
        const quint32 len = readU32(d + pos + 4, true);
        const size_t padded = size_t(len) + (size_t(len) & 1U);
        if (quint64(pos) + 8ULL + quint64(len) > quint64(end)) return false;
        WebPChunk c;
        std::memcpy(c.fourCc, d + pos, 4);
        c.data = fileBytes.mid(qsizetype(pos + 8), qsizetype(len));
        chunks.push_back(std::move(c));
        pos += 8 + std::min(padded, end - (pos + 8));
    }
    return !chunks.empty();
}

bool probeWebPCanvas(const std::vector<WebPChunk>& chunks, int& width, int& height, bool& hasAlpha) {
    width = 0;
    height = 0;
    hasAlpha = false;
    for (const auto& c : chunks) {
        if (std::memcmp(c.fourCc, "VP8X", 4) == 0 && c.data.size() >= 10) {
            const auto* p = reinterpret_cast<const unsigned char*>(c.data.constData());
            hasAlpha = (p[0] & 0x10U) != 0;
            width  = int(quint32(p[4]) | (quint32(p[5]) << 8) | (quint32(p[6]) << 16)) + 1;
            height = int(quint32(p[7]) | (quint32(p[8]) << 8) | (quint32(p[9]) << 16)) + 1;
            return width > 0 && height > 0;
        }
        if (std::memcmp(c.fourCc, "VP8 ", 4) == 0 && c.data.size() >= 10) {
            const auto* p = reinterpret_cast<const unsigned char*>(c.data.constData());
            if (p[3] == 0x9DU && p[4] == 0x01U && p[5] == 0x2AU) {
                width  = int(readU16(p + 6, true) & 0x3FFFU);
                height = int(readU16(p + 8, true) & 0x3FFFU);
                return width > 0 && height > 0;
            }
        }
        if (std::memcmp(c.fourCc, "VP8L", 4) == 0 && c.data.size() >= 5) {
            const auto* p = reinterpret_cast<const unsigned char*>(c.data.constData());
            if (p[0] == 0x2FU) {
                const quint32 bits = readU32(p + 1, true);
                width    = int(bits & 0x3FFFU) + 1;
                height   = int((bits >> 14) & 0x3FFFU) + 1;
                hasAlpha = ((bits >> 28) & 1U) != 0;
                return width > 0 && height > 0;
            }
        }
    }
    return false;
}

QByteArray buildWebPBytes(const std::vector<WebPChunk>& chunks) {
    QByteArray body;
    body.append("WEBP", 4);
    for (const auto& c : chunks) {
        body.append(c.fourCc, 4);
        appendLe32(body, quint32(c.data.size()));
        body.append(c.data);
        if ((c.data.size() & 1) != 0) body.append('\0');
    }
    QByteArray out;
    out.reserve(body.size() + 8);
    out.append("RIFF", 4);
    appendLe32(out, quint32(body.size()));
    out.append(body);
    return out;
}

bool readFileBounded(const QString& path, QByteArray& out, QString& error) {
    QFile f(path);
    if (!f.exists()) {
        error = qtTrId("源文件不存在或无法访问。");
        return false;
    }
    if (f.size() <= 0 || f.size() > kMaxMetadataRewriteBytes) {
        error = qtTrId("文件为空或超过无损元数据编辑大小上限（256 MB）。");
        return false;
    }
    if (!f.open(QIODevice::ReadOnly)) {
        error = qtTrId("无法打开源文件进行读取。");
        return false;
    }
    out = f.readAll();
    if (out.isEmpty()) {
        error = qtTrId("无法读取源文件内容。");
        return false;
    }
    return true;
}

bool writeFileAtomically(const QString& targetPath, const QByteArray& data, QString& error) {
    if (targetPath.trimmed().isEmpty()) {
        error = qtTrId("目标保存路径无效。");
        return false;
    }
    QSaveFile out(targetPath);
    if (!out.open(QIODevice::WriteOnly)) {
        error = qtTrId("无法写入目标文件：%1").arg(out.errorString());
        return false;
    }
    if (out.write(data) != data.size()) {
        out.cancelWriting();
        error = qtTrId("写入目标文件失败：%1").arg(out.errorString());
        return false;
    }
    if (!out.commit()) {
        error = qtTrId("保存目标文件失败：%1").arg(out.errorString());
        return false;
    }
    return true;
}

QByteArray extractTiffExif(const QByteArray& fileBytes, ContainerKind kind, bool* xmpHasGpsOut = nullptr) {
    if (xmpHasGpsOut) *xmpHasGpsOut = false;
    if (kind == ContainerKind::Jpeg) {
        std::vector<JpegSegment> segs;
        QByteArray tail;
        if (!parseJpegSegments(fileBytes, segs, tail)) return {};
        QByteArray tiff;
        for (const auto& s : segs) {
            if (s.marker == 0xE1U) {
                if (tiff.isEmpty() && hasExifPrefix(s.payload)) {
                    tiff = s.payload.mid(6);
                } else if (xmpHasGpsOut && hasXmpPrefix(s.payload) && xmpContainsGps(s.payload)) {
                    *xmpHasGpsOut = true;
                }
            }
        }
        return tiff;
    }
    if (kind == ContainerKind::Png) {
        std::vector<PngChunk> chunks;
        if (!parsePngChunks(fileBytes, chunks)) return {};
        QByteArray tiff;
        for (const auto& c : chunks) {
            if (tiff.isEmpty() && std::memcmp(c.type, "eXIf", 4) == 0) {
                tiff = hasExifPrefix(c.data) ? c.data.mid(6) : c.data;
            } else if (xmpHasGpsOut && std::memcmp(c.type, "iTXt", 4) == 0
                       && c.data.startsWith("XML:com.adobe.xmp") && xmpContainsGps(c.data)) {
                *xmpHasGpsOut = true;
            }
        }
        return tiff;
    }
    if (kind == ContainerKind::WebP) {
        std::vector<WebPChunk> chunks;
        if (!parseWebPChunks(fileBytes, chunks)) return {};
        QByteArray tiff;
        for (const auto& c : chunks) {
            if (tiff.isEmpty() && std::memcmp(c.fourCc, "EXIF", 4) == 0) {
                tiff = hasExifPrefix(c.data) ? c.data.mid(6) : c.data;
            } else if (xmpHasGpsOut && std::memcmp(c.fourCc, "XMP ", 4) == 0
                       && xmpContainsGps(c.data)) {
                *xmpHasGpsOut = true;
            }
        }
        return tiff;
    }
    return {};
}

// Seek-walk JPEG/PNG/WebP container headers directly on QFile without reading
// compressed image payloads (IDAT / entropy scan / VP8 bitstream) into RAM.
bool extractTiffExifFromFile(const QString& filePath,
                             ContainerKind& kindOut,
                             QByteArray& tiffOut,
                             bool* xmpHasGpsOut = nullptr,
                             bool enforceRewriteLimit = false) {
    kindOut = ContainerKind::Unknown;
    tiffOut.clear();
    if (xmpHasGpsOut) *xmpHasGpsOut = false;

    QFile f(filePath);
    if (!f.exists() || !f.open(QIODevice::ReadOnly)) return false;
    const qint64 fileSize = f.size();
    if (fileSize <= 0 || (enforceRewriteLimit && fileSize > kMaxMetadataRewriteBytes)) return false;

    const QByteArray hdr = f.read(16);
    kindOut = detectContainer(hdr);
    if (kindOut == ContainerKind::Unknown) return false;

    constexpr quint32 kMaxMetadataChunkBytes = 16U * 1024U * 1024U;
    constexpr int     kMaxContainerChunks    = 65536;
    auto failContainer = [&]() -> bool {
        tiffOut.clear();
        if (xmpHasGpsOut) *xmpHasGpsOut = false;
        return false;
    };

    if (kindOut == ContainerKind::Jpeg) {
        if (fileSize < 4 || !f.seek(2)) return failContainer();
        for (int segIdx = 0; segIdx < kMaxContainerChunks && f.pos() < fileSize; ++segIdx) {
            char b = 0;
            if (!f.getChar(&b) || static_cast<unsigned char>(b) != 0xFFU) return failContainer();
            unsigned char marker = 0xFFU;
            int fillGuard = 0;
            while (marker == 0xFFU && fillGuard < 4096 && f.getChar(&b)) {
                marker = static_cast<unsigned char>(b);
                ++fillGuard;
            }
            if (marker == 0xFFU) return failContainer();
            if (marker == 0xD9U) return true;
            if (marker == 0xDAU) return f.pos() < fileSize ? true : failContainer();
            if (marker == 0x01U || (marker >= 0xD0U && marker <= 0xD7U)) continue;

            const QByteArray lenBuf = f.read(2);
            if (lenBuf.size() != 2) return failContainer();
            const quint16 segLen = readU16(reinterpret_cast<const unsigned char*>(lenBuf.constData()), false);
            if (segLen < 2) return failContainer();
            const qint64 payloadBytes = qint64(segLen) - 2;
            if (f.pos() + payloadBytes > fileSize) return failContainer();

            if (marker == 0xE1U && payloadBytes > 0 && (tiffOut.isEmpty() || xmpHasGpsOut != nullptr)) {
                const QByteArray payload = f.read(payloadBytes);
                if (payload.size() != payloadBytes) return failContainer();
                if (tiffOut.isEmpty() && hasExifPrefix(payload)) {
                    tiffOut = payload.mid(6);
                } else if (xmpHasGpsOut && hasXmpPrefix(payload) && xmpContainsGps(payload)) {
                    *xmpHasGpsOut = true;
                }
            } else if (!f.seek(f.pos() + payloadBytes)) {
                return failContainer();
            }
        }
        return failContainer();
    }

    if (kindOut == ContainerKind::Png) {
        if (fileSize < 20 || !f.seek(8)) return failContainer();
        bool sawIhdr = false;
        bool sawIend = false;
        for (int chunkIdx = 0; chunkIdx < kMaxContainerChunks && f.pos() < fileSize; ++chunkIdx) {
            const qint64 chunkPos = f.pos();
            if (fileSize - chunkPos < 12) return failContainer();
            const QByteArray ch = f.read(8);
            if (ch.size() != 8) return failContainer();
            const quint32 len = readU32(reinterpret_cast<const unsigned char*>(ch.constData()), false);
            const char* type = ch.constData() + 4;
            if (quint64(chunkPos) + 12ULL + quint64(len) > quint64(fileSize)) return failContainer();

            if (std::memcmp(type, "IHDR", 4) == 0) sawIhdr = true;
            if (std::memcmp(type, "IEND", 4) == 0) sawIend = true;

            const bool wantExif = tiffOut.isEmpty() && std::memcmp(type, "eXIf", 4) == 0;
            const bool wantXmp  = (xmpHasGpsOut != nullptr) && std::memcmp(type, "iTXt", 4) == 0;
            if ((wantExif || wantXmp) && len > 0) {
                if (len > kMaxMetadataChunkBytes) return failContainer();
                const QByteArray data = f.read(qint64(len));
                if (data.size() != qint64(len)) return failContainer();
                if (wantExif) {
                    tiffOut = hasExifPrefix(data) ? data.mid(6) : data;
                } else if (wantXmp && data.startsWith("XML:com.adobe.xmp") && xmpContainsGps(data)) {
                    *xmpHasGpsOut = true;
                }
            }
            if (!f.seek(chunkPos + 12 + qint64(len))) return failContainer();
            if (sawIend) break;
        }
        return (sawIhdr && sawIend) ? true : failContainer();
    }

    if (kindOut == ContainerKind::WebP) {
        if (fileSize < 12) return failContainer();
        const quint32 declaredRiff = readU32(reinterpret_cast<const unsigned char*>(hdr.constData() + 4), true);
        if (quint64(declaredRiff) + 8ULL > quint64(fileSize)) return failContainer();
        const qint64 end = qint64(declaredRiff) + 8;
        if (!f.seek(12)) return failContainer();
        int chunkCount = 0;
        while (f.pos() < end && chunkCount < kMaxContainerChunks) {
            const qint64 chunkPos = f.pos();
            if (end - chunkPos < 8) return failContainer();
            const QByteArray ch = f.read(8);
            if (ch.size() != 8) return failContainer();
            const char* fourCc = ch.constData();
            const quint32 len = readU32(reinterpret_cast<const unsigned char*>(ch.constData() + 4), true);
            if (quint64(chunkPos) + 8ULL + quint64(len) > quint64(end)) return failContainer();

            const bool wantExif = tiffOut.isEmpty() && std::memcmp(fourCc, "EXIF", 4) == 0;
            const bool wantXmp  = (xmpHasGpsOut != nullptr) && std::memcmp(fourCc, "XMP ", 4) == 0;
            if ((wantExif || wantXmp) && len > 0) {
                if (len > kMaxMetadataChunkBytes) return failContainer();
                const QByteArray data = f.read(qint64(len));
                if (data.size() != qint64(len)) return failContainer();
                if (wantExif) {
                    tiffOut = hasExifPrefix(data) ? data.mid(6) : data;
                } else if (wantXmp && xmpContainsGps(data)) {
                    *xmpHasGpsOut = true;
                }
            }
            const qint64 padded = qint64(len) + (qint64(len) & 1LL);
            const qint64 nextPos = chunkPos + 8 + std::min<qint64>(padded, end - (chunkPos + 8));
            if (!f.seek(nextPos)) return failContainer();
            ++chunkCount;
        }
        return (chunkCount > 0 && f.pos() == end) ? true : failContainer();
    }

    return failContainer();
}

QString formatRational(const TiffEntry& e, bool asFraction = false, const QString& suffix = {}) {
    if (e.type != kTiffRational || e.count < 1 || e.raw.size() < 8) return {};
    const auto* p = reinterpret_cast<const unsigned char*>(e.raw.constData());
    const quint32 num = readU32(p, true);
    const quint32 den = readU32(p + 4, true);
    if (den == 0) return {};
    if (asFraction && num > 0 && num < den) {
        const quint32 inv = (den + num / 2) / num;
        return QStringLiteral("1/%1").arg(inv) + suffix;
    }
    return QString::number(double(num) / double(den), 'f', 1) + suffix;
}

QString formatGpsCoord(const TiffEntry& coord, const QString& ref) {
    if (coord.type != kTiffRational || coord.count < 3 || coord.raw.size() < 24) return {};
    const auto* p = reinterpret_cast<const unsigned char*>(coord.raw.constData());
    auto rat = [&](int idx) -> double {
        const quint32 n = readU32(p + idx * 8, true);
        const quint32 d = readU32(p + idx * 8 + 4, true);
        return d == 0 ? 0.0 : double(n) / double(d);
    };
    const double deg = rat(0);
    const double min = rat(1);
    const double sec = rat(2);
    QString s = QStringLiteral("%1° %2' %3\"")
                    .arg(deg, 0, 'f', 0)
                    .arg(min, 0, 'f', 0)
                    .arg(sec, 0, 'f', 2);
    if (!ref.isEmpty()) s += QLatin1Char(' ') + ref;
    return s;
}

QString tagDisplayName(ExifGroup group, quint16 tag) {
    if (group == ExifGroup::Gps) {
        switch (tag) {
        case kTagGpsLatRef: return QStringLiteral("GPSLatitudeRef");
        case kTagGpsLat:    return QStringLiteral("GPSLatitude");
        case kTagGpsLonRef: return QStringLiteral("GPSLongitudeRef");
        case kTagGpsLon:    return QStringLiteral("GPSLongitude");
        default:            return QStringLiteral("GPS 0x%1").arg(tag, 4, 16, QLatin1Char('0'));
        }
    }
    switch (tag) {
    case kTagImageDescription:  return QStringLiteral("ImageDescription");
    case kTagMake:              return QStringLiteral("Make");
    case kTagModel:             return QStringLiteral("Model");
    case kTagOrientation:       return QStringLiteral("Orientation");
    case kTagDateTime:          return QStringLiteral("DateTime");
    case kTagArtist:            return QStringLiteral("Artist");
    case kTagCopyright:         return QStringLiteral("Copyright");
    case kTagExposureTime:      return QStringLiteral("ExposureTime");
    case kTagFNumber:           return QStringLiteral("FNumber");
    case kTagIsoSpeed:          return QStringLiteral("ISOSpeedRatings");
    case kTagDateTimeOriginal:  return QStringLiteral("DateTimeOriginal");
    case kTagDateTimeDigitized: return QStringLiteral("DateTimeDigitized");
    case kTagFocalLength:       return QStringLiteral("FocalLength");
    case kTagLensMake:          return QStringLiteral("LensMake");
    case kTagLensModel:         return QStringLiteral("LensModel");
    default:                    return QStringLiteral("0x%1").arg(tag, 4, 16, QLatin1Char('0'));
    }
}

QString formatEntryValue(const TiffEntry& e, ExifGroup group) {
    if (e.type == kTiffAscii) return decodeEntryText(e);
    if (e.type == kTiffShort && e.count >= 1 && e.raw.size() >= 2) {
        return QString::number(readU16(reinterpret_cast<const unsigned char*>(e.raw.constData()), true));
    }
    if (e.type == kTiffLong && e.count >= 1 && e.raw.size() >= 4) {
        return QString::number(readU32(reinterpret_cast<const unsigned char*>(e.raw.constData()), true));
    }
    if (e.type == kTiffRational && e.count >= 1 && e.raw.size() >= 8) {
        if (group == ExifGroup::Gps && (e.tag == kTagGpsLat || e.tag == kTagGpsLon)) {
            return formatGpsCoord(e, {});
        }
        if (e.tag == kTagExposureTime) return formatRational(e, true, QStringLiteral(" sec"));
        if (e.tag == kTagFNumber)      return QStringLiteral("f/") + formatRational(e);
        if (e.tag == kTagFocalLength)  return formatRational(e, false, QStringLiteral(" mm"));
        return formatRational(e);
    }
    return {};
}

}  // namespace

bool isLosslessMetadataFormat(const QString& filePath) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QByteArray hdr = f.read(16);
    return detectContainer(hdr) != ContainerKind::Unknown;
}

bool isValidExifDateTime(const QString& text) {
    static const QRegularExpression kFmt(
        QStringLiteral(R"(^\d{4}:\d{2}:\d{2} \d{2}:\d{2}:\d{2}$)"));
    if (!kFmt.match(text).hasMatch()) return false;
    const QDateTime dt = QDateTime::fromString(text, QStringLiteral("yyyy:MM:dd HH:mm:ss"));
    return dt.isValid() && dt.date().year() >= 1900 && dt.date().year() <= 2199;
}

ExifEditableFields readEditableExif(const QString& filePath) {
    ExifEditableFields out;
    ContainerKind kind = ContainerKind::Unknown;
    QByteArray tiff;
    bool xmpGps = false;
    if (!extractTiffExifFromFile(filePath, kind, tiff, &xmpGps, /*enforceRewriteLimit=*/true)) {
        return out;
    }
    out.supported = true;
    out.hasGps = xmpGps;
    if (tiff.isEmpty()) return out;

    const ParsedExif parsed = parseExifTiff(tiff);
    if (!parsed.valid) return out;

    if (!parsed.gpsIfd.empty()) out.hasGps = true;
    if (const auto* e = findEntry(parsed.exifIfd, kTagDateTimeOriginal)) {
        out.dateTimeOriginal = decodeEntryText(*e);
    } else if (const auto* e0 = findEntry(parsed.ifd0, kTagDateTime)) {
        out.dateTimeOriginal = decodeEntryText(*e0);
    }
    if (const auto* e = findEntry(parsed.ifd0, kTagOrientation)) {
        if (e->type == kTiffShort && e->raw.size() >= 2) {
            const int o = int(readU16(reinterpret_cast<const unsigned char*>(e->raw.constData()), true));
            if (o >= 1 && o <= 8) out.orientation = o;
        }
    }
    if (const auto* e = findEntry(parsed.ifd0, kTagArtist))      out.artist      = decodeEntryText(*e);
    if (const auto* e = findEntry(parsed.ifd0, kTagCopyright))   out.copyright   = decodeEntryText(*e);
    if (const auto* e = findEntry(parsed.ifd0, kTagImageDescription)) {
        out.description = decodeEntryText(*e);
    }
    return out;
}

ImageMetadata readContainerImageMetadata(const QString& filePath) {
    ImageMetadata meta;
    ContainerKind kind = ContainerKind::Unknown;
    QByteArray tiff;
    if (!extractTiffExifFromFile(filePath, kind, tiff, nullptr, /*enforceRewriteLimit=*/false)
        || tiff.isEmpty()) {
        return meta;
    }

    const ParsedExif parsed = parseExifTiff(tiff);
    if (!parsed.valid) return meta;

    auto appendGroup = [&](const std::vector<TiffEntry>& entries, ExifGroup defaultGroup) {
        for (const auto& e : entries) {
            ExifGroup grp = defaultGroup;
            if (defaultGroup == ExifGroup::Camera && e.tag >= 0xA432U && e.tag <= 0xA435U) {
                grp = ExifGroup::Lens;
            }
            const QString val = formatEntryValue(e, grp);
            if (val.isEmpty()) continue;
            ExifEntryInfo info;
            info.group = grp;
            info.tag = e.tag;
            info.key = tagDisplayName(grp, e.tag);
            info.value = val;
            meta.all.append(info);
        }
    };
    appendGroup(parsed.ifd0, ExifGroup::Basic);
    appendGroup(parsed.exifIfd, ExifGroup::Camera);
    appendGroup(parsed.gpsIfd, ExifGroup::Gps);
    if (meta.all.isEmpty()) return meta;

    meta.hasExif = true;
    if (const auto* e = findEntry(parsed.ifd0, kTagMake))          meta.cameraMake = decodeEntryText(*e);
    if (const auto* e = findEntry(parsed.ifd0, kTagModel))         meta.cameraModel = decodeEntryText(*e);
    if (const auto* e = findEntry(parsed.exifIfd, kTagLensModel))  meta.lens = decodeEntryText(*e);
    if (const auto* e = findEntry(parsed.exifIfd, kTagDateTimeOriginal)) {
        meta.dateTimeOriginal = decodeEntryText(*e);
    }
    if (const auto* e = findEntry(parsed.exifIfd, kTagExposureTime)) {
        meta.exposureTime = formatRational(*e, true, QStringLiteral(" sec"));
    }
    if (const auto* e = findEntry(parsed.exifIfd, kTagFNumber)) {
        meta.fNumber = QStringLiteral("f/") + formatRational(*e);
    }
    if (const auto* e = findEntry(parsed.exifIfd, kTagFocalLength)) {
        meta.focalLength = formatRational(*e, false, QStringLiteral(" mm"));
    }
    if (const auto* e = findEntry(parsed.exifIfd, kTagIsoSpeed)) {
        meta.isoSpeed = formatEntryValue(*e, ExifGroup::Camera);
    }
    if (const auto* e = findEntry(parsed.ifd0, kTagOrientation)) {
        if (e->type == kTiffShort && e->raw.size() >= 2) {
            const int o = int(readU16(reinterpret_cast<const unsigned char*>(e->raw.constData()), true));
            if (o >= 1 && o <= 8) meta.orientation = o;
        }
    }
    QString latRef, lonRef;
    if (const auto* e = findEntry(parsed.gpsIfd, kTagGpsLatRef)) latRef = decodeEntryText(*e);
    if (const auto* e = findEntry(parsed.gpsIfd, kTagGpsLonRef)) lonRef = decodeEntryText(*e);
    if (const auto* e = findEntry(parsed.gpsIfd, kTagGpsLat))    meta.gpsLatitude = formatGpsCoord(*e, latRef);
    if (const auto* e = findEntry(parsed.gpsIfd, kTagGpsLon))    meta.gpsLongitude = formatGpsCoord(*e, lonRef);
    return meta;
}

MetadataWriteResult stripPrivacyMetadata(const QString& sourcePath,
                                         const QString& targetPath,
                                         PrivacyStripMode mode) {
    MetadataWriteResult res;
    QByteArray fileBytes;
    if (!readFileBounded(sourcePath, fileBytes, res.error)) return res;

    const ContainerKind kind = detectContainer(fileBytes);
    if (kind == ContainerKind::Unknown) {
        res.error = qtTrId("当前格式不支持无损元数据擦除（支持 JPEG / PNG / WebP）。");
        return res;
    }

    QByteArray outBytes;

    if (kind == ContainerKind::Jpeg) {
        std::vector<JpegSegment> segs;
        QByteArray tail;
        if (!parseJpegSegments(fileBytes, segs, tail)) {
            res.error = qtTrId("JPEG 文件结构损坏或已截断，已中止改写。");
            return res;
        }

        if (mode == PrivacyStripMode::StripAllPrivacy) {
            int preservedOrientation = 0;
            std::vector<JpegSegment> kept;
            kept.reserve(segs.size());
            for (const auto& s : segs) {
                if (s.marker == 0xE1U) {  // APP1: EXIF or XMP
                    if (hasExifPrefix(s.payload)) {
                        const ParsedExif ex = parseExifTiff(s.payload.mid(6));
                        if (ex.valid) {
                            if (!ex.gpsIfd.empty()) res.removedGps = true;
                            if (preservedOrientation == 0) {
                                if (const auto* oe = findEntry(ex.ifd0, kTagOrientation)) {
                                    if (oe->type == kTiffShort && oe->raw.size() >= 2) {
                                        const int o = int(readU16(
                                            reinterpret_cast<const unsigned char*>(oe->raw.constData()), true));
                                        if (o >= 2 && o <= 8) preservedOrientation = o;
                                    }
                                }
                            }
                        }
                    } else if (hasXmpPrefix(s.payload) && xmpContainsGps(s.payload)) {
                        res.removedGps = true;
                    }
                    ++res.removedSegments;
                    res.modified = true;
                    continue;
                }
                if (s.marker == 0xEDU || s.marker == 0xECU || s.marker == 0xFEU) {
                    // APP13 (IPTC/Photoshop), APP12 (Ducky), COM (comment)
                    ++res.removedSegments;
                    res.modified = true;
                    continue;
                }
                kept.push_back(s);
            }

            // Preserve non-default orientation in a tiny Orientation-only APP1 so phone photos
            // do not rotate sideways after lossless privacy stripping.
            if (preservedOrientation >= 2 && preservedOrientation <= 8) {
                const QByteArray minTiff = buildOrientationOnlyTiff(preservedOrientation);
                JpegSegment orientSeg;
                orientSeg.marker = 0xE1U;
                orientSeg.payload.append("Exif\0\0", 6);
                orientSeg.payload.append(minTiff);
                size_t insertAt = (!kept.empty() && kept[0].marker == 0xE0U) ? 1 : 0;
                kept.insert(kept.begin() + ptrdiff_t(insertAt), std::move(orientSeg));
            }
            outBytes = buildJpegBytes(kept, tail);
        } else {
            // StripGpsOnly: offset-preserving in-place GPS scrubbing on EXIF + XMP GPS scrubbing.
            for (auto& s : segs) {
                if (s.marker == 0xE1U && hasExifPrefix(s.payload)) {
                    QByteArray tiff = s.payload.mid(6);
                    bool gpsHit = false;
                    if (scrubGpsInPlace(tiff, gpsHit) && gpsHit) {
                        QByteArray rebuilt;
                        rebuilt.append("Exif\0\0", 6);
                        rebuilt.append(tiff);
                        s.payload = std::move(rebuilt);
                        res.removedGps = true;
                        res.modified = true;
                        ++res.removedSegments;
                    }
                } else if (s.marker == 0xE1U && hasXmpPrefix(s.payload)) {
                    static constexpr int kHdrLen = 29;  // "http://ns.adobe.com/xap/1.0/\0"
                    bool gpsHit = false;
                    const QByteArray cleaned = scrubXmpGps(s.payload.mid(kHdrLen), gpsHit);
                    if (gpsHit) {
                        QByteArray rebuilt = s.payload.left(kHdrLen);
                        rebuilt.append(cleaned);
                        if (rebuilt.size() <= kMaxJpegApp1Payload) {
                            s.payload = std::move(rebuilt);
                            res.removedGps = true;
                            res.modified = true;
                            ++res.removedSegments;
                        }
                    }
                }
            }
            outBytes = buildJpegBytes(segs, tail);
        }
    } else if (kind == ContainerKind::Png) {
        std::vector<PngChunk> chunks;
        if (!parsePngChunks(fileBytes, chunks)) {
            res.error = qtTrId("PNG 文件结构损坏或已截断，已中止改写。");
            return res;
        }
        if (mode == PrivacyStripMode::StripAllPrivacy) {
            std::vector<PngChunk> kept;
            kept.reserve(chunks.size());
            for (const auto& c : chunks) {
                const bool isExif = std::memcmp(c.type, "eXIf", 4) == 0;
                const bool isText = std::memcmp(c.type, "tEXt", 4) == 0
                                 || std::memcmp(c.type, "zTXt", 4) == 0
                                 || std::memcmp(c.type, "iTXt", 4) == 0
                                 || std::memcmp(c.type, "tIME", 4) == 0;
                if (isExif || isText) {
                    if (isExif) {
                        const QByteArray tiff = hasExifPrefix(c.data) ? c.data.mid(6) : c.data;
                        const ParsedExif ex = parseExifTiff(tiff);
                        if (ex.valid && !ex.gpsIfd.empty()) res.removedGps = true;
                    } else if (std::memcmp(c.type, "iTXt", 4) == 0 && xmpContainsGps(c.data)) {
                        res.removedGps = true;
                    }
                    ++res.removedSegments;
                    res.modified = true;
                    continue;
                }
                kept.push_back(c);
            }
            outBytes = buildPngBytes(kept);
        } else {
            for (auto& c : chunks) {
                if (std::memcmp(c.type, "eXIf", 4) == 0) {
                    const bool prefixed = hasExifPrefix(c.data);
                    QByteArray tiff = prefixed ? c.data.mid(6) : c.data;
                    bool gpsHit = false;
                    if (scrubGpsInPlace(tiff, gpsHit) && gpsHit) {
                        c.data = prefixed ? (QByteArray("Exif\0\0", 6) + tiff) : tiff;
                        res.removedGps = true;
                        res.modified = true;
                        ++res.removedSegments;
                    }
                } else if (std::memcmp(c.type, "iTXt", 4) == 0 && c.data.startsWith("XML:com.adobe.xmp")) {
                    bool gpsHit = false;
                    const QByteArray cleaned = scrubPngItxtXmpGps(c.data, gpsHit);
                    if (gpsHit) {
                        c.data = cleaned;
                        res.removedGps = true;
                        res.modified = true;
                        ++res.removedSegments;
                    }
                }
            }
            outBytes = buildPngBytes(chunks);
        }
    } else if (kind == ContainerKind::WebP) {
        std::vector<WebPChunk> chunks;
        if (!parseWebPChunks(fileBytes, chunks)) {
            res.error = qtTrId("WebP 文件结构损坏或已截断，已中止改写。");
            return res;
        }
        if (mode == PrivacyStripMode::StripAllPrivacy) {
            std::vector<WebPChunk> kept;
            kept.reserve(chunks.size());
            for (const auto& c : chunks) {
                if (std::memcmp(c.fourCc, "EXIF", 4) == 0 || std::memcmp(c.fourCc, "XMP ", 4) == 0) {
                    if (std::memcmp(c.fourCc, "EXIF", 4) == 0) {
                        const QByteArray tiff = hasExifPrefix(c.data) ? c.data.mid(6) : c.data;
                        const ParsedExif ex = parseExifTiff(tiff);
                        if (ex.valid && !ex.gpsIfd.empty()) res.removedGps = true;
                    } else if (xmpContainsGps(c.data)) {
                        res.removedGps = true;
                    }
                    ++res.removedSegments;
                    res.modified = true;
                    continue;
                }
                kept.push_back(c);
            }
            for (auto& c : kept) {
                if (std::memcmp(c.fourCc, "VP8X", 4) == 0 && !c.data.isEmpty()) {
                    // Clear EXIF (bit 3 = 0x08) and XMP (bit 2 = 0x04) feature flags.
                    c.data[0] = static_cast<char>(static_cast<unsigned char>(c.data[0]) & ~0x0CU);
                }
            }
            outBytes = buildWebPBytes(kept);
        } else {
            for (auto& c : chunks) {
                if (std::memcmp(c.fourCc, "EXIF", 4) == 0) {
                    const bool prefixed = hasExifPrefix(c.data);
                    QByteArray tiff = prefixed ? c.data.mid(6) : c.data;
                    bool gpsHit = false;
                    if (scrubGpsInPlace(tiff, gpsHit) && gpsHit) {
                        c.data = prefixed ? (QByteArray("Exif\0\0", 6) + tiff) : tiff;
                        res.removedGps = true;
                        res.modified = true;
                        ++res.removedSegments;
                    }
                } else if (std::memcmp(c.fourCc, "XMP ", 4) == 0) {
                    bool gpsHit = false;
                    const QByteArray cleaned = scrubXmpGps(c.data, gpsHit);
                    if (gpsHit) {
                        c.data = cleaned;
                        res.removedGps = true;
                        res.modified = true;
                        ++res.removedSegments;
                    }
                }
            }
            outBytes = buildWebPBytes(chunks);
        }
    }

    if (!writeFileAtomically(targetPath, outBytes, res.error)) return res;
    res.ok = true;
    res.lossless = true;
    return res;
}

MetadataWriteResult editExifMetadata(const QString& sourcePath,
                                     const QString& targetPath,
                                     const ExifEditRequest& request) {
    MetadataWriteResult res;

    // Validate request at boundary before touching disk.
    if (request.dateTimeOriginal.has_value() && !request.dateTimeOriginal->isEmpty()
        && !isValidExifDateTime(*request.dateTimeOriginal)) {
        res.error = qtTrId("拍摄时间格式无效，应为 YYYY:MM:DD HH:MM:SS。");
        return res;
    }
    if (request.orientation.has_value()
        && (*request.orientation < 0 || *request.orientation > 8)) {
        res.error = qtTrId("画面方向值无效（应为 0–8）。");
        return res;
    }

    QByteArray fileBytes;
    if (!readFileBounded(sourcePath, fileBytes, res.error)) return res;

    const ContainerKind kind = detectContainer(fileBytes);
    if (kind == ContainerKind::Unknown) {
        res.error = qtTrId("当前格式不支持无损 EXIF 编辑（支持 JPEG / PNG / WebP）。");
        return res;
    }

    const QByteArray existingTiff = extractTiffExif(fileBytes, kind);
    ParsedExif parsed = existingTiff.isEmpty() ? ParsedExif{} : parseExifTiff(existingTiff);

    if (request.dateTimeOriginal.has_value()) {
        upsertAsciiEntry(parsed.exifIfd, kTagDateTimeOriginal, *request.dateTimeOriginal);
        upsertAsciiEntry(parsed.exifIfd, kTagDateTimeDigitized, *request.dateTimeOriginal);
        upsertAsciiEntry(parsed.ifd0, kTagDateTime, *request.dateTimeOriginal);
        res.modified = true;
    }
    if (request.orientation.has_value()) {
        if (*request.orientation == 0) removeEntry(parsed.ifd0, kTagOrientation);
        else upsertShortEntry(parsed.ifd0, kTagOrientation, quint16(*request.orientation));
        res.modified = true;
    }
    if (request.artist.has_value()) {
        upsertAsciiEntry(parsed.ifd0, kTagArtist, *request.artist);
        res.modified = true;
    }
    if (request.copyright.has_value()) {
        upsertAsciiEntry(parsed.ifd0, kTagCopyright, *request.copyright);
        res.modified = true;
    }
    if (request.description.has_value()) {
        upsertAsciiEntry(parsed.ifd0, kTagImageDescription, *request.description);
        res.modified = true;
    }
    if (request.removeGps && !parsed.gpsIfd.empty()) {
        parsed.gpsIfd.clear();
        res.removedGps = true;
        res.modified = true;
    }

    const QByteArray newTiff = serializeExifTiff(
        std::move(parsed.ifd0), std::move(parsed.exifIfd),
        request.removeGps ? std::vector<TiffEntry>{} : std::move(parsed.gpsIfd));

    QByteArray outBytes;

    if (kind == ContainerKind::Jpeg) {
        if (!newTiff.isEmpty() && newTiff.size() + 6 > kMaxJpegApp1Payload) {
            res.error = qtTrId("EXIF 数据超出 JPEG APP1 长度上限（64 KB）。");
            return res;
        }
        std::vector<JpegSegment> segs;
        QByteArray tail;
        if (!parseJpegSegments(fileBytes, segs, tail)) {
            res.error = qtTrId("JPEG 文件结构损坏或已截断，已中止改写。");
            return res;
        }

        std::vector<JpegSegment> rebuilt;
        rebuilt.reserve(segs.size() + 1);
        bool inserted = false;
        auto makeApp1 = [&]() {
            JpegSegment seg;
            seg.marker = 0xE1U;
            seg.payload.append("Exif\0\0", 6);
            seg.payload.append(newTiff);
            return seg;
        };

        for (auto& s : segs) {
            if (s.marker == 0xE1U && hasExifPrefix(s.payload)) {
                if (!inserted && !newTiff.isEmpty()) {
                    rebuilt.push_back(makeApp1());
                    inserted = true;
                }
                continue;
            }
            if (request.removeGps && s.marker == 0xE1U && hasXmpPrefix(s.payload)) {
                static constexpr int kHdrLen = 29;
                bool gpsHit = false;
                const QByteArray cleaned = scrubXmpGps(s.payload.mid(kHdrLen), gpsHit);
                if (gpsHit) {
                    QByteArray xmpSeg = s.payload.left(kHdrLen);
                    xmpSeg.append(cleaned);
                    if (xmpSeg.size() <= kMaxJpegApp1Payload) {
                        s.payload = std::move(xmpSeg);
                        res.removedGps = true;
                        res.modified = true;
                    }
                }
            }
            rebuilt.push_back(std::move(s));
        }

        if (!inserted && !newTiff.isEmpty()) {
            const size_t insertAt = (!rebuilt.empty() && rebuilt[0].marker == 0xE0U) ? 1 : 0;
            rebuilt.insert(rebuilt.begin() + ptrdiff_t(insertAt), makeApp1());
        }
        outBytes = buildJpegBytes(rebuilt, tail);
    } else if (kind == ContainerKind::Png) {
        std::vector<PngChunk> chunks;
        if (!parsePngChunks(fileBytes, chunks)) {
            res.error = qtTrId("PNG 文件结构损坏或已截断，已中止改写。");
            return res;
        }
        std::vector<PngChunk> rebuilt;
        rebuilt.reserve(chunks.size() + 1);
        bool inserted = false;
        for (auto& c : chunks) {
            if (std::memcmp(c.type, "eXIf", 4) == 0) {
                if (!inserted && !newTiff.isEmpty()) {
                    PngChunk ex;
                    std::memcpy(ex.type, "eXIf", 4);
                    ex.data = newTiff;
                    rebuilt.push_back(std::move(ex));
                    inserted = true;
                }
                continue;
            }
            if (!inserted && !newTiff.isEmpty() && std::memcmp(c.type, "IDAT", 4) == 0) {
                PngChunk ex;
                std::memcpy(ex.type, "eXIf", 4);
                ex.data = newTiff;
                rebuilt.push_back(std::move(ex));
                inserted = true;
            }
            if (request.removeGps && std::memcmp(c.type, "iTXt", 4) == 0
                && c.data.startsWith("XML:com.adobe.xmp")) {
                bool gpsHit = false;
                const QByteArray cleaned = scrubPngItxtXmpGps(c.data, gpsHit);
                if (gpsHit) {
                    c.data = cleaned;
                    res.removedGps = true;
                    res.modified = true;
                }
            }
            rebuilt.push_back(std::move(c));
        }
        outBytes = buildPngBytes(rebuilt);
    } else if (kind == ContainerKind::WebP) {
        std::vector<WebPChunk> chunks;
        if (!parseWebPChunks(fileBytes, chunks)) {
            res.error = qtTrId("WebP 文件结构损坏或已截断，已中止改写。");
            return res;
        }
        std::vector<WebPChunk> rebuilt;
        rebuilt.reserve(chunks.size() + 2);
        bool hasVp8x = false;
        for (auto& c : chunks) {
            if (std::memcmp(c.fourCc, "VP8X", 4) == 0) hasVp8x = true;
            if (std::memcmp(c.fourCc, "EXIF", 4) == 0) continue;
            if (request.removeGps && std::memcmp(c.fourCc, "XMP ", 4) == 0) {
                bool gpsHit = false;
                const QByteArray cleaned = scrubXmpGps(c.data, gpsHit);
                if (gpsHit) {
                    c.data = cleaned;
                    res.removedGps = true;
                    res.modified = true;
                }
            }
            rebuilt.push_back(std::move(c));
        }
        if (!newTiff.isEmpty()) {
            if (!hasVp8x) {
                int w = 0, h = 0;
                bool hasAlpha = false;
                if (!probeWebPCanvas(rebuilt, w, h, hasAlpha)) {
                    res.error = qtTrId("无法解析 WebP 画布尺寸以写入 EXIF。");
                    return res;
                }
                WebPChunk vp8x;
                std::memcpy(vp8x.fourCc, "VP8X", 4);
                vp8x.data = QByteArray(10, '\0');
                vp8x.data[0] = static_cast<char>(0x08U | (hasAlpha ? 0x10U : 0x00U));
                const quint32 wm1 = quint32(w - 1);
                const quint32 hm1 = quint32(h - 1);
                vp8x.data[4] = static_cast<char>(wm1 & 0xFFU);
                vp8x.data[5] = static_cast<char>((wm1 >> 8) & 0xFFU);
                vp8x.data[6] = static_cast<char>((wm1 >> 16) & 0xFFU);
                vp8x.data[7] = static_cast<char>(hm1 & 0xFFU);
                vp8x.data[8] = static_cast<char>((hm1 >> 8) & 0xFFU);
                vp8x.data[9] = static_cast<char>((hm1 >> 16) & 0xFFU);
                rebuilt.insert(rebuilt.begin(), std::move(vp8x));
            } else {
                for (auto& c : rebuilt) {
                    if (std::memcmp(c.fourCc, "VP8X", 4) == 0 && !c.data.isEmpty()) {
                        c.data[0] = static_cast<char>(static_cast<unsigned char>(c.data[0]) | 0x08U);
                    }
                }
            }
            WebPChunk exifChunk;
            std::memcpy(exifChunk.fourCc, "EXIF", 4);
            exifChunk.data = newTiff;
            rebuilt.push_back(std::move(exifChunk));
        } else if (hasVp8x) {
            for (auto& c : rebuilt) {
                if (std::memcmp(c.fourCc, "VP8X", 4) == 0 && !c.data.isEmpty()) {
                    c.data[0] = static_cast<char>(static_cast<unsigned char>(c.data[0]) & ~0x08U);
                }
            }
        }
        outBytes = buildWebPBytes(rebuilt);
    }

    if (!writeFileAtomically(targetPath, outBytes, res.error)) return res;
    res.ok = true;
    res.lossless = true;
    return res;
}

}  // namespace janus::core
