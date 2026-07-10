// T11 片0:imgkernel 库骨架契约——Kernel 枚举面、支撑半径、Nearest 坐标口径。
// 半径是分离重采样窗口的唯一真值(片1/2 的 tap 数=2*radius),先契约锁定防
// 实现片各写各的常量漂移;Nearest 口径按设计门一审高①钉死为 cv INTER_NEAREST
// 的 floor 映射(非 half-pixel round),含非整数比例序列(二审低4 长期锁)。
#include "janus/imgkernel/Resample.h"

#include <QtTest>

using janus::imgkernel::Kernel;
using janus::imgkernel::nearestSourceIndex;
using janus::imgkernel::supportRadius;

class ImgKernelTest : public QObject {
    Q_OBJECT
private slots:
    void supportRadiusPerKernel();
    void radiusIsCompileTimeUsable();
    void nearestFloorMappingNonIntegerRatios();
    void nearestClampsToSourceBounds();
};

void ImgKernelTest::supportRadiusPerKernel() {
    QCOMPARE(supportRadius(Kernel::Nearest), 0);
    QCOMPARE(supportRadius(Kernel::Bilinear), 1);
    QCOMPARE(supportRadius(Kernel::Bicubic), 2);
    QCOMPARE(supportRadius(Kernel::Lanczos4), 4);
}

void ImgKernelTest::radiusIsCompileTimeUsable() {
    static_assert(supportRadius(Kernel::Lanczos4) == 4, "constexpr 契约");
    constexpr int taps = 2 * supportRadius(Kernel::Lanczos4);
    QCOMPARE(taps, 8);
}

void ImgKernelTest::nearestFloorMappingNonIntegerRatios() {
    // 缩小 5→3(invScale=5/3):floor(0)=0, floor(1.67)=1, floor(3.33)=3。
    const double down = 5.0 / 3.0;
    QCOMPARE(nearestSourceIndex(0, down, 5), 0);
    QCOMPARE(nearestSourceIndex(1, down, 5), 1);
    QCOMPARE(nearestSourceIndex(2, down, 5), 3);
    // 放大 3→5(invScale=0.6):0,0,1,1,2 —— floor 口径特征序列;
    // half-pixel round 口径会得 0,0,1,2,2,与此可区分(一审高①防倒退)。
    const double up = 3.0 / 5.0;
    QCOMPARE(nearestSourceIndex(0, up, 3), 0);
    QCOMPARE(nearestSourceIndex(1, up, 3), 0);
    QCOMPARE(nearestSourceIndex(2, up, 3), 1);
    QCOMPARE(nearestSourceIndex(3, up, 3), 1);
    QCOMPARE(nearestSourceIndex(4, up, 3), 2);
}

void ImgKernelTest::nearestClampsToSourceBounds() {
    // 浮点累计误差可能把末像素映射推到 srcSize,须 clamp 到 srcSize-1。
    QCOMPARE(nearestSourceIndex(9, 0.5, 5), 4);       // floor(4.5)=4=边界
    QCOMPARE(nearestSourceIndex(10, 0.5, 5), 4);      // floor(5.0)=5→clamp 4
    QCOMPARE(nearestSourceIndex(0, 2.0, 1), 0);       // 单像素源恒 0
}

QTEST_MAIN(ImgKernelTest)
#include "ImgKernelTest.moc"
