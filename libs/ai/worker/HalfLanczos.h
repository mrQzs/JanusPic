#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace janus::ai::detail {

inline std::array<float, 8> halfLanczosWeights() {
    constexpr double pi = 3.14159265358979323846;
    std::array<float, 8> weights{};
    double sum = 0;
    for (int i = 0; i < 8; ++i) {
        const double distance = 3.5 - i;
        const double value = std::sin(pi * distance) / (pi * distance)
            * std::sin(pi * distance / 4) / (pi * distance / 4);
        weights[i] = static_cast<float>(value);
        sum += value;
    }
    for (float& weight : weights) weight = static_cast<float>(weight / sum);
    return weights;
}

// Same separable 2:1, eight-tap filter and floating-point accumulation order as
// the full horizontal intermediate. Only the rows needed by the current output
// footprint are retained. Coordinates remain relative to the complete context
// tile, including clamping at its boundary, before cropping the requested core.
// The caller validates dimensions/finite input and quantizes the returned RGBA.
template<class Read, class Store>
void halfLanczosRegion(int width, int height, int left, int top,
                       int outputWidth, int outputHeight, Read read, Store store) {
    using Pixel = std::array<float, 4>;
    const auto weights = halfLanczosWeights();
    const int halfWidth = width / 2;
    std::vector<Pixel> horizontal(static_cast<size_t>(halfWidth) * 8);
    std::vector<Pixel> row(static_cast<size_t>(width));
    std::array<int, 8> rowIds;
    rowIds.fill(-1);
    for (int y = 0; y < outputHeight; ++y) {
        std::array<const Pixel*, 8> rows{};
        for (int tap = 0; tap < 8; ++tap) {
            const int iy = std::clamp((top + y) * 2 - 3 + tap, 0, height - 1);
            const int slot = iy % 8;
            Pixel* filtered = horizontal.data() + static_cast<size_t>(slot) * halfWidth;
            if (rowIds[slot] != iy) {
                for (int x = 0; x < width; ++x) {
                    row[x] = read(x, iy);
                    for (int c = 0; c < 3; ++c) row[x][c] *= row[x][3];
                }
                // Discarded horizontal context never contributes to a core pixel.
                for (int x = left; x < left + outputWidth; ++x) {
                    Pixel value{};
                    for (int k = 0; k < 8; ++k) {
                        const auto& sample = row[std::clamp(x * 2 - 3 + k, 0, width - 1)];
                        for (int c = 0; c < 4; ++c) value[c] += sample[c] * weights[k];
                    }
                    filtered[x] = value;
                }
                rowIds[slot] = iy;
            }
            rows[tap] = filtered;
        }
        for (int x = 0; x < outputWidth; ++x) {
            Pixel value{};
            for (int tap = 0; tap < 8; ++tap) {
                const auto& sample = rows[tap][left + x];
                for (int c = 0; c < 4; ++c) value[c] += sample[c] * weights[tap];
            }
            if (value[3] > 1e-8f)
                for (int c = 0; c < 3; ++c) value[c] /= value[3];
            else value[0] = value[1] = value[2] = 0;
            store(x, y, value);
        }
    }
}

} // namespace janus::ai::detail
