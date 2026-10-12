#pragma once

#include <QImage>
#include <QObject>
#include <QSize>
#include <QStringList>
#include <memory>

namespace janus::core { class IImageSourceRegistry; }
namespace janus::ui {

// GUI-thread owner of bounded image work. Registry lifetime must include this
// object's destruction. Decoding/metadata never run on the GUI thread.
class ImageLoadCoordinator final : public QObject {
    Q_OBJECT
public:
    struct FileVersion {
        qint64 bytes = -1, modified = 0;
        bool operator==(const FileVersion& other) const {
            return bytes == other.bytes && modified == other.modified;
        }
    };
    static FileVersion fileVersion(const QString& path);
    enum class Resolution { DisplayPreview, FullResolution };
    struct Options {
        Resolution resolution = Resolution::DisplayPreview;
        int cacheBytes = 256 * 1024 * 1024;
        int cacheEntries = 8; // Zero disables the count limit, never the byte limit.
        bool readMetadata = true;
        int maxActive = 2;
        int maxWanted = 3;
        int maxAttempts = 1;
        int retryDelayMs = 600;
        // Positive values defer new neighbor work until all current primary
        // deliveries (including retries) finish, then this quiet period passes.
        // Already-running neighbors remain reusable when promoted to primary.
        int prefetchDelayMs = 0;
        QByteArray tracePrefix = "ui.slideshow";
    };
    ImageLoadCoordinator(core::IImageSourceRegistry* sources, Options options,
                         QObject* parent = nullptr);
    ~ImageLoadCoordinator() override;
    // Replaces the wanted set, including queued work. Running obsolete codecs
    // may finish, but cannot publish, populate the cache or read metadata.
    void request(const QStringList& primaryPaths, const QStringList& neighbors,
                 const QSize& physicalViewport = {});
    bool busy() const;
    void shutdown(); // Terminal, nonblocking; drained means no image/work held.
    qint64 cacheBytes() const;
    qint64 pendingBytes() const;
    int activeCount() const;
    int queuedCount() const;
    // Full-resolution clients with a legacy synchronous read entry point use
    // this same cache, never a second independently budgeted image cache.
    QImage cachedFullFrame(const QString& path) const;
    bool containsFullFrame(const QString& path) const;
    QImage decodeFullFrame(const QString& path); // Synchronous compatibility entry, never called by paint.

signals:
    void imageReady(const QString& path, const QImage& image, const QString& exifText);
    void drained();
    void inventoryChanged();

private:
    struct State;
    std::unique_ptr<State> m_state;
};
} // namespace janus::ui
