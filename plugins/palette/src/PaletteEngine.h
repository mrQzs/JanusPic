#pragma once

#include <QColor>
#include <QImage>
#include <QVector>

// 片G2(F05/P29) 调色板/色卡提取引擎。从图片提取 k 个主色(按占比降序)并渲染色卡。
// 主路径 OpenCV K-Means 聚类;无 OpenCV(Debug 门控)降级到粗量化直方图取主色——
// 功能不缺席,仅质量降。纯逻辑,可单测。
namespace palette {

struct Swatch {
    QColor color;        // 主色
    double proportion;   // 占比 [0,1]
};

// 提取至多 k 个主色(空簇过滤,故返回数 ≤ k);按占比降序。src 空 / k<1 返回空。
QVector<Swatch> extract(const QImage& src, int k);

// 渲染色卡:每主色一条横带,带内标 HEX + 占比%(对比色文字)。空/宽<16 返回空图。
QImage renderCard(const QVector<Swatch>& swatches, int width);

// 本构建是否走 OpenCV K-Means(否则直方图降级)。
bool usesKmeans() noexcept;

}  // namespace palette
