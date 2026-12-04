#pragma once

#include "janus/core/ExactImageBacking.h"
#include <QImage>
#include <QVector>

namespace janus::core {

// Immutable pixel states with independent CPU-history and backing-file budgets.
// The current state is never evicted. Only explicit releaseCpu drops a state's
// resident pixels while retaining its backing; ordinary callers stay resident.
class JANUS_CORE_API EditUndoStack {
public:
    static constexpr qint64 kDefaultBudgetBytes = 512LL * 1024 * 1024;
    static constexpr qint64 kDefaultBackingBudgetBytes = 4LL * 1024 * 1024 * 1024;
    struct Lease {
        QImage image;
        std::shared_ptr<const ExactImageBacking> backing;
        quint64 id = 0;
        quint64 storageEpoch = 1;
        bool isValid() const { return id != 0 && (!image.isNull() || bool(backing)); }
    };
    explicit EditUndoStack(qint64 budgetBytes = kDefaultBudgetBytes);
    bool reset(const QImage& base);
    bool reset(const QImage& base, std::shared_ptr<const ExactImageBacking> backing);
    void clear();
    bool pushState(const QImage& state);
    QImage baseState() const;
    bool originalRetained() const;
    Lease originalLease() const;
    Lease currentLease() const;
    Lease lease(quint64 id) const;
    QList<quint64> stateIds() const;
    bool canUndo() const;
    bool canRedo() const;
    quint64 undoStateId() const;
    quint64 redoStateId() const;
    // No implicit I/O. Nonresident targets leave the cursor unchanged.
    QImage undo();
    QImage redo();
    // The caller supplies an exactly restored adjacent state, not an edit.
    bool commitMove(quint64 expectedCurrent, quint64 target, const QImage& restored);
    bool attachBacking(quint64 id, quint64 storageEpoch,
                       std::shared_ptr<const ExactImageBacking> backing);
    bool releaseCpu(quint64 id, quint64 storageEpoch);
    int stateCount() const;
    quint64 currentStateId() const;
    void setBudgetBytes(qint64 bytes);
    void setBackingBudgetBytes(qint64 bytes);
    qint64 budgetBytes() const { return m_budget; }
    qint64 backingBudgetBytes() const { return m_backingBudget; }
    qint64 historyCpuBytes() const;
    qint64 backingBytes() const;

private:
    void evictOverBudget();
    int indexOf(quint64 id) const;
    quint64 allocateStateId();
    QVector<Lease> m_states;
    quint64 m_nextStateId = 1;
    int m_cursor = -1;
    qint64 m_budget;
    qint64 m_backingBudget = kDefaultBackingBudgetBytes;
    bool m_baseEvicted = false;
};

} // namespace janus::core
