#pragma once

#include <QObject>
#include <QString>
#include <QSet>
#include <functional>
#include <memory>

class QImage;

namespace janus::core { class IImageSourceRegistry; }

namespace janus::ui {

// GUI-thread coordinator. The registry must outlive the loader. Decodes share
// the process budget; completed images also occupy bounded delivery slots.
class ThumbnailLoader : public QObject {
    Q_OBJECT
public:
    explicit ThumbnailLoader(janus::core::IImageSourceRegistry* registry,
                             QObject* parent = nullptr);
    ~ThumbnailLoader() override;

    void request(const QString& path, int edgePx);
    // Opt-in foreground isolation: hold requests in a GUI-thread queue before
    // QThreadPool submission while a navigation settle timer is active or
    // canDispatch() reports foreground contention (bounded by an anti-starvation cap).
    void setDispatchGate(std::function<bool()> canDispatch);
    void deferDispatch(int settleMs);
    // Reusable invalidation: cancels old requests and drops held results without
    // waiting for a codec that does not support interruption.
    void clearPending();
    // Preserve requests still demanded by this consumer; obsolete queued,
    // running and posted results are cancelled without invalidating survivors.
    void retainRequests(const QSet<QString>& wanted);

    // Terminal nonblocking cancellation. drained means no queued/running work
    // or loader-held image remains; destruction joins as a final safety net.
    void shutdown();
    Q_INVOKABLE bool busy() const;

    struct WorkState {
        qint64 queuedTasks = 0;
        qint64 activeTasks = 0;
        qint64 pendingDeliveries = 0;
        qint64 workingImageBytes = 0;
        qint64 pendingDeliveryBytes = 0;
        qint64 guiDeliveryImages = 0;
        qint64 guiDeliveryBytes = 0;
    };
    WorkState workState() const;

signals:
    void ready(const QString& path, const QImage& thumb);
    void failed(const QString& path);
    void drained();

private:
    struct State;
    std::unique_ptr<State> m_state;
};

} // namespace janus::ui
