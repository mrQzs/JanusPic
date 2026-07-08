#pragma once

#include <QColor>
#include <QSizeF>
#include <QString>
#include <QStringList>

namespace janus::imagetopdf {

// F07 图片转 PDF 的渲染核心（纯逻辑，仅依赖 Qt Gui：QPdfWriter/QPainter/
// QImageReader）。每张图占一页，按 PageSpec 决定页面尺寸/方向/边距/缩放。
struct PageSpec {
    // 页面尺寸：固定纸张，或每页贴合各自图片（扫描件常用，无留白）。
    enum class Paper { A4, A3, A5, Letter, Legal, FitImage };
    // 方向：Auto = 按图片长宽自动选纵/横（FitImage 下忽略，页随图）。
    enum class Orientation { Portrait, Landscape, Auto };
    // 图像在可打印区内的缩放：适应（留白）/ 铺满（裁切）/ 拉伸（变形）。
    enum class Fit { Contain, Cover, Stretch };

    Paper       paper       = Paper::A4;
    Orientation orientation = Orientation::Auto;
    Fit         fit         = Fit::Contain;
    double      marginMm    = 10.0;      // 四边统一边距（FitImage 也生效）
    int         dpi         = 300;       // 渲染分辨率 & FitImage 像素→物理换算
    QColor      background  = Qt::white; // 页面底色（留白/透明图区域）
};

// 命名纸张的 mm 尺寸（纵向，w < h）；FitImage 无固定尺寸返回空 QSizeF()。
QSizeF paperSizeMm(PageSpec::Paper paper);

// 按 spec 把 imagePaths 每图一页写成 PDF。
// 返回成功渲染的页数（跳过无法解码的图）；无法打开输出文件返回 -1；
// 有效图为 0（空列表或全部解码失败）不产出文件、返回 0。
int buildPdf(const QStringList& imagePaths, const PageSpec& spec,
             const QString& outputPath);

}  // namespace janus::imagetopdf
