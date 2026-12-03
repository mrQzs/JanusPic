#pragma once

#include "janus/plugin/IWatermarkService.h"

#include <QImage>

// P16 水印引擎：文字 / 图片两种水印源，九宫格定位 + 偏移、不透明度、平铺。
// 纯函数（QPainter 合成），可被批处理经 IWatermarkService 复用。
namespace watermark {

using Anchor = janus::plugin::IWatermarkService::Anchor;
using Placement = janus::plugin::IWatermarkService::Placement;
using TextStyle = janus::plugin::IWatermarkService::TextSpec;

// 把 mark 合成到 base，返回新图；base 或 mark 为空返回 base 的拷贝。
QImage applyImageWatermark(const QImage& base, const QImage& mark, const Placement& p);

// 把文字渲染为水印合成到 base；base 为空或 text 为空返回 base 的拷贝。
QImage applyTextWatermark(const QImage& base, const TextStyle& style, const Placement& p);

}  // namespace watermark
