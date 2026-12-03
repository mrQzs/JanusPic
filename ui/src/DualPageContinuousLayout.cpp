#include <QCoreApplication>
#include "DualPageContinuousLayout.h"

#include <QFileInfo>
#include <QPainter>
#include <QtGlobal>

#include <algorithm>

namespace janus::ui {

void DualPageContinuousLayout::initPageCount(int count) {
    m_aspect.fill(0.0, qMax(0, count));
}

void DualPageContinuousLayout::beginDrag(const QPoint& pos) {
    m_dragging = true;
    m_dragFrom = pos;
    m_dragScroll = m_scroll;
}

qreal DualPageContinuousLayout::dragDelta(const QPoint& pos) const noexcept {
    return m_dragScroll - (pos.y() - m_dragFrom.y()) - m_scroll;
}

void DualPageContinuousLayout::clearCaches() {
    m_images.clear();
    m_scaled.clear();
    m_dragging = false;
}

void DualPageContinuousLayout::onImageReady(int page, const QImage& image) {
    if (page < 0 || page >= m_aspect.size() || image.width() <= 0) return;
    m_aspect[page] = qreal(image.height()) / image.width();
    if (m_active) {
        m_images.insert(page, image);
        m_scaled.remove(page);
    }
}

int DualPageContinuousLayout::columnWidth(int viewWidth, int viewHeight) {
    return qMax(1, qMin(viewWidth - 2 * kCanvasGap, qMax(480, qRound(viewHeight * 0.8))));
}

void DualPageContinuousLayout::layout(const QStringList& paths, const QSet<QString>& failed,
                                      int viewWidth, int viewHeight, int fallbackPage) {
    const int n = int(paths.size());
    const bool laidOut = m_tops.size() == n + 1;
    const int anchor = laidOut ? currentPage(viewHeight, fallbackPage) : -1;
    const qreal anchorFrac = anchor >= 0 && m_tops[anchor + 1] > m_tops[anchor]
        ? (m_scroll + kTopBarHeight - m_tops[anchor]) / (m_tops[anchor + 1] - m_tops[anchor]) : 0;
    const int w = columnWidth(viewWidth, viewHeight);
    qreal sum = 0;
    int known = 0;
    for (qreal a : std::as_const(m_aspect))
        if (a > 0) { sum += a; ++known; }
    const qreal estimate = known > 0 ? sum / known : kDefaultAspect;
    m_tops.resize(n + 1);
    qreal y = kTopBarHeight;
    for (int i = 0; i < n; ++i) {
        m_tops[i] = y;
        y += failed.contains(paths.at(i))
            ? kFailedStripHeight
            : w * (m_aspect[i] > 0 ? m_aspect[i] : estimate);
        y += m_gap;
    }
    m_tops[n] = y;
    if (anchor >= 0) {
        m_scroll = m_tops[anchor]
            + anchorFrac * (m_tops[anchor + 1] - m_tops[anchor]) - kTopBarHeight;
    }
}

int DualPageContinuousLayout::currentPage(int viewHeight, int fallbackPage) const {
    const int n = qMax(0, int(m_tops.size()) - 1);
    if (m_tops.size() != n + 1 || n == 0) return qMax(0, fallbackPage);
    const qreal probe = m_scroll + kTopBarHeight + (viewHeight - kTopBarHeight) / 3.0;
    const auto it = std::upper_bound(m_tops.cbegin(), m_tops.cend() - 1, probe);
    return qBound(0, int(it - m_tops.cbegin()) - 1, n - 1);
}

qreal DualPageContinuousLayout::scrollToPageOffset(int page, int pageCount) const {
    if (m_tops.size() != pageCount + 1 || pageCount <= 0) return 0;
    page = qBound(0, page, pageCount - 1);
    return m_tops[page] - kTopBarHeight - m_scroll;
}

bool DualPageContinuousLayout::scrollByDelta(qreal dy, int pageCount, int viewHeight,
                                             int fallbackPage, int* outNewPage) {
    if (m_tops.size() != pageCount + 1) return false;
    const qreal maxScroll = qMax<qreal>(0, m_tops[pageCount] + kBotBarHeight - viewHeight);
    m_scroll = qBound<qreal>(0, m_scroll + dy, maxScroll);
    const int page = currentPage(viewHeight, fallbackPage);
    if (page != m_lastPage) {
        m_lastPage = page;
        if (outNewPage) *outNewPage = page;
        return true;
    }
    return false;
}

QRect DualPageContinuousLayout::pageRect(int page, int viewWidth, int viewHeight) const {
    if (page < 0 || page + 1 >= m_tops.size()) return {};
    const int w = columnWidth(viewWidth, viewHeight);
    const qreal top = m_tops[page] - m_scroll;
    const qreal h = m_tops[page + 1] - m_tops[page] - m_gap;
    return QRect(QPoint((viewWidth - w) / 2, qRound(top)), QSize(w, qRound(h)));
}

QRect DualPageContinuousLayout::retryRect(int page, const QStringList& paths,
                                          const QSet<QString>& failed,
                                          int viewWidth, int viewHeight) const {
    if (!m_active || page < 0 || page >= paths.size() || !failed.contains(paths.at(page))) return {};
    const QRect strip = pageRect(page, viewWidth, viewHeight);
    return QRect(strip.right() - 16 - 64, strip.center().y() - 14, 64, 28);
}

void DualPageContinuousLayout::collectRequests(const QStringList& paths, const QSet<QString>& failed,
                                               int viewHeight, QStringList& primary,
                                               QStringList& neighbors) {
    const int n = int(paths.size());
    if (m_tops.size() != n + 1 || n == 0) return;
    const qreal top = m_scroll, bottom = m_scroll + viewHeight;
    int first = int(std::upper_bound(m_tops.cbegin(), m_tops.cend() - 1, top) - m_tops.cbegin()) - 1;
    first = qBound(0, first, n - 1);
    int last = first;
    while (last + 1 < n && m_tops[last + 1] < bottom) ++last;
    const auto wanted = [this, &paths, &failed](int page) {
        return page >= 0 && page < paths.size() && !m_images.contains(page)
            && !failed.contains(paths.at(page));
    };
    for (int i = first; i <= last; ++i)
        if (wanted(i)) primary << paths.at(i);
    for (int i : {last + 1, last + 2, first - 1, last + 3})
        if (wanted(i)) neighbors << paths.at(i);
    for (auto it = m_images.begin(); it != m_images.end();) {
        if (it.key() < first - 3 || it.key() > last + 5) {
            m_scaled.remove(it.key());
            it = m_images.erase(it);
        } else {
            ++it;
        }
    }
}

void DualPageContinuousLayout::paint(QPainter& p, const QStringList& paths, const QSet<QString>& failed,
                                     int viewWidth, int viewHeight, qreal dpr, bool idle,
                                     const QColor& accent, const QColor& ink, const QColor& inkMuted,
                                     int fallbackPage, const QFont& bodyFont, const QFont& boldBodyFont,
                                     const QFont& monoBodyFont, const QFont& monoSmallFont) {
    const int n = int(paths.size());
    if (m_tops.size() != n + 1) return;
    const int w = columnWidth(viewWidth, viewHeight);
    if (w != m_scaledWidth || !qFuzzyCompare(dpr, m_scaledDpr)) {
        m_scaled.clear();
        m_scaledWidth = w;
        m_scaledDpr = dpr;
    }
    for (int i = 0; i < n; ++i) {
        const QRect r = pageRect(i, viewWidth, viewHeight);
        if (r.bottom() < 0) continue;
        if (r.top() > viewHeight) break;
        if (failed.contains(paths.at(i))) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 122, 92, 31));
            p.drawRoundedRect(r, 6, 6);
            p.setFont(bodyFont);
            p.setPen(QColor(0xFF, 0x7A, 0x5C));
            p.drawText(r.adjusted(16, 0, -96, 0), Qt::AlignVCenter | Qt::AlignLeft,
                       qtTrId("第 %1 页无法显示，已跳过（%2）").arg(i + 1).arg(QFileInfo(paths.at(i)).fileName()));
            const QRect retry = retryRect(i, paths, failed, viewWidth, viewHeight);
            p.setFont(boldBodyFont);
            p.setPen(accent.isValid() ? accent : ink);
            p.drawText(retry, Qt::AlignCenter, qtTrId("重试"));
            continue;
        }
        const QImage image = m_images.value(i);
        if (image.isNull()) {
            p.fillRect(r, QColor(255, 255, 255, 14));
            p.setFont(monoBodyFont);
            p.setPen(inkMuted);
            p.drawText(r, Qt::AlignCenter, QString::number(i + 1));
            continue;
        }
        QPixmap& scaled = m_scaled[i];
        if (scaled.isNull()) {
            scaled = QPixmap::fromImage(image.scaled(r.size() * dpr, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
            scaled.setDevicePixelRatio(dpr);
        }
        p.drawPixmap(r.topLeft(), scaled);
    }
    if (idle) return;
    const qreal maxScroll = qMax<qreal>(1, m_tops[n] + kBotBarHeight - viewHeight);
    const QRect track(viewWidth - 10, kTopBarHeight + 12, 3, viewHeight - kTopBarHeight - kBotBarHeight - 24);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(242, 242, 244, 46));
    p.drawRoundedRect(track, 1.5, 1.5);
    const int thumbY = track.top() + qRound((track.height() - 28) * (m_scroll / maxScroll));
    p.setBrush(accent.isValid() ? accent : ink);
    p.drawRoundedRect(QRect(track.left(), thumbY, 3, 28), 1.5, 1.5);
    const QString pos = QStringLiteral("%1 / %2").arg(currentPage(viewHeight, fallbackPage) + 1).arg(n);
    p.setFont(monoSmallFont);
    const QRect label(track.left() - 12 - p.fontMetrics().horizontalAdvance(pos) - 12, thumbY + 2, 0, 24);
    const QRect pill = label.adjusted(0, 0, p.fontMetrics().horizontalAdvance(pos) + 12, 0);
    p.setBrush(QColor(18, 20, 23, 204));
    p.drawRoundedRect(pill, 12, 12);
    p.setPen(ink);
    p.drawText(pill, Qt::AlignCenter, pos);
}

}  // namespace janus::ui
