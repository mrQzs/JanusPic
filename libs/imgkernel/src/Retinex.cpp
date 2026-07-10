#include "janus/imgkernel/Retinex.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace janus::imgkernel {

namespace {

// REFLECT_101 索引(cv GaussianBlur 默认边界;窗口可远大于图像,循环折返)。
int reflect101(int i, int size) {
    if (size == 1) return 0;
    while (i < 0 || i >= size) {
        if (i < 0) i = -i;
        if (i >= size) i = 2 * size - 2 - i;
    }
    return i;
}

// SVG 规范 boxes-for-gauss:3 个 box 宽度近似 σ 高斯。
void boxSizesForGauss(double sigma, int sizes[3]) {
    constexpr int n = 3;
    const double wIdeal = std::sqrt(12.0 * sigma * sigma / n + 1.0);
    int wl = int(std::floor(wIdeal));
    if (wl % 2 == 0) --wl;
    wl = std::max(1, wl);
    const int wu = wl + 2;
    const double mIdeal =
        (12.0 * sigma * sigma - n * wl * wl - 4.0 * n * wl - 3.0 * n) /
        (-4.0 * wl - 4.0);
    const int m = std::clamp(int(std::lround(mIdeal)), 0, n);
    for (int i = 0; i < n; ++i) sizes[i] = i < m ? wl : wu;
}

// 单趟一维 box blur(REFLECT_101,滑动窗口 O(1)/元素,r 可大于 size)。
void boxBlurLine(const float* src, float* dst, int size, int stride, int r) {
    const double norm = 1.0 / (2 * r + 1);
    double acc = 0.0;
    for (int i = -r; i <= r; ++i) acc += src[reflect101(i, size) * stride];
    dst[0] = float(acc * norm);
    for (int i = 1; i < size; ++i) {
        acc += src[reflect101(i + r, size) * stride];
        acc -= src[reflect101(i - r - 1, size) * stride];
        dst[i * stride] = float(acc * norm);
    }
}

// 平面 box blur 一次(水平+垂直)。
void boxBlurPlane(std::vector<float>& plane, std::vector<float>& tmp, int w,
                  int h, int r) {
    for (int y = 0; y < h; ++y)
        boxBlurLine(plane.data() + size_t(y) * w, tmp.data() + size_t(y) * w,
                    w, 1, r);
    for (int x = 0; x < w; ++x)
        boxBlurLine(tmp.data() + x, plane.data() + x, h, w, r);
}

}  // namespace

QImage ssr(const QImage& argb32, double sigma) {
    if (argb32.isNull() || argb32.format() != QImage::Format_ARGB32 ||
        !std::isfinite(sigma) || sigma <= 0.0)
        return {};
    const int w = argb32.width(), h = argb32.height();
    // 片6+7 复核低2:超大 finite σ 会让 box 半径的 int 转换溢出/反射循环
    // 步数爆炸;σ 超过最长边后模糊已饱和为近全图均值,clamp 无语义损失。
    sigma = std::min(sigma, double(std::max(w, h)));

    int sizes[3];
    boxSizesForGauss(sigma, sizes);

    // f = I+1;blur = 3×box(f);ssr = log(f) − log(blur)。
    std::vector<float> orig(size_t(w) * h * 3);
    for (int y = 0; y < h; ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(argb32.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const size_t i = (size_t(y) * w + x) * 3;
            orig[i + 0] = float(qRed(line[x])) + 1.0f;
            orig[i + 1] = float(qGreen(line[x])) + 1.0f;
            orig[i + 2] = float(qBlue(line[x])) + 1.0f;
        }
    }
    // 按通道平面模糊(box blur 需平面连续步长)。
    std::vector<float> ssrv(size_t(w) * h * 3);
    {
        std::vector<float> plane(size_t(w) * h), tmp(size_t(w) * h);
        for (int c = 0; c < 3; ++c) {
            for (size_t i = 0; i < size_t(w) * h; ++i)
                plane[i] = orig[i * 3 + size_t(c)];
            for (const int s : sizes) boxBlurPlane(plane, tmp, w, h, (s - 1) / 2);
            for (size_t i = 0; i < size_t(w) * h; ++i) {
                const float f = orig[i * 3 + size_t(c)];
                const float b = std::max(plane[i], 1.0f);   // blur(I+1) ≥ 1
                ssrv[i * 3 + size_t(c)] = std::log(f) - std::log(b);
            }
        }
    }
    // 全局(跨 3 通道)minmax 归一 0..255,cv::normalize NORM_MINMAX 同口径。
    float mn = std::numeric_limits<float>::max();
    float mx = std::numeric_limits<float>::lowest();
    for (const float v : ssrv) {
        mn = std::min(mn, v);
        mx = std::max(mx, v);
    }
    const double scale = mx > mn ? 255.0 / (double(mx) - mn) : 0.0;

    QImage out(w, h, QImage::Format_ARGB32);
    if (out.isNull()) return {};
    for (int y = 0; y < h; ++y) {
        const QRgb* sline = reinterpret_cast<const QRgb*>(argb32.constScanLine(y));
        QRgb* oline = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const size_t i = (size_t(y) * w + x) * 3;
            const auto to8 = [&](float v) {
                return std::clamp(int(std::lround((double(v) - mn) * scale)), 0, 255);
            };
            oline[x] = qRgba(to8(ssrv[i]), to8(ssrv[i + 1]), to8(ssrv[i + 2]),
                             qAlpha(sline[x]));   // alpha 原样
        }
    }
    return out;
}

}  // namespace janus::imgkernel
