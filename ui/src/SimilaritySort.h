#pragma once

#include <QImage>
#include <QVector>

namespace janus::ui {

// C2 对比选片「排序:相似」的纯函数件:dHash 感知哈希 + 汉明距离 +
// 贪心最近邻排序。纯 Qt 实现,无 OpenCV 依赖;全部可单测。

// 9×8 灰度差分哈希(64-bit)。空图返回 0。
quint64 dHash64(const QImage& image);

// 汉明距离(0..64)。
int hammingDistance(quint64 a, quint64 b);

// 贪心最近邻排序:从 anchorIndex(越界钳 0)起,每步挑与当前哈希距离
// 最小的未用元素。返回原下标的新顺序(相似图聚拢相邻,锚点居首——
// 用户正在看的那张保持第一);O(n²) 汉明,千张毫秒级。
QVector<int> greedyOrderBySimilarity(const QVector<quint64>& hashes,
                                     int anchorIndex = 0);

}  // namespace janus::ui
