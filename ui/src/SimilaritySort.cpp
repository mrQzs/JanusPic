#include "SimilaritySort.h"

namespace janus::ui {

quint64 dHash64(const QImage& image) {
    if (image.isNull()) return 0;
    const QImage g = image.convertToFormat(QImage::Format_Grayscale8)
                         .scaled(9, 8, Qt::IgnoreAspectRatio,
                                 Qt::SmoothTransformation);
    if (g.isNull() || g.width() < 9 || g.height() < 8) return 0;
    quint64 h = 0;
    for (int y = 0; y < 8; ++y) {
        const uchar* line = g.constScanLine(y);
        for (int x = 0; x < 8; ++x) {
            h <<= 1;
            if (line[x + 1] > line[x]) h |= 1;
        }
    }
    return h;
}

int hammingDistance(quint64 a, quint64 b) {
    return qPopulationCount(a ^ b);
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
