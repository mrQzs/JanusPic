#pragma once

#include "janus/base/PerfTrace.h"
#include <QCoreApplication>
#include <QImage>
#include <QObject>
#include <QSet>
#include <QVariant>
#include <initializer_list>
#include <atomic>

namespace janus::ui::perf {
inline bool observing() {
    if (base::perfEnabled()) return true;
    // The harness sets this once before constructing any UI. It remains true
    // for trace-off A/B runs so diagnostic bookkeeping is held constant.
    static const bool harness = QCoreApplication::instance()
        && QCoreApplication::instance()->property("janus.perf.observe").toBool();
    return harness;
}
inline base::PerfContext newContext(base::PerfContext parent = {}) {
    if (base::perfEnabled()) return base::perfNewContext(parent);
    if (!observing()) return {};
    static std::atomic<quint64> next{1};
    return {next.fetch_add(1, std::memory_order_relaxed), parent.operationId};
}
// Diagnostics are opt-in. Properties let the GUI harness inspect internal
// widgets without exporting their types or changing plugin interfaces.
inline base::PerfContext context(const QObject* object) {
    if (!observing()) return {};
    return {object->property("perfOperationId").toULongLong(),
            object->property("perfParentId").toULongLong()};
}
inline void setContext(QObject* object, base::PerfContext value) {
    if (!observing()) return;
    if (!value.operationId) value = newContext();
    object->setProperty("perfOperationId", QVariant::fromValue(value.operationId));
    object->setProperty("perfParentId", QVariant::fromValue(value.parentId));
}
inline void counter(QObject* object, const char* property, const char* event,
                    qint64 value, base::PerfContext ctx = {}) {
    if (!observing()) return;
    object->setProperty(property, value);
    base::perfCounter(event, value, ctx.operationId ? ctx : context(object));
}
// Local holder inventory only, not process memory: QImage copies sharing the
// same backing are counted once. Never call bits(), detach(), or toImage().
inline qint64 uniqueImageBytes(std::initializer_list<const QImage*> images) {
    if (!observing()) return 0;
    QSet<const uchar*> seen;
    qint64 bytes = 0;
    for (const auto* image : images) {
        if (image && !image->isNull() && !seen.contains(image->constBits())) {
            seen.insert(image->constBits()); bytes += image->sizeInBytes();
        }
    }
    return bytes;
}
} // namespace janus::ui::perf
