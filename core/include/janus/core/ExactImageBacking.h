// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2025-2026 mg-chao
// Adapted from snow_image_viewer/src/core/image_raster_store.{h,cpp} and
// snow_image/src/raster.cpp, mg-chao/snow-apps@4079db7160efcf9dff2c4ba413131dbe74659bb2.
// JanusPic: Qt image formats/metadata, bounded checksummed reads, no codec dependency.
#pragma once

#include "janus/core/janus_core_export.h"
#include <QColorSpace>
#include <QImage>
#include <QMap>
#include <QString>
#include <atomic>
#include <memory>

namespace janus::core {

// An immutable, committed temporary pixel file. This is a synchronous worker
// primitive, not a cache or a document identity. No UI, decoder or GPU access.
// Concurrent reads use independent file handles. Callers retain a shared owner
// for the duration of a call; a returned QImage owns its memory independently.
// The create input must remain unchanged during the synchronous call. Neither
// failure nor success removes/changes a caller's image. Default limit rejection
// lets future consumers keep their existing CPU image as the fallback.
class JANUS_CORE_API ExactImageBacking final {
public:
    static constexpr qint64 DefaultMaximumBytes = 4ll * 1024 * 1024 * 1024;
    static constexpr qint64 DefaultMetadataBytes = 16ll * 1024 * 1024;
    static constexpr int MaximumRegionSide = 512;
    enum class Error { None, InvalidInput, Canceled, LimitExceeded, Io, Corrupt, OutOfMemory };

    struct Descriptor {
        QSize size;
        QImage::Format format = QImage::Format_Invalid;
        qsizetype bytesPerLine = 0;
        qint64 pixelBytes = 0; // includes the original scanline padding
        QColorSpace colorSpace;
        int dotsPerMeterX = 0, dotsPerMeterY = 0;
        qreal devicePixelRatio = 1;
        QPoint offset;
        QList<QRgb> colorTable;
        QMap<QString, QString> text;
        JANUS_CORE_API bool isValid() const noexcept;
    };
    struct CreateOptions {
        QString directory; // empty: system temporary directory; never an input image path
        qint64 maximumBytes = DefaultMaximumBytes; // entire file, including metadata/hashes
        qint64 maximumMetadataBytes = DefaultMetadataBytes;
    };
    struct CreateResult {
        std::shared_ptr<const ExactImageBacking> backing;
        Error error = Error::None;
        QString message;
        bool succeeded() const noexcept { return error == Error::None && bool(backing); }
    };
    struct ImageResult {
        QImage image;
        Error error = Error::None;
        QString message;
        qint64 pixelBytesRead = 0; // verified payload I/O; excludes bounded metadata
        bool succeeded() const noexcept { return error == Error::None && !image.isNull(); }
    };

    static CreateResult create(const QImage& image, const CreateOptions& options,
                               const std::atomic_bool* cancel = nullptr) noexcept;
    static CreateResult create(const QImage& image, const std::atomic_bool* cancel = nullptr) noexcept;
    ~ExactImageBacking();
    ExactImageBacking(const ExactImageBacking&) = delete;
    ExactImageBacking& operator=(const ExactImageBacking&) = delete;

    const Descriptor& descriptor() const noexcept;
    const QString& filePath() const noexcept; // diagnostics only; not a persisted import format
    qint64 storedBytes() const noexcept;
    // byteBudget limits output pixel storage; verification uses at most one
    // additional 64KiB pixel block and a bounded metadata read buffer.
    ImageResult materialize(const std::atomic_bool* cancel = nullptr,
                            qint64 byteBudget = DefaultMaximumBytes) const noexcept;
    // Original format/channel values. Non-byte-aligned mono regions preserve
    // pixel indices and bit order; new output padding is zero. Metadata is kept,
    // including the original offset and DPR (coordinates here are physical).
    ImageResult readRegion(const QRect& region, const std::atomic_bool* cancel = nullptr,
                           qint64 byteBudget = DefaultMaximumBytes) const noexcept;

private:
    struct Impl;
    explicit ExactImageBacking(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> d;
};

} // namespace janus::core
