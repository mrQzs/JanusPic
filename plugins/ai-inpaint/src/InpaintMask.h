#pragma once

#include <QByteArray>
#include <QImage>
#include <QPointF>
#include <QRect>
#include <QVector>

namespace inpaint {

// The mask is always in source pixels: zero keeps a pixel, nonzero removes it.
// History stores compressed changed rectangles, never full source images.
class InpaintMask final {
public:
    explicit InpaintMask(QSize size, qsizetype historyLimit = 32 * 1024 * 1024);
    const QImage& image() const { return m_image; }
    bool hasSelection() const { return m_selected != 0; }
    bool drawing() const { return m_drawing; }
    bool canUndo() const { return !m_drawing && m_index > 0; }
    bool canRedo() const { return !m_drawing && m_index < m_history.size(); }
    qsizetype historyBytes() const { return m_historyBytes; }
    bool beginStroke(QPointF point, qreal diameter, bool erase);
    void extendStroke(QPointF point);
    bool endStroke(QPointF point);
    bool clear();
    bool undo();
    bool redo();

private:
    struct Edit { QRect rect; QByteArray before; QByteArray after; };
    void paintSegment(QPointF from, QPointF to);
    QByteArray patch(const QImage& image, const QRect& rect) const;
    void restore(const QRect& rect, const QByteArray& compressed);
    void record(Edit edit);
    void recount();
    QImage m_image;
    QImage m_beforeStroke;
    QVector<Edit> m_history;
    qsizetype m_index = 0;
    qsizetype m_historyBytes = 0;
    qsizetype m_limit;
    qint64 m_selected = 0;
    QRect m_changed;
    QPointF m_last;
    qreal m_diameter = 1;
    bool m_erase = false;
    bool m_drawing = false;
};

} // namespace inpaint
