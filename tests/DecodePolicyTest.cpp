// R1/T2.1(规划R1):解码决策纯函数——读头后、解码前决定目标尺寸:
// 超硬上限拒绝(防 OOM);像素 >2× 显示需求逐级 /2(保 2 倍放大余量);
// viewport 未知(hint 空)一律全尺寸(向后兼容)。

#include "janus/core/DecodePolicy.h"

#include <QtTest>
#include <QCoreApplication>

using namespace janus::core;

class DecodePolicyTest : public QObject {
    Q_OBJECT
private slots:
    void invalidFullSizePassesThrough() {
        QCOMPARE(chooseTarget({}, {1920, 1080}).action, DecodeDecision::FullSize);
        QCOMPARE(chooseTarget({-3, 10}, {1920, 1080}).action, DecodeDecision::FullSize);
    }

    void emptyViewportMeansFullSize() {   // hint 未喂:行为向后兼容
        QCOMPARE(chooseTarget({8000, 6000}, {}).action, DecodeDecision::FullSize);
        QCOMPARE(chooseTarget({8000, 6000}, {0, 0}).action, DecodeDecision::FullSize);
    }

    void rejectsOverHardMax() {           // 乘法防溢出:1e5×1e5=1e10 px
        const auto d = chooseTarget({100000, 100000}, {1920, 1080});
        QCOMPARE(d.action, DecodeDecision::Reject);
        // 自定上限同样生效
        QCOMPARE(chooseTarget({30000, 30000}, {1920, 1080}, 100'000'000).action,
                 DecodeDecision::Reject);
    }

    // H5a:RAW 全尺寸冲洗前的像素闸即本策略「空 viewport」口径,入参为【传感器
    // 缓冲】raw_width×raw_height(unpack 分配驱动)——合法相机 RAW(含中画幅约
    // 1 亿像素)放行,畸形/巨幅传感器缓冲在 demosaic 分配前拒绝。零/非法尺寸的
    // 拒绝在调用点行内处理(chooseTarget 把 0 当 FullSize),此处仅钉上限口径。
    void rawPreDecodeGate() {
        QCOMPARE(chooseTarget({8280, 5520}, {}).action,   // ~45MP 全画幅缓冲
                 DecodeDecision::FullSize);
        QCOMPARE(chooseTarget({11656, 8742}, {}).action,  // ~102MP 中画幅缓冲
                 DecodeDecision::FullSize);
        QCOMPARE(chooseTarget({40000, 40000}, {}).action, // 1.6G px 畸形缓冲
                 DecodeDecision::Reject);
    }

    void withinTwoTimesViewportStaysFull() {
        // 200×200 对 100×100 视口 = 恰好 2×:不降(余量边界含等号)
        QCOMPARE(chooseTarget({200, 200}, {100, 100}).action, DecodeDecision::FullSize);
        // 任一维已贴合(窄长图):不降,防过度降采样
        QCOMPARE(chooseTarget({150, 8000}, {100, 100}).action, DecodeDecision::FullSize);
    }

    void halvesUntilWithinBudget() {
        // 800×600 对 100×100:/2→400×300(仍两维均 >200)/2→200×150(w 达界)
        const auto d = chooseTarget({800, 600}, {100, 100});
        QCOMPARE(d.action, DecodeDecision::Scaled);
        QCOMPARE(d.target, QSize(200, 150));
        // 纵横比不变(整数 /2 序列)
        QCOMPARE(d.target.width() * 600, d.target.height() * 800);
    }

    // R1 复核(低):奇数逐级 /2 的纵横比漂移——最终目标按原比例从宽度
    // 重推高度(setScaledSize 不保比例,目标须自身无形变)。
    void oddDimensionsKeepAspect() {
        const auto d = chooseTarget({1001, 301}, {60, 15});
        QCOMPARE(d.action, DecodeDecision::Scaled);
        // 宽 1001→500→250→125→62(125 仍 >2×60 再减);高按原比例
        // round(62*301/1001)=19(整除链为 18,漂移被比例重推修正)
        QCOMPARE(d.target, QSize(62, 19));
        const double srcRatio = 1001.0 / 301.0;
        const double dstRatio = double(d.target.width()) / d.target.height();
        QVERIFY(qAbs(srcRatio - dstRatio) / srcRatio < 0.02);   // 比例偏差 <2%
    }

    // R1 复核(低):超大 viewport 值不得触发 int 溢出 UB(qint64 预算)。
    void hugeViewportNoOverflow() {
        QCOMPARE(chooseTarget({8000, 6000}, {2'000'000'000, 2'000'000'000}).action,
                 DecodeDecision::FullSize);
    }

    void largePhotoOn4kViewport() {
        // 12000×9000(108MP)对 4K 视口(3840×2160):/2→6000×4500,
        // 6000≤7680 但 4500>4320?4500>2*2160=4320 且 6000<7680 → 任一维
        // 贴合即停 → 6000×4500。
        const auto d = chooseTarget({12000, 9000}, {3840, 2160});
        QCOMPARE(d.action, DecodeDecision::Scaled);
        QCOMPARE(d.target, QSize(6000, 4500));
    }
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    DecodePolicyTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "DecodePolicyTest.moc"
