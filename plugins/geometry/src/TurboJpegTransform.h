#pragma once

#include <QString>

namespace janus::geometry {

struct TurboJpegResult {
    bool    ok = false;
    QString error;
};

bool hasTurboJpegSupport() noexcept;
TurboJpegResult rotateJpegLosslessInProcess(const QString& path, int degrees);

}  // namespace janus::geometry
