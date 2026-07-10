#include "AutoEnhanceEngine.h"

#include "janus/imgkernel/Clahe.h"     // T11:自研 CLAHE(OpenCV 退场)
#include "janus/imgkernel/Retinex.h"   // T11:自研 SSR

#include <algorithm>
#include <cmath>   // std::lround、std::max

namespace auto_enhance {

namespace {

// 灰世界白平衡（纯 Qt）：按各通道均值缩放至共同灰，中和色偏。
QImage grayWorld(const QImage& src) {
    const QImage in = src.convertToFormat(QImage::Format_ARGB32);
    double sumR = 0, sumG = 0, sumB = 0;
    const qint64 n = qint64(in.width()) * in.height();
    if (n == 0) return {};
    for (int y = 0; y < in.height(); ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(in.scanLine(y));
        for (int x = 0; x < in.width(); ++x) {
            sumR += qRed(line[x]);
            sumG += qGreen(line[x]);
            sumB += qBlue(line[x]);
        }
    }
    const double mR = sumR / n, mG = sumG / n, mB = sumB / n;
    const double gray = (mR + mG + mB) / 3.0;
    const double sR = mR > 0.5 ? gray / mR : 1.0;
    const double sG = mG > 0.5 ? gray / mG : 1.0;
    const double sB = mB > 0.5 ? gray / mB : 1.0;

    QImage out = in;
    for (int y = 0; y < out.height(); ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const QRgb px = line[x];
            line[x] = qRgba(
                std::clamp(int(std::lround(qRed(px) * sR)), 0, 255),
                std::clamp(int(std::lround(qGreen(px) * sG)), 0, 255),
                std::clamp(int(std::lround(qBlue(px) * sB)), 0, 255),
                qAlpha(px));
        }
    }
    return out;
}

}  // namespace

// T11:CLAHE(Lab L 通道,clip 2.0/8×8)与 SSR(σ=maxEdge/8+1)由
// janus::imgkernel 提供,参数与 alpha 保留语义对齐旧 cv 路径;σ 公式
// 留引擎(策略参数),库收算好的值。全配置三策略可用,Debug 不再禁用。
QImage enhance(const QImage& src, Strategy strategy) {
    if (src.isNull()) return {};
    switch (strategy) {
    case Strategy::GrayWorld:
        return grayWorld(src);
    case Strategy::Retinex: {
        const QImage in = src.convertToFormat(QImage::Format_ARGB32);
        const double sigma = std::max(in.width(), in.height()) / 8.0 + 1.0;
        return janus::imgkernel::ssr(in, sigma);
    }
    case Strategy::Clahe: {
        const QImage in = src.convertToFormat(QImage::Format_ARGB32);
        return janus::imgkernel::claheLab(in, 2.0, QSize(8, 8));
    }
    }
    return {};
}

bool strategyAvailable(Strategy) noexcept { return true; }   // T11:恒真

}  // namespace auto_enhance
