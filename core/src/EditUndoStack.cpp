#include "EditUndoStack.h"
#include <limits>

namespace janus::core {
namespace {
qint64 saturatedAdd(qint64 total, qint64 bytes) {
    if (bytes <= 0) return total;
    return bytes > std::numeric_limits<qint64>::max() - total
        ? std::numeric_limits<qint64>::max() : total + bytes;
}
}

EditUndoStack::EditUndoStack(qint64 bytes) : m_budget(qMax<qint64>(0, bytes)) {}
quint64 EditUndoStack::allocateStateId() {
    const quint64 id = m_nextStateId;
    if (id) ++m_nextStateId; // wrapping to zero permanently exhausts this stack
    return id;
}
bool EditUndoStack::reset(const QImage& base) { return reset(base, {}); }
bool EditUndoStack::reset(const QImage& base, std::shared_ptr<const ExactImageBacking> backing) {
    if (base.isNull() && !backing) { clear(); return true; }
    const quint64 id = allocateStateId();
    if (!id) return false;
    m_states = {{base, std::move(backing), id, 1}};
    m_cursor = 0;
    m_baseEvicted = false;
    return true;
}
void EditUndoStack::clear() {
    m_states.clear();
    m_cursor = -1;
    m_baseEvicted = false;
}
bool EditUndoStack::pushState(const QImage& state) {
    if (state.isNull()) return false;
    if (m_cursor < 0) return reset(state);
    const quint64 id = allocateStateId();
    if (!id) return false;
    m_states.resize(m_cursor + 1);
    m_states.append({state, {}, id, 1});
    ++m_cursor;
    evictOverBudget();
    return true;
}
int EditUndoStack::indexOf(quint64 id) const {
    if (id) for (int i = 0; i < m_states.size(); ++i)
        if (m_states[i].id == id) return i;
    return -1;
}
EditUndoStack::Lease EditUndoStack::lease(quint64 id) const {
    const int index = indexOf(id);
    return index < 0 ? Lease{} : m_states[index];
}
EditUndoStack::Lease EditUndoStack::currentLease() const {
    return m_cursor < 0 ? Lease{} : m_states[m_cursor];
}
EditUndoStack::Lease EditUndoStack::originalLease() const {
    return originalRetained() ? m_states.first() : Lease{};
}
QList<quint64> EditUndoStack::stateIds() const {
    QList<quint64> ids;
    ids.reserve(m_states.size());
    for (const auto& state : m_states) ids.append(state.id);
    return ids;
}
bool EditUndoStack::canUndo() const { return m_cursor > 0; }
bool EditUndoStack::canRedo() const { return m_cursor >= 0 && m_cursor + 1 < m_states.size(); }
quint64 EditUndoStack::undoStateId() const { return canUndo() ? m_states[m_cursor - 1].id : 0; }
quint64 EditUndoStack::redoStateId() const { return canRedo() ? m_states[m_cursor + 1].id : 0; }
QImage EditUndoStack::undo() {
    if (!canUndo() || m_states[m_cursor - 1].image.isNull()) return {};
    const QImage image = m_states[m_cursor - 1].image;
    return commitMove(currentStateId(), undoStateId(), image) ? image : QImage();
}
QImage EditUndoStack::redo() {
    if (!canRedo() || m_states[m_cursor + 1].image.isNull()) return {};
    const QImage image = m_states[m_cursor + 1].image;
    return commitMove(currentStateId(), redoStateId(), image) ? image : QImage();
}
bool EditUndoStack::commitMove(quint64 expectedCurrent, quint64 target, const QImage& image) {
    if (image.isNull() || currentStateId() != expectedCurrent || !target
        || (target != undoStateId() && target != redoStateId())) return false;
    const int index = indexOf(target);
    if (m_states[index].storageEpoch == std::numeric_limits<quint64>::max()) return false;
    m_states[index].image = image;
    ++m_states[index].storageEpoch;
    m_cursor = index;
    // A formerly current large image now counts as history. Unlike the old
    // resident-only stack, every move enforces both budgets immediately, so a
    // too-large redo can be evicted here while the new current stays intact.
    evictOverBudget();
    return true;
}
bool EditUndoStack::attachBacking(quint64 id, quint64 epoch,
                                  std::shared_ptr<const ExactImageBacking> backing) {
    const int index = indexOf(id);
    if (index < 0 || m_states[index].storageEpoch != epoch || m_states[index].backing
        || m_states[index].image.isNull() || !backing || !backing->descriptor().isValid()
        || backing->storedBytes() <= 0 || backing->storedBytes() > m_backingBudget
        || epoch == std::numeric_limits<quint64>::max()) return false;
    // Admission is atomic, including eviction: rejection must not remove other
    // history entries just because this completion could not be retained.
    EditUndoStack candidate = *this;
    candidate.m_states[index].backing = std::move(backing);
    ++candidate.m_states[index].storageEpoch;
    candidate.evictOverBudget();
    if (candidate.indexOf(id) < 0) return false;
    *this = std::move(candidate);
    return true;
}
bool EditUndoStack::releaseCpu(quint64 id, quint64 epoch) {
    const int index = indexOf(id);
    if (index < 0 || m_states[index].storageEpoch != epoch
        || !m_states[index].backing || m_states[index].image.isNull()
        || epoch == std::numeric_limits<quint64>::max()) return false;
    m_states[index].image = {};
    ++m_states[index].storageEpoch;
    return true;
}
int EditUndoStack::stateCount() const { return int(m_states.size()); }
quint64 EditUndoStack::currentStateId() const { return m_cursor < 0 ? 0 : m_states[m_cursor].id; }
QImage EditUndoStack::baseState() const { return m_states.isEmpty() ? QImage() : m_states.first().image; }
bool EditUndoStack::originalRetained() const { return !m_states.isEmpty() && !m_baseEvicted; }
void EditUndoStack::setBudgetBytes(qint64 bytes) {
    m_budget = qMax<qint64>(0, bytes);
    evictOverBudget();
}
void EditUndoStack::setBackingBudgetBytes(qint64 bytes) {
    m_backingBudget = qMax<qint64>(0, bytes);
    evictOverBudget();
}
qint64 EditUndoStack::historyCpuBytes() const {
    qint64 bytes = 0;
    for (int i = 0; i < m_states.size(); ++i)
        if (i != m_cursor) bytes = saturatedAdd(bytes, m_states[i].image.sizeInBytes());
    return bytes;
}
qint64 EditUndoStack::backingBytes() const {
    qint64 bytes = 0;
    for (const auto& state : m_states)
        if (state.backing) bytes = saturatedAdd(bytes, state.backing->storedBytes());
    return bytes;
}
void EditUndoStack::evictOverBudget() {
    const auto over = [this] { return historyCpuBytes() > m_budget || backingBytes() > m_backingBudget; };
    while (m_cursor > 0 && over()) {
        m_states.removeFirst();
        --m_cursor;
        m_baseEvicted = true;
    }
    while (m_states.size() - 1 > m_cursor && over()) m_states.removeLast();
    // A smaller budget cannot evict the current state. External worker leases
    // may also outlive evicted entries; these counters measure stack ownership.
}

} // namespace janus::core
