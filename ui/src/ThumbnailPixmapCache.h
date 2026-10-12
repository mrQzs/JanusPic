#pragma once

#include "janus/base/PerfTrace.h"

#include <QHash>
#include <QPixmap>
#include <QString>

#include <algorithm>
#include <list>
#include <optional>

namespace janus::ui {

// GUI-thread raster cache shared by the browser and filmstrip. The budget is
// based on physical pixel dimensions (DPR is already reflected by size()),
// depth and scanline alignment, not the requested square thumbnail size.
// This is a conservative per-entry pixel cost, not an attribution of Qt/driver
// memory or a claim that implicitly shared pixmaps have been physically copied.
class ThumbnailPixmapCache final {
public:
    static constexpr qint64 kDefaultBudgetBytes = 64LL * 1024 * 1024;
    struct SourceVersion {
        qint64 size = -1;
        qint64 modifiedMsecs = -1;
        bool exists = false;
        bool operator==(const SourceVersion& other) const {
            return size == other.size && modifiedMsecs == other.modifiedMsecs
                && exists == other.exists;
        }
    };
    struct Validation {
        SourceVersion source;
        quint64 generation = 0;
    };

    explicit ThumbnailPixmapCache(qint64 budgetBytes = kDefaultBudgetBytes,
                                  int maxEntries = 0)
        : m_budgetBytes(std::max<qint64>(0, budgetBytes)),
          m_maxEntries(std::max(0, maxEntries)) {}

    ThumbnailPixmapCache(const ThumbnailPixmapCache&) = delete;
    ThumbnailPixmapCache& operator=(const ThumbnailPixmapCache&) = delete;

    static qint64 pixelCost(const QPixmap& pixmap) {
        if (pixmap.isNull()) return 0;
        const qint64 rowBytes = ((qint64(pixmap.width()) * pixmap.depth() + 31) / 32) * 4;
        return rowBytes * pixmap.height();
    }

    // Only consumption changes recency. Inventory queries, including peek(),
    // never touch it, so a diagnostics poll cannot change which entry is evicted.
    const QPixmap* find(const QString& path) {
        const auto found = m_entries.find(path);
        if (found == m_entries.end()) return nullptr;
        m_recent.splice(m_recent.begin(), m_recent, found->position);
        return &found->pixmap;
    }
    const QPixmap* peek(const QString& path) const {
        const auto found = m_entries.constFind(path);
        return found == m_entries.cend() ? nullptr : &found->pixmap;
    }
    bool contains(const QString& path) const { return m_entries.contains(path); }
    int size() const { return int(m_entries.size()); }
    qint64 pixelBytes() const { return m_pixelBytes; }
    qint64 budgetBytes() const { return m_budgetBytes; }
    int maxEntries() const { return m_maxEntries; }
    // Optional caller-owned source identity lives with the bounded entry. These
    // metadata operations do not promote an entry or perform filesystem I/O.
    std::optional<Validation> validation(const QString& path) const {
        const auto found = m_entries.constFind(path);
        return found == m_entries.cend() ? std::nullopt : found->validation;
    }
    void markValidated(const QString& path, quint64 generation) {
        const auto found = m_entries.find(path);
        if (found != m_entries.end() && found->validation)
            found->validation->generation = generation;
    }

    bool insert(const QString& path, const QPixmap& pixmap,
                std::optional<Validation> validation = std::nullopt) {
        remove(path);
        const qint64 cost = pixelCost(pixmap);
        if (cost <= 0 || cost > m_budgetBytes) return false;
        while (!m_recent.empty()
               && (m_pixelBytes > m_budgetBytes - cost
                   || (m_maxEntries > 0 && size() >= m_maxEntries)))
            remove(m_recent.back());
        m_recent.push_front(path);
        m_entries.insert(path, Entry{pixmap, cost, m_recent.begin(), validation});
        m_pixelBytes += cost;
        return true;
    }
    bool remove(const QString& path) {
        const auto found = m_entries.find(path);
        if (found == m_entries.end()) return false;
        m_pixelBytes -= found->cost;
        m_recent.erase(found->position);
        m_entries.erase(found);
        return true;
    }
    void clear() {
        // The entry phase includes destruction of our pixmap references. It
        // does not claim that other holders or Qt/driver allocations released.
        // Fixed-count scopes inherit the caller's trace context; no per-entry
        // events, eviction callbacks or deferred release are introduced.
        base::PerfScope clearScope("ui.thumbnail_cache.clear");
        {
            base::PerfScope scope("ui.thumbnail_cache.clear_entries");
            m_entries.clear();
        }
        {
            base::PerfScope scope("ui.thumbnail_cache.clear_recency");
            m_recent.clear();
        }
        m_pixelBytes = 0;
    }

private:
    struct Entry {
        QPixmap pixmap;
        qint64 cost;
        std::list<QString>::iterator position;
        std::optional<Validation> validation;
    };
    QHash<QString, Entry> m_entries;
    std::list<QString> m_recent;
    qint64 m_budgetBytes;
    int m_maxEntries;
    qint64 m_pixelBytes = 0;
};

} // namespace janus::ui
