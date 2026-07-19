#include "GestureRecognizer.h"

#include <cstdlib>

namespace janus::ui {

namespace {
// 轴向迟滞比 1.3(整数比 13/10,避浮点):见头文件注释。
constexpr int kHystNum = 13, kHystDen = 10;

QChar classify(int dx, int dy, QChar lastDir) {
    const bool lastHorizontal = lastDir == u'L' || lastDir == u'R';
    const bool lastVertical   = lastDir == u'U' || lastDir == u'D';
    bool horizontal;
    if (lastHorizontal)
        horizontal = std::abs(dy) * kHystDen < std::abs(dx) * kHystNum;
    else if (lastVertical)
        horizontal = std::abs(dx) * kHystDen >= std::abs(dy) * kHystNum;
    else
        horizontal = std::abs(dx) > std::abs(dy);   // 首段:主轴裸判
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
    const int dx = p.x() - m_anchor.x();
    const int dy = p.y() - m_anchor.y();
    // 平方比较避 sqrt(阈值 ≤64,乘积远离溢出)。
    if (dx * dx + dy * dy < m_minSeg * m_minSeg) return;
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
