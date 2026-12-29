#pragma once

#include "janus/ai/ModelStore.h"
#include <QByteArray>
#include <QJsonObject>
#include <functional>

namespace janus::ai::detail {

enum class WorkerProtocol { Matting = 1, SuperResolution = 2, Inpainting = 3, Ocr = 4 };
using TileProgress = std::function<void(int completed, int total)>;

// Parses only the existing worker wire formats; it neither starts processes
// nor reads image files. Chunk boundaries are deliberately not significant.
class WorkerResponse final {
public:
    explicit WorkerResponse(WorkerProtocol protocol, int expectedTiles = 0,
                            TileProgress progress = {});
    QString append(const QByteArray& chunk);
    Result finish(int exitCode) const;
    bool isResponseComplete() const noexcept;
    int completedTiles() const { return m_completed; }

private:
    WorkerProtocol m_protocol;
    int m_expectedTiles;
    TileProgress m_progress;
    QByteArray m_pending;
    qint64 m_bytes = 0;
    int m_completed = -1;
    bool m_receivedResult = false;
    QJsonObject m_response;
    QString m_error;
};

} // namespace janus::ai::detail
