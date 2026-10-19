// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2025-2026 mg-chao
// Adapted from snow_image_viewer/src/core/image_raster_store.{h,cpp} and
// snow_image/src/raster.cpp, mg-chao/snow-apps@4079db7160efcf9dff2c4ba413131dbe74659bb2.
// JanusPic: retain committed-file/shared-owner lifecycle and chunk integrity;
// replace Snow raster descriptors/mappings with exact Qt bytes and metadata.
#include "janus/core/ExactImageBacking.h"
#include "janus/core/ExactImageBackingStore.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryFile>
#include <QThread>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <utility>

namespace janus::core {
namespace {
using Backing = ExactImageBacking;
using Error = Backing::Error;
constexpr qint64 HeaderBytes = 128;
constexpr qint64 ChunkBytes = 64 * 1024;
constexpr qint64 DigestBytes = 32;
bool canceled(const std::atomic_bool* cancel) noexcept {
    return cancel && cancel->load(std::memory_order_relaxed);
}
QString message(Error error) {
    switch (error) {
    case Error::InvalidInput: return QStringLiteral("Invalid exact-image input or region.");
    case Error::Canceled: return QStringLiteral("Exact-image operation canceled.");
    case Error::LimitExceeded: return QStringLiteral("Exact-image byte budget exceeded.");
    case Error::Io: return QStringLiteral("The exact-image temporary file could not be accessed.");
    case Error::Corrupt: return QStringLiteral("The exact-image temporary file is incomplete or corrupt.");
    case Error::OutOfMemory: return QStringLiteral("Exact-image memory allocation failed.");
    default: return {};
    }
}
Backing::CreateResult createFailure(Error error) { return {{}, error, message(error)}; }
Backing::ImageResult readFailure(Error error, qint64 read = 0) { return {{}, error, message(error), read}; }
bool add(qint64 a, qint64 b, qint64& result) noexcept {
    if (a < 0 || b < 0 || a > std::numeric_limits<qint64>::max() - b) return false;
    result = a + b; return true;
}
bool multiply(qint64 a, qint64 b, qint64& result) noexcept {
    if (a < 0 || b < 0 || (b && a > std::numeric_limits<qint64>::max() / b)) return false;
    result = a * b; return true;
}
int depth(QImage::Format format) noexcept {
    if (format <= QImage::Format_Invalid || format >= QImage::NImageFormats) return 0;
    // QPixelFormat counts meaningful channel bits; RGB555/RGB666/RGB444
    // nevertheless occupy whole 16/24/16-bit pixels in a QImage scanline.
    const int bits = QImage::toPixelFormat(format).bitsPerPixel();
    return bits == 1 ? 1 : ((bits + 7) / 8) * 8;
}
Error validateRegion(const Backing::Descriptor& descriptor, const QRect& region, qint64 byteBudget) noexcept {
    if (region.width() <= 0 || region.height() <= 0 || region.width() > Backing::MaximumRegionSide
        || region.height() > Backing::MaximumRegionSide || region.x() < 0 || region.y() < 0
        || qint64(region.x()) + region.width() > descriptor.size.width()
        || qint64(region.y()) + region.height() > descriptor.size.height()) return Error::InvalidInput;
    const qint64 stride = ((qint64(region.width()) * depth(descriptor.format) + 31) / 32) * 4;
    return byteBudget < stride * region.height() ? Error::LimitExceeded : Error::None;
}
void configure(QDataStream& stream) {
    stream.setVersion(QDataStream::Qt_6_0);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.setFloatingPointPrecision(QDataStream::DoublePrecision);
}
void applyMetadata(const Backing::Descriptor& descriptor, QImage& image) {
    image.setColorSpace(descriptor.colorSpace);
    image.setDotsPerMeterX(descriptor.dotsPerMeterX);
    image.setDotsPerMeterY(descriptor.dotsPerMeterY);
    image.setDevicePixelRatio(descriptor.devicePixelRatio);
    image.setOffset(descriptor.offset);
    image.setColorTable(descriptor.colorTable);
    for (auto it = descriptor.text.cbegin(); it != descriptor.text.cend(); ++it)
        image.setText(it.key(), it.value());
}
void deletePixels(void* data) { delete[] static_cast<uchar*>(data); }

// Serialize only trusted in-process values. Reads compare the file manifest to
// its trusted digest; they never deserialize attacker-controlled lengths/types.
QByteArray metadata(const Backing::Descriptor& descriptor) {
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    configure(stream);
    stream << qint32(descriptor.size.width()) << qint32(descriptor.size.height())
           << qint32(descriptor.format) << qint64(descriptor.bytesPerLine)
           << descriptor.pixelBytes << descriptor.colorSpace << descriptor.colorSpace.description()
           << qint32(descriptor.dotsPerMeterX) << qint32(descriptor.dotsPerMeterY)
           << double(descriptor.devicePixelRatio) << descriptor.offset
           << descriptor.colorTable << descriptor.text;
    return stream.status() == QDataStream::Ok ? bytes : QByteArray{};
}
QByteArray header(const QByteArray& nonce, qint64 manifestBytes, qint64 pixelBytes,
                  qint64 chunks, const QByteArray& manifestDigest) {
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    configure(stream);
    stream.writeRawData("JPXIMG1\0", 8);
    stream << quint32(1) << quint32(1); // version, committed
    stream.writeRawData(nonce.constData(), nonce.size());
    stream << quint64(manifestBytes) << quint64(pixelBytes) << quint32(ChunkBytes) << quint64(chunks);
    stream.writeRawData(manifestDigest.constData(), manifestDigest.size());
    const auto used = bytes.size();
    bytes.resize(HeaderBytes);
    std::memset(bytes.data() + used, 0, size_t(HeaderBytes - used));
    return bytes;
}
} // namespace

struct ExactImageBacking::Impl {
    Descriptor descriptor;
    QString path;
    QByteArray expectedHeader, manifestDigest, chunkDigests;
    qint64 manifestBytes = 0, pixelOffset = 0, totalBytes = 0;
    std::shared_ptr<ExactImageBackingStore::Reservation> reservation;
    ~Impl() { if (!reservation && !path.isEmpty()) QFile::remove(path); }

    Error open(QFile& file, const std::atomic_bool* cancel) const {
        if (canceled(cancel)) return Error::Canceled;
        file.setFileName(path);
        if (!file.open(QIODevice::ReadOnly)) return Error::Io;
        if (file.size() != totalBytes || file.read(HeaderBytes) != expectedHeader) return Error::Corrupt;
        QCryptographicHash hash(QCryptographicHash::Sha256);
        qint64 remaining = manifestBytes;
        while (remaining) {
            if (canceled(cancel)) return Error::Canceled;
            const qint64 count = std::min(remaining, ChunkBytes);
            const QByteArray bytes = file.read(count);
            if (bytes.size() != count) return Error::Corrupt;
            hash.addData(bytes);
            remaining -= count;
        }
        return hash.result() == manifestDigest ? Error::None : Error::Corrupt;
    }
    Error chunk(QFile& file, qint64 index, QByteArray& bytes, qint64& read,
                const std::atomic_bool* cancel) const {
        if (canceled(cancel)) return Error::Canceled;
        const qint64 offset = index * ChunkBytes;
        if (index < 0 || offset >= descriptor.pixelBytes) return Error::Corrupt;
        const qint64 count = std::min(ChunkBytes, descriptor.pixelBytes - offset);
        if (!file.seek(pixelOffset + offset)) return Error::Io;
        bytes = file.read(count);
        read += bytes.size();
        if (bytes.size() != count) return Error::Corrupt;
        const QByteArray digest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
        if (std::memcmp(digest.constData(), chunkDigests.constData() + index * DigestBytes, DigestBytes))
            return Error::Corrupt;
        return canceled(cancel) ? Error::Canceled : Error::None;
    }
};

struct ExactImageBacking::Reader::Impl {
    struct Entry { qint64 index = -1; QByteArray bytes; quint64 used = 0; };
    // Declaration order closes QFile before releasing the last file owner.
    std::shared_ptr<const ExactImageBacking::Impl> source;
    QFile file;
    QList<Entry> cache;
    qint64 budget = ChunkBytes;
    quint64 tick = 0;
    Qt::HANDLE thread = QThread::currentThreadId();
    Statistics statistics;

    Error copy(qint64 offset, char* target, qint64 count, const std::atomic_bool* cancel) {
        while (count) {
            if (canceled(cancel)) return Error::Canceled;
            const qint64 index = offset / ChunkBytes;
            auto entry = std::find_if(cache.begin(), cache.end(),
                [index](const Entry& candidate) { return candidate.index == index; });
            if (entry == cache.end()) {
                const qint64 bytes = std::min(ChunkBytes, source->descriptor.pixelBytes - index * ChunkBytes);
                while (statistics.cacheBytes > budget - bytes && !cache.isEmpty()) {
                    const auto oldest = std::min_element(cache.begin(), cache.end(),
                        [](const Entry& a, const Entry& b) { return a.used < b.used; });
                    statistics.cacheBytes -= oldest->bytes.size();
                    cache.erase(oldest);
                }
                Entry loaded;
                loaded.index = index;
                const Error error = source->chunk(file, index, loaded.bytes, statistics.pixelBytesRead, cancel);
                ++statistics.payloadBlockReads;
                if (error != Error::None) return error;
                cache.append(std::move(loaded));
                entry = std::prev(cache.end());
                statistics.cacheBytes += entry->bytes.size();
                statistics.peakCacheBytes = std::max(statistics.peakCacheBytes, statistics.cacheBytes);
            }
            entry->used = ++tick;
            const qint64 within = offset % ChunkBytes;
            const qint64 take = std::min(count, qint64(entry->bytes.size()) - within);
            if (take <= 0) return Error::Corrupt;
            std::memcpy(target, entry->bytes.constData() + within, size_t(take));
            offset += take; target += take; count -= take;
        }
        return Error::None;
    }
};
ExactImageBacking::Reader::Reader(std::unique_ptr<Impl> impl) : d(std::move(impl)) {}
ExactImageBacking::Reader::~Reader() = default;
ExactImageBacking::Reader::Statistics ExactImageBacking::Reader::statistics() const noexcept { return d->statistics; }
ExactImageBacking::ReaderResult ExactImageBacking::openReader(const std::atomic_bool* cancel,
                                                              qint64 cacheByteBudget) const noexcept {
    try {
        if (cacheByteBudget <= 0) return {{}, Error::InvalidInput, message(Error::InvalidInput)};
        auto impl = std::make_unique<Reader::Impl>();
        impl->source = d;
        impl->budget = std::clamp(cacheByteBudget, ChunkBytes, 4ll * 1024 * 1024);
        if (const Error error = d->open(impl->file, cancel); error != Error::None)
            return {{}, error, message(error)};
        impl->statistics.metadataBytesRead = HeaderBytes + d->manifestBytes;
        return {std::unique_ptr<Reader>(new Reader(std::move(impl))), Error::None, {}};
    } catch (const std::bad_alloc&) { return {{}, Error::OutOfMemory, message(Error::OutOfMemory)}; }
      catch (...) { return {{}, Error::Io, message(Error::Io)}; }
}

bool ExactImageBacking::Descriptor::isValid() const noexcept {
    const int bits = depth(format);
    qint64 rowBits = 0, total = 0;
    return size.width() > 0 && size.height() > 0 && bits > 0 && (bits == 1 || bits % 8 == 0)
        && multiply(size.width(), bits, rowBits) && bytesPerLine >= (rowBits + 7) / 8
        && multiply(bytesPerLine, size.height(), total) && total == pixelBytes
        && total > 0 && total <= std::numeric_limits<qsizetype>::max()
        && std::isfinite(devicePixelRatio) && devicePixelRatio > 0;
}
ExactImageBacking::ExactImageBacking(std::unique_ptr<Impl> impl) : d(std::move(impl)) {}
ExactImageBacking::~ExactImageBacking() = default;
const ExactImageBacking::Descriptor& ExactImageBacking::descriptor() const noexcept { return d->descriptor; }
const QString& ExactImageBacking::filePath() const noexcept { return d->path; }
qint64 ExactImageBacking::storedBytes() const noexcept { return d->totalBytes; }

ExactImageBacking::CreateResult ExactImageBacking::create(const QImage& image,
                                                         const std::atomic_bool* cancel) noexcept {
    return create(image, CreateOptions{}, cancel);
}
ExactImageBacking::CreateResult ExactImageBacking::create(const QImage& image, const CreateOptions& options,
                                                         const std::atomic_bool* cancel) noexcept {
    try {
        if (canceled(cancel)) return createFailure(Error::Canceled);
        if (image.isNull() || options.maximumBytes <= 0 || options.maximumMetadataBytes <= 0)
            return createFailure(Error::InvalidInput);
        auto impl = std::make_unique<Impl>();
        auto& descriptor = impl->descriptor;
        descriptor.size = image.size(); descriptor.format = image.format();
        descriptor.bytesPerLine = image.bytesPerLine(); descriptor.pixelBytes = image.sizeInBytes();
        descriptor.devicePixelRatio = image.devicePixelRatio();
        if (!descriptor.isValid()) return createFailure(Error::InvalidInput);
        if (descriptor.pixelBytes > options.maximumBytes) return createFailure(Error::LimitExceeded);
        descriptor.colorSpace = image.colorSpace();
        descriptor.dotsPerMeterX = image.dotsPerMeterX(); descriptor.dotsPerMeterY = image.dotsPerMeterY();
        descriptor.offset = image.offset(); descriptor.colorTable = image.colorTable();
        const auto keys = image.textKeys();
        qint64 estimate = 512 + descriptor.colorSpace.iccProfile().size()
            + qint64(descriptor.colorTable.size()) * 4 + descriptor.colorSpace.description().size() * 2;
        if (estimate > options.maximumMetadataBytes) return createFailure(Error::LimitExceeded);
        for (const auto& key : keys) {
            const QString value = image.text(key);
            const qint64 bytes = (qint64(key.size()) + value.size()) * 2 + 16;
            if (!add(estimate, bytes, estimate) || estimate > options.maximumMetadataBytes)
                return createFailure(Error::LimitExceeded);
            descriptor.text.insert(key, value);
        }
        QByteArray manifest = metadata(descriptor);
        if (manifest.isEmpty()) return createFailure(Error::OutOfMemory);
        const qint64 chunks = (descriptor.pixelBytes - 1) / ChunkBytes + 1;
        qint64 digestBytes = 0;
        if (!multiply(chunks, DigestBytes, digestBytes)
            || !add(manifest.size(), digestBytes, impl->manifestBytes)
            || impl->manifestBytes > options.maximumMetadataBytes
            || impl->manifestBytes > std::numeric_limits<qsizetype>::max()
            || !add(HeaderBytes, impl->manifestBytes, impl->pixelOffset)
            || !add(impl->pixelOffset, descriptor.pixelBytes, impl->totalBytes)
            || impl->totalBytes > options.maximumBytes)
            return createFailure(Error::LimitExceeded);
        impl->chunkDigests.reserve(qsizetype(digestBytes));
        QString directory = options.directory;
        if (directory.isEmpty()) {
            auto store = options.store;
            if (!store) {
                const auto created = ExactImageBackingStore::defaultStore(cancel);
                if (!created.succeeded()) return createFailure(created.error);
                store = created.store;
            }
            auto reserved = store->reserve(impl->totalBytes, cancel);
            if (!reserved.reservation) return createFailure(reserved.error);
            impl->reservation = std::move(reserved.reservation);
            directory = impl->reservation->directory();
        }
        QTemporaryFile file(QDir(directory).absoluteFilePath(QStringLiteral("janus-exact-XXXXXX")));
        if (!file.open()) return createFailure(Error::Io);
        if (impl->reservation) {
            // The reservation owns even a partially written file, so an unlink
            // failure cannot accidentally refund its process-wide disk charge.
            impl->reservation->setFilePath(file.fileName());
            file.setAutoRemove(false);
        }
        if (!file.seek(impl->pixelOffset)) return createFailure(Error::Io);
        for (qint64 offset = 0; offset < descriptor.pixelBytes; offset += ChunkBytes) {
            if (canceled(cancel)) return createFailure(Error::Canceled);
            const qint64 count = std::min(ChunkBytes, descriptor.pixelBytes - offset);
            const char* data = reinterpret_cast<const char*>(image.constBits()) + offset;
            if (file.write(data, count) != count) return createFailure(Error::Io);
            impl->chunkDigests += QCryptographicHash::hash(QByteArrayView(data, count), QCryptographicHash::Sha256);
        }
        manifest += impl->chunkDigests;
        impl->manifestDigest = QCryptographicHash::hash(manifest, QCryptographicHash::Sha256);
        impl->expectedHeader = header(QUuid::createUuid().toRfc4122(), impl->manifestBytes,
                                      descriptor.pixelBytes, chunks, impl->manifestDigest);
        if (canceled(cancel)) return createFailure(Error::Canceled);
        if (!file.seek(HeaderBytes) || file.write(manifest) != manifest.size() || !file.flush())
            return createFailure(Error::Io);
        if (canceled(cancel)) return createFailure(Error::Canceled);
        if (!file.seek(0) || file.write(impl->expectedHeader) != HeaderBytes || !file.flush())
            return createFailure(Error::Io);
        if (canceled(cancel)) return createFailure(Error::Canceled);
        // Only transfer ownership after commit. On every earlier failure the
        // QTemporaryFile cleans up exactly the unique file it created.
        impl->path = QFileInfo(file.fileName()).absoluteFilePath();
        auto owner = std::shared_ptr<const ExactImageBacking>(new ExactImageBacking(std::move(impl)));
        file.setAutoRemove(false);
        return {std::move(owner), Error::None, {}};
    } catch (const std::bad_alloc&) { return createFailure(Error::OutOfMemory); }
      catch (...) { return createFailure(Error::Io); }
}

ExactImageBacking::ImageResult ExactImageBacking::materialize(const std::atomic_bool* cancel,
                                                              qint64 byteBudget) const noexcept {
    qint64 read = 0;
    try {
        if (canceled(cancel)) return readFailure(Error::Canceled);
        if (byteBudget < d->descriptor.pixelBytes) return readFailure(Error::LimitExceeded);
        QFile file;
        if (const Error error = d->open(file, cancel); error != Error::None) return readFailure(error);
        auto pixels = std::make_unique<uchar[]>(size_t(d->descriptor.pixelBytes));
        QByteArray bytes;
        for (qint64 offset = 0; offset < d->descriptor.pixelBytes; offset += ChunkBytes) {
            const Error error = d->chunk(file, offset / ChunkBytes, bytes, read, cancel);
            if (error != Error::None) return readFailure(error, read);
            std::memcpy(pixels.get() + offset, bytes.constData(), size_t(bytes.size()));
        }
        if (canceled(cancel)) return readFailure(Error::Canceled, read);
        QImage image(pixels.get(), d->descriptor.size.width(), d->descriptor.size.height(),
                     d->descriptor.bytesPerLine, d->descriptor.format, deletePixels, pixels.get());
        if (image.isNull()) return readFailure(Error::OutOfMemory, read);
        pixels.release();
        applyMetadata(d->descriptor, image);
        if (canceled(cancel)) return readFailure(Error::Canceled, read);
        return {std::move(image), Error::None, {}, read};
    } catch (const std::bad_alloc&) { return readFailure(Error::OutOfMemory, read); }
      catch (...) { return readFailure(Error::Io, read); }
}

ExactImageBacking::ImageResult ExactImageBacking::readRegion(const QRect& region,
        const std::atomic_bool* cancel, qint64 byteBudget) const noexcept {
    if (canceled(cancel)) return readFailure(Error::Canceled);
    if (const Error error = validateRegion(d->descriptor, region, byteBudget); error != Error::None)
        return readFailure(error);
    auto session = openReader(cancel);
    if (!session.succeeded()) return readFailure(session.error);
    return session.reader->readRegion(region, cancel, byteBudget);
}
ExactImageBacking::ImageResult ExactImageBacking::Reader::readRegion(const QRect& region,
        const std::atomic_bool* cancel, qint64 byteBudget, bool preserveAttributes) noexcept {
    qint64 read = 0;
    const qint64 before = d->statistics.pixelBytesRead;
    try {
        if (canceled(cancel)) return readFailure(Error::Canceled);
        if (d->thread != QThread::currentThreadId()) return readFailure(Error::InvalidInput);
        const auto& descriptor = d->source->descriptor;
        if (const Error error = validateRegion(descriptor, region, byteBudget); error != Error::None)
            return readFailure(error);
        const int bits = depth(descriptor.format);
        QImage image(region.size(), descriptor.format);
        if (image.isNull()) return readFailure(Error::OutOfMemory);
        std::memset(image.bits(), 0, size_t(image.sizeInBytes()));
        if (preserveAttributes) applyMetadata(descriptor, image);
        else image.setColorTable(descriptor.colorTable);
        ++d->statistics.regionReads;
        d->statistics.maximumRegionSize = d->statistics.maximumRegionSize.expandedTo(region.size());
        for (int y = 0; y < region.height(); ++y) {
            if (canceled(cancel)) return readFailure(Error::Canceled, read);
            const qint64 row = qint64(region.y() + y) * descriptor.bytesPerLine;
            if (bits == 1) {
                char packed[65]{}; // <=512 pixels + up to seven leading bits
                const int startBit = region.x() % 8;
                const int count = (startBit + region.width() + 7) / 8;
                const Error error = d->copy(row + region.x() / 8, packed, count, cancel);
                read = d->statistics.pixelBytesRead - before;
                if (error != Error::None) return readFailure(error, read);
                const bool lsb = descriptor.format == QImage::Format_MonoLSB;
                auto* output = image.scanLine(y);
                for (int x = 0; x < region.width(); ++x) {
                    const int sourceBit = startBit + x;
                    const int sourceShift = lsb ? sourceBit % 8 : 7 - sourceBit % 8;
                    if ((uchar(packed[sourceBit / 8]) >> sourceShift) & 1)
                        output[x / 8] |= uchar(1u << (lsb ? x % 8 : 7 - x % 8));
                }
            } else {
                const qint64 bpp = bits / 8;
                const Error error = d->copy(row + qint64(region.x()) * bpp,
                    reinterpret_cast<char*>(image.scanLine(y)), qint64(region.width()) * bpp, cancel);
                read = d->statistics.pixelBytesRead - before;
                if (error != Error::None) return readFailure(error, read);
            }
        }
        if (canceled(cancel)) return readFailure(Error::Canceled, read);
        return {std::move(image), Error::None, {}, read};
    } catch (const std::bad_alloc&) { return readFailure(Error::OutOfMemory, read); }
      catch (...) { return readFailure(Error::Io, read); }
}
} // namespace janus::core
