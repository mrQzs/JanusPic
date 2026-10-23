#pragma once
#include "MattingEngine.h"
#include "janus/ai/ModelStore.h"
#include <QString>

namespace matting::model {
enum class Mode { Classic, General, Portrait };
struct Status { bool available = false; QString message; };
struct Result { QImage image; QString error; bool cancelled = false; };
struct InstallResult {
    QString error;
    bool cancelled = false;
    janus::ai::Failure failure = janus::ai::Failure::None;
};
Status status(Mode mode);
QString downloadDescription(Mode mode);
// B7-04 模型准备块的读数:模型体积、共享运行库体积、还要下载多少(纯色模式全为 0)。
qint64 modelBytes(Mode mode);
QString modelName(Mode mode);
qint64 runtimeBytes();
qint64 pendingDownloadBytes(Mode mode);
InstallResult install(Mode mode, const std::atomic_bool* cancel = nullptr,
                      janus::ai::InstallProgress* progress = nullptr);
Result apply(const QImage& source, Mode mode, const Options& options,
             const std::atomic_bool* cancel = nullptr);
// Pure postprocessing, separately testable without network/runtime/model.
QImage compositeMatte(const QImage& source, const QImage& matte,
                      const Options& options,
                      const std::atomic_bool* cancel = nullptr);
} // namespace matting::model
