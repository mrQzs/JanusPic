#pragma once

#include <QString>
#include <QStringList>

// P19 内置滤镜预设：以过程化 3D LUT（.cube 文本，size 17）表达，复用 Lut3D
// 解析/三线性插值路径。黑白/棕褐/暖色/冷色/高对比/反相。
namespace filters {

// 全部内置预设名（稳定顺序）。
QStringList builtinPresetNames();

// 生成指定预设的 .cube 文本；未知名返回空串。
QString buildPresetCube(const QString& name);

}  // namespace filters
