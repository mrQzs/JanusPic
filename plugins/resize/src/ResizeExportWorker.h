#pragma once

#include "EncodedArtifact.h"
#include "ResizeEngine.h"
#include <QFutureWatcher>
#include <QImage>
#include <QObject>
#include <QPointer>
#include <QThreadPool>
#include <atomic>
#include <functional>
#include <optional>

namespace resize_export {

using CancelToken = std::shared_ptr<std::atomic_bool>;
struct Parameters {
    QImage source;
    QSize target;
    resize_engine::Algorithm algorithm = resize_engine::Algorithm::Lanczos;
    QString format;
    int quality = 92;
    int dpi = 0;
    bool srgb = true;
};
struct Result {
    std::shared_ptr<const EncodedArtifact> artifact;
    QString error;
};

QString validate(const Parameters& parameters);
Result encode(const Parameters& parameters, const CancelToken& cancelled = {});
QImage flattenForFormat(const QImage& source, const QString& format);

// Plugin-owned, not dialog-owned. A closed dialog cancels its ticket without
// joining. Plugin shutdown drains the shared single-job pool before unloading.
class Worker final : public QObject {
public:
    explicit Worker(QThreadPool* pool);
    ~Worker() override;
    void request(Parameters parameters, CancelToken cancelled, QObject* receiver,
                 std::function<void(Result)> completion);
    Result buildNow(const Parameters& parameters);
    void cancelAndWait();

private:
    struct Request {
        Parameters parameters;
        CancelToken cancelled;
        QPointer<QObject> receiver;
        std::function<void(Result)> completion;
    };
    void launchPending();
    QThreadPool* m_pool;
    QFutureWatcher<Result>* m_watcher = nullptr;
    CancelToken m_activeCancel;
    std::optional<Request> m_pending;
};
} // namespace resize_export
