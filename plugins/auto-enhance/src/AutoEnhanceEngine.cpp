#include "AutoEnhanceEngine.h"

#if JANUS_HAS_OPENCV
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#endif

#include <algorithm>
#include <cmath>   // std::lround：grayWorld() 在无 OpenCV 构建也编译

namespace auto_enhance {

namespace {

// 灰世界白平衡（纯 Qt，始终可用）：按各通道均值缩放至共同灰，中和色偏。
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

#if JANUS_HAS_OPENCV

// QImage(ARGB32) ↔ cv::Mat(BGR)，alpha 单独留存后回贴。
cv::Mat toBgr(const QImage& argb) {
    cv::Mat rgba(argb.height(), argb.width(), CV_8UC4,
                 const_cast<uchar*>(argb.constBits()),
                 static_cast<size_t>(argb.bytesPerLine()));
    cv::Mat bgr;
    cv::cvtColor(rgba, bgr, cv::COLOR_BGRA2BGR);   // QImage ARGB32 内存序为 BGRA(小端)
    return bgr;
}

QImage fromBgrWithAlpha(const cv::Mat& bgr, const QImage& alphaSrc) {
    cv::Mat bgra;
    cv::cvtColor(bgr, bgra, cv::COLOR_BGR2BGRA);
    QImage out(bgra.cols, bgra.rows, QImage::Format_ARGB32);
    for (int y = 0; y < bgra.rows; ++y) {
        const uchar* row = bgra.ptr<uchar>(y);
        QRgb* line = reinterpret_cast<QRgb*>(out.scanLine(y));
        const QRgb* aline = reinterpret_cast<const QRgb*>(alphaSrc.constScanLine(y));
        for (int x = 0; x < bgra.cols; ++x) {
            line[x] = qRgba(row[x * 4 + 2], row[x * 4 + 1], row[x * 4 + 0],
                            qAlpha(aline[x]));
        }
    }
    return out;
}

// CLAHE：LAB L 通道限制对比度自适应直方图均衡（老照片/局部对比）。
QImage clahe(const QImage& src) {
    const QImage in = src.convertToFormat(QImage::Format_ARGB32);
    cv::Mat bgr = toBgr(in);
    cv::Mat lab;
    cv::cvtColor(bgr, lab, cv::COLOR_BGR2Lab);
    std::vector<cv::Mat> ch;
    cv::split(lab, ch);
    cv::Ptr<cv::CLAHE> op = cv::createCLAHE(2.0, cv::Size(8, 8));
    op->apply(ch[0], ch[0]);
    cv::merge(ch, lab);
    cv::Mat outBgr;
    cv::cvtColor(lab, outBgr, cv::COLOR_Lab2BGR);
    return fromBgrWithAlpha(outBgr, in);
}

// 单尺度 Retinex（SSR）：每通道 log(I+1) - log(blur(I)+1)，归一化回 0..255。
QImage retinex(const QImage& src) {
    const QImage in = src.convertToFormat(QImage::Format_ARGB32);
    cv::Mat bgr = toBgr(in);
    cv::Mat f;
    bgr.convertTo(f, CV_32F, 1.0, 1.0);   // +1 避免 log(0)

    const double sigma = std::max(in.width(), in.height()) / 8.0 + 1.0;
    cv::Mat blur;
    cv::GaussianBlur(f, blur, cv::Size(0, 0), sigma);

    cv::Mat logI, logB;
    cv::log(f, logI);
    cv::log(blur, logB);
    cv::Mat ssr = logI - logB;

    cv::normalize(ssr, ssr, 0, 255, cv::NORM_MINMAX);
    cv::Mat outBgr;
    ssr.convertTo(outBgr, CV_8U);
    return fromBgrWithAlpha(outBgr, in);
}

#endif  // JANUS_HAS_OPENCV

}  // namespace

QImage enhance(const QImage& src, Strategy strategy) {
    if (src.isNull()) return {};
    switch (strategy) {
    case Strategy::GrayWorld:
        return grayWorld(src);
    case Strategy::Retinex:
#if JANUS_HAS_OPENCV
        return retinex(src);
#else
        return {};
#endif
    case Strategy::Clahe:
#if JANUS_HAS_OPENCV
        return clahe(src);
#else
        return {};
#endif
    }
    return {};
}

bool strategyAvailable(Strategy strategy) noexcept {
    if (strategy == Strategy::GrayWorld) return true;
#if JANUS_HAS_OPENCV
    return true;
#else
    return false;
#endif
}

}  // namespace auto_enhance
