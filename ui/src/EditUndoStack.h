#pragma once

#include <QImage>
#include <QVector>

namespace janus::ui {

// 片U1:全局编辑撤销栈(快照 + 字节预算)。
// 背景:编辑类插件统一经 IImageEditUiService::applyImage 替换显示帧,
// 此前旧帧直接丢弃,一键类操作(如自动增强)无法回撤。
// 模型:状态序列 states[0..n] + 游标(指当前显示帧)。pushState 截断游标
// 右侧(新编辑作废 redo 链)后追加;undo/redo 移动游标并返回目标帧。
// 预算:只计「历史帧」字节(游标帧与 ImageView 显示帧是 QImage 隐式共享,
// 不构成额外驻留);超出从最老历史丢起,redo 远端次之,游标帧永不丢——
// 预算再小也不破坏当前状态,只是撤销级数变浅。默认 512MB ≈ 12.6MP
// 16-bit(96MB/帧)5 级历史,与 16d 缓存预算同一量纲哲学。
class EditUndoStack {
public:
    static constexpr qint64 kDefaultBudgetBytes = 512LL * 1024 * 1024;

    explicit EditUndoStack(qint64 budgetBytes = kDefaultBudgetBytes);

    void reset(const QImage& base);       // 开图/切图:唯一基态(空图等价 clear)
    void clear();                         // 关文档:空栈
    void pushState(const QImage& state);  // applyImage 后的新状态(空图忽略)
    bool canUndo() const;
    bool canRedo() const;
    QImage undo();                        // 前置 canUndo();返回回退到的帧
    QImage redo();                        // 前置 canRedo();返回前进到的帧
    int  stateCount() const;              // 测试观察:含游标帧的状态总数
    void setBudgetBytes(qint64 bytes);

private:
    void evictOverBudget();

    QVector<QImage> m_states;
    int             m_cursor = -1;
    qint64          m_budget;
};

}  // namespace janus::ui
