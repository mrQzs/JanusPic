// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "janus/core/ExactImageBacking.h"
#include <memory>

namespace janus::core {

// Worker-side temporary storage policy. A store owns one locked process/session
// directory. Backing and Reader leases keep it alive after this wrapper dies.
// This is disposable storage, not recovery/autosave or a persisted import API.
class JANUS_CORE_API ExactImageBackingStore final {
public:
    struct Options {
        // Empty: GenericCacheLocation/JanusPic/exact-images-v1. Only direct,
        // marked session-UUID children are eligible for conservative cleanup.
        QString rootDirectory;
        qint64 maximumBytes = ExactImageBacking::DefaultMaximumBytes;
        qint64 minimumFreeBytes = 256ll * 1024 * 1024;
    };
    struct CreateResult {
        std::shared_ptr<ExactImageBackingStore> store;
        ExactImageBacking::Error error = ExactImageBacking::Error::None;
        QString message;
        bool succeeded() const noexcept { return error == ExactImageBacking::Error::None && bool(store); }
    };
    struct Statistics {
        qint64 reservedBytes = 0; // pending + committed + failed-unlink bytes
        qint64 retainedBytes = 0; // failed unlink; retried on the next admission
        qint64 maximumBytes = 0;
    };
    static CreateResult create(const Options& options, const std::atomic_bool* cancel = nullptr) noexcept;
    // A single 4 GiB cap for default creations in THIS process, not across
    // processes. Kept until process shutdown. Explicit stores have their own cap.
    static CreateResult defaultStore(const std::atomic_bool* cancel = nullptr) noexcept;
    ~ExactImageBackingStore();
    ExactImageBackingStore(const ExactImageBackingStore&) = delete;
    ExactImageBackingStore& operator=(const ExactImageBackingStore&) = delete;
    const QString& rootDirectory() const noexcept;
    const QString& sessionDirectory() const noexcept;
    Statistics statistics() const noexcept;

private:
    friend class ExactImageBacking;
    struct Impl;
    class Reservation {
    public:
        ~Reservation();
        const QString& directory() const noexcept;
        // Only the freshly created absolute QTemporaryFile path is accepted.
        void setFilePath(const QString& path);
    private:
        friend class ExactImageBackingStore;
        Reservation(std::shared_ptr<Impl> impl, qint64 bytes);
        std::shared_ptr<Impl> d;
        QString path;
        qint64 bytes = 0;
    };
    struct ReservationResult {
        std::shared_ptr<Reservation> reservation;
        ExactImageBacking::Error error = ExactImageBacking::Error::None;
    };
    ReservationResult reserve(qint64 bytes, const std::atomic_bool* cancel) noexcept;
    explicit ExactImageBackingStore(std::shared_ptr<Impl> impl);
    std::shared_ptr<Impl> d;
};

} // namespace janus::core
