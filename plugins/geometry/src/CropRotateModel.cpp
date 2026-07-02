#include "CropRotateModel.h"

#include "GeometryEngine.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace geometry {

namespace {

double clampd(double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); }

int igcd(int a, int b) { return b ? igcd(b, a % b) : a; }

// 命中常见比例时返回规范写法，否则按 gcd 约分。对标 design crop.js simpleRatio。
QString simpleRatio(int w, int h) {
    if (w <= 0 || h <= 0) return QStringLiteral("—");
    const double r = double(w) / double(h);
    static const std::array<std::pair<int, int>, 9> known{{
        {1, 1}, {4, 3}, {3, 2}, {16, 9}, {5, 4}, {4, 5}, {9, 16}, {2, 3}, {3, 4}}};
    for (const auto& [a, b] : known)
        if (std::abs(r - double(a) / double(b)) < 0.02)
            return QStringLiteral("%1 : %2").arg(a).arg(b);
    const int g = std::max(1, igcd(w, h));
    return QStringLiteral("%1 : %2").arg(w / g).arg(h / g);
}

}  // namespace

CropRotateModel::CropRotateModel(QSize imageSize) : m_src(imageSize) {}

void CropRotateModel::setImageSize(QSize size) { m_src = size; }

QSize CropRotateModel::orientedSize() const {
    if (m_rot90 == 90 || m_rot90 == 270) return QSize(m_src.height(), m_src.width());
    return m_src;
}

static QRect cropRectFor(const QRectF& box, QSize oriented) {
    const int ow = oriented.width(), oh = oriented.height();
    if (ow <= 0 || oh <= 0) return QRect();
    int x = int(std::lround(box.x() * ow));
    int y = int(std::lround(box.y() * oh));
    int w = int(std::lround(box.width() * ow));
    int h = int(std::lround(box.height() * oh));
    x = std::clamp(x, 0, ow - 1);
    y = std::clamp(y, 0, oh - 1);
    w = std::clamp(w, 1, ow - x);
    h = std::clamp(h, 1, oh - y);
    return QRect(x, y, w, h);
}

QRect CropRotateModel::cropRect() const { return cropRectFor(m_box, orientedSize()); }

int CropRotateModel::areaPercent() const {
    return int(std::lround(m_box.width() * m_box.height() * 100.0));
}

QString CropRotateModel::ratioText() const {
    const QSize s = cropPixelSize();
    return simpleRatio(s.width(), s.height());
}

void CropRotateModel::clampBox() {
    double w = clampd(m_box.width(),  kMinFrac, 1.0);
    double h = clampd(m_box.height(), kMinFrac, 1.0);
    double x = clampd(m_box.x(), 0.0, 1.0 - w);
    double y = clampd(m_box.y(), 0.0, 1.0 - h);
    m_box = QRectF(x, y, w, h);
}

void CropRotateModel::dragBy(Grip grip, QPointF deltaNorm) {
    const double dx = deltaNorm.x(), dy = deltaNorm.y();
    double X = m_box.x(), Y = m_box.y(), W = m_box.width(), H = m_box.height();

    if (grip == Grip::Move) {
        X = clampd(X + dx, 0.0, 1.0 - W);
        Y = clampd(Y + dy, 0.0, 1.0 - H);
        m_box = QRectF(X, Y, W, H);
        return;
    }

    const bool L = grip == Grip::Left  || grip == Grip::TopLeft  || grip == Grip::BottomLeft;
    const bool R = grip == Grip::Right || grip == Grip::TopRight || grip == Grip::BottomRight;
    const bool T = grip == Grip::Top   || grip == Grip::TopLeft  || grip == Grip::TopRight;
    const bool B = grip == Grip::Bottom|| grip == Grip::BottomLeft || grip == Grip::BottomRight;

    double left = X, top = Y, right = X + W, bottom = Y + H;
    if (L) left   = clampd(X + dx, 0.0, right - kMinFrac);
    if (R) right  = clampd(right + dx, left + kMinFrac, 1.0);
    if (T) top    = clampd(Y + dy, 0.0, bottom - kMinFrac);
    if (B) bottom = clampd(bottom + dy, top + kMinFrac, 1.0);
    X = left; Y = top; W = right - left; H = bottom - top;

    if (m_ratioLocked) {
        const QSize o = orientedSize();
        if (o.width() > 0 && o.height() > 0) {
            const double targetH = (W * o.width()) / (m_ratio * o.height());
            if (T) Y = bottom - targetH;
            H = targetH;
            if (Y < 0.0) Y = 0.0;
        }
    }
    m_box = QRectF(X, Y, W, H);
    clampBox();
}

void CropRotateModel::applyRatioToBox() {
    const QSize o = orientedSize();
    if (o.width() <= 0 || o.height() <= 0) return;
    const double cx = m_box.center().x(), cy = m_box.center().y();
    double w = 0.84;
    double h = (w * o.width()) / (m_ratio * o.height());
    if (h > 0.88) { h = 0.88; w = (m_ratio * o.height() * h) / o.width(); }
    w = clampd(w, kMinFrac, 1.0);
    h = clampd(h, kMinFrac, 1.0);
    const double x = clampd(cx - w / 2.0, 0.0, 1.0 - w);
    const double y = clampd(cy - h / 2.0, 0.0, 1.0 - h);
    m_box = QRectF(x, y, w, h);
}

void CropRotateModel::setFreeRatio() { m_ratioLocked = false; }

void CropRotateModel::setFixedRatio(double widthOverHeight) {
    if (widthOverHeight <= 0.0) return;
    m_ratioLocked = true;
    m_ratio = widthOverHeight;
    applyRatioToBox();
}

void CropRotateModel::lockCurrentRatio() {
    const QSize s = cropPixelSize();
    if (s.height() <= 0) return;
    m_ratio = double(s.width()) / double(s.height());
    m_ratioLocked = true;
}

void CropRotateModel::useOriginalRatio() {
    const QSize o = orientedSize();
    if (o.height() <= 0) return;
    setFixedRatio(double(o.width()) / double(o.height()));
}

void CropRotateModel::setAngle(double degrees) { m_angle = clampd(degrees, -45.0, 45.0); }

void CropRotateModel::rotateClockwise()        { m_rot90 = (m_rot90 + 90) % 360; }
void CropRotateModel::rotateCounterClockwise() { m_rot90 = (m_rot90 + 270) % 360; }
void CropRotateModel::flipHorizontal()         { m_flipH = !m_flipH; }
void CropRotateModel::flipVertical()           { m_flipV = !m_flipV; }

QString CropRotateModel::angleText() const {
    return QStringLiteral("%1%2°")
        .arg(m_angle > 0.0 ? QStringLiteral("+") : QString())
        .arg(m_angle, 0, 'f', 1);
}

void CropRotateModel::reset() {
    m_box = defaultBox();
    m_ratioLocked = false;
    m_ratio = 1.0;
    m_angle = 0.0;
    m_rot90 = 0;
    m_flipH = false;
    m_flipV = false;
}

QImage CropRotateModel::compose(const QImage& src) const {
    if (src.isNull()) return QImage();
    QImage img = src;
    if (m_rot90 != 0) img = rotateQuarter(img, m_rot90 / 90);
    if (m_flipH)      img = geometry::flipHorizontal(img);   // 限定：避开同名成员
    if (m_flipV)      img = geometry::flipVertical(img);
    if (m_angle != 0.0 && arbitraryRotationSupported()) {
        QImage rot = rotateArbitrary(img, m_angle, /*expandCanvas=*/false);
        if (!rot.isNull()) img = rot;
    }
    if (img.isNull()) return QImage();
    return crop(img, cropRectFor(m_box, img.size()));
}


CropRotateModel::Snapshot CropRotateModel::snapshot() const {
    return {m_box, m_ratioLocked, m_ratio, m_angle, m_rot90, m_flipH, m_flipV};
}

void CropRotateModel::restore(const Snapshot& s) {
    m_box = s.box;
    m_ratioLocked = s.ratioLocked;
    m_ratio = s.ratio;
    m_angle = s.angle;
    m_rot90 = s.rot90;
    m_flipH = s.flipH;
    m_flipV = s.flipV;
    clampBox();
}

}  // namespace geometry
