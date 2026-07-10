#include "PaletteEngine.h"

#include "janus/imgkernel/Kmeans.h"   // T11:自研 k-means++(OpenCV 退场)

#include <QFont>
#include <QPainter>

#include <algorithm>
#include <span>
#include <vector>

namespace palette {

namespace {

// 转 ARGB32 + 降采样到 ≤128 边:主色统计对分辨率不敏感,小图 kmeans/直方图都快得多。
// 用 FastTransformation(最近邻)——平滑插值会在色彩边界生成原图不存在的混合色污染主色
// (高频红蓝条纹被平滑成紫)。最近邻只抽样真实像素,保色彩分布保真(Codex 复核中 1)。
QImage prepared(const QImage& src) {
    QImage a = src.convertToFormat(QImage::Format_ARGB32);
    constexpr int kMaxEdge = 128;
    if (a.width() > kMaxEdge || a.height() > kMaxEdge)
        a = a.scaled(kMaxEdge, kMaxEdge, Qt::KeepAspectRatio, Qt::FastTransformation);
    return a;
}

struct Cluster { double r = 0, g = 0, b = 0; qint64 count = 0; };

// 统一收尾:过滤空簇,按占比降序。
QVector<Swatch> finalize(const std::vector<Cluster>& clusters, qint64 total) {
    QVector<Swatch> out;
    if (total <= 0) return out;
    for (const Cluster& c : clusters) {
        if (c.count <= 0) continue;
        out.push_back({QColor(std::clamp(int(c.r + 0.5), 0, 255),
                              std::clamp(int(c.g + 0.5), 0, 255),
                              std::clamp(int(c.b + 0.5), 0, 255)),
                       double(c.count) / double(total)});
    }
    std::sort(out.begin(), out.end(),
              [](const Swatch& a, const Swatch& b) { return a.proportion > b.proportion; });
    return out;
}

// T11:自研 kmeansPP,参数对齐旧 cv::kmeans 调用(10 iter/EPS 1.0/
// 3 restarts/PP 种子);固定种子 → 同图同 k 结果逐位可复现(旧 cv
// theRNG 进程态做不到)。直方图降级路径随宏一并退场,全配置同一实现。
QVector<Swatch> kmeansExtract(const QImage& a, int k) {
    std::vector<QVector3D> pts;
    pts.reserve(size_t(a.width()) * a.height());
    for (int y = 0; y < a.height(); ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(a.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            if (qAlpha(line[x]) == 0) continue;   // 跳过全透明像素
            pts.emplace_back(float(qRed(line[x])), float(qGreen(line[x])),
                             float(qBlue(line[x])));
        }
    }
    if (pts.empty()) return {};
    const int kk = std::min(k, int(pts.size()));
    const auto res = janus::imgkernel::kmeansPP(
        std::span<const QVector3D>(pts.data(), pts.size()), kk,
        /*iters=*/10, /*eps=*/1.0, /*restarts=*/3, /*seed=*/0x9E3779B9u);
    std::vector<Cluster> cs;
    cs.reserve(size_t(res.centers.size()));
    for (int i = 0; i < res.centers.size(); ++i)
        cs.push_back({res.centers[i].x(), res.centers[i].y(),
                      res.centers[i].z(), res.counts[i]});
    return finalize(cs, qint64(pts.size()));
}

}  // namespace

QVector<Swatch> extract(const QImage& src, int k) {
    if (src.isNull() || k < 1) return {};
    return kmeansExtract(prepared(src), k);
}

QImage renderCard(const QVector<Swatch>& swatches, int width) {
    if (swatches.isEmpty() || width < 16) return {};
    const int band = std::max(28, width / 6);
    QImage card(width, band * swatches.size(), QImage::Format_ARGB32);
    card.fill(Qt::white);
    QPainter p(&card);
    p.setRenderHint(QPainter::Antialiasing, true);
    QFont f = p.font();
    f.setPixelSize(std::max(11, band / 3));
    p.setFont(f);
    const int inset = std::max(8, band / 3);
    for (int i = 0; i < swatches.size(); ++i) {
        const Swatch& s = swatches.at(i);
        const QRect r(0, i * band, width, band);
        p.fillRect(r, s.color);
        // 文字对比色:按亮度取黑/白,保证 HEX 在任何底色上可读。
        const double lum = 0.299 * s.color.red() + 0.587 * s.color.green()
                         + 0.114 * s.color.blue();
        p.setPen(lum > 140.0 ? Qt::black : Qt::white);
        const QRect textRect = r.adjusted(inset, 0, -inset, 0);
        p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft,
                   s.color.name(QColor::HexRgb).toUpper());
        p.drawText(textRect, Qt::AlignVCenter | Qt::AlignRight,
                   QStringLiteral("%1%").arg(qRound(s.proportion * 100.0)));
    }
    return card;
}

}  // namespace palette
