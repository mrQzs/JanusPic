#pragma once

#include "janus/base/Logger.h"

#include <QException>
#include <QFuture>
#include <QMutexLocker>
#include <QString>
#include <QUnhandledException>
#include <QtGlobal>

#include <exception>
#include <optional>
#include <utility>

namespace janus::base {

template <typename T>
struct FutureTakeOutcome {
    enum class Status { Ok, Canceled, Failed };

    Status status = Status::Failed;
    std::optional<T> value;
    QString errorDetail;
};

namespace detail {

inline void logFutureFailure(ILogger* logger,
                             const char* logCategory,
                             const QString& actionLabel,
                             const QString& detail) {
    const QString cat = (logCategory && *logCategory)
        ? QString::fromLatin1(logCategory)
        : QStringLiteral("janus.async");
    const QString label = actionLabel.isEmpty() ? QStringLiteral("task") : actionLabel;
    const QString msg = detail.isEmpty()
        ? QStringLiteral("%1 failed with unknown exception").arg(label)
        : QStringLiteral("%1 failed: %2").arg(label, detail);
    if (logger) {
        logger->warn(cat, msg);
    } else {
        qWarning("%s: %s", qPrintable(cat), qPrintable(msg));
    }
}

inline QString extractExceptionMessage(const QUnhandledException& unhandled) {
    const std::exception_ptr ptr = unhandled.exception();
    if (!ptr) return QString();
    try {
        std::rethrow_exception(ptr);
    } catch (const std::exception& ex) {
        return QString::fromUtf8(ex.what());
    } catch (...) {
        return QString();
    }
}

}  // namespace detail

template <typename T>
FutureTakeOutcome<T> takeFutureResult(QFuture<T>& future,
                                      ILogger* logger,
                                      const char* logCategory,
                                      const QString& actionLabel) {
    FutureTakeOutcome<T> outcome;
    try {
        // Wait unconditionally first so exceptions rethrow cleanly and worker state settles.
        future.waitForFinished();

        QFutureInterfaceBase base = QFutureInterfaceBase::get(future);
        {
            QMutexLocker<QMutex> locker(&base.mutex());
            if (!base.hasException()) {
                if (base.isCanceled()) {
                    outcome.status = FutureTakeOutcome<T>::Status::Canceled;
                    return outcome;
                }
                auto& store = base.resultStoreBase();
                // Do NOT call base.resultCount() or base.isResultReadyAt() here: m_mutex is non-recursive.
                if (store.count() <= 0) {
                    locker.unlock();
                    detail::logFutureFailure(logger, logCategory, actionLabel,
                                             QStringLiteral("future finished with no result"));
                    outcome.status = FutureTakeOutcome<T>::Status::Failed;
                    return outcome;
                }
                // Must be non-const so pos.value<T>() returns T& for std::move_if_noexcept
                // (required for move-only T).
                QtPrivate::ResultIteratorBase pos = store.resultAt(0);
                if (pos == store.end() || !pos.isValid()) {
                    locker.unlock();
                    detail::logFutureFailure(logger, logCategory, actionLabel,
                                             QStringLiteral("future finished with no result"));
                    outcome.status = FutureTakeOutcome<T>::Status::Failed;
                    return outcome;
                }
                outcome.value.emplace(std::move_if_noexcept(pos.value<T>()));
                store.template clear<T>();
                outcome.status = FutureTakeOutcome<T>::Status::Ok;
                return outcome;
            }
        }
        // Only reachable if hasException() was observed after waitForFinished().
        base.exceptionStore().rethrowException();
    } catch (const QUnhandledException& ex) {
        outcome.status = FutureTakeOutcome<T>::Status::Failed;
        outcome.errorDetail = detail::extractExceptionMessage(ex);
        detail::logFutureFailure(logger, logCategory, actionLabel, outcome.errorDetail);
        return outcome;
    } catch (const std::exception& ex) {
        outcome.status = FutureTakeOutcome<T>::Status::Failed;
        outcome.errorDetail = QString::fromUtf8(ex.what());
        detail::logFutureFailure(logger, logCategory, actionLabel, outcome.errorDetail);
        return outcome;
    } catch (...) {
        outcome.status = FutureTakeOutcome<T>::Status::Failed;
        detail::logFutureFailure(logger, logCategory, actionLabel, outcome.errorDetail);
        return outcome;
    }
}

}  // namespace janus::base
