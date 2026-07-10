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

// kmeans++ 种子:首中心均匀随机,后续按到最近已选中心的 D² 加权采样。
std::vector<QVector3D> seedPlusPlus(std::span<const QVector3D> pts, int k,
                                    XorShift32& rng) {
    std::vector<QVector3D> centers;
    centers.reserve(size_t(k));
    centers.push_back(pts[size_t(rng.below(int(pts.size())))]);
    std::vector<double> minD2(pts.size());
    for (size_t i = 0; i < pts.size(); ++i)
        minD2[i] = dist2(pts[i], centers[0]);
    while (int(centers.size()) < k) {
        double sum = 0.0;
        for (const double d : minD2) sum += d;
        if (sum <= 0.0) {   // 剩余点全与已选中心重合:任取补齐
            centers.push_back(pts[size_t(rng.below(int(pts.size())))]);
        } else {
            double r = rng.uniform() * sum;
            size_t pick = pts.size() - 1;
            for (size_t i = 0; i < pts.size(); ++i) {
                r -= minD2[i];
                if (r <= 0.0) { pick = i; break; }
            }
            centers.push_back(pts[pick]);
        }
        const QVector3D& c = centers.back();
        for (size_t i = 0; i < pts.size(); ++i)
            minD2[i] = std::min(minD2[i], dist2(pts[i], c));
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
        // update(空簇重置为距其所属中心最远的点,cv 风格)
        double maxShift2 = 0.0;
        for (int c = 0; c < k; ++c) {
            QVector3D next;
            if (counts[size_t(c)] > 0) {
                next = QVector3D(float(sx[size_t(c)] / counts[size_t(c)]),
                                 float(sy[size_t(c)] / counts[size_t(c)]),
                                 float(sz[size_t(c)] / counts[size_t(c)]));
            } else {
                double far = -1.0;
                size_t farIdx = 0;
                for (size_t i = 0; i < pts.size(); ++i) {
                    const double d =
                        dist2(pts[i], run.centers[size_t(label[i])]);
                    if (d > far) { far = d; farIdx = i; }
                }
                if (far <= 0.0) { next = run.centers[size_t(c)]; }   // 全同点
                else { next = pts[farIdx]; }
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
        if (run.sse < best.sse) best = std::move(run);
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
