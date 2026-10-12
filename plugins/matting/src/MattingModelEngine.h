#pragma once
#include "MattingEngine.h"
#include <QString>

namespace matting::model {
enum class Mode { Classic, General, Portrait };
struct Status { bool available = false; QString message; };
struct Result { QImage image; QString error; bool cancelled = false; };
struct InstallResult { QString error; bool cancelled = false; };
Status status(Mode mode);
QString downloadDescription(Mode mode);
InstallResult install(Mode mode, const std::atomic_bool* cancel = nullptr);
Result apply(const QImage& source, Mode mode, const Options& options,
             const std::atomic_bool* cancel = nullptr);
// Pure postprocessing, separately testable without network/runtime/model.
QImage compositeMatte(const QImage& source, const QImage& matte,
                      const Options& options,
                      const std::atomic_bool* cancel = nullptr);
} // namespace matting::model
