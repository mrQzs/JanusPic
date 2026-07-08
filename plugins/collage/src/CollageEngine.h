#pragma once

#include <QColor>
#include <QImage>
#include <QVector>

// 片I1(F10/P27) 图片拼接引擎:把多张图按横向/纵向/网格用 QPainter 合成一张。纯逻辑、无 widget、
// 无 I/O(只吃 QImage),离线可测。间距(图间+外边距)与底色可调。
// 尺寸口径:横向统一到公共高度(取各图最小高,只缩不放)、纵向统一到公共宽度(最小宽);
// 网格单元取各图最大宽高,每格内图按保比贴合居中(以对齐九宫格,允许放大填格)。
namespace janus::collage {

enum class Layout { Horizontal, Vertical, Grid };

// 画布单边硬上限(px):合成尺寸(64 位算)超此即判失控 → compose 返回空图。
// 既防 int 溢出 UB,也防失控大分配把负溢出伪装成 1px 画布静默裁剪。
inline constexpr int kMaxCanvasDim = 200000;

struct CollageOptions {
    Layout layout     = Layout::Horizontal;
    int    spacing    = 8;              // 图间与外边距(px),<0 视作 0
    QColor background = Qt::white;      // 缝隙/外边/网格留白底色(可带 alpha)
    int    columns    = 2;             // 仅 Grid:列数(行数由图片数推出),<1 视作 1
};

// 合成拼接图(ARGB32)。忽略空图;全为空/列表空 → 空图。
QImage compose(const QVector<QImage>& images, const CollageOptions& opt);

}  // namespace janus::collage
