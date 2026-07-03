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

QVector<int> greedyOrderBySimilarity(const QVector<quint64>& hashes) {
    const int n = int(hashes.size());
    QVector<int> order;
    order.reserve(n);
    if (n == 0) return order;
    QVector<bool> used(n, false);
    int cur = 0;   // 锚定首张:保持用户当前起点,后续逐张贴最近邻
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
