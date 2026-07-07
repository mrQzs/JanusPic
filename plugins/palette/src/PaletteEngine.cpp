#include "PaletteEngine.h"

#if JANUS_HAS_OPENCV
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <vector>
#endif

#include <QFont>
#include <QHash>
#include <QPainter>

#include <algorithm>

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

#if JANUS_HAS_OPENCV

QVector<Swatch> kmeansExtract(const QImage& a, int k) {
    std::vector<cv::Vec3f> pts;
    pts.reserve(size_t(a.width()) * a.height());
    for (int y = 0; y < a.height(); ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(a.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            if (qAlpha(line[x]) == 0) continue;   // 跳过全透明像素
            pts.emplace_back(float(qRed(line[x])), float(qGreen(line[x])), float(qBlue(line[x])));
        }
    }
    if (pts.empty()) return {};
    const int kk = std::min(k, int(pts.size()));
    cv::Mat data(int(pts.size()), 3, CV_32F, pts.data());
    cv::Mat labels, centers;
    cv::kmeans(data, kk, labels,
               cv::TermCriteria(cv::TermCriteria::EPS + cv::TermCriteria::MAX_ITER, 10, 1.0),
               3, cv::KMEANS_PP_CENTERS, centers);
    std::vector<Cluster> cs(static_cast<size_t>(kk));
    for (int i = 0; i < labels.rows; ++i) cs[size_t(labels.at<int>(i))].count++;
    for (int i = 0; i < kk; ++i) {
        cs[size_t(i)].r = centers.at<float>(i, 0);
        cs[size_t(i)].g = centers.at<float>(i, 1);
        cs[size_t(i)].b = centers.at<float>(i, 2);
    }
    return finalize(cs, qint64(pts.size()));
}

#else

// 无 OpenCV 降级:每通道量化到 16 级(4096 桶)统计频次,取频次最高的 k 桶为初始主色,
// 再把每个像素重分配到最近的主色重新计数——占比和=1,与 kmeans「全样本入最近簇」口径一致
// (否则只用桶频次占比和可远小于 1,两路语义不一致;Codex 复核中 2)。
QVector<Swatch> histogramExtract(const QImage& a, int k) {
    const auto quantize = [](int v) { const int idx = v * 16 / 256; return idx * 255 / 15; };
    QHash<QRgb, qint64> bins;
    qint64 total = 0;
    for (int y = 0; y < a.height(); ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(a.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            if (qAlpha(line[x]) == 0) continue;
            const QRgb q = qRgb(quantize(qRed(line[x])), quantize(qGreen(line[x])),
                                quantize(qBlue(line[x])));
            ++bins[q];
            ++total;
        }
    }
    if (total == 0) return {};
    // 取频次前 k 桶为初始主色。
    std::vector<QRgb> keys;
    keys.reserve(size_t(bins.size()));
    for (auto it = bins.constBegin(); it != bins.constEnd(); ++it) keys.push_back(it.key());
    std::sort(keys.begin(), keys.end(),
              [&bins](QRgb a, QRgb b) { return bins.value(a) > bins.value(b); });
    if (int(keys.size()) > k) keys.resize(size_t(k));
    std::vector<Cluster> cs;
    cs.reserve(keys.size());
    for (QRgb key : keys)
        cs.push_back({double(qRed(key)), double(qGreen(key)), double(qBlue(key)), 0});
    // 每像素重分配到最近主色(欧氏 RGB),重新计数 → 占比和=1。
    for (int y = 0; y < a.height(); ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(a.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            if (qAlpha(line[x]) == 0) continue;
            const double r = qRed(line[x]), g = qGreen(line[x]), b = qBlue(line[x]);
            int best = 0;
            double bestD = -1;
            for (int i = 0; i < int(cs.size()); ++i) {
                const double dr = r - cs[i].r, dg = g - cs[i].g, db = b - cs[i].b;
                const double d = dr * dr + dg * dg + db * db;
                if (bestD < 0 || d < bestD) { bestD = d; best = i; }
            }
            cs[size_t(best)].count++;
        }
    }
    return finalize(cs, total);
}

#endif

}  // namespace

QVector<Swatch> extract(const QImage& src, int k) {
    if (src.isNull() || k < 1) return {};
    const QImage a = prepared(src);
#if JANUS_HAS_OPENCV
    return kmeansExtract(a, k);
#else
    return histogramExtract(a, k);
#endif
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

bool usesKmeans() noexcept {
#if JANUS_HAS_OPENCV
    return true;
#else
    return false;
#endif
}

}  // namespace palette
