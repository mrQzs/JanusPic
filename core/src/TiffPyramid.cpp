#include "TiffPyramid.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/base/PerfTrace.h"
#include <tiffio.h>
#include <QColorSpace>
#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <climits>
#include <cstring>
#include <functional>
#include <limits>
#include <vector>

namespace janus::core {
namespace {
constexpr quint64 kBlockBytes = 32ULL * 1024 * 1024;
constexpr quint64 kInternalBytes = 64ULL * 1024 * 1024;
constexpr quint64 kIccBytes = 16ULL * 1024 * 1024;
constexpr int kDirectoryLimit = 1024;
constexpr int kSubDepthLimit = 16;
bool cancelled(const std::atomic_bool* value) {
    return value && value->load(std::memory_order_relaxed);
}
struct Stamp {
    qint64 size = -1, modified = -1;
    bool operator==(const Stamp&) const = default;
};
Stamp stamp(const QString& path) {
    janus::base::PerfScope trace("tiff.file_stat");
    const QFileInfo info(path);
    return info.isFile() ? Stamp{info.size(), info.lastModified().toMSecsSinceEpoch()} : Stamp{};
}
struct ErrorState { bool failed = false; };
int errorHandler(TIFF*, void* context, const char*, const char*, va_list) {
    static_cast<ErrorState*>(context)->failed = true;
    return 1;
}
int warningHandler(TIFF*, void*, const char*, const char*, va_list) { return 1; }
struct CloseTiff { void operator()(TIFF* file) const { if (file) TIFFClose(file); } };
using Handle = std::unique_ptr<TIFF, CloseTiff>;
Handle open(const QString& path, ErrorState& error, bool headerOnly = false) {
    janus::base::PerfScope trace("tiff.file_open");
    trace.outcome("failed");
    TIFFOpenOptions* options = TIFFOpenOptionsAlloc();
    if (!options) return {};
    TIFFOpenOptionsSetMaxSingleMemAlloc(options, tmsize_t(kBlockBytes));
#if defined(TIFFLIB_AT_LEAST) && TIFFLIB_AT_LEAST(4, 6, 0)
    TIFFOpenOptionsSetMaxCumulatedMemAlloc(options, tmsize_t(kInternalBytes));
#endif
    TIFFOpenOptionsSetErrorHandlerExtR(options, errorHandler, &error);
    TIFFOpenOptionsSetWarningHandlerExtR(options, warningHandler, nullptr);
    // No whole-file mapping, no eager strile arrays, no strip chopping. A
    // region job already knows its IFD offset and need not parse IFD0 first.
    const char* mode = headerOnly ? "rmOch" : "rmOc";
#ifdef Q_OS_WIN
    TIFF* raw = TIFFOpenWExt(reinterpret_cast<const wchar_t*>(path.utf16()), mode, options);
#else
    TIFF* raw = TIFFOpenExt(path.toUtf8().constData(), mode, options);
#endif
    TIFFOpenOptionsFree(options);
    if (raw && !error.failed) trace.outcome("ok");
    return Handle(raw);
}
bool selectDirectory(TIFF* file, quint64 offset) {
    // TIFFSetSubDirectory performs the actual IFD parse. readDirectory below
    // extracts already-parsed tags and must not be mistaken for all parse I/O.
    janus::base::PerfScope trace("tiff.directory_select");
    janus::base::perfCounter("tiff.directory_offset", qint64(offset));
    const bool result = TIFFSetSubDirectory(file, offset) != 0;
    if (!result) trace.outcome("failed");
    return result;
}
bool advanceDirectory(TIFF* file) {
    janus::base::PerfScope trace("tiff.directory_advance");
    const bool result = TIFFReadDirectory(file) != 0;
    if (!result) trace.outcome("failed");
    return result;
}
struct Directory {
    quint64 offset = 0;
    uint32_t width = 0, height = 0, tileWidth = 0, tileHeight = 0, subfile = 0;
    uint16_t bits = 0, samples = 0, orientation = 1, photometric = 0, compression = 0;
    quint64 tileBytes = 0, rowBytes = 0;
    bool supported = false;
    QByteArray icc;
    QList<quint64> children;
    QSize size() const {
        return orientation >= 5 ? QSize(int(height), int(width)) : QSize(int(width), int(height));
    }
    bool gray() const { return samples == 1; }
    int maximum() const { return bits == 16 ? 65535 : 255; }
    QImage::Format format() const {
        return gray() ? (bits == 16 ? QImage::Format_Grayscale16 : QImage::Format_Grayscale8)
                      : (bits == 16 ? QImage::Format_RGBA64 : QImage::Format_ARGB32);
    }
};
bool readDirectory(TIFF* file, Directory& result, bool readMetadata = true) {
    janus::base::PerfScope trace("tiff.directory_read");
    trace.outcome("failed");
    result.offset = TIFFCurrentDirOffset(file);
    if (!result.offset || !TIFFGetField(file, TIFFTAG_IMAGEWIDTH, &result.width)
        || !TIFFGetField(file, TIFFTAG_IMAGELENGTH, &result.height)
        || !result.width || !result.height || result.width > uint32_t(INT_MAX) || result.height > uint32_t(INT_MAX)) return false;
    TIFFGetFieldDefaulted(file, TIFFTAG_SUBFILETYPE, &result.subfile);
    TIFFGetFieldDefaulted(file, TIFFTAG_BITSPERSAMPLE, &result.bits);
    TIFFGetFieldDefaulted(file, TIFFTAG_SAMPLESPERPIXEL, &result.samples);
    TIFFGetFieldDefaulted(file, TIFFTAG_ORIENTATION, &result.orientation);
    TIFFGetFieldDefaulted(file, TIFFTAG_COMPRESSION, &result.compression);
    TIFFGetField(file, TIFFTAG_PHOTOMETRIC, &result.photometric);
    uint16_t sampleFormat = SAMPLEFORMAT_UINT, planar = PLANARCONFIG_CONTIG;
    uint32_t depth = 1, tileDepth = 1;
    TIFFGetFieldDefaulted(file, TIFFTAG_SAMPLEFORMAT, &sampleFormat);
    TIFFGetFieldDefaulted(file, TIFFTAG_PLANARCONFIG, &planar);
    TIFFGetFieldDefaulted(file, TIFFTAG_IMAGEDEPTH, &depth);
    TIFFGetFieldDefaulted(file, TIFFTAG_TILEDEPTH, &tileDepth);
    const bool channels = (result.photometric == PHOTOMETRIC_MINISBLACK && result.samples == 1)
        || (result.photometric == PHOTOMETRIC_RGB && (result.samples == 3 || result.samples == 4));
    bool alpha = true;
    if (result.samples == 4) {
        uint16_t count = 0; uint16_t* extras = nullptr;
        if (TIFFGetField(file, TIFFTAG_EXTRASAMPLES, &count, &extras))
            alpha = count <= 1 && (!count || (extras && (extras[0] == EXTRASAMPLE_UNASSALPHA || extras[0] == EXTRASAMPLE_UNSPECIFIED)));
    }
    if (TIFFIsTiled(file)) {
        TIFFGetField(file, TIFFTAG_TILEWIDTH, &result.tileWidth);
        TIFFGetField(file, TIFFTAG_TILELENGTH, &result.tileHeight);
        result.tileBytes = TIFFTileSize64(file);
        result.rowBytes = TIFFTileRowSize64(file);
    }
    const quint64 expectedRow = quint64(result.tileWidth) * result.samples * (result.bits / 8);
    result.supported = (result.bits == 8 || result.bits == 16) && sampleFormat == SAMPLEFORMAT_UINT
        && planar == PLANARCONFIG_CONTIG && depth == 1 && tileDepth == 1 && channels && alpha
        && result.orientation >= 1 && result.orientation <= 8 && TIFFIsCODECConfigured(result.compression)
        && result.tileWidth && result.tileHeight && result.rowBytes == expectedRow
        && result.tileBytes > 0 && result.tileBytes <= kBlockBytes
        && result.tileBytes / result.tileHeight == expectedRow && result.tileBytes % result.tileHeight == 0;
    if (readMetadata) {
        uint32_t length = 0; void* profile = nullptr;
        if (TIFFGetField(file, TIFFTAG_ICCPROFILE, &length, &profile) && length) {
            if (!profile || length > kIccBytes) return false;
            result.icc = QByteArray(static_cast<const char*>(profile), qsizetype(length));
        }
        uint16_t count = 0; uint64_t* offsets = nullptr;
        if (TIFFGetField(file, TIFFTAG_SUBIFD, &count, &offsets) && count) {
            if (!offsets || count > 64) return false;
            // TIFF owns the tag buffer; a directory switch invalidates it.
            for (uint16_t i = 0; i < count; ++i) result.children.append(offsets[i]);
        }
    }
    trace.outcome("ok");
    return true;
}
bool compatible(const Directory& base, const Directory& level) {
    const QSize a = base.size(), b = level.size();
    if (!base.supported || !level.supported || (level.subfile & FILETYPE_MASK)
        || base.bits != level.bits || base.samples != level.samples || base.photometric != level.photometric
        || b.width() > a.width() || b.height() > a.height() || b == a
        || (!level.icc.isEmpty() && level.icc != base.icc)) return false;
    // Permit one-pixel rounding in odd-sized reductions, not cropped images.
    return std::abs(qint64(a.width()) * b.height() - qint64(a.height()) * b.width())
        <= qint64(a.width()) + a.height();
}
QPoint toDisplay(const Directory& d, int x, int y) {
    const int w = int(d.width), h = int(d.height);
    switch (d.orientation) {
    case 2: return {w - 1 - x, y};
    case 3: return {w - 1 - x, h - 1 - y};
    case 4: return {x, h - 1 - y};
    case 5: return {y, x};
    case 6: return {h - 1 - y, x};
    case 7: return {h - 1 - y, w - 1 - x};
    case 8: return {y, w - 1 - x};
    default: return {x, y};
    }
}
QPoint fromDisplay(const Directory& d, int x, int y) {
    const int w = int(d.width), h = int(d.height);
    switch (d.orientation) {
    case 2: return {w - 1 - x, y};
    case 3: return {w - 1 - x, h - 1 - y};
    case 4: return {x, h - 1 - y};
    case 5: return {y, x};
    case 6: return {y, h - 1 - x};
    case 7: return {w - 1 - y, h - 1 - x};
    case 8: return {w - 1 - y, x};
    default: return {x, y};
    }
}
struct Pixel { int r, g, b, a; };
Pixel pixel(const uchar* data, const Directory& d) {
    auto sample = [&](int channel) {
        if (d.bits == 8) return int(data[channel]);
        quint16 value; std::memcpy(&value, data + channel * 2, sizeof(value)); return int(value);
    };
    const int r = sample(0);
    return {r, d.gray() ? r : sample(1), d.gray() ? r : sample(2), d.samples == 4 ? sample(3) : d.maximum()};
}
void put(QImage& image, int x, int y, const Directory& d, Pixel p) {
    if (d.gray()) {
        if (d.bits == 16) reinterpret_cast<quint16*>(image.scanLine(y))[x] = quint16(p.r);
        else image.scanLine(y)[x] = uchar(p.r);
    } else if (d.bits == 16) {
        reinterpret_cast<QRgba64*>(image.scanLine(y))[x] = qRgba64(quint16(p.r), quint16(p.g), quint16(p.b), quint16(p.a));
    } else reinterpret_cast<QRgb*>(image.scanLine(y))[x] = qRgba(p.r, p.g, p.b, p.a);
}
template<class Function>
bool forPixels(TIFF* file, const Directory& d, const QRect& region, const std::atomic_bool* cancel,
               const char* consumePhase, Function consume) {
    const QPoint a = fromDisplay(d, region.left(), region.top());
    const QPoint b = fromDisplay(d, region.right(), region.bottom());
    const QRect bounds(QPoint(std::min(a.x(), b.x()), std::min(a.y(), b.y())),
                       QPoint(std::max(a.x(), b.x()), std::max(a.y(), b.y())));
    const quint64 firstX = quint64(bounds.left()) / d.tileWidth * d.tileWidth;
    const quint64 firstY = quint64(bounds.top()) / d.tileHeight * d.tileHeight;
    std::vector<uchar> buffer(size_t(d.tileBytes));
    for (quint64 ty = firstY; ty <= quint64(bounds.bottom()); ty += d.tileHeight) {
        for (quint64 tx = firstX; tx <= quint64(bounds.right()); tx += d.tileWidth) {
            if (cancelled(cancel)) return false;
            const uint32_t tile = TIFFComputeTile(file, uint32_t(tx), uint32_t(ty), 0, 0);
            int error = 0;
            const quint64 compressed = TIFFGetStrileByteCountWithErr(file, tile, &error);
            if (error || !compressed || compressed > kBlockBytes) return false;
            const tmsize_t got = [&] {
                janus::base::PerfScope trace("tiff.native_tile_decode", {}, qint64(compressed));
                // Encoded-tile API combines logical file reading with codec
                // decompression. These bytes are compressed payload, not a
                // physical-disk measurement or hardware memory bandwidth.
                janus::base::perfCounter("tiff.native_tile_index", tile);
                janus::base::perfCounter("tiff.native_tile_ifd", qint64(d.offset));
                janus::base::perfCounter("tiff.native_tile_decoded_bytes", qint64(d.tileBytes));
                const auto result = TIFFReadEncodedTile(file, tile, buffer.data(), tmsize_t(d.tileBytes));
                if (result < 0) trace.outcome("failed");
                return result;
            }();
            const int left = std::max(int(tx), bounds.left()), top = std::max(int(ty), bounds.top());
            const int right = int(std::min(tx + d.tileWidth - 1, quint64(bounds.right())));
            const int bottom = int(std::min(ty + d.tileHeight - 1, quint64(bounds.bottom())));
            const quint64 required = quint64(bottom - int(ty)) * d.rowBytes + quint64(right - int(tx) + 1) * d.samples * (d.bits / 8);
            if (got < 0 || quint64(got) < required) return false;
            janus::base::PerfScope consumeTrace(consumePhase, {},
                qint64(right - left + 1) * (bottom - top + 1) * d.samples * (d.bits / 8));
            for (int y = top; y <= bottom; ++y) {
                if (cancelled(cancel)) { consumeTrace.outcome("cancelled"); return false; }
                for (int x = left; x <= right; ++x) {
                    const uchar* source = buffer.data() + quint64(y - int(ty)) * d.rowBytes
                        + quint64(x - int(tx)) * d.samples * (d.bits / 8);
                    consume(toDisplay(d, x, y), pixel(source, d));
                }
            }
        }
    }
    return !cancelled(cancel);
}
class TiffPyramid final : public IImagePyramid {
public:
    TiffPyramid(QString path, Stamp fileStamp, QList<Directory> native)
        : m_path(std::move(path)), m_stamp(fileStamp), m_native(std::move(native)) {
        const QSize full = m_native.front().size();
        if (!m_native.front().icc.isEmpty()) m_colorSpace = QColorSpace::fromIccProfile(m_native.front().icc);
        for (const auto& item : m_native) m_levels.append(item.size());
        for (QSize size = full; size != QSize(1, 1);) {
            size = {size.width() / 2 + size.width() % 2, size.height() / 2 + size.height() % 2};
            if (!m_levels.contains(size)) m_levels.append(size);
        }
        auto larger = [](QSize a, QSize b) { return qint64(a.width()) * a.height() > qint64(b.width()) * b.height(); };
        std::sort(m_levels.begin(), m_levels.end(), larger);
        QList<QSize> monotonic;
        for (const QSize size : m_levels) {
            if (!monotonic.isEmpty() && (size == monotonic.back() || size.width() > monotonic.back().width() || size.height() > monotonic.back().height())) continue;
            monotonic.append(size);
        }
        m_levels = std::move(monotonic);
    }
    QList<QSize> levelSizes() const override { return m_levels; }
    QImage readRegion(int level, const QRect& region, const std::atomic_bool* cancel) const override {
        janus::base::PerfScope trace("tiff.read_region");
        janus::base::perfCounter("tiff.level", level);
        trace.outcome("failed");
        try {
            auto result = read(level, region, cancel);
            trace.outcome(cancelled(cancel) ? "cancelled" : result.isNull() ? "failed" : "ok");
            return result;
        } catch (...) { trace.outcome("exception"); return {}; }
    }
private:
    QImage read(int level, const QRect& region, const std::atomic_bool* cancel) const {
        if (cancelled(cancel) || level < 0 || level >= m_levels.size() || region.isEmpty()
            || region.width() > 512 || region.height() > 512 || region.x() < 0 || region.y() < 0
            || qint64(region.x()) + region.width() > m_levels[level].width()
            || qint64(region.y()) + region.height() > m_levels[level].height()
            || stamp(m_path) != m_stamp) return {};
        janus::base::CancelableHeavyWorkPermit permit(cancel);
        if (!permit.acquired() || cancelled(cancel)) return {};
        const QSize target = m_levels[level];
        const Directory* chosen = &m_native.front();
        for (const auto& candidate : m_native) {
            const QSize size = candidate.size();
            if (size.width() >= target.width() && size.height() >= target.height()
                && qint64(size.width()) * size.height() < qint64(chosen->size().width()) * chosen->size().height()) chosen = &candidate;
        }
        const Directory& d = *chosen;
        ErrorState error;
        auto file = open(m_path, error, true);
        Directory actual;
        if (!file || !selectDirectory(file.get(), d.offset) || !readDirectory(file.get(), actual, false)
            || error.failed || !actual.supported || actual.width != d.width || actual.height != d.height
            || actual.bits != d.bits || actual.samples != d.samples || actual.orientation != d.orientation
            || actual.photometric != d.photometric || actual.compression != d.compression
            || actual.tileWidth != d.tileWidth || actual.tileHeight != d.tileHeight || actual.tileBytes != d.tileBytes) return {};
        QImage output(region.size(), d.format());
        if (output.isNull()) return {};
        if (m_colorSpace.isValid()) output.setColorSpace(m_colorSpace);
        const QSize source = d.size();
        if (source == target) {
            if (!forPixels(file.get(), d, region, cancel, "tiff.native_pixel_convert", [&](QPoint point, Pixel value) {
                put(output, point.x() - region.x(), point.y() - region.y(), d, value);
            })) return {};
        } else {
            // Exact global area averaging. A file without native overviews can
            // require reading many source tiles for its first overview: memory
            // is bounded, but this cannot remove the underlying I/O cost.
            struct Sum { double r = 0, g = 0, b = 0, alpha = 0, weight = 0; };
            std::vector<Sum> sums(size_t(region.width()) * region.height());
            const qint64 sw = source.width(), sh = source.height(), tw = target.width(), th = target.height();
            const int left = int(qint64(region.left()) * sw / tw), top = int(qint64(region.top()) * sh / th);
            const int right = int(((qint64(region.right()) + 1) * sw + tw - 1) / tw - 1);
            const int bottom = int(((qint64(region.bottom()) + 1) * sh + th - 1) / th - 1);
            if (!forPixels(file.get(), d, QRect(QPoint(left, top), QPoint(right, bottom)), cancel, "tiff.scale_accumulate", [&](QPoint point, Pixel value) {
                const qint64 x0 = qint64(point.x()) * tw, x1 = (qint64(point.x()) + 1) * tw;
                const qint64 y0 = qint64(point.y()) * th, y1 = (qint64(point.y()) + 1) * th;
                const int dx0 = std::max(region.left(), int(x0 / sw)), dx1 = std::min(region.right(), int((x1 - 1) / sw));
                const int dy0 = std::max(region.top(), int(y0 / sh)), dy1 = std::min(region.bottom(), int((y1 - 1) / sh));
                for (int dy = dy0; dy <= dy1; ++dy) for (int dx = dx0; dx <= dx1; ++dx) {
                    const double weight = double(std::min(x1, (qint64(dx) + 1) * sw) - std::max(x0, qint64(dx) * sw))
                        * double(std::min(y1, (qint64(dy) + 1) * sh) - std::max(y0, qint64(dy) * sh));
                    Sum& sum = sums[size_t(dy - region.y()) * region.width() + dx - region.x()];
                    const double alpha = value.a * weight;
                    sum.r += value.r * alpha; sum.g += value.g * alpha; sum.b += value.b * alpha;
                    sum.alpha += alpha; sum.weight += weight;
                }
            })) return {};
            janus::base::PerfScope finalizeTrace("tiff.scale_finalize", {}, output.sizeInBytes());
            auto rounded = [&](double value) { return std::clamp(int(std::lround(value)), 0, d.maximum()); };
            for (int y = 0; y < region.height(); ++y) {
                if (cancelled(cancel)) { finalizeTrace.outcome("cancelled"); return {}; }
                for (int x = 0; x < region.width(); ++x) {
                    const Sum& sum = sums[size_t(y) * region.width() + x];
                    if (!(sum.weight > 0)) return {};
                    const int alpha = rounded(sum.alpha / sum.weight);
                    const Pixel value = sum.alpha > 0 && alpha > 0
                        ? Pixel{rounded(sum.r / sum.alpha), rounded(sum.g / sum.alpha), rounded(sum.b / sum.alpha), alpha}
                        : Pixel{0, 0, 0, 0};
                    put(output, x, y, d, value);
                }
            }
        }
        return !error.failed && !cancelled(cancel) && stamp(m_path) == m_stamp ? output : QImage{};
    }
    QString m_path;
    Stamp m_stamp;
    QList<Directory> m_native;
    QList<QSize> m_levels;
    QColorSpace m_colorSpace;
};
} // namespace

QList<TiffPage> indexTiffPages(const QString& path) {
    try {
        const Stamp fileStamp = stamp(path);
        if (fileStamp.size < 0) return {};
        ErrorState error;
        auto file = open(path, error);
        if (!file) return {};
        QList<Directory> main;
        QSet<quint64> visited;
        quint64 iccTotal = 0;
        auto accept = [&](Directory& directory) {
            if (!readDirectory(file.get(), directory) || error.failed || visited.contains(directory.offset)
                || visited.size() >= kDirectoryLimit) return false;
            visited.insert(directory.offset);
            iccTotal += quint64(directory.icc.size());
            return iccTotal <= kBlockBytes;
        };
        for (;;) {
            Directory directory;
            if (!accept(directory)) return {};
            main.append(std::move(directory));
            // TIFFReadDirectory returns zero for both EOF and rejected loops.
            // Only an explicit zero NextIFD is a legitimate end of the chain.
            if (TIFFLastDirectory(file.get())) break;
            if (!advanceDirectory(file.get())) return {};
        }
        if (error.failed || main.isEmpty() || !TIFFIsCODECConfigured(main.front().compression)) return {};
        struct Page { Directory base; QList<Directory> levels; int position = 0; QSet<quint64> subSeen; };
        QList<Page> pages;
        QHash<quint64, int> owners;
        // Reduced directories can precede their full-resolution page. First
        // establish the actual pages, then associate thumbnails by geometry.
        for (int i = 0; i < main.size(); ++i) {
            const auto& directory = main[i];
            if (directory.subfile & (FILETYPE_MASK | FILETYPE_REDUCEDIMAGE)) continue;
            owners.insert(directory.offset, pages.size());
            pages.append(Page{directory, {directory}, i, {}});
        }
        if (pages.isEmpty()) {
            int largest = -1;
            for (int i = 0; i < main.size(); ++i) {
                if (main[i].subfile & FILETYPE_MASK) continue;
                if (largest < 0 || quint64(main[i].width) * main[i].height > quint64(main[largest].width) * main[largest].height) largest = i;
            }
            // Some stand-alone thumbnails are themselves marked reduced.
            // Retain the largest one when no full-resolution page exists.
            if (largest < 0) return {};
            owners.insert(main[largest].offset, 0);
            pages.append(Page{main[largest], {main[largest]}, largest, {}});
        }
        for (int i = 0; i < main.size(); ++i) {
            const auto& directory = main[i];
            if ((directory.subfile & FILETYPE_MASK) || !(directory.subfile & FILETYPE_REDUCEDIMAGE)
                || owners.contains(directory.offset)) continue;
            int previous = -1, following = -1;
            for (int p = 0; p < pages.size(); ++p) {
                if (!compatible(pages[p].base, directory)) continue;
                if (pages[p].position < i) previous = p;
                else if (following < 0) following = p;
            }
            const int owner = previous >= 0 ? previous : following;
            if (owner >= 0) {
                owners.insert(directory.offset, owner);
                pages[owner].levels.append(directory);
            }
        }
        const QSet<quint64> mainOffsets = visited;
        struct SubDirectory { Directory directory; quint64 next = 0; };
        QHash<quint64, SubDirectory> subCache;
        QSet<quint64> ancestors;
        std::function<bool(quint64, Page&, int)> visitSub;
        visitSub = [&](quint64 offset, Page& page, int depth) {
            if (depth > kSubDepthLimit) return false;
            QList<quint64> chain;
            while (offset) {
                // A repeated completed node is legal when SubIFD arrays and
                // chains overlap; an active ancestor denotes an actual cycle.
                if (mainOffsets.contains(offset) || ancestors.contains(offset)) return false;
                if (page.subSeen.contains(offset)) break;
                ancestors.insert(offset); chain.append(offset); page.subSeen.insert(offset);
                if (!subCache.contains(offset)) {
                    if (!selectDirectory(file.get(), offset)) return false;
                    Directory child;
                    if (!accept(child)) return false;
                    const bool next = !TIFFLastDirectory(file.get());
                    if (next && !advanceDirectory(file.get())) return false;
                    if (error.failed) return false;
                    subCache.insert(offset, SubDirectory{child, next ? TIFFCurrentDirOffset(file.get()) : 0});
                }
                // Recursion may grow the hash, so do not retain a reference.
                const SubDirectory cached = subCache.value(offset);
                const Directory& child = cached.directory;
                if (compatible(page.base, child)) page.levels.append(child);
                for (const quint64 sub : child.children) if (!sub || !visitSub(sub, page, depth + 1)) return false;
                offset = cached.next;
            }
            for (const quint64 item : chain) ancestors.remove(item);
            return true;
        };
        for (const auto& directory : main) {
            const auto owner = owners.constFind(directory.offset);
            if (owner == owners.constEnd()) continue;
            for (const quint64 child : directory.children) if (!child || !visitSub(child, pages[owner.value()], 0)) return {};
        }
        if (error.failed || stamp(path) != fileStamp) return {};
        QList<TiffPage> result;
        for (auto& page : pages) {
            std::shared_ptr<const IImagePyramid> pyramid;
            if (page.base.supported) pyramid = std::make_shared<TiffPyramid>(path, fileStamp, std::move(page.levels));
            result.append({page.base.offset, pyramid ? page.base.size() : QSize(int(page.base.width), int(page.base.height)), std::move(pyramid)});
        }
        return result;
    } catch (...) { return {}; }
}
} // namespace janus::core
