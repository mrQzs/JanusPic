#include "janus/imgkernel/Kmeans.h"

#include <algorithm>
#include <limits>
#include <vector>

namespace janus::imgkernel {

namespace {

struct XorShift32 {
    quint32 s;
    explicit XorShift32(quint32 seed) : s(seed ? seed : 0x9E3779B9u) {}
    quint32 next() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    double uniform() { return next() / 4294967296.0; }            // [0,1)
    int below(int n) { return int(uniform() * n); }               // [0,n)
};

double dist2(const QVector3D& a, const QVector3D& b) {
    const double dx = double(a.x()) - b.x();
    const double dy = double(a.y()) - b.y();
    const double dz = double(a.z()) - b.z();
    return dx * dx + dy * dy + dz * dz;
}

// kmeans++ 种子:首中心均匀随机;后续每个新中心做 3 次 D² 加权试验,
// 取「加入后剩余 D² 总和最小」的候选——cv generateCentersPP 的
// SPP_TRIALS=3 贪心同款(片5 复核中1:标准单采样在边界/不均匀数据上
// 会选到不同初始中心,不算对齐旧 cv 调用点)。
std::vector<QVector3D> seedPlusPlus(std::span<const QVector3D> pts, int k,
                                    XorShift32& rng) {
    constexpr int kTrials = 3;   // cv SPP_TRIALS
    std::vector<QVector3D> centers;
    centers.reserve(size_t(k));
    centers.push_back(pts[size_t(rng.below(int(pts.size())))]);
    std::vector<double> minD2(pts.size());
    for (size_t i = 0; i < pts.size(); ++i)
        minD2[i] = dist2(pts[i], centers[0]);
    std::vector<double> candD2(pts.size()), bestD2(pts.size());
    while (int(centers.size()) < k) {
        double sum = 0.0;
        for (const double d : minD2) sum += d;
        if (sum <= 0.0) {   // 剩余点全与已选中心重合:任取补齐,D² 不变
            centers.push_back(pts[size_t(rng.below(int(pts.size())))]);
            continue;
        }
        double bestSum = -1.0;
        size_t bestIdx = 0;
        for (int trial = 0; trial < kTrials; ++trial) {
            double r = rng.uniform() * sum;
            size_t cand = pts.size() - 1;
            for (size_t i = 0; i < pts.size(); ++i) {
                r -= minD2[i];
                if (r <= 0.0) { cand = i; break; }
            }
            double newSum = 0.0;
            for (size_t i = 0; i < pts.size(); ++i) {
                candD2[i] = std::min(minD2[i], dist2(pts[i], pts[cand]));
                newSum += candD2[i];
            }
            if (bestSum < 0.0 || newSum < bestSum) {
                bestSum = newSum;
                bestIdx = cand;
                bestD2.swap(candD2);
            }
        }
        centers.push_back(pts[bestIdx]);
        minD2.swap(bestD2);
    }
    return centers;
}

struct Run {
    std::vector<QVector3D> centers;
    std::vector<int> counts;
    double sse = std::numeric_limits<double>::max();
};

Run lloydOnce(std::span<const QVector3D> pts, int k, int iters, double eps,
              XorShift32& rng) {
    Run run;
    run.centers = seedPlusPlus(pts, k, rng);
    std::vector<int> label(pts.size(), 0);
    for (int iter = 0; iter < iters; ++iter) {
        // assign
        std::vector<double> sx(size_t(k), 0.0), sy(size_t(k), 0.0),
            sz(size_t(k), 0.0);
        std::vector<int> counts(size_t(k), 0);
        for (size_t i = 0; i < pts.size(); ++i) {
            int best = 0;
            double bestD = dist2(pts[i], run.centers[0]);
            for (int c = 1; c < k; ++c) {
                const double d = dist2(pts[i], run.centers[size_t(c)]);
                if (d < bestD) { bestD = d; best = c; }
            }
            label[i] = best;
            sx[size_t(best)] += pts[i].x();
            sy[size_t(best)] += pts[i].y();
            sz[size_t(best)] += pts[i].z();
            counts[size_t(best)]++;
        }
        // 空簇平衡先于均值更新(cv 风格,片5 复核中2 对齐):从最大簇
        // 迁「离该簇均值最远」的点入空簇,即时更新双方 counts/sums/label
        // (同轮后续空簇据此判断;下轮 assign 仍全量重算)。
        for (int c = 0; c < k; ++c) {
            if (counts[size_t(c)] > 0) continue;
            int biggest = 0;
            for (int b = 1; b < k; ++b)
                if (counts[size_t(b)] > counts[size_t(biggest)]) biggest = b;
            if (counts[size_t(biggest)] <= 1) continue;   // 无点可迁(全同点等)
            const QVector3D mean(
                float(sx[size_t(biggest)] / counts[size_t(biggest)]),
                float(sy[size_t(biggest)] / counts[size_t(biggest)]),
                float(sz[size_t(biggest)] / counts[size_t(biggest)]));
            double far = -1.0;
            size_t farIdx = pts.size();
            for (size_t i = 0; i < pts.size(); ++i) {
                if (label[i] != biggest) continue;
                const double d = dist2(pts[i], mean);
                if (farIdx == pts.size() || d > far) { far = d; farIdx = i; }
            }
            if (farIdx == pts.size()) continue;
            label[farIdx] = c;
            counts[size_t(c)]++;
            counts[size_t(biggest)]--;
            const QVector3D& p = pts[farIdx];
            sx[size_t(c)] += p.x(); sy[size_t(c)] += p.y(); sz[size_t(c)] += p.z();
            sx[size_t(biggest)] -= p.x();
            sy[size_t(biggest)] -= p.y();
            sz[size_t(biggest)] -= p.z();
        }
        // update:均值更新(空簇平衡后 counts 仍可能为 0——全同点分支)。
        double maxShift2 = 0.0;
        for (int c = 0; c < k; ++c) {
            QVector3D next;
            if (counts[size_t(c)] > 0) {
                next = QVector3D(float(sx[size_t(c)] / counts[size_t(c)]),
                                 float(sy[size_t(c)] / counts[size_t(c)]),
                                 float(sz[size_t(c)] / counts[size_t(c)]));
            } else {
                next = run.centers[size_t(c)];   // 不可平衡:中心原地
            }
            maxShift2 = std::max(maxShift2, dist2(next, run.centers[size_t(c)]));
            run.centers[size_t(c)] = next;
        }
        if (maxShift2 < eps * eps) break;
    }
    // 终局 assign:counts/sse 与最终中心一致。
    run.counts.assign(size_t(k), 0);
    run.sse = 0.0;
    for (size_t i = 0; i < pts.size(); ++i) {
        int best = 0;
        double bestD = dist2(pts[i], run.centers[0]);
        for (int c = 1; c < k; ++c) {
            const double d = dist2(pts[i], run.centers[size_t(c)]);
            if (d < bestD) { bestD = d; best = c; }
        }
        run.counts[size_t(best)]++;
        run.sse += bestD;
    }
    return run;
}

}  // namespace

KmeansResult kmeansPP(std::span<const QVector3D> pts, int k, int iters,
                      double eps, int restarts, quint32 seed) {
    KmeansResult out;
    if (pts.empty() || k < 1) return out;
    k = std::min(k, int(pts.size()));
    iters = std::max(1, iters);
    restarts = std::max(1, restarts);
    XorShift32 rng(seed);   // 单流跨重启消耗,整体确定
    Run best;
    for (int r = 0; r < restarts; ++r) {
        Run run = lloydOnce(pts, k, iters, eps, rng);
        if (r == 0 || run.sse < best.sse) best = std::move(run);
    }
    out.centers.reserve(k);
    out.counts.reserve(k);
    for (int c = 0; c < k; ++c) {
        out.centers.push_back(best.centers[size_t(c)]);
        out.counts.push_back(best.counts[size_t(c)]);
    }
    return out;
}

}  // namespace janus::imgkernel
