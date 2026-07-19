#pragma once

#include <QPoint>
#include <QString>
#include <QVector>

namespace janus::ui {

// F35 片1:鼠标手势方向序列识别(设计 T1)。纯逻辑,无 QWidget 依赖。
//
// 算法:维护锚点;新点距锚点 ≥ minSegPx 才判向,与序列尾同向则折叠(仅
// 推进锚点),异向入列。**轴向迟滞 1.3×**:段方向为水平时判垂直需
// |dy| ≥ 1.3|dx|(反之对称),近 45° 直线保持首判方向不震荡(裸
// |dx|>|dy| 会把东北直线判成 RU 误触发默认「旋转」);同轴反向(R↔L/
// U↔D)与首段无迟滞。屏幕坐标系:dy<0 = U。
//
// 序列上限 6:第 7 段出现即 overflow(sequence() 恒空、HUD 未识别、
// release 不派发)——正常手势 1–3 段,防病态轨迹无限增长。
//
// 增量式(begin/addPoint,拖拽实时 HUD)与纯函数 recognize(测试矩阵/
// 录制画板)共享同一实现,结果恒一致。
class GestureRecognizer {
public:
    static constexpr int kMaxSequence = 6;

    // 灵敏度档 0/1/2 → 最小段长 64/40/26 px(设计稿);越界钳中档 40。
    static int minSegForSensitivity(int level);

    void begin(const QPoint& p, int minSegPx);
    void addPoint(const QPoint& p);
    // 当前方向序列("RU");overflow 后恒空串。
    QString sequence() const { return m_overflow ? QString() : m_seq; }
    bool overflowed() const { return m_overflow; }

    static QString recognize(const QVector<QPoint>& pts, int minSegPx);
    // 存储/录制校验:字符 ∈ UDLR、长度 1–6、相邻不重复(折叠后 recognizer
    // 不可能产出 "RR",接受即死映射,设计 T5)。
    static bool isValidSequence(const QString& seq);

private:
    QPoint  m_anchor;
    QString m_seq;
    int     m_minSeg   = 40;
    bool    m_overflow = false;
};

}  // namespace janus::ui
