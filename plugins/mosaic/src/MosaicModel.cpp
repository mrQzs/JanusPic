#include "MosaicModel.h"

#include <algorithm>
#include <cmath>

namespace mosaic {

namespace {
double clampd(double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); }
}  // namespace

MosaicModel::MosaicModel(QSize imageSize) : m_src(imageSize) {}

void MosaicModel::setImageSize(QSize size) { m_src = size; }

int MosaicModel::addRegion(QRectF boxNorm, Shape shape) {
    double w = clampd(boxNorm.width(),  0.0, 1.0);
    double h = clampd(boxNorm.height(), 0.0, 1.0);
    if (w < kMinFrac || h < kMinFrac) return -1;          // 过小不收
    double x = clampd(boxNorm.x(), 0.0, 1.0 - w);
    double y = clampd(boxNorm.y(), 0.0, 1.0 - h);
    const int id = m_nextId++;
    m_regions.push_back({id, QRectF(x, y, w, h), shape});
    return id;
}

bool MosaicModel::moveRegion(int id, QPointF deltaNorm) {
    for (Region& r : m_regions) {
        if (r.id != id) continue;
        const double x = clampd(r.box.x() + deltaNorm.x(), 0.0, 1.0 - r.box.width());
        const double y = clampd(r.box.y() + deltaNorm.y(), 0.0, 1.0 - r.box.height());
        r.box.moveTo(x, y);
        return true;
    }
    return false;
}

bool MosaicModel::removeRegion(int id) {
    const auto n = m_regions.size();
    m_regions.erase(std::remove_if(m_regions.begin(), m_regions.end(),
                                   [id](const Region& r) { return r.id == id; }),
                    m_regions.end());
    return m_regions.size() != n;
}

void MosaicModel::clear() { m_regions.clear(); }

QRect MosaicModel::pixelRectFor(const QRectF& box, QSize size) {
    const int w = size.width(), h = size.height();
    if (w <= 0 || h <= 0) return QRect();
    int x = int(std::lround(box.x() * w));
    int y = int(std::lround(box.y() * h));
    int rw = int(std::lround(box.width()  * w));
    int rh = int(std::lround(box.height() * h));
    x = std::clamp(x, 0, w - 1);
    y = std::clamp(y, 0, h - 1);
    rw = std::clamp(rw, 1, w - x);
    rh = std::clamp(rh, 1, h - y);
    return QRect(x, y, rw, rh);
}

QRect MosaicModel::pixelRect(const Region& r) const { return pixelRectFor(r.box, m_src); }

const MosaicModel::Region* MosaicModel::regionAt(int id) const {
    for (const Region& r : m_regions)
        if (r.id == id) return &r;
    return nullptr;
}

QImage MosaicModel::compose(const QImage& src) const {
    if (src.isNull()) return QImage();
    QImage out = src;
    // 按实际传入源图尺寸映射选区，免受 m_src 未设置/失同步影响（Codex review P2）。
    for (const Region& r : m_regions) {
        RegionSpec spec;
        spec.rect = pixelRectFor(r.box, src.size());
        spec.shape = r.shape;
        spec.style = m_style;
        spec.strength = m_strength;
        spec.feather = m_feather;
        spec.solidColor = m_solidColor;
        out = applyRegionSpec(out, spec);
    }
    return out;
}

}  // namespace mosaic
