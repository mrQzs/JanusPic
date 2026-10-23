#pragma once
#include "janus/ai/ModelStore.h"
#include <QRect>
#include <QSize>
#include <atomic>

namespace inpaint {
struct Plan {
    QRect workRect;
    QSize scaledSize;
    qint64 estimatedHostBytes = 0;
    QString error;
    bool allowed() const { return error.isEmpty(); }
};
struct Result {
    QImage image;
    QString error;
    bool cancelled = false;
    bool succeeded() const { return !image.isNull() && error.isEmpty() && !cancelled; }
};
Plan plan(const QImage& source, const QImage& mask);
janus::ai::Status status();
QString downloadDescription();
janus::ai::Result install(const std::atomic_bool* cancel = nullptr,
                          janus::ai::InstallProgress* progress = nullptr);
Result apply(const QImage& source, const QImage& mask, const std::atomic_bool* cancel = nullptr);

// Pure preprocessing/compositing seams shared with precision and geometry tests.
// The learned model only sees one 512-square region, never independent tiles.
namespace detail {
struct Prepared { QImage image, mask; Plan plan; };
Prepared prepare(const QImage& source, const QImage& mask, const std::atomic_bool* cancel = nullptr);
Result composite(const QImage& source, const QImage& mask, const Plan& plan,
                 const QImage& prediction, const std::atomic_bool* cancel = nullptr);
}
} // namespace inpaint
