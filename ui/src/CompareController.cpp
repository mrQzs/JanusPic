#include "CompareController.h"

#include <algorithm>

namespace janus::ui {

namespace {
constexpr int kMinZoom = 50;
constexpr int kMaxZoom = 400;
}

CompareController::CompareController(QObject* parent) : QObject(parent) {
    m_slots = QVector<int>(4, -1);
}

void CompareController::start(const QStringList& candidates, int startIndex) {
    m_candidates = candidates;
    m_slots.fill(-1);
    const int n = candidateCount();
    if (n > 0) {
        const int s = ((startIndex % n) + n) % n;   // 规范化负/越界起点
        for (int i = 0; i < 4; ++i)
            m_slots[i] = (s + i) % n;
    }
    m_active = 0;
    emit changed();
}

void CompareController::reorderCandidates(const QVector<int>& order) {
    const int n = candidateCount();
    if (int(order.size()) != n || n == 0) return;
    QVector<bool> seen(n, false);
    for (int idx : order) {
        if (idx < 0 || idx >= n || seen[idx]) return;   // 非排列:忽略
        seen[idx] = true;
    }
    QStringList reordered;
    reordered.reserve(n);
    for (int idx : order) reordered << m_candidates.at(idx);
    start(reordered, 0);   // 复用装填逻辑:新序首张起
}

void CompareController::setMode(CompareMode m) {
    if (m_mode == m) return;
    m_mode = m;
    if (m_active >= paneCount()) m_active = 0;
    emit changed();
}

void CompareController::setActivePane(int pane) {
    if (pane < 0 || pane >= paneCount() || pane == m_active) return;
    m_active = pane;
    emit changed();
}

void CompareController::cycleActivePane() {
    m_active = (m_active + 1) % paneCount();
    emit changed();
}

void CompareController::loadIntoActivePane(int candidateIndex) {
    if (candidateIndex < 0 || candidateIndex >= candidateCount()) return;
    m_slots[m_active] = candidateIndex;
    emit changed();
}

void CompareController::setZoom(int percent) {
    const int z = std::clamp(percent, kMinZoom, kMaxZoom);
    if (z == m_zoom) return;
    m_zoom = z;
    emit changed();
}

void CompareController::setSplit(int percent) {
    const int s = std::clamp(percent, 0, 100);
    if (s == m_split) return;
    m_split = s;
    emit changed();
}

int CompareController::candidateAt(int pane) const {
    if (pane < 0 || pane >= m_slots.size()) return -1;
    return m_slots[pane];
}

QString CompareController::pathForPane(int pane) const {
    const int c = candidateAt(pane);
    if (c < 0 || c >= candidateCount()) return {};
    return m_candidates[c];
}

int CompareController::paneOfCandidate(int candidateIndex) const {
    for (int pane = 0; pane < paneCount(); ++pane)
        if (m_slots.value(pane, -1) == candidateIndex) return pane;
    return -1;
}

QVector<QRect> computeCompareRects(QSize viewport, int paneCount, int gap) {
    QVector<QRect> rects;
    const int W = viewport.width(), H = viewport.height();
    if (W <= 0 || H <= 0) return rects;
    const int cw = (W - gap) / 2;
    if (paneCount == 4) {
        const int ch = (H - gap) / 2;
        rects << QRect(0, 0, cw, ch)
              << QRect(cw + gap, 0, W - cw - gap, ch)
              << QRect(0, ch + gap, cw, H - ch - gap)
              << QRect(cw + gap, ch + gap, W - cw - gap, H - ch - gap);
    } else {
        rects << QRect(0, 0, cw, H)
              << QRect(cw + gap, 0, W - cw - gap, H);
    }
    return rects;
}

int splitXForCanvas(const QRect& canvas, int splitPercent) {
    return canvas.left() + canvas.width() * std::clamp(splitPercent, 0, 100) / 100;
}

int splitPercentForX(const QRect& canvas, int x) {
    if (canvas.width() <= 0) return 0;
    return std::clamp(int((x - canvas.left()) * 100 / canvas.width()), 0, 100);
}

}  // namespace janus::ui
