#include "InpaintMask.h"

#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace inpaint {

InpaintMask::InpaintMask(QSize size, qsizetype historyLimit)
    : m_image(size, QImage::Format_Grayscale8),
      m_limit(std::clamp<qsizetype>(historyLimit, 0, 32 * 1024 * 1024)) {
    m_image.fill(0);
}

bool InpaintMask::beginStroke(QPointF point, qreal diameter, bool erase) {
    if (m_drawing || m_image.isNull() || !QRectF(m_image.rect()).contains(point)
        || !std::isfinite(diameter) || diameter <= 0) return false;
    m_beforeStroke = m_image;
    m_changed = {};
    m_diameter = std::clamp(diameter, qreal(1), qreal(2048));
    m_erase = erase;
    m_drawing = true;
    m_last = point;
    paintSegment(point, point);
    return true;
}

void InpaintMask::extendStroke(QPointF point) {
    if (!m_drawing || !std::isfinite(point.x()) || !std::isfinite(point.y())) return;
    // Pointer coordinates may leave the image while dragging. Painter clipping
    // preserves the correct crossing segment without inventing edge strokes.
    paintSegment(m_last, point);
    m_last = point;
}

bool InpaintMask::endStroke(QPointF point) {
    if (!m_drawing) return false;
    extendStroke(point); // Mouse release need not have a preceding move event.
    m_drawing = false;
    const QByteArray before = patch(m_beforeStroke, m_changed);
    const QByteArray after = patch(m_image, m_changed);
    m_beforeStroke = {};
    if (before == after) return false;
    record({m_changed, before, after});
    return true;
}

void InpaintMask::paintSegment(QPointF from, QPointF to) {
    const qreal margin = m_diameter / 2 + 2;
    const QRect region = QRectF(QPointF(std::min(from.x(), to.x()) - margin,
                                       std::min(from.y(), to.y()) - margin),
                                QPointF(std::max(from.x(), to.x()) + margin,
                                        std::max(from.y(), to.y()) + margin))
                             .toAlignedRect().intersected(m_image.rect());
    if (region.isEmpty()) return;
    // Qt cannot paint directly on Grayscale8. Only allocate a stroke-local tile.
    QImage coverage(region.size(), QImage::Format_ARGB32_Premultiplied);
    coverage.fill(Qt::transparent);
    QPainter painter(&coverage);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(-region.topLeft());
    if (from == to) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::white);
        painter.drawEllipse(from, m_diameter / 2, m_diameter / 2);
    } else {
        painter.setPen(QPen(Qt::white, m_diameter, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawLine(from, to);
    }
    painter.end();
    for (int y = 0; y < region.height(); ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(coverage.constScanLine(y));
        auto* destination = m_image.scanLine(y + region.y()) + region.x();
        for (int x = 0; x < region.width(); ++x) {
            const int amount = qAlpha(row[x]);
            const int old = destination[x];
            const int value = m_erase ? (old * (255 - amount) + 127) / 255
                                      : std::max(old, amount);
            destination[x] = static_cast<uchar>(value);
            m_selected += int(value != 0) - int(old != 0);
        }
    }
    m_changed = m_changed.isEmpty() ? region : m_changed.united(region);
}

QByteArray InpaintMask::patch(const QImage& image, const QRect& rect) const {
    if (rect.isEmpty()) return {};
    QByteArray bytes(qsizetype(rect.width()) * rect.height(), Qt::Uninitialized);
    for (int y = 0; y < rect.height(); ++y)
        std::memcpy(bytes.data() + qsizetype(y) * rect.width(),
                    image.constScanLine(y + rect.y()) + rect.x(), size_t(rect.width()));
    return qCompress(bytes, 1);
}

void InpaintMask::restore(const QRect& rect, const QByteArray& compressed) {
    const QByteArray bytes = qUncompress(compressed);
    if (bytes.size() != qsizetype(rect.width()) * rect.height()) return;
    for (int y = 0; y < rect.height(); ++y)
        std::memcpy(m_image.scanLine(y + rect.y()) + rect.x(),
                    bytes.constData() + qsizetype(y) * rect.width(), size_t(rect.width()));
    recount();
}

void InpaintMask::record(Edit edit) {
    while (m_history.size() > m_index) {
        m_historyBytes -= m_history.last().before.size() + m_history.last().after.size() + sizeof(Edit);
        m_history.removeLast();
    }
    const qsizetype bytes = edit.before.size() + edit.after.size() + sizeof(Edit);
    while (!m_history.isEmpty() && m_historyBytes + bytes > m_limit) {
        m_historyBytes -= m_history.first().before.size() + m_history.first().after.size() + sizeof(Edit);
        m_history.removeFirst();
        --m_index;
    }
    if (bytes > m_limit) return;
    m_historyBytes += bytes;
    m_history.push_back(std::move(edit));
    m_index = m_history.size();
}

void InpaintMask::recount() {
    m_selected = 0;
    for (int y = 0; y < m_image.height(); ++y) {
        const auto* row = m_image.constScanLine(y);
        for (int x = 0; x < m_image.width(); ++x) m_selected += row[x] != 0;
    }
}

bool InpaintMask::clear() {
    if (m_drawing || !hasSelection()) return false;
    const QByteArray before = patch(m_image, m_image.rect());
    m_image.fill(0);
    m_selected = 0;
    record({m_image.rect(), before, patch(m_image, m_image.rect())});
    return true;
}

bool InpaintMask::undo() {
    if (!canUndo()) return false;
    const auto& edit = m_history[--m_index];
    restore(edit.rect, edit.before);
    return true;
}

bool InpaintMask::redo() {
    if (!canRedo()) return false;
    const auto& edit = m_history[m_index++];
    restore(edit.rect, edit.after);
    return true;
}

} // namespace inpaint
