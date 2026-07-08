#pragma once

#include <QImage>
#include <QVector>

// 片H1(F09/P26) 长图分割引擎:把一张长图按纵向切成多条全宽子图。纯逻辑、无 widget、
// 无 I/O(裁切只吃 QImage),离线可测。两种策略:等分 N 份 / 按高度上限;切点计算与
// 裁切分离,便于对话框先画分割线预览、导出时再逐条 copy。
namespace janus::longsplit {

// 一条切片的纵向范围 [y, y+h),全宽。
struct SliceRange { int y = 0; int h = 0; };

// 等分 count 份:尽量均匀,余数(height%count)分给前若干片(各多 1px),无缝覆盖 [0,height)。
// height<=0 或 count<=0 → 空;count>height → 钳到 height(每片至少 1px)。
QVector<SliceRange> equalSlices(int height, int count);

// 按高度上限 maxH:每片高 maxH,末片为余数;片数 = ceil(height/maxH)。
// height<=0 或 maxH<=0 → 空;maxH>=height → 单片整图。
QVector<SliceRange> maxHeightSlices(int height, int maxH);

// 按范围裁出全宽子图(纯 QImage::copy)。范围越界自动钳制到图内;空图或无效范围 → 空图。
QImage sliceImage(const QImage& src, const SliceRange& r);

}  // namespace janus::longsplit
