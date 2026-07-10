// T11 过渡期对照层(设计 §2.3):自研 imgkernel vs OpenCV,库层直比
// (不经引擎格式策略)。目标恒编译,slot 内 #if JANUS_HAS_OPENCV 跑
// parity、#else QSKIP——设计门二审中1:禁「整体 #if 包裹」,Debug 会
// 编出零用例空测假绿(先例 OpenCvDelayLoadTest slot 内跳过)。
// 阈值(设计 §2.3 表,实测定案):Nearest 逐位;Bilinear PSNR≥45dB;
// Bicubic/Lanczos4 PSNR≥40dB 且均值差<0.5/255;16U 同阈(65535 口径)。
// 数据留档 docs/perf;片8 本文件随 OpenCV 退场删除。

#include "janus/imgkernel/Resample.h"

#include <QtTest>

#if JANUS_HAS_OPENCV
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#endif

using janus::imgkernel::Kernel;
using janus::imgkernel::resample;

namespace {

// 质数尺寸避开整比巧合,覆盖非整数相位全谱。
constexpr int kSrcW = 97, kSrcH = 61;

#if JANUS_HAS_OPENCV

QImage makeGradient8() {
    QImage img(kSrcW, kSrcH, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < kSrcH; ++y) {
        auto* line = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < kSrcW; ++x) {
            const int v = (x * 255) / (kSrcW - 1);
            const int u = (y * 255) / (kSrcH - 1);
            line[x] = qRgba(v, u, (v + u) / 2, 255);
        }
    }
    return img;
}

QImage makeChecker8() {
    QImage img(kSrcW, kSrcH, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < kSrcH; ++y) {
        auto* line = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < kSrcW; ++x) {
            const int v = ((x / 8) + (y / 8)) % 2 ? 230 : 25;
            line[x] = qRgba(v, v, v, 255);
        }
    }
    return img;
}

QImage makeNoise8() {
    QImage img(kSrcW, kSrcH, QImage::Format_ARGB32_Premultiplied);
    quint32 s = 0x12345678u;   // 固定 LCG,确定性
    for (int y = 0; y < kSrcH; ++y) {
        auto* line = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < kSrcW; ++x) {
            s = s * 1664525u + 1013904223u;
            const int r = int((s >> 8) & 0xFF), g = int((s >> 16) & 0xFF);
            const int b = int((s >> 24) & 0xFF);
            line[x] = qRgba(qMin(r, 255), qMin(g, 255), qMin(b, 255), 255);
        }
    }
    return img;
}

QImage makeGradient16() {
    QImage img(kSrcW, kSrcH, QImage::Format_RGBA64_Premultiplied);
    for (int y = 0; y < kSrcH; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < kSrcW; ++x) {
            const quint16 v = quint16(300 + x * 613 + y * 97);   // 非 257 倍数域
            row[x] = qRgba64(v, quint16(65535 - v), quint16(v / 2 + 7), 65535);
        }
    }
    return img;
}

int cvInterFor(Kernel k) {
    switch (k) {
    case Kernel::Nearest:  return cv::INTER_NEAREST;
    case Kernel::Bilinear: return cv::INTER_LINEAR;
    case Kernel::Bicubic:  return cv::INTER_CUBIC;
    case Kernel::Lanczos4: return cv::INTER_LANCZOS4;
    }
    return cv::INTER_LINEAR;
}

QImage cvResize(const QImage& src, const QSize& target, Kernel k) {
    const bool deep = src.format() == QImage::Format_RGBA64_Premultiplied;
    cv::Mat in(src.height(), src.width(), deep ? CV_16UC4 : CV_8UC4,
               const_cast<uchar*>(src.constBits()),
               size_t(src.bytesPerLine()));
    cv::Mat out;
    cv::resize(in, out, cv::Size(target.width(), target.height()), 0.0, 0.0,
               cvInterFor(k));
    const QImage view(out.data, out.cols, out.rows, qsizetype(out.step),
                      src.format());
    return view.copy();
}

struct Stats {
    double psnr = 0.0;      // dB;逐字节口径(4 通道一并)
    double meanDiff = 0.0;  // 平均带符号偏移(检系统性半像素漂移)
    qint64 mismatch = 0;    // 不等字节数(Nearest 逐位断言用)
};

Stats compare8(const QImage& a, const QImage& b) {
    Q_ASSERT(a.size() == b.size());
    Stats st;
    double se = 0.0, sd = 0.0;
    qint64 n = 0;
    for (int y = 0; y < a.height(); ++y) {
        const uchar* pa = a.constScanLine(y);
        const uchar* pb = b.constScanLine(y);
        for (int i = 0; i < a.width() * 4; ++i) {
            const int d = int(pa[i]) - int(pb[i]);
            se += double(d) * d;
            sd += d;
            st.mismatch += d != 0;
            ++n;
        }
    }
    const double mse = se / double(n);
    st.psnr = mse <= 0.0 ? 999.0 : 10.0 * std::log10(255.0 * 255.0 / mse);
    st.meanDiff = sd / double(n);
    return st;
}

Stats compare16(const QImage& a, const QImage& b) {
    Q_ASSERT(a.size() == b.size());
    Stats st;
    double se = 0.0, sd = 0.0;
    qint64 n = 0;
    for (int y = 0; y < a.height(); ++y) {
        const auto* pa = reinterpret_cast<const quint16*>(a.constScanLine(y));
        const auto* pb = reinterpret_cast<const quint16*>(b.constScanLine(y));
        for (int i = 0; i < a.width() * 4; ++i) {
            const double d = double(pa[i]) - double(pb[i]);
            se += d * d;
            sd += d;
            st.mismatch += pa[i] != pb[i];
            ++n;
        }
    }
    const double mse = se / double(n);
    st.psnr = mse <= 0.0 ? 999.0 : 10.0 * std::log10(65535.0 * 65535.0 / mse);
    st.meanDiff = sd / double(n);
    return st;
}

const char* kernelName(Kernel k) {
    switch (k) {
    case Kernel::Nearest:  return "Nearest";
    case Kernel::Bilinear: return "Bilinear";
    case Kernel::Bicubic:  return "Bicubic";
    case Kernel::Lanczos4: return "Lanczos4";
    }
    return "?";
}

#endif  // JANUS_HAS_OPENCV

}  // namespace

class AlgoParityTest : public QObject {
    Q_OBJECT
private slots:
    void parityResizeNearest8UBitExact();
    void parityResizeSmooth8U_data();
    void parityResizeSmooth8U();
    void parityResize16U();
    void perfProbeLanczosDownscale();
};

void AlgoParityTest::parityResizeNearest8UBitExact() {
#if JANUS_HAS_OPENCV
    for (const QImage& src : {makeGradient8(), makeChecker8(), makeNoise8()}) {
        for (const QSize& t : {QSize(41, 29), QSize(160, 120), QSize(97, 61)}) {
            const QImage mine = resample(src, t, Kernel::Nearest);
            const QImage ref = cvResize(src, t, Kernel::Nearest);
            const Stats st = compare8(mine, ref);
            QCOMPARE(st.mismatch, qint64(0));   // floor 口径逐位一致
        }
    }
#else
    QSKIP("Debug 无 OpenCV(过渡期 parity 仅 Release 有对照)");
#endif
}

void AlgoParityTest::parityResizeSmooth8U_data() {
    QTest::addColumn<int>("kernel");
    QTest::addColumn<double>("minPsnr");
    QTest::newRow("Bilinear") << int(Kernel::Bilinear) << 45.0;
    QTest::newRow("Bicubic") << int(Kernel::Bicubic) << 40.0;
    QTest::newRow("Lanczos4") << int(Kernel::Lanczos4) << 40.0;
}

void AlgoParityTest::parityResizeSmooth8U() {
#if JANUS_HAS_OPENCV
    QFETCH(int, kernel);
    QFETCH(double, minPsnr);
    const auto k = Kernel(kernel);
    const QImage fixtures[] = {makeGradient8(), makeChecker8(), makeNoise8()};
    const char* names[] = {"gradient", "checker", "noise"};
    int fi = 0;
    for (const QImage& src : fixtures) {
        for (const QSize& t : {QSize(41, 29), QSize(160, 120)}) {
            const QImage mine = resample(src, t, k);
            const QImage ref = cvResize(src, t, k);
            const Stats st = compare8(mine, ref);
            qInfo("parity resize 8U %-8s %-8s %dx%d->%dx%d  PSNR=%.2fdB mean=%.4f",
                  kernelName(k), names[fi], src.width(), src.height(),
                  t.width(), t.height(), st.psnr, st.meanDiff);
            QVERIFY2(st.psnr >= minPsnr,
                     qPrintable(QStringLiteral("%1 %2 PSNR %3 < %4")
                                    .arg(kernelName(k), names[fi])
                                    .arg(st.psnr).arg(minPsnr)));
            QVERIFY2(std::abs(st.meanDiff) < 0.5,
                     qPrintable(QStringLiteral("%1 %2 系统性偏移 %3")
                                    .arg(kernelName(k), names[fi])
                                    .arg(st.meanDiff)));
        }
        ++fi;
    }
#else
    QSKIP("Debug 无 OpenCV(过渡期 parity 仅 Release 有对照)");
#endif
}

void AlgoParityTest::parityResize16U() {
#if JANUS_HAS_OPENCV
    const QImage src = makeGradient16();
    for (Kernel k : {Kernel::Nearest, Kernel::Bilinear, Kernel::Bicubic,
                     Kernel::Lanczos4}) {
        for (const QSize& t : {QSize(41, 29), QSize(160, 120)}) {
            const QImage mine = resample(src, t, k);
            const QImage ref = cvResize(src, t, k);
            const Stats st = compare16(mine, ref);
            qInfo("parity resize 16U %-8s %dx%d->%dx%d  PSNR=%.2fdB mean=%.4f",
                  kernelName(k), src.width(), src.height(), t.width(),
                  t.height(), st.psnr, st.meanDiff);
            if (k == Kernel::Nearest)
                QCOMPARE(st.mismatch, qint64(0));
            else
                QVERIFY2(st.psnr >= (k == Kernel::Bilinear ? 45.0 : 40.0),
                         qPrintable(QStringLiteral("16U %1 PSNR %2")
                                        .arg(kernelName(k)).arg(st.psnr)));
        }
    }
#else
    QSKIP("Debug 无 OpenCV(过渡期 parity 仅 Release 有对照)");
#endif
}

void AlgoParityTest::perfProbeLanczosDownscale() {
#if JANUS_HAS_OPENCV
    // 性能探针(设计 §2.4:数据留档,不入硬断言——机器差异 flaky):
    // 3000×2000 → 50% Lanczos4,imgkernel(标量)vs cv(SIMD+并行)。
    QImage big(3000, 2000, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < big.height(); ++y) {
        auto* line = reinterpret_cast<QRgb*>(big.scanLine(y));
        for (int x = 0; x < big.width(); ++x)
            line[x] = qRgba((x * 7 + y) & 0xFF, (x + y * 3) & 0xFF,
                            (x ^ y) & 0xFF, 255);
    }
    const QSize half(1500, 1000);
    QElapsedTimer timer;
    timer.start();
    const QImage mine = resample(big, half, Kernel::Lanczos4);
    const qint64 mineMs = timer.restart();
    const QImage ref = cvResize(big, half, Kernel::Lanczos4);
    const qint64 cvMs = timer.elapsed();
    QVERIFY(!mine.isNull());
    const Stats st = compare8(mine, ref);
    qInfo("perf 6MP Lanczos4 50%%: imgkernel=%lldms cv=%lldms (x%.1f)  PSNR=%.2fdB",
          mineMs, cvMs, cvMs > 0 ? double(mineMs) / double(cvMs) : 0.0, st.psnr);
    QVERIFY(st.psnr >= 40.0);
#else
    QSKIP("Debug 无 OpenCV(过渡期 parity 仅 Release 有对照)");
#endif
}

QTEST_MAIN(AlgoParityTest)
#include "AlgoParityTest.moc"
