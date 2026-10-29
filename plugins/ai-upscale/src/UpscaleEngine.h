#pragma once

#include "janus/ai/ModelStore.h"
#include <QImage>
#include <QRect>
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

// B7-T2 处理前检查:整张图超限时的两条出路,都用和 plan() 同一套上限。
// 先缩到多大再放大正好不超限(保持比例);一个像素都放不下返回空尺寸。
QSize fitSourceSize(const QImage& source, int scale);
// 能放大的最大正方形区域(提示用)。
QSize maxRegionSize(const QImage& source, int scale);
// 把框选区域以中心为准等比收小到不超限,并裁到图内。
QRect fitRegion(const QImage& source, const QRect& region, int scale);
janus::ai::Status status();
QString downloadDescription();
janus::ai::Result install(const std::atomic_bool* cancel = nullptr,
                          janus::ai::InstallProgress* progress = nullptr);
Result apply(const QImage& source, const Options& options,
             const std::atomic_bool* cancel = nullptr, Progress* progress = nullptr);

} // namespace upscale
