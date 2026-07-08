#include "SliceEngine.h"

#include <QtGlobal>

#include <algorithm>

namespace janus::longsplit {

QVector<SliceRange> equalSlices(int height, int count) {
    QVector<SliceRange> out;
    if (height <= 0 || count <= 0) return out;
    count = std::min(count, height);              // 每片至少 1px:份数不超过像素行数
    const int base = height / count;
    const int rem  = height % count;              // 前 rem 片各多 1px,吸收余数不留缝
    int y = 0;
    for (int i = 0; i < count; ++i) {
        const int h = base + (i < rem ? 1 : 0);
        out.push_back({y, h});
        y += h;
    }
    return out;                                   // Σh == height,首片 y=0,片片相接
}

QVector<SliceRange> maxHeightSlices(int height, int maxH) {
    QVector<SliceRange> out;
    if (height <= 0 || maxH <= 0) return out;
    // 按实际裁得的片高推进(而非 y+=maxH):末片 h==height-y 时 y 恰好到 height,
    // 永不越过 → 规避超大图/超大 maxH 下 y+=maxH 的 int 有符号溢出 UB(Codex 复核 中)。
    for (int y = 0; y < height; ) {
        const int h = std::min(maxH, height - y);
        out.push_back({y, h});
        y += h;
    }
    return out;
}

QImage sliceImage(const QImage& src, const SliceRange& r) {
    if (src.isNull() || r.h <= 0) return QImage();
    const int y = qBound(0, r.y, src.height());
    const int h = qBound(0, r.h, src.height() - y);
    if (h <= 0) return QImage();
    return src.copy(0, y, src.width(), h);        // 全宽,纵向 [y, y+h)
}

}  // namespace janus::longsplit
