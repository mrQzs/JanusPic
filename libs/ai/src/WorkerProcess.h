#pragma once

#include "WorkerProtocol.h"
#include <QElapsedTimer>

namespace janus::ai::detail {

struct WorkerRunOptions {
    ModelId model;
    WorkerProtocol protocol;
    qint64 timeoutMs;
    QString timeoutError;
    // Null preserves matting v1's separate queue and inference time budgets.
    const QElapsedTimer* totalDeadline = nullptr;
    int expectedTiles = 0;
    TileProgress progress;
};

// Writes the request, confines the child, then sends GO. The helper owns all
// process I/O, resource limits, cancellation and final response validation.
Result runWorker(const QJsonObject& request, const QString& temporaryDirectory,
                 const WorkerRunOptions& options, const std::atomic_bool* cancel);

// Internal bounded sidecar copy, separate from the inference protocol. Returns
// copied bytes, or -1 for ambiguous/oversized input or a failed copy. Partial
// captures from crashed workers are retained for diagnosis.
qint64 preserveWorkerDiagnostics(const QString& sourceDirectory, const QString& destinationDirectory);

} // namespace janus::ai::detail
