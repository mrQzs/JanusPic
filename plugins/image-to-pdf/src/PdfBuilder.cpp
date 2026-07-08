#include "PdfBuilder.h"

#include <QImage>
#include <QImageReader>
#include <QMarginsF>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>

#include <algorithm>

namespace janus::imagetopdf {

namespace {

using Paper = PageSpec::Paper;
using Orientation = PageSpec::Orientation;
using Fit = PageSpec::Fit;

constexpr int    kMinDpi      = 72;      // 渲染分辨率合理下限
constexpr int    kMaxDpi      = 2400;    // 上限：防超大 px 画布爆内存
constexpr double kMaxPaperMm  = 5000.0;  // PDF 页面 ~200 inch 上限保护

// 图像按 fit 策略塞入 area（px 坐标），返回目标绘制矩形（Cover 可溢出，
// 由调用方裁剪）。area 或图为空返回空矩形。
QRectF fitInto(QSizeF imgSize, const QRectF& area, Fit fit) {
    if (imgSize.isEmpty() || area.isEmpty()) return {};
    if (fit == Fit::Stretch) return area;
    const Qt::AspectRatioMode mode = fit == Fit::Cover
        ? Qt::KeepAspectRatioByExpanding : Qt::KeepAspectRatio;
    QSizeF scaled = imgSize.scaled(area.size(), mode);
    QRectF r(QPointF(0, 0), scaled);
    r.moveCenter(area.center());
    return r;
}

// 决定某张图对应页面的 QPageLayout（边距置 0，绘制时自管，坐标原点即页
// 左上，避免 QPdfWriter 边距坐标歧义）。
QPageLayout layoutFor(const QImage& img, const PageSpec& spec) {
    QSizeF mm;
    if (spec.paper == Paper::FitImage) {
        const double d = spec.dpi > 0 ? spec.dpi : 300;   // 调用方已钳 dpi
        mm = QSizeF(img.width() * 25.4 / d, img.height() * 25.4 / d);
        // 钳到 [1, kMaxPaperMm]：极小图兜底 0 尺寸页，极大图/低 dpi 兜底
        // 超限页面尺寸（Codex 复核）。
        mm.setWidth(std::clamp(mm.width(), 1.0, kMaxPaperMm));
        mm.setHeight(std::clamp(mm.height(), 1.0, kMaxPaperMm));
    } else {
        mm = paperSizeMm(spec.paper);           // 纵向 w < h
        bool landscape = false;
        switch (spec.orientation) {
        case Orientation::Portrait:  landscape = false; break;
        case Orientation::Landscape: landscape = true;  break;
        case Orientation::Auto:      landscape = img.width() > img.height(); break;
        }
        if (landscape) mm = QSizeF(mm.height(), mm.width());
    }
    QPageSize ps(mm, QPageSize::Millimeter, QString(), QPageSize::ExactMatch);
    return QPageLayout(ps, QPageLayout::Portrait,   // 尺寸已含方向
                       QMarginsF(0, 0, 0, 0), QPageLayout::Millimeter);
}

// 把一张图绘制到当前页（writer 的 pageLayout 已设好）。
void drawPage(QPainter& p, QPdfWriter& writer, const QImage& img,
              const PageSpec& spec) {
    const int res = writer.resolution();
    const QRectF pagePx = writer.pageLayout().fullRectPixels(res);
    p.fillRect(pagePx, spec.background);

    // maxInset 先取 max(0, …)：页面像素 < 2 时上界会变负，直接 std::clamp
    // 会违反 lo<=hi 前置条件（UB）。Codex 复核。
    const double minDim = std::min(pagePx.width(), pagePx.height());
    const double maxInset = std::max(0.0, minDim / 2.0 - 1.0);
    const double mPx = std::clamp(spec.marginMm / 25.4 * res, 0.0, maxInset);
    const QRectF printablePx = pagePx.adjusted(mPx, mPx, -mPx, -mPx);

    const QRectF target = fitInto(QSizeF(img.size()), printablePx, spec.fit);
    if (target.isEmpty()) return;   // 边距吃满页面：留空白页

    p.save();
    if (spec.fit == Fit::Cover) p.setClipRect(printablePx);   // 铺满裁切溢出
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.drawImage(target, img);
    p.restore();
}

}  // namespace

QSizeF paperSizeMm(PageSpec::Paper paper) {
    switch (paper) {
    case Paper::A4:     return {210.0, 297.0};
    case Paper::A3:     return {297.0, 420.0};
    case Paper::A5:     return {148.0, 210.0};
    case Paper::Letter: return {215.9, 279.4};
    case Paper::Legal:  return {215.9, 355.6};
    case Paper::FitImage: return {};
    }
    return {210.0, 297.0};
}

int buildPdf(const QStringList& imagePaths, const PageSpec& spec,
             const QString& outputPath) {
    // 钳 dpi 到合理区间，统一喂给渲染/换算（防超大画布爆内存、超限页面）。
    PageSpec s = spec;
    s.dpi = std::clamp(spec.dpi > 0 ? spec.dpi : 300, kMinDpi, kMaxDpi);

    QPdfWriter writer(outputPath);
    writer.setResolution(s.dpi);
    writer.setCreator(QStringLiteral("JanusPic"));

    QPainter painter;
    int rendered = 0;
    for (const QString& path : imagePaths) {
        QImageReader reader(path);
        reader.setAutoTransform(true);          // 按 EXIF 朝向
        // 超大图由 QImageReader 默认 allocationLimit(Qt6 ~256MB)兜底：
        // 超限 read() 返回空图，落入下面的跳过分支，不会 OOM。
        const QImage img = reader.read();
        if (img.isNull()) continue;             // 跳过无法解码/超限的图

        const QPageLayout layout = layoutFor(img, s);
        if (rendered == 0) {
            writer.setPageLayout(layout);
            if (!painter.begin(&writer)) return -1;   // 输出无法打开
        } else {
            writer.setPageLayout(layout);       // 下一页尺寸（可逐页不同）
            if (!writer.newPage()) {            // 新页失败（如磁盘满）
                painter.end();
                return -1;
            }
        }
        drawPage(painter, writer, img, s);
        ++rendered;
    }
    if (rendered > 0) painter.end();
    return rendered;                            // 0 = 无有效图，未产出文件
}

}  // namespace janus::imagetopdf
