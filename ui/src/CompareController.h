#pragma once

#include <QObject>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

#include <algorithm>

namespace janus::ui {

enum class CompareMode { Two, Four, Slider };

// 对比选片状态：候选池 / 窗格槽位 / 活动窗格 / 模式 / 同步缩放。纯逻辑，可单测。
class CompareController : public QObject {
    Q_OBJECT
public:
    explicit CompareController(QObject* parent = nullptr);

    void start(const QStringList& candidates, int startIndex);
    // C2 相似排序:按新顺序(原下标序列)重排候选并从新首张重新装填
    // 窗格(聚拢连拍的语义即重排胶片条)。order 必须是 0..n-1 的排列,
    // 否则忽略。
    void reorderCandidates(const QVector<int>& order);
    void setMode(CompareMode m);
    void setActivePane(int pane);
    void cycleActivePane();
    void loadIntoActivePane(int candidateIndex);
    void setZoom(int percent);                 // 钳 [50, 400]
    void setSplit(int percent);                // 钳 [0, 100]（A·B 滑块分隔）
    int  split() const { return m_split; }

    CompareMode mode() const { return m_mode; }
    int     paneCount() const { return m_mode == CompareMode::Four ? 4 : 2; }
    int     candidateCount() const { return int(m_candidates.size()); }
    QStringList candidates() const { return m_candidates; }   // C2:当前候选序
    int     activePane() const { return m_active; }
    int     zoom() const { return m_zoom; }
    int     candidateAt(int pane) const;       // m_slots[pane]，越界 -1
    QString pathForPane(int pane) const;
    int     paneOfCandidate(int candidateIndex) const;   // 候选所在窗格(0..paneCount-1)，不在则 -1

signals:
    void changed();

private:
    QStringList  m_candidates;
    QVector<int> m_slots;          // 固定 4 槽；仅前 paneCount() 有效
    int          m_active = 0;
    CompareMode  m_mode = CompareMode::Two;
    int          m_zoom = 100;
    int          m_split = 50;
};

// 纯几何：viewport 等分 paneCount 窗格（2→1×2、4→2×2），gap 间隔，行优先。
QVector<QRect> computeCompareRects(QSize viewport, int paneCount, int gap);

// A·B 滑块几何：split% ↔ canvas 内分隔 x（纯函数，可测）。
// 片F5:改 inline 头内定义——看图态 ImageView 头内即得,不引入跨 TU 链接依赖
// (否则每个直接编译 ImageView.cpp 的测试 target 都要连编 CompareController.cpp)。
inline int splitXForCanvas(const QRect& canvas, int splitPercent) {
    return canvas.left() + canvas.width() * std::clamp(splitPercent, 0, 100) / 100;
}
inline int splitPercentForX(const QRect& canvas, int x) {
    if (canvas.width() <= 0) return 0;
    return std::clamp(int((x - canvas.left()) * 100 / canvas.width()), 0, 100);
}
// 片F6a:水平分界的 y 轴对偶(横向滑块)。与 x 轴同构,只换 top/height。
inline int splitYForCanvas(const QRect& canvas, int splitPercent) {
    return canvas.top() + canvas.height() * std::clamp(splitPercent, 0, 100) / 100;
}
inline int splitPercentForY(const QRect& canvas, int y) {
    if (canvas.height() <= 0) return 0;
    return std::clamp(int((y - canvas.top()) * 100 / canvas.height()), 0, 100);
}

}  // namespace janus::ui
