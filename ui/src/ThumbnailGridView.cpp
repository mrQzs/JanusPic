#include "ThumbnailGridView.h"

#include "BrowseModel.h"

#include <QResizeEvent>
#include <QScrollBar>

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
}

void ThumbnailGridView::setLoader(ThumbnailLoader* loader) { m_loader = loader; }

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

// paint / thumbnails / interaction — later tasks
void ThumbnailGridView::paintEvent(QPaintEvent*) {}
void ThumbnailGridView::mousePressEvent(QMouseEvent*) {}
void ThumbnailGridView::mouseDoubleClickEvent(QMouseEvent*) {}
void ThumbnailGridView::keyPressEvent(QKeyEvent*) {}

}  // namespace janus::ui
