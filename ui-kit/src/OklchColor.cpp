#include "janus/uikit/OklchColor.h"

#include <QtMath>

#include <algorithm>
#include <cmath>

namespace janus::uikit {

namespace {
double linearToSrgb(double c) {
    c = std::clamp(c, 0.0, 1.0);
    return c <= 0.0031308 ? 12.92 * c
                          : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
}
int to8bit(double linear) {
    return std::clamp(static_cast<int>(qRound(linearToSrgb(linear) * 255.0)), 0, 255);
}
}  // namespace

QColor oklchToSrgb(double L, double C, double H, double alpha) {
    const double hr = qDegreesToRadians(H);
    const double a = C * std::cos(hr);
    const double b = C * std::sin(hr);

    const double l_ = L + 0.3963377774 * a + 0.2158037573 * b;
    const double m_ = L - 0.1055613458 * a - 0.0638541728 * b;
    const double s_ = L - 0.0894841775 * a - 1.2914855480 * b;

    const double l = l_ * l_ * l_;
    const double m = m_ * m_ * m_;
    const double s = s_ * s_ * s_;

    const double rLin =  4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s;
    const double gLin = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s;
    const double bLin = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s;

    const int alpha8 =
        std::clamp(static_cast<int>(qRound(std::clamp(alpha, 0.0, 1.0) * 255.0)), 0, 255);
    return QColor(to8bit(rLin), to8bit(gLin), to8bit(bLin), alpha8);
}

}  // namespace janus::uikit
