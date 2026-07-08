#include "CollageEngine.h"

#include <QPainter>
#include <QtGlobal>

#include <algorithm>

namespace janus::collage {

namespace {

int iround(double v) { return int(v + 0.5); }

QImage makeCanvas(int w, int h, const QColor& bg) {
    QImage canvas(std::max(1, w), std::max(1, h), QImage::Format_ARGB32);
    canvas.fill(bg);
    return canvas;
}

}  // namespace

QImage compose(const QVector<QImage>& imagesIn, const CollageOptions& opt) {
    QVector<QImage> imgs;
    imgs.reserve(imagesIn.size());
    for (const QImage& im : imagesIn)
        if (!im.isNull()) imgs.push_back(im);
    if (imgs.isEmpty()) return QImage();

    const int sp = std::max(0, opt.spacing);
    const int n  = int(imgs.size());

    if (opt.layout == Layout::Horizontal) {
        int H = imgs.first().height();
        for (const QImage& im : imgs) H = std::min(H, im.height());   // 公共高=最小高(只缩不放)
        QVector<int> ws;
        int totalW = 0;
        for (const QImage& im : imgs) {
            const int w = std::max(1, iround(double(im.width()) * H / im.height()));
            ws.push_back(w);
            totalW += w;
        }
        QImage canvas = makeCanvas(sp * (n + 1) + totalW, sp * 2 + H, opt.background);
        QPainter p(&canvas);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        int x = sp;
        for (int i = 0; i < n; ++i) {
            p.drawImage(QRect(x, sp, ws[i], H), imgs[i]);
            x += ws[i] + sp;
        }
        return canvas;
    }

    if (opt.layout == Layout::Vertical) {
        int W = imgs.first().width();
        for (const QImage& im : imgs) W = std::min(W, im.width());    // 公共宽=最小宽
        QVector<int> hs;
        int totalH = 0;
        for (const QImage& im : imgs) {
            const int h = std::max(1, iround(double(im.height()) * W / im.width()));
            hs.push_back(h);
            totalH += h;
        }
        QImage canvas = makeCanvas(sp * 2 + W, sp * (n + 1) + totalH, opt.background);
        QPainter p(&canvas);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        int y = sp;
        for (int i = 0; i < n; ++i) {
            p.drawImage(QRect(sp, y, W, hs[i]), imgs[i]);
            y += hs[i] + sp;
        }
        return canvas;
    }

    // Grid:列数固定,行数推出;单元取各图最大宽高,格内保比贴合居中。
    const int cols = std::max(1, opt.columns);
    const int rows = (n + cols - 1) / cols;
    int cellW = 1, cellH = 1;
    for (const QImage& im : imgs) {
        cellW = std::max(cellW, im.width());
        cellH = std::max(cellH, im.height());
    }
    QImage canvas = makeCanvas(sp * (cols + 1) + cellW * cols,
                               sp * (rows + 1) + cellH * rows, opt.background);
    QPainter p(&canvas);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    for (int i = 0; i < n; ++i) {
        const int r = i / cols;
        const int c = i % cols;
        const int cellX = sp + c * (cellW + sp);
        const int cellY = sp + r * (cellH + sp);
        QSize fit = imgs[i].size();
        fit.scale(cellW, cellH, Qt::KeepAspectRatio);
        QRect target(QPoint(0, 0), fit);
        target.moveCenter(QPoint(cellX + cellW / 2, cellY + cellH / 2));
        p.drawImage(target, imgs[i]);
    }
    return canvas;
}

}  // namespace janus::collage
