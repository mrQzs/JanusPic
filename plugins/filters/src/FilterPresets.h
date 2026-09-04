#pragma once

#include <QImage>
#include <QString>
#include <QStringList>

// P19 内置滤镜预设：以过程化 3D LUT（.cube 文本，size 17）表达，复用 Lut3D
// 解析/三线性插值路径。设计稿 22 款具名风格（filters.js CSS 配方转录，
// 统一按 grayscale→sepia→hueRotate→saturate→contrast→brightness 顺序
// 近似）+ 兼容旧 6 款（黑白/棕褐/暖色/冷色/高对比/反相，批处理与既有
// 调用按名可达）。tone 空间渐变叠加记遗留（LUT 无法表达空间性）。
namespace filters {

// 全部内置预设名（稳定顺序：设计 22 款在前，兼容 6 款殿后）。
QStringList builtinPresetNames();

// 收藏等持久化场景使用不随语言变化的 key。读取时同时兼容旧版
// 保存的中文/英文显示名，避免切换语言后收藏丢失。非内置名原样返回。
QString presetStorageKey(const QString& displayName);
QString presetNameFromStorage(const QString& storedName);

// 生成指定预设的 .cube 文本；未知名返回空串。
QString buildPresetCube(const QString& name);

// ---- P19 滤镜库元数据（设计稿分类/副标/LUT 徽标） ----
// 分类：经典 / 胶片 / 黑白 / 电影 / LUT；兼容旧款归"经典"。未知名返回空。
QString lookCategory(const QString& name);
// 副标关键词（如 "高对比 · 冷青"）；无则空。
QString lookKeyword(const QString& name);
// 是否 LUT 款（列表 ◆ 徽标）。
bool    lookIsLut(const QString& name);
// 全部分类（含"全部"，UI 段选顺序）。
QStringList lookCategories();

// ---- 颗粒 / 暗角（应用阶段空间效果，0..100；0 为关） ----
// 颗粒用坐标哈希确定性噪声（可测、无全局随机依赖）；暗角为径向压暗。
QImage applyGrainVignette(const QImage& src, int grain, int vignette);

}  // namespace filters
