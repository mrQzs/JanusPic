#include <QCoreApplication>
#include "ThumbnailGridView.h"
#include "UiPerf.h"
#include "BrowseModel.h"
#include "janus/ui/IconRepository.h"
#include "ThumbnailLoader.h"
#include "VideoThumbQueue.h"     // F27 片3:视频缩略共享队列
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

namespace {
constexpr int kGap = 14;
constexpr int kPad = 22;
constexpr int kHeaderH = 34;
constexpr int kCaptionH = 50;   // 名称行 + cmeta 行(W×H·大小 / N 项)

bool isRawExt(const QString& ext) {
    static const QStringList kRaw{
        QStringLiteral("ARW"), QStringLiteral("CR2"), QStringLiteral("CR3"),
        QStringLiteral("NEF"), QStringLiteral("RAF"), QStringLiteral("DNG"),
        QStringLiteral("ORF"), QStringLiteral("RW2")};
    return kRaw.contains(ext);
}
}

ThumbnailGridView::ThumbnailGridView(QWidget* parent) : QAbstractScrollArea(parent) {
    if (perf::observing()) setObjectName(QStringLiteral("perfThumbnailGrid"));
    // B5-01:名称 / 次行用等宽小字,组标题 600;字体一次建好,绘制时不新建。
    m_nameFont.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"),
                            QStringLiteral("Consolas"), QStringLiteral("Microsoft YaHei UI")});
    m_nameFont.setPixelSize(11);
    m_metaFont = m_nameFont;
    m_metaFont.setPixelSize(10);
    m_badgeFont = m_metaFont;
    m_badgeFont.setWeight(QFont::DemiBold);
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

void ThumbnailGridView::paintEvent(QPaintEvent* ev) {
    // Explicit cache clears can happen without a resize or model reset. Build
    // fresh demand lazily here so a still-visible view can request pixels again.
    if (m_visibleImagePaths.isEmpty() && !m_suspended) synchronizeVisibleDemand();
    base::PerfScope scope("ui.browse.paint", perf::context(this));
    const bool observing = perf::observing();
    int visibleImages = 0, drawnImages = 0, paintedCells = 0;
    const auto painted = qScopeGuard([&] {
        if (!observing) return;
        setProperty("perfPaintCount", property("perfPaintCount").toULongLong() + 1);
        perf::counter(this, "perfPaintedCells", "ui.browse.painted_cells",
                      property("perfPaintedCells").toLongLong() + paintedCells);
        // Final ready callbacks and scroll changes schedule full updates.
        // A partial hover/metadata repaint cannot certify a new clear target.
        // QRegion::contains(QRect) means overlap, unlike QRect::contains.
        // Certify a full target only when no viewport pixel remains uncovered.
        if (QRegion(viewport()->rect()).subtracted(ev->region()).isEmpty()) {
            perf::counter(this, "perfFullPaintCount", "ui.browse.full_paint_count",
                          property("perfFullPaintCount").toLongLong() + 1);
            const bool complete = visibleImages > 0 && drawnImages == visibleImages;
            const bool previous = property("perfVisibleComplete").toBool();
            setProperty("perfVisibleComplete", complete);
            setProperty("perfVisibleImageCount", visibleImages);
            if (complete && !previous)
                base::perfInstant("ui.browse.visible_complete_paint", perf::context(this));
        }
    });
    QPainter p(viewport());
    // 调色板色一次取出,在逐单元循环中复用。
    const QColor base = palette().color(QPalette::Base);
    const QColor altBase = palette().color(QPalette::AlternateBase);
    const QColor text = palette().color(QPalette::WindowText);
    const QColor highlight = palette().color(QPalette::Highlight);   // accent.fill(选中格底弱洗)
    const QColor ring = palette().color(QPalette::Accent);           // accent.ring:悬停/选中描边
    const QColor ink = palette().color(QPalette::Link);              // accent.ink:文件夹图标、评分点
    // 复核中:尊重脏区——hover 局部失效时只重绘旧/新两格,不再整屏。
    const QRect dirty = ev->rect();
    p.fillRect(dirty, base);
    m_visibleCellRect.clear();   // 可视矩形表每帧全量重建(中5)
    if (!m_model) return;

    const int scroll = verticalScrollBar()->value();
    const int vpTop = scroll, vpBot = scroll + viewport()->height();
    // 假定 relayout() 已按当前 m_cellSize/宽度跑过(由 setCellSize/resizeEvent/rebuildFromModel 维护此不变量)。
    const int cellStride = rowPitch();

    int y = 0;
    for (int g = 0; g < m_model->groupCount(); ++g) {
        // 分组标题(B5-01):600 标题 + 等宽条数 + 其后一条发丝线。
        if (y + kHeaderH > vpTop && y < vpBot) {
            const QRect head(kPad, y - scroll, viewport()->width() - 2 * kPad, kHeaderH);
            const QString title = m_model->groupTitle(g);
            p.setFont(m_headerFont);
            p.setPen(text);
            p.drawText(head, Qt::AlignVCenter, title);
            int x = head.left() + QFontMetrics(m_headerFont).horizontalAdvance(title) + 8;
            const QString count = QString::number(m_model->itemCount(g));
            p.setFont(m_nameFont);
            p.setPen(palette().color(QPalette::PlaceholderText));
            p.drawText(QRect(x, head.top(), head.width(), head.height()), Qt::AlignVCenter, count);
            x += QFontMetrics(m_nameFont).horizontalAdvance(count) + 10;
            if (x < head.right()) {
                p.setPen(QPen(palette().color(QPalette::Mid), 1));
                p.drawLine(x, head.center().y(), head.right(), head.center().y());
            }
            p.setFont(font());
        }
        y += kHeaderH;

        const int n = m_model->itemCount(g);
        const int rows = (n + m_cols - 1) / std::max(1, m_cols);
        const int first = y < vpBot ? std::max(0, (vpTop - y) / cellStride) : rows;
        const int last = std::min(rows - 1, (vpBot - 1 - y) / cellStride);
        for (int r = first; r <= last; ++r) {
            const int rowTop = y + r * cellStride;
            if (rowTop + cellStride < vpTop || rowTop > vpBot) continue;   // 行不可见:跳过
            for (int c = 0; c < m_cols; ++c) {
                const int idx = r * m_cols + c;
                if (idx >= n) break;
                const auto& e = m_model->entryAt(g, idx);
                const int x = kPad + c * (m_cellSize + kGap);
                const QRect thumbRect(x, rowTop - scroll, m_cellSize, m_cellSize);
                const QRect cellFull(x, rowTop - scroll, m_cellSize,
                                     m_cellSize + kCaptionH);
                const bool visibleImage = observing && !e.isFolder
                    && thumbRect.intersects(viewport()->rect());
                if (visibleImage) ++visibleImages;
                // 矩形表在脏区跳过**之前**登记:局部重绘帧也保全表。
                m_visibleCellRect.insert(e.path, cellFull);
                // 单元整体(含名称区)不在脏区:跳过,文本整形也省掉。
                if (!ev->region().intersects(cellFull)) continue;
                ++paintedCells;

                const bool selected = m_selectedPaths.contains(e.path);
                // B5-01 卡片:整格(缩略 + 两行字)圆角 8;选中 = 强调弱底 + 1.5px 强调环,
                // 悬停 = 1px 次级字色环。
                const QRectF card = QRectF(cellFull).adjusted(-4, -4, 4, 2);
                if (selected || e.path == m_hoverPath) {
                    p.setRenderHint(QPainter::Antialiasing, true);
                    if (selected) {
                        QColor selection = highlight;
                        selection.setAlpha(46);
                        p.setPen(QPen(ring, 1.5));
                        p.setBrush(selection);
                    } else {
                        p.setPen(QPen(palette().color(QPalette::PlaceholderText), 1));
                        p.setBrush(Qt::NoBrush);
                    }
                    p.drawRoundedRect(card.adjusted(0.75, 0.75, -0.75, -0.75), 8, 8);
                    p.setBrush(Qt::NoBrush);
                    p.setRenderHint(QPainter::Antialiasing, false);
                }

                // 缩略图(缓存命中即画,否则占位 + 请求)
                if (!e.isFolder) {
                    const bool isVideo = e.kind == BrowseModel::Kind::Video;
                    if (const QPixmap* cached = m_cache.find(e.path)) {
                        const QPixmap& pm = *cached;
                        const QSize s = pm.size().scaled(thumbRect.size(), Qt::KeepAspectRatio);
                        const QRect dst(thumbRect.x() + (thumbRect.width() - s.width()) / 2,
                                        thumbRect.y() + (thumbRect.height() - s.height()) / 2,
                                        s.width(), s.height());
                        QPainterPath round;   // B5-01 缩略圆角 5
                        round.addRoundedRect(QRectF(dst), 5, 5);
                        p.save();
                        p.setRenderHint(QPainter::Antialiasing, true);
                        p.setClipPath(round, Qt::IntersectClip);
                        p.drawPixmap(dst, pm);
                        p.restore();
                        if (visibleImage && !pm.isNull())
                            ++drawnImages;
                        if (isVideo) drawVideoAdornments(p, thumbRect, e.path);
                    } else if (isVideo && m_videoFailed.contains(e.path)) {
                        // F27 片3:失败占位(暗底+视频剪影,§2-T7)——绘制态
                        // 而非缓存像素,随源切换清。
                        drawVideoPlaceholder(p, thumbRect);
                        drawVideoAdornments(p, thumbRect, e.path);
                    } else {
                        p.fillRect(thumbRect, altBase);
                        if (isVideo && !m_suspended) {
                            // F27:请求分流——视频走进程级共享队列(T5,
                            // 尺寸固定 256,消费方降采样)。
                            VideoThumbQueue::instance()->request(e.path);
                            drawVideoAdornments(p, thumbRect, e.path);
                        } else if (!isVideo && m_loader && !m_suspended
                                   && m_visibleImagePaths.contains(e.path)) {
                            m_requested.insert(e.path);
                            m_loader->request(e.path, m_cellSize);   // 仅可视单元请求
                        }
                    }
                } else {
                    // S-BROWSE 片3(设计 .cell.folder):sunken 底 + 46% 青
                    // 文件夹剪影(sw1.4,自绘 24 单位 path,免 IconRepository
                    // 依赖=免直编目标扩链)+ 右下「N 项」计数药丸。
                    p.fillRect(thumbRect, altBase);
                    const qreal iconEdge = thumbRect.width() * 0.46;
                    const qreal fscale = iconEdge / 24.0;
                    QColor fcolor = ink;
                    fcolor.setAlpha(230);
                    p.save();
                    p.setRenderHint(QPainter::Antialiasing);
                    p.translate(
                        thumbRect.x() + (thumbRect.width() - iconEdge) / 2.0,
                        thumbRect.y() + (thumbRect.height() - iconEdge) / 2.0);
                    p.scale(fscale, fscale);
                    QPainterPath fp;   // 设计 #i-folder 折角剪影近似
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
                    p.setPen(QPen(fcolor, 1.4, Qt::SolidLine, Qt::RoundCap,
                                  Qt::RoundJoin));
                    p.setBrush(Qt::NoBrush);
                    p.drawPath(fp);
                    p.restore();
                    // 计数药丸(设计 .fcount:right 8 bottom 7,raised 底
                    // hairline 边 faint 字)。
                    QString cnt = qtTrId("%1 项").arg(e.childCount);
                    const QFontMetrics pfm = p.fontMetrics();
                    const int ph = pfm.height() + 2;
                    // 复核低:120px 小格/大字体下药丸钳到缩略区留边内,
                    // 超宽文本省略,不压剪影不越格。
                    const int maxPw = thumbRect.width() - 16;
                    int pw = pfm.horizontalAdvance(cnt) + 14;
                    if (pw > maxPw) {
                        cnt = pfm.elidedText(cnt, Qt::ElideRight, maxPw - 14);
                        // 终轮低3:钳制最后做——qMax 在外侧曾令极端大
                        // 字体(ph>maxPw)再次突破上限。
                        pw = qMin(maxPw, qMax(ph,
                                              pfm.horizontalAdvance(cnt) + 14));
                    }
                    const QRect pill(thumbRect.right() - 8 - pw,
                                     thumbRect.bottom() - 7 - ph, pw, ph);
                    p.setRenderHint(QPainter::Antialiasing);
                    p.setPen(QPen(palette().color(QPalette::Mid), 1));
                    p.setBrush(base);
                    p.drawRoundedRect(pill, ph / 2.0, ph / 2.0);
                    p.setPen(palette().color(QPalette::PlaceholderText));
                    p.drawText(pill, Qt::AlignCenter, cnt);
                    p.setBrush(Qt::NoBrush);
                    p.setRenderHint(QPainter::Antialiasing, false);
                }
                // 键盘焦点格:选中卡片里再给缩略图一圈细环,方向键移动时看得出落点。
                if (selected && e.path == m_focusPath && m_selectedPaths.size() > 1) {
                    p.setPen(QPen(ring, 1));
                    p.drawRect(thumbRect.adjusted(0, 0, -1, -1));
                }
                // 徽标(设计 badge):RAW/GIF 左上角小签。
                const bool raw = !e.isFolder && isRawExt(e.ext);
                const bool gif = !e.isFolder && e.ext == QStringLiteral("GIF");
                if (raw || gif) {
                    const QString tag = raw ? QStringLiteral("RAW")
                                            : QStringLiteral("GIF");
                    const QFontMetrics fm(m_badgeFont);
                    // B5-01:徽标在左上角,深底白字。
                    const int bh = fm.height() + 2;
                    const QRect badge(thumbRect.left() + 7, thumbRect.top() + 7,
                                      fm.horizontalAdvance(tag) + 10, bh);
                    p.setRenderHint(QPainter::Antialiasing, true);
                    p.setPen(Qt::NoPen);
                    p.setBrush(QColor(18, 20, 23, 204));
                    p.drawRoundedRect(badge, 4, 4);
                    p.setFont(m_badgeFont);
                    p.setPen(QColor(0xF2, 0xF2, 0xF4));
                    p.drawText(badge, Qt::AlignCenter, tag);
                    p.setFont(font());
                    p.setBrush(Qt::NoBrush);
                    p.setRenderHint(QPainter::Antialiasing, false);
                }
                // B1 star 收藏角标(设计 badge star):右上角实心星,
                // 底板压暗保证任意图上可读。尺寸随字高派生(自适应铁律)。
                if (!e.isFolder && m_starred.contains(e.path)) {
                    const int starPx = p.fontMetrics().height() + 2;
                    if (m_starBadge.isNull()
                        || m_starBadge.deviceIndependentSize().toSize().width()
                               != starPx) {
                        m_starBadge = IconRepository::pixmap(
                            QStringLiteral("favorite-on"),
                            QColor(0xf6, 0xb7, 0x3c), starPx);
                    }
                    // B5-01:星直接贴右上角,不再垫圆底。
                    p.drawPixmap(thumbRect.right() - 7 - starPx + 1, thumbRect.top() + 7, m_starBadge);
                }
                // 片4 评分圆点(设计 .rating:左下 5 点,gap 2,on=accent 青,
                // off 白 55%;与 RAW/GIF 徽标同角,共存时上移让位)。
                const int rating =
                    e.isFolder ? 0 : qBound(0, m_ratings.value(e.path, 0), 5);
                if (rating > 0) {
                    // 色/尺寸每帧常量,单元循环外不可得(fontH 依赖 painter),
                    // 就地 static 化 off 色即可(Codex 片4低级项微优化)。
                    static const QColor kDotOff(255, 255, 255, 140);
                    const int fontH = p.fontMetrics().height();
                    const int dotPx = qMax(3, fontH / 4);
                    const int gap = 2;
                    Q_UNUSED(fontH);
                    const int dy = thumbRect.bottom() - 7 - dotPx;   // 徽标已移到左上,不再让位
                    int dx = thumbRect.left() + 7;
                    p.setPen(Qt::NoPen);
                    for (int i = 0; i < 5; ++i) {
                        p.setBrush(i < rating ? ink : kDotOff);
                        p.drawEllipse(QRect(dx, dy, dotPx, dotPx));
                        dx += dotPx + gap;
                    }
                    p.setBrush(Qt::NoBrush);
                }
                // 名称(B5-01):等宽 11px 左对齐,过长中间省略;+4 为名称区顶部内边距。
                p.setFont(m_nameFont);
                p.setPen(text);
                p.drawText(QRect(x, thumbRect.bottom() + 4, m_cellSize,
                                 kCaptionH / 2 - 2),
                           Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                           QFontMetrics(m_nameFont).elidedText(e.name, Qt::ElideMiddle, m_cellSize));
                // cmeta 行(设计):图片 W×H · 大小;文件夹 N 项。
                QString meta;
                if (e.isFolder) {
                    meta = qtTrId("文件夹");   // 片3:计数迁右下药丸(设计)
                } else {
                    if (e.pixelSize.isValid())
                        meta = QStringLiteral("%1×%2 · %3")
                                   .arg(e.pixelSize.width())
                                   .arg(e.pixelSize.height())
                                   .arg(QLocale().formattedDataSize(e.bytes, 1));
                    else
                        meta = QLocale().formattedDataSize(e.bytes, 1);
                }
                p.setFont(m_metaFont);
                p.setPen(palette().color(QPalette::PlaceholderText));
                p.drawText(QRect(x, thumbRect.bottom() + kCaptionH / 2 + 2,
                                 m_cellSize, kCaptionH / 2 - 4),
                           Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                           QFontMetrics(m_metaFont).elidedText(meta, Qt::ElideRight, m_cellSize));
                p.setFont(font());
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
