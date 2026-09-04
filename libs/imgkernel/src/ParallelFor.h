#pragma once

#include "janus/base/ThreadPoolTuning.h"

// janus::imgkernel — 行块并行基建(T12,设计 §2.1/§2.4/§3)。
// 私有头(src/,不进公共 include 面);决策与执行分层:
//   plannedChunks — 纯决策函数,hw 注入可离线单测(设计门一审中②);
//   parallelForRows — std::thread 现起 K−1 worker + 调用线程执行末份,
//     与 Qt 线程设施完全正交(不触全局 QThreadPool,无嵌套饿死);
//     单次调用几十~几百 ms 的核,线程创建 ~50µs/个 占比 <0.5%。
// worker 契约:fn(y0,y1) noexcept——一切可失败操作(缓冲分配、QImage
// 构造、权重表构建)须在调用前完成,进入并行区后只剩指针算术与累加。

#include <QtGlobal>

#include <algorithm>
#include <thread>
#include <vector>

namespace janus::imgkernel::internal {

// 每像素成本分档,auto 模式像素阈值二选一(设计门一审低③):
// nearest 是行拷贝级,2M 像素以下起线程收益薄;多 tap 累加核 512² 起算。
enum class CostClass { Nearest, Smooth };

inline unsigned hardwareWorkers() noexcept {
    return unsigned(janus::base::nestedWorkerLimit());
}

// 行域切分决策(纯函数):返回条带数,1=串行。
// workers:0=auto(hw+护栏);1/负=显式串行;≥2=显式条带数——绕过像素
// 阈值与条带下限(测试缝:小图确定性逼多条带,设计门一审高①),但受
// rows 与 kMaxExplicitChunks 硬顶(二审中①:防调用方传入巨值起 ~rows
// 个线程、预分配等量 ring)。
inline int plannedChunks(int rows, qint64 cols, int workers, unsigned hw,
                         CostClass c) noexcept {
    if (rows < 1 || cols < 1) return 1;
    if (workers == 1 || workers < 0) return 1;
    constexpr int kMaxExplicitChunks = 64;
    const int hwCapped = int(std::clamp(hw, 1u, 1024u));
    if (workers >= 2)
        return std::min({workers, rows, kMaxExplicitChunks, hwCapped});
    if (hw <= 1) return 1;   // auto:单核/探测失败
    const qint64 minPixels =
        (c == CostClass::Nearest) ? (qint64(1) << 21) : (qint64(1) << 18);
    // 阈值比较用除法:rows*cols < minPixels ⟺ cols ≤ (minPixels−1)/rows,
    // 免 qint64 乘法对巨值 cols 的有符号溢出 UB(片1 复核低1)。
    if (cols <= (minPixels - 1) / rows) return 1;
    constexpr int kMinRowsPerChunk = 16;   // 条带过薄→边界重复行占比高
    return std::clamp(std::min(hwCapped, rows / kMinRowsPerChunk), 1, rows);
}

// [0,rows) 均匀切 chunks 条带(前 rem 份多 1 行),K−1 个 std::thread +
// 调用线程执行末份。fn(chunk, y0, y1):chunk∈[0,K) 为条带号,供需要条带
// 私有状态的核索引预分配缓冲(resample 私有 ring,设计 §2.3);fn 按值
// 拷进各线程(捕获引用的 lambda 拷贝廉价)。
// RAII joiner:即使某次 thread 构造抛出(资源不足),已起线程也先 join
// 再传播——异常只可能发生在主线程,与串行路径的 bad_alloc 语义同级。
template <typename Fn>
void parallelForRows(int rows, int chunks, Fn&& fn) {
    if (rows < 1) return;
    const int k = std::clamp(chunks, 1, rows);
    if (k == 1) {
        fn(0, 0, rows);
        return;
    }
    std::vector<std::thread> pool;
    pool.reserve(size_t(k - 1));
    struct Joiner {
        std::vector<std::thread>& t;
        ~Joiner() {
            for (auto& th : t)
                if (th.joinable()) th.join();
        }
    } joiner{pool};
    const int base = rows / k, rem = rows % k;
    int y = 0;
    for (int i = 0; i < k - 1; ++i) {
        const int len = base + (i < rem ? 1 : 0);
        pool.emplace_back(fn, i, y, y + len);
        y += len;
    }
    fn(k - 1, y, rows);   // 末份在调用线程,前台等待型语义占满全部核(§2.4)
}

}  // namespace janus::imgkernel::internal
