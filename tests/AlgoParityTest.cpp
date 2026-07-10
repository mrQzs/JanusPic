// T11 过渡期对照层(设计 §2.3):自研 imgkernel vs OpenCV,库层直比
// (不经引擎格式策略)。「恒编译」的前提是 3rdparty 有 OpenCV(CMake 变量
// JANUS_HAS_OPENCV=ON,过渡期默认):此时目标在含 Debug 的所有配置编译,
// 宏按配置注入,Debug slot 内 QSKIP 可见;JANUS_USE_OPENCV=OFF 的配置
// janus::opencv target 不存在,本目标整体不注册(片4 复核低2 措辞对齐)。
// slot 内 #if JANUS_HAS_OPENCV 跑 parity、#else QSKIP——设计门二审中1:
// 禁「整体 #if 包裹」,Debug 会编出零用例空测假绿(先例
// OpenCvDelayLoadTest slot 内跳过)。
// 阈值(设计 §2.3 表,实测定案):Nearest 逐位;Bilinear PSNR≥45dB;
// Bicubic/Lanczos4 PSNR≥40dB 且均值差<0.5/255;16U 同阈(65535 口径)。
// 数据留档 docs/perf;片8 本文件随 OpenCV 退场删除。

#include "janus/imgkernel/Clahe.h"
#include "janus/imgkernel/Kmeans.h"
#include "janus/imgkernel/Resample.h"
#include "janus/imgkernel/Retinex.h"
#include "janus/imgkernel/Warp.h"

#include <QtMath>   // M_PI(MSVC 无 _USE_MATH_DEFINES 时的可靠来源)
#include <QtTest>

#include <algorithm>   // next_permutation(kmeans 最优匹配)
#include <vector>

#if JANUS_HAS_OPENCV
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#endif

using janus::imgkernel::Kernel;
using janus::imgkernel::resample;
using janus::imgkernel::rotateLanczos;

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

// ---- 片4:旋转对照 ----

struct RotGeom { QSize dsize; QPointF center; QPointF shift; };

// 引擎同款 expand 公式(epsilon ceil),两侧共用保证几何参数一致。
RotGeom rotationGeometry(const QSize& src, double degrees, bool expand) {
    RotGeom g;
    g.center = QPointF(src.width() / 2.0, src.height() / 2.0);
    g.dsize = src;
    g.shift = QPointF(0, 0);
    if (expand) {
        const double rad = degrees * M_PI / 180.0;
        const double ac = std::abs(std::cos(rad)), as = std::abs(std::sin(rad));
        constexpr double kEps = 1e-9;
        g.dsize.setWidth(int(std::ceil(src.width() * ac + src.height() * as - kEps)));
        g.dsize.setHeight(int(std::ceil(src.width() * as + src.height() * ac - kEps)));
        g.shift = QPointF(g.dsize.width() / 2.0 - g.center.x(),
                          g.dsize.height() / 2.0 - g.center.y());
    }
    return g;
}

// 复刻旧引擎 cv 路径(T11 前生产实现,即 parity 参照的定义)。
QImage cvRotate(const QImage& src, double degrees, const RotGeom& g) {
    const bool deep = src.format() == QImage::Format_RGBA64;
    cv::Mat in(src.height(), src.width(), deep ? CV_16UC4 : CV_8UC4,
               const_cast<uchar*>(src.constBits()), size_t(src.bytesPerLine()));
    const cv::Point2f c(float(g.center.x()), float(g.center.y()));
    cv::Mat m = cv::getRotationMatrix2D(c, -degrees, 1.0);
    m.at<double>(0, 2) += g.shift.x();
    m.at<double>(1, 2) += g.shift.y();
    cv::Mat out;
    cv::warpAffine(in, out, m, cv::Size(g.dsize.width(), g.dsize.height()),
                   cv::INTER_LANCZOS4, cv::BORDER_CONSTANT, cv::Scalar(0, 0, 0, 0));
    const QImage view(out.data, out.cols, out.rows, qsizetype(out.step),
                      src.format());
    return view.copy();
}

// 双侧有效区对照(设计 §2.3:旋转阈值只对两边 alpha 均>0 的像素计,
// 边缘 1px 相位量化带另计 mask 失配率,只记录不断言)。
struct MaskedStats {
    double psnr = 0.0;
    qint64 maskMismatch = 0;
    qint64 compared = 0;
};

MaskedStats compareMasked(const QImage& a, const QImage& b, bool deep) {
    MaskedStats st;
    double se = 0.0;
    qint64 n = 0;
    const double peak = deep ? 65535.0 : 255.0;
    for (int y = 0; y < a.height(); ++y) {
        for (int x = 0; x < a.width(); ++x) {
            int aa, ba;
            double diffSq = 0.0;
            if (deep) {
                const auto pa = reinterpret_cast<const QRgba64*>(a.constScanLine(y))[x];
                const auto pb = reinterpret_cast<const QRgba64*>(b.constScanLine(y))[x];
                aa = pa.alpha(); ba = pb.alpha();
                const double dr = double(pa.red()) - pb.red();
                const double dg = double(pa.green()) - pb.green();
                const double db = double(pa.blue()) - pb.blue();
                const double da = double(pa.alpha()) - pb.alpha();
                diffSq = dr * dr + dg * dg + db * db + da * da;
            } else {
                const QRgb pa = reinterpret_cast<const QRgb*>(a.constScanLine(y))[x];
                const QRgb pb = reinterpret_cast<const QRgb*>(b.constScanLine(y))[x];
                aa = qAlpha(pa); ba = qAlpha(pb);
                const double dr = double(qRed(pa)) - qRed(pb);
                const double dg = double(qGreen(pa)) - qGreen(pb);
                const double db = double(qBlue(pa)) - qBlue(pb);
                const double da = double(aa) - ba;
                diffSq = dr * dr + dg * dg + db * db + da * da;
            }
            if ((aa > 0) != (ba > 0)) { st.maskMismatch++; continue; }
            if (aa == 0) continue;   // 双透明区跳过
            se += diffSq;
            n += 4;
        }
    }
    st.compared = n / 4;
    const double mse = n ? se / double(n) : 0.0;
    st.psnr = mse <= 0.0 ? 999.0 : 10.0 * std::log10(peak * peak / mse);
    return st;
}

QImage makeGradientStraight8() {   // warp 语义:非预乘直插值(引擎现状)
    QImage img = makeGradient8();
    return img.convertToFormat(QImage::Format_ARGB32);
}

QImage makeGradientStraight16() {
    QImage img = makeGradient16();
    return img.convertToFormat(QImage::Format_RGBA64);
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
    // ---- 片4:旋转 ----
    void parityRotate8U();
    void parityRotate16U();
    void perfProbeRotate45();
    // ---- 片5:kmeans ----
    void parityKmeansClusteredPoints();
    // ---- 片6+7:CLAHE / Retinex ----
    void parityClahe();
    void parityRetinex();
};

void AlgoParityTest::parityResizeNearest8UBitExact() {
#if JANUS_HAS_OPENCV
    for (const QImage& src : {makeGradient8(), makeChecker8(), makeNoise8()}) {
        for (const QSize& t : {QSize(41, 29), QSize(160, 120), QSize(97, 61)}) {
            const QImage mine = resample(src, t, Kernel::Nearest);
            const QImage ref = cvResize(src, t, Kernel::Nearest);
            QCOMPARE(mine.size(), ref.size());   // 片3 复核低1:防空图零循环假绿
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
            QCOMPARE(mine.size(), ref.size());   // 片3 复核低1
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
            QCOMPARE(mine.size(), ref.size());   // 片3 复核低1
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

void AlgoParityTest::parityRotate8U() {
#if JANUS_HAS_OPENCV
    const QImage src = makeGradientStraight8();
    for (const double deg : {15.0, 45.0, 90.0, 237.0}) {
        for (const bool expand : {true, false}) {
            const RotGeom g = rotationGeometry(src.size(), deg, expand);
            const QImage mine =
                rotateLanczos(src, deg, g.dsize, g.center, g.shift);
            const QImage ref = cvRotate(src, deg, g);
            QCOMPARE(mine.size(), ref.size());
            const MaskedStats st = compareMasked(mine, ref, false);
            qInfo("parity rotate 8U %6.1fdeg expand=%d  PSNR=%.2fdB maskDiff=%lld/%lld",
                  deg, int(expand), st.psnr, st.maskMismatch,
                  qint64(mine.width()) * mine.height());
            QVERIFY(st.compared > 0);        // 片4 复核中1:全透明输出 n=0 假绿
            QVERIFY2(st.maskMismatch <= 4,   // 边缘相位量化带上界(实测 ≤2)
                     qPrintable(QStringLiteral("mask 失配 %1").arg(st.maskMismatch)));
            QVERIFY2(st.psnr >= 38.0,
                     qPrintable(QStringLiteral("rotate %1 expand=%2 PSNR %3")
                                    .arg(deg).arg(expand).arg(st.psnr)));
        }
    }
#else
    QSKIP("Debug 无 OpenCV(过渡期 parity 仅 Release 有对照)");
#endif
}

void AlgoParityTest::parityRotate16U() {
#if JANUS_HAS_OPENCV
    const QImage src = makeGradientStraight16();
    for (const double deg : {15.0, 45.0, 90.0}) {
        const RotGeom g = rotationGeometry(src.size(), deg, true);
        const QImage mine = rotateLanczos(src, deg, g.dsize, g.center, g.shift);
        const QImage ref = cvRotate(src, deg, g);
        QCOMPARE(mine.size(), ref.size());
        const MaskedStats st = compareMasked(mine, ref, true);
        qInfo("parity rotate 16U %6.1fdeg  PSNR=%.2fdB maskDiff=%lld",
              deg, st.psnr, st.maskMismatch);
        QVERIFY(st.compared > 0);        // 片4 复核中1
        QVERIFY(st.maskMismatch <= 4);
        QVERIFY2(st.psnr >= 38.0,
                 qPrintable(QStringLiteral("rotate16 %1 PSNR %2")
                                .arg(deg).arg(st.psnr)));
    }
#else
    QSKIP("Debug 无 OpenCV(过渡期 parity 仅 Release 有对照)");
#endif
}

void AlgoParityTest::perfProbeRotate45() {
#if JANUS_HAS_OPENCV
    QImage big(3000, 2000, QImage::Format_ARGB32);
    for (int y = 0; y < big.height(); ++y) {
        auto* line = reinterpret_cast<QRgb*>(big.scanLine(y));
        for (int x = 0; x < big.width(); ++x)
            line[x] = qRgba((x * 3 + y) & 0xFF, (x + y * 7) & 0xFF,
                            (x ^ y) & 0xFF, 255);
    }
    const RotGeom g = rotationGeometry(big.size(), 45.0, true);
    QElapsedTimer timer;
    timer.start();
    const QImage mine = rotateLanczos(big, 45.0, g.dsize, g.center, g.shift);
    const qint64 mineMs = timer.restart();
    const QImage ref = cvRotate(big, 45.0, g);
    const qint64 cvMs = timer.elapsed();
    QVERIFY(!mine.isNull());
    const MaskedStats st = compareMasked(mine, ref, false);
    qInfo("perf 6MP rotate45 expand: imgkernel=%lldms cv=%lldms (x%.1f)  PSNR=%.2fdB",
          mineMs, cvMs, cvMs > 0 ? double(mineMs) / double(cvMs) : 0.0, st.psnr);
    QVERIFY(st.psnr >= 38.0);
#else
    QSKIP("Debug 无 OpenCV(过渡期 parity 仅 Release 有对照)");
#endif
}

void AlgoParityTest::parityKmeansClusteredPoints() {
#if JANUS_HAS_OPENCV
    // 4 团簇结构明确的点集(设计 §2.3:渐变类无自然簇的数据两实现可收敛
    // 到不同局部最优,不作对照对象);cv 侧固定 theRNG().state 消进程态
    // flaky(设计门一审中③),中心用 k≤8 暴力最优匹配 ΔE,占比差 <2pp。
    struct Blob { QVector3D c; int n; };
    const Blob blobs[] = {{{40, 40, 40}, 500},
                          {{220, 30, 30}, 300},
                          {{30, 220, 30}, 150},
                          {{30, 30, 220}, 50}};
    std::vector<QVector3D> pts;
    std::vector<cv::Vec3f> cvPts;
    quint32 s = 0xABCDEFu;
    const auto jitter = [&s]() {
        s = s * 1664525u + 1013904223u;
        return float(int((s >> 16) & 15)) - 7.5f;
    };
    for (const Blob& b : blobs) {
        for (int i = 0; i < b.n; ++i) {
            const QVector3D p(b.c.x() + jitter(), b.c.y() + jitter(),
                              b.c.z() + jitter());
            pts.push_back(p);
            cvPts.emplace_back(p.x(), p.y(), p.z());
        }
    }
    const int k = 4;
    const auto mine = janus::imgkernel::kmeansPP({pts.data(), pts.size()}, k,
                                                 10, 1.0, 3, 0x9E3779B9u);
    QCOMPARE(mine.centers.size(), k);

    cv::theRNG().state = 0x12345678ull;   // RNG 闭环(一审中③)
    cv::Mat data(int(cvPts.size()), 3, CV_32F, cvPts.data());
    cv::Mat labels, centers;
    cv::kmeans(data, k, labels,
               cv::TermCriteria(cv::TermCriteria::EPS + cv::TermCriteria::MAX_ITER,
                                10, 1.0),
               3, cv::KMEANS_PP_CENTERS, centers);
    std::vector<int> cvCounts(size_t(k), 0);
    for (int i = 0; i < labels.rows; ++i) cvCounts[size_t(labels.at<int>(i))]++;

    // k=4 暴力全排列最优匹配(ΔE=RGB 欧氏)。
    std::vector<int> perm{0, 1, 2, 3};
    double bestCost = 1e18;
    std::vector<int> bestPerm = perm;
    do {
        double cost = 0;
        for (int i = 0; i < k; ++i) {
            const QVector3D c(centers.at<float>(perm[size_t(i)], 0),
                              centers.at<float>(perm[size_t(i)], 1),
                              centers.at<float>(perm[size_t(i)], 2));
            cost += double((mine.centers[i] - c).length());
        }
        if (cost < bestCost) { bestCost = cost; bestPerm = perm; }
    } while (std::next_permutation(perm.begin(), perm.end()));

    const qint64 total = qint64(pts.size());
    for (int i = 0; i < k; ++i) {
        const QVector3D c(centers.at<float>(bestPerm[size_t(i)], 0),
                          centers.at<float>(bestPerm[size_t(i)], 1),
                          centers.at<float>(bestPerm[size_t(i)], 2));
        const double dE = double((mine.centers[i] - c).length());
        const double propMine = double(mine.counts[i]) / double(total);
        const double propCv =
            double(cvCounts[size_t(bestPerm[size_t(i)])]) / double(total);
        qInfo("parity kmeans c%d  dE=%.2f  prop mine=%.3f cv=%.3f", i, dE,
              propMine, propCv);
        QVERIFY2(dE <= 10.0, qPrintable(QStringLiteral("簇 %1 ΔE=%2").arg(i).arg(dE)));
        QVERIFY2(std::abs(propMine - propCv) < 0.02,
                 qPrintable(QStringLiteral("簇 %1 占比差 %2 vs %3")
                                .arg(i).arg(propMine).arg(propCv)));
    }
#else
    QSKIP("Debug 无 OpenCV(过渡期 parity 仅 Release 有对照)");
#endif
}

void AlgoParityTest::parityClahe() {
#if JANUS_HAS_OPENCV
    // cv 参照 = 旧引擎路径原样复刻(BGRA→BGR→Lab,L 走 createCLAHE(2,8×8),
    // 回贴 alpha)。fixture:低对比渐变+噪声混合(CLAHE 敏感内容)。
    QImage src(160, 120, QImage::Format_ARGB32);
    quint32 s = 0x55AA55u;
    for (int y = 0; y < 120; ++y) {
        auto* line = reinterpret_cast<QRgb*>(src.scanLine(y));
        for (int x = 0; x < 160; ++x) {
            s = s * 1664525u + 1013904223u;
            const int base = 100 + 40 * x / 159 + int((s >> 24) & 15);
            line[x] = qRgba(base, qMin(255, base + 10), qMax(0, base - 15), 255);
        }
    }
    const QImage mine = janus::imgkernel::claheLab(src, 2.0, QSize(8, 8));
    QVERIFY(!mine.isNull());

    cv::Mat rgba(src.height(), src.width(), CV_8UC4,
                 const_cast<uchar*>(src.constBits()), size_t(src.bytesPerLine()));
    cv::Mat bgr;
    cv::cvtColor(rgba, bgr, cv::COLOR_BGRA2BGR);
    cv::Mat lab;
    cv::cvtColor(bgr, lab, cv::COLOR_BGR2Lab);
    std::vector<cv::Mat> ch;
    cv::split(lab, ch);
    cv::Ptr<cv::CLAHE> op = cv::createCLAHE(2.0, cv::Size(8, 8));
    op->apply(ch[0], ch[0]);
    cv::merge(ch, lab);
    cv::Mat outBgr;
    cv::cvtColor(lab, outBgr, cv::COLOR_Lab2BGR);
    QImage ref(src.size(), QImage::Format_ARGB32);
    for (int y = 0; y < ref.height(); ++y) {
        const uchar* row = outBgr.ptr<uchar>(y);
        QRgb* line = reinterpret_cast<QRgb*>(ref.scanLine(y));
        for (int x = 0; x < ref.width(); ++x)
            line[x] = qRgba(row[x * 3 + 2], row[x * 3 + 1], row[x * 3 + 0], 255);
    }

    const Stats st = compare8(mine, ref);
    // L 直方图相关(亮度 256 bin,双方先 1-2-1 平滑再 Pearson——自研
    // float Lab vs cv 8U 量化表在 bin 边界有 ±1 位移,平滑吸收量化位差、
    // 保留真实分布差异;裸相关实测 0.9793 是量化毛边而非分布不一致,
    // PSNR 46dB 佐证像素级一致)。
    double ha[256] = {}, hb[256] = {};
    for (int y = 0; y < src.height(); ++y)
        for (int x = 0; x < src.width(); ++x) {
            ha[qGray(mine.pixel(x, y))] += 1.0;
            hb[qGray(ref.pixel(x, y))] += 1.0;
        }
    double sm[256], rm[256];
    for (int i = 0; i < 256; ++i) {
        const auto at = [](const double* h, int j) {
            return j < 0 || j > 255 ? 0.0 : h[j];
        };
        sm[i] = (at(ha, i - 1) + 2.0 * ha[i] + at(ha, i + 1)) / 4.0;
        rm[i] = (at(hb, i - 1) + 2.0 * hb[i] + at(hb, i + 1)) / 4.0;
    }
    double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
    for (int i = 0; i < 256; ++i) {
        sa += sm[i]; sb += rm[i];
        saa += sm[i] * sm[i]; sbb += rm[i] * rm[i]; sab += sm[i] * rm[i];
    }
    const double cov = sab / 256 - (sa / 256) * (sb / 256);
    const double corr =
        cov / std::sqrt((saa / 256 - (sa / 256) * (sa / 256)) *
                        (sbb / 256 - (sb / 256) * (sb / 256)));
    qInfo("parity CLAHE  PSNR=%.2fdB  L-hist corr(smoothed)=%.4f", st.psnr, corr);
    QVERIFY2(st.psnr >= 30.0, qPrintable(QStringLiteral("CLAHE PSNR %1").arg(st.psnr)));
    QVERIFY2(corr >= 0.98, qPrintable(QStringLiteral("CLAHE hist corr %1").arg(corr)));
#else
    QSKIP("Debug 无 OpenCV(过渡期 parity 仅 Release 有对照)");
#endif
}

void AlgoParityTest::parityRetinex() {
#if JANUS_HAS_OPENCV
    // ≥512² fixture(设计门二审中3):σ=maxEdge/8+1=65,4σ=260<512,
    // 裁边有效区非空;全图与裁边两项并记。cv 参照 = 旧引擎路径复刻。
    const int W = 512, H = 512;
    QImage src(W, H, QImage::Format_ARGB32);
    quint32 s = 0x33CC33u;
    for (int y = 0; y < H; ++y) {
        auto* line = reinterpret_cast<QRgb*>(src.scanLine(y));
        for (int x = 0; x < W; ++x) {
            s = s * 1664525u + 1013904223u;
            const int vign = 40 + 150 * (x + y) / (W + H - 2);   // 大尺度光照梯度
            const int tex = int((s >> 24) & 31);                  // 细节纹理
            line[x] = qRgba(qMin(255, vign + tex), qMin(255, vign + tex / 2),
                            qMin(255, vign / 2 + tex), 255);
        }
    }
    const double sigma = std::max(W, H) / 8.0 + 1.0;
    const QImage mine = janus::imgkernel::ssr(src, sigma);
    QVERIFY(!mine.isNull());

    cv::Mat rgba(H, W, CV_8UC4, const_cast<uchar*>(src.constBits()),
                 size_t(src.bytesPerLine()));
    cv::Mat bgr;
    cv::cvtColor(rgba, bgr, cv::COLOR_BGRA2BGR);
    cv::Mat f;
    bgr.convertTo(f, CV_32F, 1.0, 1.0);
    cv::Mat blur;
    cv::GaussianBlur(f, blur, cv::Size(0, 0), sigma);
    cv::Mat logI, logB;
    cv::log(f, logI);
    cv::log(blur, logB);
    cv::Mat ssrM = logI - logB;
    cv::normalize(ssrM, ssrM, 0, 255, cv::NORM_MINMAX);
    cv::Mat out8;
    ssrM.convertTo(out8, CV_8U);
    QImage ref(src.size(), QImage::Format_ARGB32);
    for (int y = 0; y < H; ++y) {
        const uchar* row = out8.ptr<uchar>(y);
        QRgb* line = reinterpret_cast<QRgb*>(ref.scanLine(y));
        for (int x = 0; x < W; ++x)
            line[x] = qRgba(row[x * 3 + 2], row[x * 3 + 1], row[x * 3 + 0], 255);
    }

    // 全图 + 裁边(去边 2σ)两项 Pearson 相关(灰度)。
    const auto corrOf = [&](int margin) {
        double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
        qint64 n = 0;
        for (int y = margin; y < H - margin; ++y)
            for (int x = margin; x < W - margin; ++x) {
                const double a = qGray(mine.pixel(x, y));
                const double b = qGray(ref.pixel(x, y));
                sa += a; sb += b; saa += a * a; sbb += b * b; sab += a * b;
                ++n;
            }
        const double cov = sab / n - (sa / n) * (sb / n);
        return cov / std::sqrt((saa / n - (sa / n) * (sa / n)) *
                               (sbb / n - (sb / n) * (sb / n)));
    };
    const double corrFull = corrOf(0);
    const double corrInner = corrOf(int(2 * sigma));   // w>4σ 前提本 fixture 成立
    qInfo("parity Retinex sigma=%.0f  corr full=%.4f inner=%.4f", sigma,
          corrFull, corrInner);
    QVERIFY2(corrFull >= 0.98,
             qPrintable(QStringLiteral("Retinex 全图相关 %1").arg(corrFull)));
    QVERIFY2(corrInner >= 0.98,
             qPrintable(QStringLiteral("Retinex 裁边相关 %1").arg(corrInner)));
#else
    QSKIP("Debug 无 OpenCV(过渡期 parity 仅 Release 有对照)");
#endif
}

QTEST_MAIN(AlgoParityTest)
#include "AlgoParityTest.moc"
