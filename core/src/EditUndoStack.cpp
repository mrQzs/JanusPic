#include "EditUndoStack.h"

namespace janus::core {

EditUndoStack::EditUndoStack(qint64 budgetBytes) : m_budget(budgetBytes) {}

void EditUndoStack::reset(const QImage& base) {
    m_states.clear();
    m_cursor = -1;
    m_baseEvicted = false;       // 片F5:新基态,原图重新在栈底
    if (base.isNull()) return;   // 空基态等价 clear(开图失败/动画帧)
    m_states.append({base, m_nextStateId++});
    m_cursor = 0;
}

void EditUndoStack::clear() {
    m_states.clear();
    m_cursor = -1;
    m_baseEvicted = false;
}

void EditUndoStack::pushState(const QImage& state) {
    if (state.isNull()) return;                    // 防御:空图不产生状态
    if (m_cursor < 0) {                            // 未 reset 即编辑:视作基态缺失,
        reset(state);                              // 以首个编辑结果起链(不可撤,
        return;                                    // 但后续编辑可撤到它)
    }
    m_states.resize(m_cursor + 1);                 // 截断 redo 链(新编辑作废)
    m_states.append({state, m_nextStateId++});
    ++m_cursor;
    evictOverBudget();
}

bool EditUndoStack::canUndo() const { return m_cursor > 0; }

bool EditUndoStack::canRedo() const {
    return m_cursor >= 0 && m_cursor + 1 < m_states.size();
}

QImage EditUndoStack::undo() {
    if (!canUndo()) return {};
    --m_cursor;
    return m_states[m_cursor].image;
}

QImage EditUndoStack::redo() {
    if (!canRedo()) return {};
    ++m_cursor;
    return m_states[m_cursor].image;
}

int EditUndoStack::stateCount() const { return int(m_states.size()); }

quint64 EditUndoStack::currentStateId() const {
    return m_cursor < 0 ? 0 : m_states[m_cursor].id;
}

QImage EditUndoStack::baseState() const {
    // 片F5:栈底基态。仅当 originalRetained() 为真时 first() 才是真正的开图原帧——
    // 预算逐出会 removeFirst() 丢弃 states[0](m_baseEvicted 记之),此后 first() 是最老
    // 留存历史帧,非原图;MainWindow 侧靠 originalRetained() 把关,原图逐出即禁用对比,
    // 绝不拿错误 before 冒充原图(Codex 复核高危 1)。
    return m_states.isEmpty() ? QImage() : m_states.first().image;
}

bool EditUndoStack::originalRetained() const {
    return !m_states.isEmpty() && !m_baseEvicted;
}

void EditUndoStack::setBudgetBytes(qint64 bytes) {
    m_budget = bytes;
    evictOverBudget();
}

void EditUndoStack::evictOverBudget() {
    // 预算只计历史帧(游标帧与 ImageView 显示帧隐式共享,非额外驻留)。
    // 逐出顺序:先最老 undo 端,再 redo 远端——优先保住「最近可撤」;
    // 游标帧永不逐出(预算再小也不破坏当前状态,只是历史变浅)。
    // 计量按 sizeInBytes 逐帧独立累加:若两历史帧 QImage 隐式共享同一底层
    // 数据(未 detach),会被重复计入 → 预算高估、逐出偏早,是保守安全方向
    // (宁可少留历史,不冒超预算驻留),不做去重(共享判定需比对 constBits,
    // 得不偿失)。每轮 O(n) 重算:栈深受预算约束(512MB≈16bit 5 帧),n 小。
    const auto historyBytes = [this] {
        qint64 sum = 0;
        for (int i = 0; i < m_states.size(); ++i)
            if (i != m_cursor) sum += qint64(m_states[i].image.sizeInBytes());
        return sum;
    };
    while (m_cursor > 0 && historyBytes() > m_budget) {
        m_states.removeFirst();      // 丢最老历史帧;首次即丢弃开图原帧(states[0])
        --m_cursor;
        m_baseEvicted = true;        // 片F5:原图已不在栈底,对比不得再拿 first() 当原图
    }
    while (m_states.size() - 1 > m_cursor && historyBytes() > m_budget)
        m_states.removeLast();
}

}  // namespace janus::core
