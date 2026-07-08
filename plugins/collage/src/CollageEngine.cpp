#include "CollageEngine.h"

#include <QPainter>
#include <QtGlobal>

#include <algorithm>

namespace janus::collage {

namespace {

int iround(double v) { return int(v + 0.5); }

// 尺寸以 64 位传入:>kMaxCanvasDim 或 ≤0 或分配失败 → 空图(调用方据此判失败,勿在其上绘制)。
QImage makeCanvas(qint64 w, qint64 h, const QColor& bg) {
    if (w <= 0 || h <= 0 || w > kMaxCanvasDim || h > kMaxCanvasDim) return QImage();
    QImage canvas(int(w), int(h), QImage::Format_ARGB32);
    if (canvas.isNull()) return QImage();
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
        qint64 totalW = 0;                        // 64 位累加防 int 溢出(大量/超宽图)
        for (const QImage& im : imgs) {
            const int w = std::max(1, iround(double(im.width()) * H / im.height()));
            ws.push_back(w);
            totalW += w;
        }
        QImage canvas = makeCanvas(qint64(sp) * (n + 1) + totalW, qint64(sp) * 2 + H,
                                   opt.background);
        if (canvas.isNull()) return QImage();     // 尺寸失控 → 失败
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
        qint64 totalH = 0;                        // 64 位累加防 int 溢出
        for (const QImage& im : imgs) {
            const int h = std::max(1, iround(double(im.height()) * W / im.width()));
            hs.push_back(h);
            totalH += h;
        }
        QImage canvas = makeCanvas(qint64(sp) * 2 + W, qint64(sp) * (n + 1) + totalH,
                                   opt.background);
        if (canvas.isNull()) return QImage();
        QPainter p(&canvas);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        int y = sp;
        for (int i = 0; i < n; ++i) {
            p.drawImage(QRect(sp, y, W, hs[i]), imgs[i]);
            y += hs[i] + sp;
        }
        return canvas;
    }

    // Grid:列数钳到 [1,n](上限 n 防 rows 计算溢出且免尾部空列),行数推出;
    // 单元取各图最大宽高,格内保比贴合居中。
    const int cols = std::clamp(opt.columns, 1, n);
    const int rows = (n + cols - 1) / cols;
    int cellW = 1, cellH = 1;
    for (const QImage& im : imgs) {
        cellW = std::max(cellW, im.width());
        cellH = std::max(cellH, im.height());
    }
    QImage canvas = makeCanvas(qint64(sp) * (cols + 1) + qint64(cellW) * cols,
                               qint64(sp) * (rows + 1) + qint64(cellH) * rows, opt.background);
    if (canvas.isNull()) return QImage();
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
