#pragma once

#include <QColor>
#include <QFont>
#include <QHash>
#include <QImage>
#include <QPixmap>
#include <QPoint>
#include <QRect>
#include <QSet>
#include <QStringList>
#include <QVector>

class QPainter;

namespace janus::ui {

class DualPageContinuousLayout {
public:
    static constexpr int kCanvasGap = 14;
    static constexpr int kTopBarHeight = 56;
    static constexpr int kBotBarHeight = 56;
    static constexpr int kFailedStripHeight = 56;
    static constexpr qreal kDefaultAspect = 1.42;

    void initPageCount(int count);

    bool isActive() const noexcept { return m_active; }
    void setActive(bool on) noexcept { m_active = on; }

    int gap() const noexcept { return m_gap; }
    void setGap(int px) noexcept { m_gap = qBound(8, px, 24); }

    qreal scroll() const noexcept { return m_scroll; }
    qreal totalHeight() const { return m_tops.value(m_tops.size() - 1); }

    bool isDragging() const noexcept { return m_dragging; }
    void beginDrag(const QPoint& pos);
    void endDrag() noexcept { m_dragging = false; }
    qreal dragDelta(const QPoint& pos) const noexcept;

    void resetLastPage() noexcept { m_lastPage = -1; }
    void clearCaches();

    void onImageReady(int page, const QImage& image);

    static int columnWidth(int viewWidth, int viewHeight);
    void layout(const QStringList& paths, const QSet<QString>& failed,
                int viewWidth, int viewHeight, int fallbackPage);
    int currentPage(int viewHeight, int fallbackPage) const;
    qreal scrollToPageOffset(int page, int pageCount) const;
    bool scrollByDelta(qreal dy, int pageCount, int viewHeight,
                       int fallbackPage, int* outNewPage);

    QRect pageRect(int page, int viewWidth, int viewHeight) const;
    QRect retryRect(int page, const QStringList& paths,
                    const QSet<QString>& failed, int viewWidth, int viewHeight) const;

    void collectRequests(const QStringList& paths, const QSet<QString>& failed,
                         int viewHeight, QStringList& primary, QStringList& neighbors);

    void paint(QPainter& p, const QStringList& paths, const QSet<QString>& failed,
               int viewWidth, int viewHeight, qreal dpr, bool idle,
               const QColor& accent, const QColor& ink, const QColor& inkMuted,
               int fallbackPage, const QFont& bodyFont, const QFont& boldBodyFont,
               const QFont& monoBodyFont, const QFont& monoSmallFont);

private:
    bool m_active = false;
    int m_gap = 8;
    qreal m_scroll = 0;
    QVector<qreal> m_aspect;
    QVector<qreal> m_tops;
    QHash<int, QImage> m_images;
    QHash<int, QPixmap> m_scaled;
    int m_scaledWidth = 0;
    qreal m_scaledDpr = 0;
    int m_lastPage = -1;
    bool m_dragging = false;
    QPoint m_dragFrom;
    qreal m_dragScroll = 0;
};

}  // namespace janus::ui
