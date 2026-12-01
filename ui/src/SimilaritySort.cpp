#include "SimilaritySort.h"

#include "janus/core/DuplicateFinder.h"

namespace janus::ui {

quint64 dHash64(const QImage& image) {
    return janus::core::computeDHash64(image);
}

int hammingDistance(quint64 a, quint64 b) {
    return janus::core::hammingDistance64(a, b);
}

QVector<int> greedyOrderBySimilarity(const QVector<quint64>& hashes,
                                     int anchorIndex) {
    const int n = int(hashes.size());
    QVector<int> order;
    order.reserve(n);
    if (n == 0) return order;
    QVector<bool> used(n, false);
    // 锚定用户正在看的那张(Codex 审核中级项):排序后它仍是第一张。
    int cur = (anchorIndex >= 0 && anchorIndex < n) ? anchorIndex : 0;
    for (int step = 0; step < n; ++step) {
        order << cur;
        used[cur] = true;
        int best = -1;
        int bestD = 65;
        for (int i = 0; i < n; ++i) {
            if (used[i]) continue;
            const int d = hammingDistance(hashes[cur], hashes[i]);
            if (d < bestD) { bestD = d; best = i; }
        }
        if (best < 0) break;
        cur = best;
    }
    return order;
}

}  // namespace janus::ui
