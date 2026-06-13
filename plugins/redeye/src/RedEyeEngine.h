#pragma once

#include <QImage>
#include <QPoint>

// P20 红眼消除引擎：在以点击点为中心的圆形区域内，按 HSV 检测红色像素并去饱和
// 压暗（保留瞳孔自然暗部）。纯函数（纯 Qt）。
namespace redeye {

// 对 src 的 (center, radius) 圆形区域做红眼修正：命中"红且够亮够饱和"的像素，
// 把红色通道压到绿蓝的灰度级（强度 strength∈[0,1] 控制压制程度）。
// src 为空或 radius<1 返回 src 拷贝；alpha 保持。
QImage correct(const QImage& src, const QPoint& center, int radius, double strength);

// 判定单个像素是否为"红眼红"（HSV：红相 + 高饱和 + 中高明度）。供测试与调参。
bool isRedEyePixel(int r, int g, int b);

}  // namespace redeye
