#include "GestureRecognizer.h"

#include <cstdlib>

namespace janus::ui {

namespace {
// 轴向迟滞比 1.3(整数比 13/10,避浮点):见头文件注释。
// 复核修正(片1中2):全程 qint64——int 的 dx*dx 与 abs*13 在大位移下是
// 有符号溢出 UB(|dx|>46340 即越界),可能把超长有效笔画误判阈值内。
constexpr qint64 kHystNum = 13, kHystDen = 10;

QChar classify(qint64 dx, qint64 dy, QChar lastDir) {
    const bool lastHorizontal = lastDir == u'L' || lastDir == u'R';
    const bool lastVertical   = lastDir == u'U' || lastDir == u'D';
    const qint64 adx = std::llabs(dx), ady = std::llabs(dy);
    bool horizontal;
    if (lastHorizontal) {
        // 复核修正(片1中1):迟滞只用于**沿轴同向延续**(防 45° 震荡);
        // 沿轴符号反转(R 后 dx<0)是新笔画而非延续,裸判主轴——否则
        // R 后 (-50,-60) 被迟滞粘成 L,契约「同轴反向无迟滞」失守。
        const bool sameSign = (lastDir == u'R') == (dx > 0);
        horizontal = sameSign ? (ady * kHystDen < adx * kHystNum)
                              : (adx > ady);
    } else if (lastVertical) {
        const bool sameSign = (lastDir == u'D') == (dy > 0);
        horizontal = sameSign ? (adx * kHystDen >= ady * kHystNum)
                              : (adx > ady);
    } else {
        horizontal = adx > ady;   // 首段:主轴裸判
    }
    if (horizontal) return dx > 0 ? u'R' : u'L';
    return dy > 0 ? u'D' : u'U';
}
}  // namespace

int GestureRecognizer::minSegForSensitivity(int level) {
    switch (level) {
    case 0: return 64;
    case 2: return 26;
    case 1: return 40;
    default: return 40;   // 损坏配置钳默认中档,不放大
    }
}

void GestureRecognizer::begin(const QPoint& p, int minSegPx) {
    m_anchor   = p;
    m_seq.clear();
    m_minSeg   = minSegPx > 0 ? minSegPx : 40;
    m_overflow = false;
}

void GestureRecognizer::addPoint(const QPoint& p) {
    if (m_overflow) return;
    // 先扩宽后相减(片1中2):int 差与平方在极端坐标下溢出 UB。
    const qint64 dx = qint64(p.x()) - qint64(m_anchor.x());
    const qint64 dy = qint64(p.y()) - qint64(m_anchor.y());
    const qint64 minSeg = m_minSeg;
    if (dx * dx + dy * dy < minSeg * minSeg) return;
    const QChar last = m_seq.isEmpty() ? QChar() : m_seq.back();
    const QChar dir  = classify(dx, dy, last);
    if (m_seq.isEmpty() || m_seq.back() != dir) {
        if (m_seq.size() >= kMaxSequence) {   // 第 7 段:病态轨迹,作废
            m_overflow = true;
            return;
        }
        m_seq.append(dir);
    }
    m_anchor = p;   // 同向折叠亦推进锚点(折返段从最近锚点重新累计)
}

QString GestureRecognizer::recognize(const QVector<QPoint>& pts, int minSegPx) {
    if (pts.size() < 2) return {};
    GestureRecognizer rec;
    rec.begin(pts.first(), minSegPx);
    for (int i = 1; i < pts.size(); ++i) rec.addPoint(pts.at(i));
    return rec.sequence();
}

bool GestureRecognizer::isValidSequence(const QString& seq) {
    if (seq.isEmpty() || seq.size() > kMaxSequence) return false;
    for (int i = 0; i < seq.size(); ++i) {
        const QChar c = seq.at(i);
        if (c != u'U' && c != u'D' && c != u'L' && c != u'R') return false;
        if (i > 0 && seq.at(i - 1) == c) return false;   // 相邻重复=死映射
    }
    return true;
}

}  // namespace janus::ui
