#include "ThumbnailGridView.h"

#include "BrowseModel.h"
#include "ThumbnailLoader.h"

#include <QPainter>
#include <QResizeEvent>
#include <QScrollBar>
#include <QtMath>

#include <algorithm>

namespace janus::ui {

namespace {
constexpr int kGap = 14;
constexpr int kPad = 22;
constexpr int kHeaderH = 34;
constexpr int kCaptionH = 34;
}

ThumbnailGridView::ThumbnailGridView(QWidget* parent) : QAbstractScrollArea(parent) {
    verticalScrollBar()->setSingleStep(24);
    connect(verticalScrollBar(), &QScrollBar::valueChanged, viewport(),
            QOverload<>::of(&QWidget::update));
}

void ThumbnailGridView::setLoader(ThumbnailLoader* loader) {
    if (m_loader == loader) return;
    m_loader = loader;
    if (m_loader)
        connect(m_loader, &ThumbnailLoader::ready, this,
                [this](const QString& path, const QImage& img) {
                    if (!m_model) return;
                    m_cache.insert(path, QPixmap::fromImage(img));
                    viewport()->update();   // 重绘(迟到结果,仍可见则刷新)
                });
}

void ThumbnailGridView::setModel(BrowseModel* model) {
    if (m_model == model) return;
    if (m_model) m_model->disconnect(this);
    m_model = model;
    if (m_model)
        connect(m_model, &BrowseModel::reset, this, &ThumbnailGridView::rebuildFromModel);
    rebuildFromModel();
}

void ThumbnailGridView::setCellSize(int px) {
    px = std::clamp(px, 120, 248);
    if (px == m_cellSize) return;
    m_cellSize = px;
    relayout();
    viewport()->update();
}

void ThumbnailGridView::relayout() {
    const int avail = viewport()->width() - 2 * kPad;
    const int cellStride = m_cellSize + kGap;
    m_cols = std::max(1, (avail + kGap) / cellStride);

    int h = 0;
    if (m_model) {
        for (int g = 0; g < m_model->groupCount(); ++g) {
            const int n = m_model->itemCount(g);
            const int rows = (n + m_cols - 1) / std::max(1, m_cols);
            h += kHeaderH + rows * (m_cellSize + kCaptionH + kGap);
        }
    }
    m_contentH = h;
    verticalScrollBar()->setRange(0, std::max(0, m_contentH - viewport()->height()));
    verticalScrollBar()->setPageStep(viewport()->height());
}

void ThumbnailGridView::rebuildFromModel() {
    m_cache.clear();
    ++m_generation;
    relayout();
    viewport()->update();
}

void ThumbnailGridView::resizeEvent(QResizeEvent* e) {
    QAbstractScrollArea::resizeEvent(e);
    relayout();
}

void ThumbnailGridView::paintEvent(QPaintEvent*) {
    QPainter p(viewport());
    p.fillRect(viewport()->rect(), palette().base());
    if (!m_model) return;

    const int scroll = verticalScrollBar()->value();
    const int vpTop = scroll, vpBot = scroll + viewport()->height();
    const int cellStride = m_cellSize + kCaptionH + kGap;

    int y = 0;
    for (int g = 0; g < m_model->groupCount(); ++g) {
        // 分组标题
        if (y + kHeaderH > vpTop && y < vpBot) {
            p.setPen(palette().color(QPalette::WindowText));
            p.drawText(QRect(kPad, y - scroll, viewport()->width() - 2 * kPad, kHeaderH),
                       Qt::AlignVCenter, m_model->groupTitle(g));
        }
        y += kHeaderH;

        const int n = m_model->itemCount(g);
        const int rows = (n + m_cols - 1) / std::max(1, m_cols);
        for (int r = 0; r < rows; ++r) {
            const int rowTop = y + r * cellStride;
            if (rowTop + cellStride < vpTop || rowTop > vpBot) continue;   // 行不可见:跳过
            for (int c = 0; c < m_cols; ++c) {
                const int idx = r * m_cols + c;
                if (idx >= n) break;
                const auto& e = m_model->entryAt(g, idx);
                const int x = kPad + c * (m_cellSize + kGap);
                const QRect thumbRect(x, rowTop - scroll, m_cellSize, m_cellSize);

                // 缩略图(缓存命中即画,否则占位 + 请求)
                if (!e.isFolder) {
                    auto it = m_cache.constFind(e.path);
                    if (it != m_cache.constEnd()) {
                        const QPixmap& pm = it.value();
                        const QSize s = pm.size().scaled(thumbRect.size(), Qt::KeepAspectRatio);
                        const QRect dst(thumbRect.x() + (thumbRect.width() - s.width()) / 2,
                                        thumbRect.y() + (thumbRect.height() - s.height()) / 2,
                                        s.width(), s.height());
                        p.drawPixmap(dst, pm);
                    } else {
                        p.fillRect(thumbRect, palette().alternateBase());
                        if (m_loader) m_loader->request(e.path, m_cellSize);   // 仅可视单元请求
                    }
                } else {
                    p.fillRect(thumbRect, palette().alternateBase());
                    p.drawText(thumbRect, Qt::AlignCenter, QStringLiteral("📁"));
                }
                // 选中描边
                if (e.path == m_focusPath) {
                    p.setPen(QPen(palette().color(QPalette::Highlight), 2));
                    p.drawRect(thumbRect.adjusted(1, 1, -1, -1));
                }
                // 名称
                p.setPen(palette().color(QPalette::WindowText));
                p.drawText(QRect(x, thumbRect.bottom() + 4, m_cellSize, kCaptionH - 4),
                           Qt::AlignHCenter | Qt::TextSingleLine, e.name);
            }
        }
        y += rows * cellStride;
    }
}

void ThumbnailGridView::mousePressEvent(QMouseEvent*) {}
void ThumbnailGridView::mouseDoubleClickEvent(QMouseEvent*) {}
void ThumbnailGridView::keyPressEvent(QKeyEvent*) {}

}  // namespace janus::ui
