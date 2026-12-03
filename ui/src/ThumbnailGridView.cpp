#include <QCoreApplication>
#include "ThumbnailGridView.h"
#include "UiPerf.h"
#include "BrowseModel.h"
#include "janus/uikit/IconRepository.h"
#include "janus/plugin/IThemeService.h"
#include "ThumbnailLoader.h"
#include "VideoThumbQueue.h"     // F27 片3:视频缩略共享队列
#include "janus/core/ImageAttributes.h"
#include "janus/core/VideoThumbnailer.h"   // F27:纯函数(时长/分辨率标签)
#include <QCursor>
#include <QHideEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMouseEvent>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QScrollBar>
#include <QScopeGuard>
#include <QShowEvent>
#include <algorithm>

namespace janus::ui {
using namespace janus::uikit;

namespace {
constexpr int kGap = 14;
constexpr int kPad = 22;
constexpr int kHeaderH = 34;
constexpr int kCaptionH = 50;   // 名称行 + cmeta 行(W×H·大小 / N 项)

bool isRawExt(const QString& ext) {
    return janus::core::isRawExtension(ext);
}
}

ThumbnailGridView::ThumbnailGridView(QWidget* parent) : QAbstractScrollArea(parent) {
    if (perf::observing()) setObjectName(QStringLiteral("perfThumbnailGrid"));
    // B5-01:名称 / 次行用等宽小字,组标题 600;字体一次建好,绘制时不新建。
    m_nameFont = janus::plugin::monoFont(font(), 11);
    m_metaFont = janus::plugin::monoFont(font(), 10);
    m_badgeFont = janus::plugin::monoFont(font(), 10, QFont::DemiBold);
    m_headerFont = font();
    m_headerFont.setPixelSize(12);
    m_headerFont.setWeight(QFont::DemiBold);
    viewport()->setMouseTracking(true);   // S-BROWSE 片3:hover 态
    viewport()->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(viewport(), &QWidget::customContextMenuRequested, this,
            [this](const QPoint& pos) {
        const QString path = entryPathAt(pos);
        if (!path.isEmpty() && !m_selectedPaths.contains(path)) selectByPath(path);
        emit contextMenuRequested(viewport()->mapToGlobal(pos), path);
    });

    setFocusPolicy(Qt::StrongFocus);   // 否则滚动区控件拿不到键盘焦点,Return/Enter 处理形同虚设
    verticalScrollBar()->setSingleStep(24);
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
        if (perf::observing()) setProperty("perfVisibleComplete", false);
        synchronizeVisibleDemand();
        updateHoverFromCursor();   // 复核中:滚动后按新偏移重命中 hover
        viewport()->update();
    });

    // Shared video results are admitted only for current visible-source paths.
    auto* vq = VideoThumbQueue::instance();
    connect(vq, &VideoThumbQueue::thumbReady, this,
            [this](const QString& path, const QImage& img) {
                if (!m_model || m_suspended || !m_videoPaths.contains(path)) return;
                const auto pixmap = QPixmap::fromImage(img);
                m_cache.insert(path, pixmap);
                recordCacheForDiagnostics();
                m_videoFailed.remove(path);
                viewport()->update();
            });
    connect(vq, &VideoThumbQueue::thumbFailed, this,
            [this](const QString& path, bool) {
                if (!m_model || !m_videoPaths.contains(path)) return;
                m_videoFailed.insert(path);   // 终态/暂态都先占位(T7)
                if (!m_suspended) viewport()->update();
            });
    connect(vq, &VideoThumbQueue::retryEligible, this,
            [this](const QString& path) {
                if (!m_model || !m_videoPaths.contains(path)) return;
                m_videoFailed.remove(path);   // 冷却到期:清占位,重绘触发重请求
                if (!m_suspended) viewport()->update();
            });
}

ThumbnailGridView::~ThumbnailGridView() {
    clearPixmapCache();
}

void ThumbnailGridView::recordCacheForDiagnostics() {
    if (!perf::observing()) return;
    // Delivery is not presentation: the next complete viewport paint must
    // include this result before a benchmark may call the target clear.
    setProperty("perfVisibleComplete", false);
    perf::counter(this, "perfCachePixelBytes", "ui.browse.cache_pixel_bytes_estimate", m_cache.pixelBytes());
    perf::counter(this, "perfCacheCount", "ui.browse.cache_count", m_cache.size());
    perf::counter(this, "perfCacheBudgetBytes", "ui.browse.cache_budget_bytes", m_cache.budgetBytes());
    // The view draws directly from its cache; it owns no additional frame copy.
    perf::counter(this, "perfWindowPixelBytes", "ui.browse.window_pixel_bytes_estimate", 0);
}

void ThumbnailGridView::clearPixmapCache() {
    // Keep release synchronous and in its original order. These default-off
    // scopes also cover source/size changes, so they do not imply a close.
    base::PerfScope clearScope("ui.browse.clear_pixmap_cache");
    {
        base::PerfScope scope("ui.browse.clear_demand");
        m_requested.clear();
        m_visibleImagePaths.clear();
    }
    {
        base::PerfScope scope("ui.browse.invalidate_loader");
        if (m_loader) m_loader->clearPending();
    }
    m_cache.clear();
    {
        base::PerfScope scope("ui.browse.clear_diagnostics");
        recordCacheForDiagnostics();
    }
    {
        base::PerfScope scope("ui.browse.clear_viewport_update");
        viewport()->update();
    }
}

void ThumbnailGridView::resetVideoFailures() {
    if (m_videoFailed.isEmpty()) return;
    m_videoFailed.clear();
    viewport()->update();
}

void ThumbnailGridView::setLoader(ThumbnailLoader* loader) {
    if (m_loader == loader) return;
    clearPixmapCache();
    if (m_loader) m_loader->disconnect(this);   // 切换 loader 时断开旧连接,避免旧 ready 双发
    m_loader = loader;
    if (m_loader) {
        connect(m_loader, &ThumbnailLoader::ready, this,
                [this](const QString& path, const QImage& img) {
                    if (!m_model || m_suspended || !m_requested.remove(path)) return;
                    const auto pixmap = QPixmap::fromImage(img);
                    m_cache.insert(path, pixmap);
                    recordCacheForDiagnostics();
                    updateDeliveredCell(path);
                });
        connect(m_loader, &ThumbnailLoader::failed, this,
                [this](const QString& path) { m_requested.remove(path); });
    }
}

void ThumbnailGridView::setModel(BrowseModel* model) {
    if (m_model == model) return;
    if (m_model) m_model->disconnect(this);
    m_model = model;
    if (m_model) {
        connect(m_model, &BrowseModel::reset, this, &ThumbnailGridView::rebuildFromModel);
        // F27 片3:占位集只随源切换清(二审高1:排序/搜索 reset 不清)。
        connect(m_model, &BrowseModel::sourceChanged, this, [this]() {
            m_videoFailed.clear();
            m_videoPaths.clear();
            clearPixmapCache();
        });
        // 元数据回补:徽标局部重绘(旁表现查,矩形表 O(1))。
        connect(m_model, &BrowseModel::entryMetaUpdated, this,
                [this](const QString& path) {
                    const auto it = m_visibleCellRect.constFind(path);
                    if (it != m_visibleCellRect.cend())
                        viewport()->update(it.value());
                });
    }
    rebuildFromModel();
}

void ThumbnailGridView::setStarredPaths(const QSet<QString>& paths) {
    if (m_starred == paths) return;
    m_starred = paths;
    viewport()->update();
}

void ThumbnailGridView::setRatings(const QHash<QString, int>& ratings) {
    if (m_ratings == ratings) return;
    m_ratings = ratings;
    viewport()->update();
}

void ThumbnailGridView::setRating(const QString& path, int rating) {
    if (m_ratings.value(path, 0) == rating) return;
    if (rating > 0) m_ratings.insert(path, rating);
    else m_ratings.remove(path);
    viewport()->update();
}

void ThumbnailGridView::setCellSize(int px) {
    px = std::clamp(px, 120, 260);
    if (px == m_cellSize) return;
    m_cellSize = px;
    clearPixmapCache();
    relayout();
    updateHoverFromCursor();   // 复核中:重排后单元几何变化,hover 重命中
    viewport()->update();
}

int ThumbnailGridView::rowPitch() const { return m_cellSize + kCaptionH + kGap; }

void ThumbnailGridView::relayout() {
    if (perf::observing()) setProperty("perfVisibleComplete", false);
    const int avail = viewport()->width() - 2 * kPad;
    const int cellStride = m_cellSize + kGap;
    m_cols = std::max(1, (avail + kGap) / cellStride);

    int h = 0;
    if (m_model) {
        for (int g = 0; g < m_model->groupCount(); ++g) {
            const int n = m_model->itemCount(g);
            const int rows = (n + m_cols - 1) / std::max(1, m_cols);
            h += kHeaderH + rows * rowPitch();
        }
    }
    m_contentH = h;
    verticalScrollBar()->setRange(0, std::max(0, m_contentH - viewport()->height()));
    verticalScrollBar()->setPageStep(viewport()->height());
    synchronizeVisibleDemand();
}

void ThumbnailGridView::synchronizeVisibleDemand() {
    QSet<QString> wanted;
    const int top = verticalScrollBar()->value();
    const int bottom = top + viewport()->height();
    const int stride = rowPitch();
    int y = 0;
    if (m_model && !m_suspended) {
        for (int group = 0; group < m_model->groupCount(); ++group) {
            y += kHeaderH;
            const int count = m_model->itemCount(group);
            const int rows = (count + m_cols - 1) / m_cols;
            if (y < bottom && y + rows * stride > top) {
                const int first = std::max(0, (top - y) / stride);
                const int last = std::min(rows - 1, (bottom - 1 - y) / stride);
                for (int row = first; row <= last; ++row) {
                    if (y + row * stride + m_cellSize <= top) continue;
                    for (int column = 0; column < m_cols; ++column) {
                        const int index = row * m_cols + column;
                        if (index >= count) break;
                        const auto& entry = m_model->entryAt(group, index);
                        if (!entry.isFolder) wanted.insert(entry.path);
                    }
                }
            }
            y += rows * stride;
        }
    }
    if (wanted == m_visibleImagePaths) return;
    m_visibleImagePaths = std::move(wanted);
    m_requested.intersect(m_visibleImagePaths);
    if (m_loader) m_loader->retainRequests(m_visibleImagePaths);
}

void ThumbnailGridView::updateDeliveredCell(const QString& path) {
    // Intermediate deliveries invalidate only their cell. The final delivery
    // still requests a full viewport paint: diagnostics certify completion
    // only after those target pixels have actually passed through paintEvent.
    const bool allAvailable = !m_visibleImagePaths.isEmpty()
        && std::all_of(m_visibleImagePaths.cbegin(), m_visibleImagePaths.cend(),
                       [this](const QString& visible) { return m_cache.contains(visible); });
    const auto cell = m_visibleCellRect.constFind(path);
    if (allAvailable || cell == m_visibleCellRect.cend()) viewport()->update();
    else viewport()->update(cell.value());
}

void ThumbnailGridView::rebuildFromModel() {
    if (m_model) perf::setContext(this, perf::context(m_model));
    base::PerfScope scope("ui.browse.grid_rebuild", perf::context(this));
    // Cancel the loader generation and clear admission before accepting results
    // from the new model/size. The loader validates identity before emitting.
    clearPixmapCache();
    m_videoPaths.clear();
    if (m_model)
        for (int group = 0; group < m_model->groupCount(); ++group)
            for (int row = 0; row < m_model->itemCount(group); ++row) {
                const auto& entry = m_model->entryAt(group, row);
                if (entry.kind == BrowseModel::Kind::Video) m_videoPaths.insert(entry.path);
            }
    relayout();
    // 换目录后清空焦点选中,避免 focusPath()/activateFocused() 指向已不存在的旧目录路径。
    // selectByPath 在路径未变时早退,故初次空焦点 setModel 时为无副作用的 no-op。
    selectByPath(QString());
    updateHoverFromCursor();   // 复核中:排序/搜索重建后 hover 不随旧路径漂移
    viewport()->update();
}

void ThumbnailGridView::resizeEvent(QResizeEvent* e) {
    QAbstractScrollArea::resizeEvent(e);
    relayout();
    updateHoverFromCursor();   // 终轮复核低2:列数变化后静止指针重命中
}

void ThumbnailGridView::hideEvent(QHideEvent* e) {
    m_suspended = true;
    clearPixmapCache();
    QAbstractScrollArea::hideEvent(e);
}

void ThumbnailGridView::showEvent(QShowEvent* e) {
    m_suspended = false;
    synchronizeVisibleDemand();
    QAbstractScrollArea::showEvent(e);
    viewport()->update();
}

struct ThumbnailGridView::GridPaintPalette {
    QColor base;
    QColor altBase;
    QColor text;
    QColor highlight;
    QColor ring;
    QColor ink;
    QColor placeholder;
    QColor mid;
};

struct ThumbnailGridView::GridPaintContext {
    QPainter& p;
    GridPaintPalette pal;
    QFontMetrics headerFm;
    QFontMetrics nameFm;
    QFontMetrics metaFm;
    QFontMetrics badgeFm;
    QLocale locale;
    QRegion dirtyRegion;
    QRect viewportRect;
    int scroll = 0;
    bool observing = false;
    int visibleImages = 0;
    int drawnImages = 0;
    int paintedCells = 0;
};

void ThumbnailGridView::paintGroupHeader(GridPaintContext& ctx, int group, int y) const {
    QPainter& p = ctx.p;
    const QRect head(kPad, y - ctx.scroll, ctx.viewportRect.width() - 2 * kPad, kHeaderH);
    const QString title = m_model->groupTitle(group);
    p.setFont(m_headerFont);
    p.setPen(ctx.pal.text);
    p.drawText(head, Qt::AlignVCenter, title);
    int x = head.left() + ctx.headerFm.horizontalAdvance(title) + 8;
    const QString count = QString::number(m_model->itemCount(group));
    p.setFont(m_nameFont);
    p.setPen(ctx.pal.placeholder);
    p.drawText(QRect(x, head.top(), head.width(), head.height()), Qt::AlignVCenter, count);
    x += ctx.nameFm.horizontalAdvance(count) + 10;
    if (x < head.right()) {
        p.setPen(QPen(ctx.pal.mid, 1));
        p.drawLine(x, head.center().y(), head.right(), head.center().y());
    }
    p.setFont(font());
}

void ThumbnailGridView::paintCellFrame(QPainter& p, const GridPaintPalette& pal,
                                       const QRect& cellFull, bool selected,
                                       bool hovered) const {
    if (!selected && !hovered) return;
    const QRectF card = QRectF(cellFull).adjusted(-4, -4, 4, 2);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (selected) {
        QColor selection = pal.highlight;
        selection.setAlpha(46);
        p.setPen(QPen(pal.ring, 1.5));
        p.setBrush(selection);
    } else {
        p.setPen(QPen(pal.placeholder, 1));
        p.setBrush(Qt::NoBrush);
    }
    p.drawRoundedRect(card.adjusted(0.75, 0.75, -0.75, -0.75), 8, 8);
    p.setBrush(Qt::NoBrush);
    p.setRenderHint(QPainter::Antialiasing, false);
}

void ThumbnailGridView::paintFolderThumbnail(QPainter& p, const GridPaintPalette& pal,
                                             const QRect& thumbRect,
                                             int childCount) const {
    p.fillRect(thumbRect, pal.altBase);
    const qreal iconEdge = thumbRect.width() * 0.46;
    const qreal fscale = iconEdge / 24.0;
    QColor fcolor = pal.ink;
    fcolor.setAlpha(230);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(
        thumbRect.x() + (thumbRect.width() - iconEdge) / 2.0,
        thumbRect.y() + (thumbRect.height() - iconEdge) / 2.0);
    p.scale(fscale, fscale);
    QPainterPath fp;
    fp.moveTo(3, 17);
    fp.lineTo(3, 7);
    fp.quadTo(3, 5, 5, 5);
    fp.lineTo(8.6, 5);
    fp.lineTo(10.6, 7);
    fp.lineTo(19, 7);
    fp.quadTo(21, 7, 21, 9);
    fp.lineTo(21, 17);
    fp.quadTo(21, 19, 19, 19);
    fp.lineTo(5, 19);
    fp.quadTo(3, 19, 3, 17);
    p.setPen(QPen(fcolor, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(fp);
    p.restore();

    QString cnt = qtTrId("%1 项").arg(childCount);
    const QFontMetrics pfm = p.fontMetrics();
    const int ph = pfm.height() + 2;
    const int maxPw = thumbRect.width() - 16;
    int pw = pfm.horizontalAdvance(cnt) + 14;
    if (pw > maxPw) {
        cnt = pfm.elidedText(cnt, Qt::ElideRight, maxPw - 14);
        pw = qMin(maxPw, qMax(ph, pfm.horizontalAdvance(cnt) + 14));
    }
    const QRect pill(thumbRect.right() - 8 - pw,
                     thumbRect.bottom() - 7 - ph, pw, ph);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(pal.mid, 1));
    p.setBrush(pal.base);
    p.drawRoundedRect(pill, ph / 2.0, ph / 2.0);
    p.setPen(pal.placeholder);
    p.drawText(pill, Qt::AlignCenter, cnt);
    p.setBrush(Qt::NoBrush);
    p.setRenderHint(QPainter::Antialiasing, false);
}

void ThumbnailGridView::paintMediaThumbnail(GridPaintContext& ctx,
                                            const BrowseModel::Entry& entry,
                                            const QRect& thumbRect,
                                            bool visibleImage) {
    QPainter& p = ctx.p;
    const bool isVideo = entry.kind == BrowseModel::Kind::Video;
    if (const QPixmap* cached = m_cache.find(entry.path)) {
        const QPixmap& pm = *cached;
        const QSize s = pm.size().scaled(thumbRect.size(), Qt::KeepAspectRatio);
        const QRect dst(thumbRect.x() + (thumbRect.width() - s.width()) / 2,
                        thumbRect.y() + (thumbRect.height() - s.height()) / 2,
                        s.width(), s.height());
        QPainterPath round;
        round.addRoundedRect(QRectF(dst), 5, 5);
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setClipPath(round, Qt::IntersectClip);
        p.drawPixmap(dst, pm);
        p.restore();
        if (visibleImage && !pm.isNull())
            ++ctx.drawnImages;
        if (isVideo) drawVideoAdornments(p, thumbRect, entry.path);
    } else if (isVideo && m_videoFailed.contains(entry.path)) {
        drawVideoPlaceholder(p, thumbRect);
        drawVideoAdornments(p, thumbRect, entry.path);
    } else {
        p.fillRect(thumbRect, ctx.pal.altBase);
        if (isVideo && !m_suspended) {
            VideoThumbQueue::instance()->request(entry.path);
            drawVideoAdornments(p, thumbRect, entry.path);
        } else if (!isVideo && m_loader && !m_suspended
                   && m_visibleImagePaths.contains(entry.path)) {
            m_requested.insert(entry.path);
            m_loader->request(entry.path, m_cellSize);
        }
    }
}

void ThumbnailGridView::paintCellOverlays(GridPaintContext& ctx,
                                          const BrowseModel::Entry& entry,
                                          const QRect& thumbRect,
                                          bool selected) {
    QPainter& p = ctx.p;
    if (selected && entry.path == m_focusPath && m_selectedPaths.size() > 1) {
        p.setPen(QPen(ctx.pal.ring, 1));
        p.drawRect(thumbRect.adjusted(0, 0, -1, -1));
    }

    const bool raw = !entry.isFolder && isRawExt(entry.ext);
    const bool gif = !entry.isFolder && entry.ext == QStringLiteral("GIF");
    if (raw || gif) {
        const QString tag = raw ? QStringLiteral("RAW") : QStringLiteral("GIF");
        const int bh = ctx.badgeFm.height() + 2;
        const QRect badge(thumbRect.left() + 7, thumbRect.top() + 7,
                          ctx.badgeFm.horizontalAdvance(tag) + 10, bh);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(18, 20, 23, 204));
        p.drawRoundedRect(badge, 4, 4);
        p.setFont(m_badgeFont);
        p.setPen(QColor(0xF2, 0xF2, 0xF4));
        p.drawText(badge, Qt::AlignCenter, tag);
        // Restore base widget font before star/dot metrics that read p.fontMetrics().
        p.setFont(font());
        p.setBrush(Qt::NoBrush);
        p.setRenderHint(QPainter::Antialiasing, false);
    }

    if (!entry.isFolder && m_starred.contains(entry.path)) {
        const int starPx = p.fontMetrics().height() + 2;
        if (m_starBadge.isNull()
            || m_starBadge.deviceIndependentSize().toSize().width() != starPx) {
            m_starBadge = IconRepository::pixmap(
                QStringLiteral("favorite-on"), QColor(0xf6, 0xb7, 0x3c), starPx);
        }
        p.drawPixmap(thumbRect.right() - 7 - starPx + 1, thumbRect.top() + 7, m_starBadge);
    }

    const int rating =
        entry.isFolder ? 0 : qBound(0, m_ratings.value(entry.path, 0), 5);
    if (rating > 0) {
        static const QColor kDotOff(255, 255, 255, 140);
        const int dotPx = qMax(3, p.fontMetrics().height() / 4);
        const int gap = 2;
        const int dy = thumbRect.bottom() - 7 - dotPx;
        int dx = thumbRect.left() + 7;
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 5; ++i) {
            p.setBrush(i < rating ? ctx.pal.ink : kDotOff);
            p.drawEllipse(QRect(dx, dy, dotPx, dotPx));
            dx += dotPx + gap;
        }
        p.setBrush(Qt::NoBrush);
    }
}

void ThumbnailGridView::paintCellCaption(GridPaintContext& ctx,
                                         const BrowseModel::Entry& entry,
                                         int x, int thumbBottom) const {
    QPainter& p = ctx.p;
    p.setFont(m_nameFont);
    p.setPen(ctx.pal.text);
    p.drawText(QRect(x, thumbBottom + 4, m_cellSize, kCaptionH / 2 - 2),
               Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
               ctx.nameFm.elidedText(entry.name, Qt::ElideMiddle, m_cellSize));

    QString meta;
    if (entry.isFolder) {
        meta = qtTrId("文件夹");
    } else if (entry.pixelSize.isValid()) {
        meta = QStringLiteral("%1×%2 · %3")
                   .arg(entry.pixelSize.width())
                   .arg(entry.pixelSize.height())
                   .arg(ctx.locale.formattedDataSize(entry.bytes, 1));
    } else {
        meta = ctx.locale.formattedDataSize(entry.bytes, 1);
    }
    p.setFont(m_metaFont);
    p.setPen(ctx.pal.placeholder);
    p.drawText(QRect(x, thumbBottom + kCaptionH / 2 + 2, m_cellSize, kCaptionH / 2 - 4),
               Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
               ctx.metaFm.elidedText(meta, Qt::ElideRight, m_cellSize));
    p.setFont(font());
}

void ThumbnailGridView::paintCell(GridPaintContext& ctx,
                                  const BrowseModel::Entry& entry,
                                  const QRect& thumbRect,
                                  const QRect& cellFull) {
    const bool visibleImage = ctx.observing && !entry.isFolder
        && thumbRect.intersects(ctx.viewportRect);
    if (visibleImage) ++ctx.visibleImages;
    // Register before dirty-region culling so partial repaints preserve O(1) hit/hover rects.
    m_visibleCellRect.insert(entry.path, cellFull);
    if (!ctx.dirtyRegion.intersects(cellFull)) return;
    ++ctx.paintedCells;

    const bool selected = m_selectedPaths.contains(entry.path);
    paintCellFrame(ctx.p, ctx.pal, cellFull, selected, entry.path == m_hoverPath);
    if (entry.isFolder) {
        paintFolderThumbnail(ctx.p, ctx.pal, thumbRect, entry.childCount);
    } else {
        paintMediaThumbnail(ctx, entry, thumbRect, visibleImage);
    }
    paintCellOverlays(ctx, entry, thumbRect, selected);
    paintCellCaption(ctx, entry, thumbRect.x(), thumbRect.bottom());
}

void ThumbnailGridView::paintEvent(QPaintEvent* ev) {
    if (m_visibleImagePaths.isEmpty() && !m_suspended) synchronizeVisibleDemand();
    base::PerfScope scope("ui.browse.paint", perf::context(this));
    QPainter p(viewport());
    GridPaintContext ctx{
        p,
        {palette().color(QPalette::Base),
         palette().color(QPalette::AlternateBase),
         palette().color(QPalette::WindowText),
         palette().color(QPalette::Highlight),
         palette().color(QPalette::Accent),
         palette().color(QPalette::Link),
         palette().color(QPalette::PlaceholderText),
         palette().color(QPalette::Mid)},
        QFontMetrics(m_headerFont),
        QFontMetrics(m_nameFont),
        QFontMetrics(m_metaFont),
        QFontMetrics(m_badgeFont),
        QLocale(),
        ev->region(),
        viewport()->rect(),
        verticalScrollBar()->value(),
        perf::observing()
    };
    const auto painted = qScopeGuard([&] {
        if (!ctx.observing) return;
        setProperty("perfPaintCount", property("perfPaintCount").toULongLong() + 1);
        perf::counter(this, "perfPaintedCells", "ui.browse.painted_cells",
                      property("perfPaintedCells").toLongLong() + ctx.paintedCells);
        if (QRegion(ctx.viewportRect).subtracted(ev->region()).isEmpty()) {
            perf::counter(this, "perfFullPaintCount", "ui.browse.full_paint_count",
                          property("perfFullPaintCount").toLongLong() + 1);
            const bool complete = ctx.visibleImages > 0 && ctx.drawnImages == ctx.visibleImages;
            const bool previous = property("perfVisibleComplete").toBool();
            setProperty("perfVisibleComplete", complete);
            setProperty("perfVisibleImageCount", ctx.visibleImages);
            if (complete && !previous)
                base::perfInstant("ui.browse.visible_complete_paint", perf::context(this));
        }
    });

    p.fillRect(ev->rect(), ctx.pal.base);
    m_visibleCellRect.clear();
    if (!m_model) return;

    const int vpTop = ctx.scroll;
    const int vpBot = ctx.scroll + ctx.viewportRect.height();
    const int cellStride = rowPitch();

    int y = 0;
    for (int g = 0; g < m_model->groupCount(); ++g) {
        if (y + kHeaderH > vpTop && y < vpBot)
            paintGroupHeader(ctx, g, y);
        y += kHeaderH;

        const int n = m_model->itemCount(g);
        const int rows = (n + m_cols - 1) / std::max(1, m_cols);
        const int first = y < vpBot ? std::max(0, (vpTop - y) / cellStride) : rows;
        const int last = std::min(rows - 1, (vpBot - 1 - y) / cellStride);
        for (int r = first; r <= last; ++r) {
            const int rowTop = y + r * cellStride;
            if (rowTop + cellStride < vpTop || rowTop > vpBot) continue;
            for (int c = 0; c < m_cols; ++c) {
                const int idx = r * m_cols + c;
                if (idx >= n) break;
                const auto& e = m_model->entryAt(g, idx);
                const int x = kPad + c * (m_cellSize + kGap);
                const QRect thumbRect(x, rowTop - ctx.scroll, m_cellSize, m_cellSize);
                const QRect cellFull(x, rowTop - ctx.scroll, m_cellSize,
                                     m_cellSize + kCaptionH);
                paintCell(ctx, e, thumbRect, cellFull);
            }
        }
        y += rows * cellStride;
    }
}

// S-BROWSE 片3:hover 追踪(局部失效经 setHoverPath,复核中级项)。
void ThumbnailGridView::mouseMoveEvent(QMouseEvent* e) {
    setHoverPath(entryPathAt(e->pos()));
    QAbstractScrollArea::mouseMoveEvent(e);
}

void ThumbnailGridView::leaveEvent(QEvent* e) {
    setHoverPath(QString());
    QAbstractScrollArea::leaveEvent(e);
}

// 复核中:指针移上滚动条时只有 viewport 收到 Leave(控件级 leaveEvent
// 不发),在此兜住,hover 不残留。
bool ThumbnailGridView::viewportEvent(QEvent* e) {
    if (e->type() == QEvent::Leave) setHoverPath(QString());
    return QAbstractScrollArea::viewportEvent(e);
}

void ThumbnailGridView::setHoverPath(const QString& hp) {
    if (hp == m_hoverPath) return;
    const QString old = m_hoverPath;
    m_hoverPath = hp;
    // 复核中:跨格 hover 只失效旧/新两格(描边外沿留 2px 余量),不再
    // 整视口重绘。矩形从上一帧可视矩形表 O(1) 取(终轮中5:原按模型
    // O(N) 扫,万级目录跨格 hover 卡顿);表未命中(首帧前/重排后表
    // 陈旧)退整视口保正确。
    bool full = false;
    for (const QString& path : {old, hp}) {
        if (path.isEmpty()) continue;
        const auto it = m_visibleCellRect.constFind(path);
        if (it != m_visibleCellRect.constEnd())
            viewport()->update(it.value().adjusted(-6, -6, 6, 4));   // 含 B5-01 卡片外沿
        else
            full = true;
    }
    if (full) viewport()->update();
}

void ThumbnailGridView::updateHoverFromCursor() {
    // 滚动/重排/重建后指针未动:按当前指针重新命中,hover 不随旧路径
    // 漂移;指针不在视口内(含滚动条上)即清。
    const QPoint vp = viewport()->mapFromGlobal(QCursor::pos());
    setHoverPath(viewport()->rect().contains(vp) ? entryPathAt(vp)
                                                 : QString());
}

QString ThumbnailGridView::entryPathAt(const QPoint& vp) const {
    if (!m_model) return {};
    const int scroll = verticalScrollBar()->value();
    const int yAbs = vp.y() + scroll;
    const int cellStride = rowPitch();
    int y = 0;
    for (int g = 0; g < m_model->groupCount(); ++g) {
        y += kHeaderH;
        const int n = m_model->itemCount(g);
        const int rows = (n + m_cols - 1) / std::max(1, m_cols);
        const int blockH = rows * cellStride;
        if (yAbs >= y && yAbs < y + blockH) {
            const int r = (yAbs - y) / cellStride;
            // 左边距 [0, kPad) 内点击无命中:C++ 整数除法向零截断,(负值)/正除数 == 0
            // 会误判为第 0 列,故除法前先挡掉。
            if (vp.x() < kPad) return {};
            const int c = (vp.x() - kPad) / (m_cellSize + kGap);
            // 宽松命中:落在单元间 kGap 或名称区/行间 gap 的点击,会命中相邻/所属单元
            // (点文件名即选中其文件),此为有意行为,不做额外收紧。
            if (c < 0 || c >= m_cols) return {};
            const int idx = r * m_cols + c;
            if (idx >= 0 && idx < n) return m_model->entryAt(g, idx).path;
            return {};
        }
        y += blockH;
    }
    return {};
}

void ThumbnailGridView::selectByPath(const QString& path) {
    selectPaths(path.isEmpty() ? QStringList() : QStringList{path}, path);
}

QStringList ThumbnailGridView::orderedEntryPaths() const {
    QStringList paths;
    if (!m_model) return paths;
    for (int g = 0; g < m_model->groupCount(); ++g)
        for (int i = 0; i < m_model->itemCount(g); ++i)
            paths.push_back(m_model->entryAt(g, i).path);
    return paths;
}

QStringList ThumbnailGridView::selectedPaths() const {
    QStringList selected;
    for (const QString& path : orderedEntryPaths())
        if (m_selectedPaths.contains(path)) selected.push_back(path);
    return selected;
}

void ThumbnailGridView::applySelection(const QSet<QString>& paths,
                                       const QString& focus,
                                       bool updateAnchor) {
    const bool selectionChangedNow = paths != m_selectedPaths;
    const bool focusChanged = focus != m_focusPath;
    if (!selectionChangedNow && !focusChanged
        && (!updateAnchor || m_anchorPath == focus))
        return;
    m_selectedPaths = paths;
    m_focusPath = focus;
    if (updateAnchor) m_anchorPath = focus;
    viewport()->update();
    if (focusChanged) emit focusEntryChanged(m_focusPath);
    if (selectionChangedNow) emit selectionChanged(selectedPaths());
}

void ThumbnailGridView::selectPaths(const QStringList& paths,
                                    const QString& focusPath) {
    const QSet<QString> wanted(paths.begin(), paths.end());
    QSet<QString> valid;
    QString first;
    for (const QString& path : orderedEntryPaths()) {
        if (!wanted.contains(path)) continue;
        valid.insert(path);
        if (first.isEmpty()) first = path;
    }
    const QString focus = valid.contains(focusPath)
        ? focusPath
        : (valid.contains(m_focusPath) ? m_focusPath : first);
    applySelection(valid, focus, true);
}

void ThumbnailGridView::scrollToPath(const QString& path) {
    if (!m_model || path.isEmpty()) return;
    const int cols = std::max(1, m_cols);
    const int pitch = rowPitch();
    int y = 0;
    for (int g = 0; g < m_model->groupCount(); ++g) {
        y += kHeaderH;
        const int n = m_model->itemCount(g);
        for (int i = 0; i < n; ++i) {
            if (m_model->entryAt(g, i).path != path) continue;
            const int top = y + (i / cols) * pitch;
            const int viewH = viewport()->height();
            QScrollBar* sb = verticalScrollBar();
            if (top < sb->value() || top + pitch > sb->value() + viewH)
                sb->setValue(std::max(0, top - (viewH - pitch) / 2));
            return;
        }
        y += ((n + cols - 1) / cols) * pitch;
    }
}

void ThumbnailGridView::selectWithModifiers(
    const QString& path, Qt::KeyboardModifiers modifiers) {
    if (path.isEmpty()) {
        if (!(modifiers & (Qt::ControlModifier | Qt::ShiftModifier)))
            applySelection({}, QString(), true);
        return;
    }
    const bool ctrl = modifiers.testFlag(Qt::ControlModifier);
    const bool shift = modifiers.testFlag(Qt::ShiftModifier);
    if (!shift) {
        if (!ctrl) {
            applySelection(QSet<QString>{path}, path, true);
            return;
        }
        QSet<QString> next = m_selectedPaths;
        if (next.contains(path)) next.remove(path); else next.insert(path);
        applySelection(next, path, true);
        return;
    }

    const QStringList all = orderedEntryPaths();
    QString anchor = m_anchorPath;
    if (!all.contains(anchor)) anchor = all.contains(m_focusPath) ? m_focusPath : path;
    const int a = all.indexOf(anchor);
    const int b = all.indexOf(path);
    QSet<QString> next = ctrl ? m_selectedPaths : QSet<QString>{};
    if (a >= 0 && b >= 0)
        for (int i = qMin(a, b); i <= qMax(a, b); ++i) next.insert(all.at(i));
    // Shift 扩选不移动锚点。
    applySelection(next, path, false);
}

void ThumbnailGridView::activateFocused() {
    if (!m_focusPath.isEmpty()) emit activated(m_focusPath);
}

void ThumbnailGridView::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton)
        selectWithModifiers(entryPathAt(e->pos()), e->modifiers());
    else
        QAbstractScrollArea::mousePressEvent(e);
}

void ThumbnailGridView::mouseDoubleClickEvent(QMouseEvent* e) {
    const QString p = entryPathAt(e->pos());
    if (!p.isEmpty()) { selectByPath(p); emit activated(p); }
}

void ThumbnailGridView::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
        activateFocused();
        return;
    }
    if (e->matches(QKeySequence::SelectAll)) {
        const QStringList all = orderedEntryPaths();
        const QString focus = all.contains(m_focusPath) ? m_focusPath
                                                        : all.value(0);
        applySelection(QSet<QString>(all.begin(), all.end()), focus, true);
        return;
    }
    if (e->key() == Qt::Key_Escape) {
        applySelection({}, QString(), true);
        return;
    }

    const QStringList all = orderedEntryPaths();
    int at = all.indexOf(m_focusPath);
    if (at < 0 && !all.isEmpty()) at = 0;
    int target = at;
    switch (e->key()) {
    case Qt::Key_Left:  --target; break;
    case Qt::Key_Right: ++target; break;
    case Qt::Key_Up:    target -= m_cols; break;
    case Qt::Key_Down:  target += m_cols; break;
    case Qt::Key_Home:  target = 0; break;
    case Qt::Key_End:   target = all.size() - 1; break;
    default:
        QAbstractScrollArea::keyPressEvent(e);
        return;
    }
    if (!all.isEmpty()) {
        target = qBound(0, target, all.size() - 1);
        selectWithModifiers(all.at(target), e->modifiers());
    }
}

// ---- F27 片3:视频格装饰(设计稿:播放圆/左上分辨率徽/右下时长角) ----

void ThumbnailGridView::drawVideoAdornments(QPainter& p, const QRect& thumbRect,
                                            const QString& path) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    // 中心播放圆(设计稿 38px @168 cell ≈ 0.23 比例,毛玻璃语义以半透明
    // 暗底近似;白描边 + 白三角)。
    const qreal d = std::clamp(thumbRect.width() * 0.23, 24.0, 46.0);
    const QRectF circle(thumbRect.center().x() - d / 2,
                        thumbRect.center().y() - d / 2, d, d);
    p.setPen(QPen(QColor(255, 255, 255, 153), 1.5));
    p.setBrush(QColor(16, 18, 24, 128));
    p.drawEllipse(circle);
    QPainterPath tri;
    const qreal tw = d * 0.34, th = d * 0.40;
    const QPointF c = circle.center() + QPointF(d * 0.04, 0);
    tri.moveTo(c.x() - tw / 2, c.y() - th / 2);
    tri.lineTo(c.x() + tw / 2, c.y());
    tri.lineTo(c.x() - tw / 2, c.y() + th / 2);
    tri.closeSubpath();
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    p.drawPath(tri);

    // 徽标数据现查旁表(设计 T4:单一真源,未知不画)。
    const auto meta =
        m_model ? m_model->videoMetaFor(path) : janus::core::VideoMeta{};
    const QFontMetrics fm = p.fontMetrics();
    auto pill = [&](const QString& text, bool topLeft) {
        if (text.isEmpty()) return;
        const int ph = fm.height() + 2;
        const int pw = fm.horizontalAdvance(text) + 12;
        if (pw > thumbRect.width() - 12) return;   // 小格让位,不压播放圆
        const QRect r = topLeft
            ? QRect(thumbRect.left() + 6, thumbRect.top() + 6, pw, ph)
            : QRect(thumbRect.right() - 6 - pw, thumbRect.bottom() - 6 - ph,
                    pw, ph);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(16, 18, 24, 184));
        p.drawRoundedRect(r, 4, 4);
        p.setPen(Qt::white);
        p.drawText(r, Qt::AlignCenter, text);
    };
    pill(janus::core::VideoThumbnailer::resolutionLabel(meta.dimensions), true);
    pill(janus::core::VideoThumbnailer::formatDuration(meta.durationMs), false);
    p.restore();
}

void ThumbnailGridView::drawVideoPlaceholder(QPainter& p,
                                             const QRect& thumbRect) {
    // 失败占位(设计 T7):暗底 + 46% 视频剪影(设计 #i-video 近似,文件夹
    // 剪影同法自绘免依赖)。
    p.save();
    p.fillRect(thumbRect, QColor(30, 33, 40));
    p.setRenderHint(QPainter::Antialiasing);
    const qreal iconEdge = thumbRect.width() * 0.4;
    const qreal s = iconEdge / 24.0;
    p.translate(thumbRect.x() + (thumbRect.width() - iconEdge) / 2.0,
                thumbRect.y() + (thumbRect.height() - iconEdge) / 2.0);
    p.scale(s, s);
    QColor c(120, 128, 140);
    p.setPen(QPen(c, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(QRectF(3, 6, 13, 12), 2, 2);
    QPainterPath cam;   // 右侧镜头楔(i-video)
    cam.moveTo(16, 10);
    cam.lineTo(21, 7.5);
    cam.lineTo(21, 16.5);
    cam.lineTo(16, 14);
    p.drawPath(cam);
    p.restore();
}

}  // namespace janus::ui
