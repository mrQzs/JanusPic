#include "DualPageController.h"

#include <QtGlobal>

namespace janus::ui {

QVector<Spread> buildSpreads(int pageCount, bool coverAlone) {
    QVector<Spread> out;
    if (pageCount <= 0) return out;
    int i = 0;
    if (coverAlone) { out.push_back({0, -1}); i = 1; }
    for (; i < pageCount; i += 2)
        out.push_back({i, i + 1 < pageCount ? i + 1 : -1});
    return out;
}

int spreadIndexOfPage(const QVector<Spread>& spreads, int page) {
    for (int i = 0; i < spreads.size(); ++i)
        if (spreads[i].left == page || spreads[i].right == page) return i;
    return 0;
}

namespace {
int lastPageOf(const Spread& sp) { return sp.right >= 0 ? sp.right : sp.left; }
}  // namespace

DualPageController::DualPageController(QObject* parent) : QObject(parent) {}

void DualPageController::rebuild() {
    m_spreads = buildSpreads(m_pageCount, m_coverAlone);
}

void DualPageController::start(int pageCount, int startPage) {
    m_pageCount = qMax(0, pageCount);
    rebuild();
    m_anchor = qBound(0, startPage, qMax(0, m_pageCount - 1));
    m_index = m_spreads.isEmpty() ? 0 : spreadIndexOfPage(m_spreads, m_anchor);
    emit changed();
}

void DualPageController::setCoverAlone(bool alone) {
    if (alone == m_coverAlone) return;
    m_coverAlone = alone;
    rebuild();
    m_index = m_spreads.isEmpty() ? 0 : spreadIndexOfPage(m_spreads, m_anchor);   // 据锚页定位
    emit changed();
}

void DualPageController::setDirection(ReadDir dir) {
    if (dir == m_dir) return;
    m_dir = dir;                 // 不改配对，只影响显示
    emit changed();
}

void DualPageController::nextSpread() {
    if (m_spreads.isEmpty()) return;
    const int n = qBound(0, m_index + 1, spreadCount() - 1);
    if (n != m_index) { m_index = n; m_anchor = m_spreads[m_index].left; emit changed(); }
}

void DualPageController::prevSpread() {
    if (m_spreads.isEmpty()) return;
    const int n = qBound(0, m_index - 1, spreadCount() - 1);
    if (n != m_index) { m_index = n; m_anchor = m_spreads[m_index].left; emit changed(); }
}

void DualPageController::goToPage(int page) {
    if (m_spreads.isEmpty()) return;
    m_anchor = qBound(0, page, m_pageCount - 1);
    m_index = spreadIndexOfPage(m_spreads, m_anchor);
    emit changed();
}

void DualPageController::goHome() {
    if (m_index != 0 || m_anchor != 0) {
        m_index = 0;
        m_anchor = m_spreads.isEmpty() ? 0 : m_spreads[0].left;
        emit changed();
    }
}

void DualPageController::goEnd() {
    const int last = qMax(0, spreadCount() - 1);
    if (m_index != last) {
        m_index = last;
        m_anchor = m_spreads.isEmpty() ? 0 : m_spreads[last].left;
        emit changed();
    }
}

Spread DualPageController::currentSpread() const {
    return m_spreads.isEmpty() ? Spread{} : m_spreads[m_index];
}

Spread DualPageController::spreadAt(int i) const {
    return (i >= 0 && i < m_spreads.size()) ? m_spreads[i] : Spread{};
}

double DualPageController::progress() const {
    if (m_spreads.isEmpty()) return 0.0;
    if (m_pageCount <= 1) return 1.0;
    return double(lastPageOf(m_spreads[m_index])) / (m_pageCount - 1);
}

}  // namespace janus::ui
