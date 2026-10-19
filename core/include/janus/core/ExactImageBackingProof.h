#pragma once

#include "janus/core/ExactImageBacking.h"

namespace janus::core {

// A short-lived proof that one exact backing was created from a particular Qt
// image owner. Independent consumers validate their private captured source,
// then retain only backing(), not the proof. The private source lease prevents
// address/cache-key reuse until all proof owners are gone.
//
// This is owner identity, not pixel-content equivalence: an independently
// allocated identical image does not match. Source buffers must remain stable
// during create and must not be changed through external/raw pointers while
// the proof is in use. Normal QImage edits detach and are rejected. This API
// cannot detect writes that bypass Qt's sharing/detachment rules.
class JANUS_CORE_API ExactImageBackingProof final {
public:
    struct CreateResult {
        std::shared_ptr<const ExactImageBackingProof> proof;
        ExactImageBacking::Error error = ExactImageBacking::Error::None;
        QString message;
        bool succeeded() const noexcept { return error == ExactImageBacking::Error::None && bool(proof); }
    };
    // Synchronous worker operation. Failure/cancellation never changes or
    // drops the caller's source; the backing factory enforces its byte limits.
    static CreateResult create(const QImage& source,
        const ExactImageBacking::CreateOptions& options = {},
        const std::atomic_bool* cancel = nullptr) noexcept;
    ~ExactImageBackingProof();
    ExactImageBackingProof(const ExactImageBackingProof&) = delete;
    ExactImageBackingProof& operator=(const ExactImageBackingProof&) = delete;

    // Read-only and safe across workers when their candidate QImages are
    // immutable for the duration of the call. No file I/O or full pixel scan.
    bool matchesSource(const QImage& source) const noexcept;
    std::shared_ptr<const ExactImageBacking> backing() const noexcept;

private:
    // Only sessions that privately retain a verified resident/backing pair may
    // mint a fresh short-lived lease after a restore. Never a public arbitrary
    // image + backing constructor.
    friend class EditorSession;
    friend class DocumentSession;
    static std::shared_ptr<const ExactImageBackingProof> fromTrustedOwner(
        const QImage& image, std::shared_ptr<const ExactImageBacking> backing) noexcept;
    struct Impl;
    explicit ExactImageBackingProof(std::unique_ptr<Impl> impl);
    std::unique_ptr<const Impl> d;
};

} // namespace janus::core
