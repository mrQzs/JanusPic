#pragma once

// 性能/内存基准工具(仅测试用,header-only):
// - MemoryProbe:进程内存采样(WorkingSet/PrivateUsage,MB)与全局峰值。
//   注意 PeakWorkingSet 是进程生命周期峰值,串行多场景会互相污染——
//   场景级用 before/after delta + 结果持有期打点,峰值仅作全局参考。
// - medianMs:场景跑 1 次热身 + N 次计时取中位数,抑制首跑抖动。

#include <QElapsedTimer>
#include <QString>

#include <algorithm>
#include <functional>
#include <vector>

#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#endif

namespace bench {

struct MemSample {
    bool   supported    = false;   // false=平台不支持/采样失败,数值无意义
    double workingSetMB = 0.0;
    double privateMB    = 0.0;
    double peakMB       = 0.0;   // 进程级历史峰值(全局)
};

inline MemSample sampleMemory() {
    MemSample s;
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(GetCurrentProcess(),
                             reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc),
                             sizeof(pmc))) {
        s.supported    = true;
        s.workingSetMB = double(pmc.WorkingSetSize) / (1024.0 * 1024.0);
        s.privateMB    = double(pmc.PrivateUsage) / (1024.0 * 1024.0);
        s.peakMB       = double(pmc.PeakWorkingSetSize) / (1024.0 * 1024.0);
    }
#endif
    // 非 Windows/失败:supported=false,消费端应显示 n/a 而非 0
    //(Codex 复核:静默 0 会被误读为「内存开销为零」)。
    return s;
}

// 1 次热身 + runs 次计时,返回中位数毫秒。fn 每次调用应是完整场景
//(含分配与释放),持有期内存由调用方在 fn 内自行打点。
inline double medianMs(int runs, const std::function<void()>& fn) {
    fn();   // 热身:文件缓存/分配器/懒初始化就位
    std::vector<double> times;
    times.reserve(size_t(runs));
    for (int i = 0; i < runs; ++i) {
        QElapsedTimer t;
        t.start();
        fn();
        times.push_back(double(t.nsecsElapsed()) / 1e6);
    }
    std::sort(times.begin(), times.end());
    return times[times.size() / 2];
}

// 单行结果:场景名 | 耗时 min/中位/max | 持有期 WorkingSet/Private 增量。
// min/max 供判断抖动与磁盘缓存影响(Codex 复核建议)。
struct Row {
    QString name;
    double  msMin = 0.0;
    double  ms = 0.0;       // median
    double  msMax = 0.0;
    double  wsDeltaMB = 0.0;
    double  privDeltaMB = 0.0;
    bool    memSupported = false;
};

}  // namespace bench
