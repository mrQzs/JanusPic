#pragma once

#include <QImage>

#include <array>
#include <cstdint>

// P13 切片 3：分通道直方图。256 级 R/G/B + Rec.601 亮度计数，纯函数。
namespace color_adjust {

struct Histogram {
    std::array<uint32_t, 256> r{};
    std::array<uint32_t, 256> g{};
    std::array<uint32_t, 256> b{};
    std::array<uint32_t, 256> luma{};
    uint32_t total = 0;   // 计入的像素数（= w·h）

    // R/G/B 三通道所有 bin 的最大计数，供显示按比例归一化；空图返回 0。
    uint32_t peak() const noexcept;
};

// 统计直方图；空图返回全零（total=0）。忽略 alpha（按不透明像素计）。
Histogram computeHistogram(const QImage& src);

}  // namespace color_adjust
