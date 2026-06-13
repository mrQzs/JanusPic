#include "FilterPresets.h"

#include <algorithm>
#include <functional>

namespace filters {

namespace {

using Transform = std::function<void(double, double, double, double&, double&, double&)>;

double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }

Transform transformFor(const QString& name) {
    if (name == QStringLiteral("黑白"))
        return [](double r, double g, double b, double& oR, double& oG, double& oB) {
            const double l = 0.299 * r + 0.587 * g + 0.114 * b;
            oR = oG = oB = l;
        };
    if (name == QStringLiteral("棕褐"))
        return [](double r, double g, double b, double& oR, double& oG, double& oB) {
            oR = clamp01(0.393 * r + 0.769 * g + 0.189 * b);
            oG = clamp01(0.349 * r + 0.686 * g + 0.168 * b);
            oB = clamp01(0.272 * r + 0.534 * g + 0.131 * b);
        };
    if (name == QStringLiteral("暖色"))
        return [](double r, double g, double b, double& oR, double& oG, double& oB) {
            oR = clamp01(r * 1.12); oG = g; oB = clamp01(b * 0.88);
        };
    if (name == QStringLiteral("冷色"))
        return [](double r, double g, double b, double& oR, double& oG, double& oB) {
            oR = clamp01(r * 0.88); oG = g; oB = clamp01(b * 1.12);
        };
    if (name == QStringLiteral("高对比"))
        return [](double r, double g, double b, double& oR, double& oG, double& oB) {
            auto curve = [](double c) { return clamp01((c - 0.5) * 1.4 + 0.5); };
            oR = curve(r); oG = curve(g); oB = curve(b);
        };
    if (name == QStringLiteral("反相"))
        return [](double r, double g, double b, double& oR, double& oG, double& oB) {
            oR = 1.0 - r; oG = 1.0 - g; oB = 1.0 - b;
        };
    return nullptr;
}

}  // namespace

QStringList builtinPresetNames() {
    return {QStringLiteral("黑白"), QStringLiteral("棕褐"), QStringLiteral("暖色"),
            QStringLiteral("冷色"), QStringLiteral("高对比"), QStringLiteral("反相")};
}

QString buildPresetCube(const QString& name) {
    const Transform fn = transformFor(name);
    if (!fn) return {};

    constexpr int size = 17;
    QString out = QStringLiteral("# JanusPic preset: %1\nLUT_3D_SIZE %2\n")
                      .arg(name).arg(size);
    for (int b = 0; b < size; ++b)
        for (int g = 0; g < size; ++g)
            for (int r = 0; r < size; ++r) {
                double oR, oG, oB;
                fn(double(r) / (size - 1), double(g) / (size - 1), double(b) / (size - 1),
                   oR, oG, oB);
                out += QStringLiteral("%1 %2 %3\n")
                           .arg(oR, 0, 'f', 6).arg(oG, 0, 'f', 6).arg(oB, 0, 'f', 6);
            }
    return out;
}

}  // namespace filters
