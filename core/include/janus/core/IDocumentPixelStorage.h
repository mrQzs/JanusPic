#pragma once

#include "janus/core/janus_core_export.h"
#include "janus/core/ExactImageBacking.h"
#include "janus/core/ExactImageBackingProof.h"
#include "janus/core/FrameCache.h"
#include <utility>

namespace janus::core {
class DocumentSession;

// Optional host capability; IDocumentSession and plugin snapshot layouts are
// unchanged. All session calls are GUI-thread only. prepare/commit do no pixel
// I/O; the last backing owner may unlink its temporary file. Request workers
// may run on a background thread and outlive the session.
// Nothing enables backing/release automatically.
struct DocumentPixelState {
    QString path;
    int page = 0;
    QSize fullSize;
    quint64 revision = 0, contentId = 0, storageEpoch = 0;
    bool fullImageResident = false, exactBackingAvailable = false, regionSourceAvailable = false;
    qint64 residentBytes = 0, backingBytes = 0;
};

// Opaque request identity. Cache tokens identify the actual pixel owner, never
// just a path or dimensions. No release/restore result retains the input frame.
class DocumentStorageIdentity {
    friend class DocumentSession;
    std::shared_ptr<const int> session;
    QString path;
    int page = 0, fileGeneration = 0;
    quint64 revision = 0, contentId = 0, storageEpoch = 0;
    FrameCache::Token cache;
    bool matchingCache = false;
};

class DocumentBackingResult {
    friend class DocumentSession;
    friend class DocumentBackingRequest;
    std::shared_ptr<const DocumentStorageIdentity> identity;
    ExactImageBacking::CreateResult result;
    QImage preview;
public:
    bool succeeded() const noexcept { return identity && result.succeeded() && !preview.isNull(); }
    ExactImageBacking::Error error() const noexcept { return result.error; }
    QString message() const { return result.message; }
    std::shared_ptr<const ExactImageBacking> backing() const { return result.backing; }
};

class DocumentBackingRequest {
    friend class DocumentSession;
    std::shared_ptr<const DocumentStorageIdentity> identity;
    QImage image;
    DocumentBackingResult complete(ExactImageBacking::CreateResult result, const std::atomic_bool* cancel) const {
        DocumentBackingResult out;
        out.identity = identity;
        out.result = std::move(result);
        if (!out.result.succeeded()) return out;
        if (cancel && cancel->load(std::memory_order_relaxed)) {
            out.result.backing.reset();
            out.result.error = ExactImageBacking::Error::Canceled;
            return out;
        }
        // Compact display storage; neither the result nor an adopted proof
        // may retain the original image owner through this preview.
        const auto previewSource = image.width() > 512 || image.height() > 512
            ? image.scaled(QSize(512, 512), Qt::KeepAspectRatio, Qt::SmoothTransformation) : image;
        out.preview = previewSource.convertToFormat(QImage::Format_ARGB32_Premultiplied).copy();
        out.preview.setDevicePixelRatio(1);
        if ((cancel && cancel->load(std::memory_order_relaxed)) || out.preview.isNull()) {
            out.result.backing.reset();
            out.result.error = out.preview.isNull() ? ExactImageBacking::Error::OutOfMemory
                                                   : ExactImageBacking::Error::Canceled;
            out.preview = {};
        }
        return out;
    }
public:
    bool isValid() const noexcept { return identity && !image.isNull(); }
    // This request pins the original pixels. Destroy all copies after the
    // worker finishes, before assessing actual CPU reclamation.
    // options caps this current snapshot's file (default 4 GiB). Cache backing
    // budgets are independent and may reject attach; neither limit accounts
    // for external leases after eviction or guarantees process-wide reclamation.
    DocumentBackingResult create(const ExactImageBacking::CreateOptions& options = {},
                                 const std::atomic_bool* cancel = nullptr) const {
        if (!isValid()) return complete({{}, ExactImageBacking::Error::InvalidInput, {}}, cancel);
        return complete(ExactImageBacking::create(image, options, cancel), cancel);
    }
    // Worker-side adoption. Owner identity, metadata and the captured lease
    // must match; equal dimensions, path or independently copied pixels do not
    // suffice. Creates only the bounded preview, never another backing file.
    // The result retains no proof/source lease; commit still validates this
    // request's document/content/storage/cache identity.
    DocumentBackingResult acceptProof(const ExactImageBackingProof& proof,
                                     const std::atomic_bool* cancel = nullptr) const {
        if (cancel && cancel->load(std::memory_order_relaxed))
            return complete({{}, ExactImageBacking::Error::Canceled, {}}, cancel);
        if (!isValid() || !proof.matchesSource(image))
            return complete({{}, ExactImageBacking::Error::InvalidInput, {}}, cancel);
        return complete({proof.backing(), ExactImageBacking::Error::None, {}}, cancel);
    }
};

class DocumentCpuReleaseRequest {
    friend class DocumentSession;
    std::shared_ptr<const DocumentStorageIdentity> identity;
    std::shared_ptr<const ExactImageBacking> backing;
public:
    bool isValid() const noexcept { return identity && backing; }
};

class DocumentRestoreResult {
    friend class DocumentSession;
    friend class DocumentRestoreRequest;
    std::shared_ptr<const DocumentStorageIdentity> identity;
    ExactImageBacking::ImageResult result;
public:
    bool succeeded() const noexcept { return identity && result.succeeded(); }
    ExactImageBacking::Error error() const noexcept { return result.error; }
    QString message() const { return result.message; }
    qint64 pixelBytesRead() const noexcept { return result.pixelBytesRead; }
};

class DocumentRestoreRequest {
    friend class DocumentSession;
    std::shared_ptr<const DocumentStorageIdentity> identity;
    std::shared_ptr<const ExactImageBacking> backing;
    QImage resident;
public:
    bool isValid() const noexcept { return identity && (backing || !resident.isNull()); }
    DocumentRestoreResult materialize(const std::atomic_bool* cancel = nullptr,
                                     qint64 byteBudget = ExactImageBacking::DefaultMaximumBytes) const {
        DocumentRestoreResult out;
        out.identity = identity;
        if (!isValid()) out.result.error = ExactImageBacking::Error::InvalidInput;
        else if (cancel && cancel->load(std::memory_order_relaxed)) out.result.error = ExactImageBacking::Error::Canceled;
        else if (!resident.isNull()) {
            if (resident.sizeInBytes() > byteBudget) out.result.error = ExactImageBacking::Error::LimitExceeded;
            else out.result.image = resident;
        } else out.result = backing->materialize(cancel, byteBudget);
        return out;
    }
};

class JANUS_CORE_API IDocumentPixelStorage {
public:
    virtual ~IDocumentPixelStorage();
    virtual DocumentPixelState pixelStorageState() const = 0; // metadata only
    virtual DocumentBackingRequest prepareExactBacking() const = 0;
    virtual bool attachExactBacking(const DocumentBackingResult& result) = 0;
    virtual DocumentCpuReleaseRequest prepareCpuRelease() const = 0;
    // Releases this session and its matching cache entry. External QImage,
    // request, provider and cache-entry leases cannot be forcibly reclaimed.
    virtual bool releaseCpuPixels(const DocumentCpuReleaseRequest& request) = 0;
    virtual DocumentRestoreRequest preparePixelRestore() const = 0;
    // A transient full-resolution lease after identity validation. Does not
    // refill session/cache, advance revision or publish document/editor events.
    virtual QImage acceptPixelRestore(const DocumentRestoreResult& result) const = 0;
    // No pixel I/O; rejects a preview-only state. Only the session's accepted
    // resident/backing pair can issue this short-lived shared-owner proof.
    virtual std::shared_ptr<const ExactImageBackingProof> residentBackingProof() const = 0;
};
} // namespace janus::core
