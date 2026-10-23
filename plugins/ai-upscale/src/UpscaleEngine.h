#pragma once

#include "janus/ai/ModelStore.h"
#include <QImage>
#include <QSize>
#include <QString>
#include <atomic>

namespace upscale {

struct Options { int scale = 2; };
struct Plan {
    QSize outputSize;
    qint64 estimatedHostBytes = 0;
    QString error;
    bool allowed() const { return error.isEmpty(); }
};
struct Progress {
    std::atomic_int completedTiles{0};
    std::atomic_int totalTiles{0};
};
struct Result {
    QImage image;
    QString error;
    bool cancelled = false;
    bool succeeded() const { return !image.isNull() && error.isEmpty() && !cancelled; }
};

// Planning and installation status use metadata only, and are safe on the GUI
// thread. apply/install run in a background thread; progress is atomic so a
// GUI timer can read it without callbacks that access widgets.
Plan plan(const QImage& source, const Options& options);
janus::ai::Status status();
QString downloadDescription();
janus::ai::Result install(const std::atomic_bool* cancel = nullptr,
                          janus::ai::InstallProgress* progress = nullptr);
Result apply(const QImage& source, const Options& options,
             const std::atomic_bool* cancel = nullptr, Progress* progress = nullptr);

} // namespace upscale
