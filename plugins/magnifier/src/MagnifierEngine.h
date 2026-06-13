#pragma once

#include <QImage>
#include <QPoint>

// P21 全屏放大镜渲染：以源图某点为中心，按倍率逆向采样出放大补丁。
// 纯函数（逐输出像素反算源坐标，最近邻采样）。圆形状裁掉外切角（透明）。
namespace magnifier {

enum class Shape { Circle, Square };

// 渲染 outSize×outSize 的放大补丁：输出中心对应 src 的 center 像素，按 zoom 放大。
// 越界输出像素透明；Circle 形状内切圆外亦透明。
// src 为空 / zoom<1 / outSize<1 返回空图。
QImage renderPatch(const QImage& src, const QPoint& center, double zoom,
                   int outSize, Shape shape);

}  // namespace magnifier
