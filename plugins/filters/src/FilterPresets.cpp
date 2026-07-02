#include "FilterPresets.h"

#include <QImage>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <functional>

namespace filters {

namespace {

using Transform = std::function<void(double, double, double, double&, double&, double&)>;

double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }


// ---- 设计稿 22 款(filters.js FILTERS 逐字转录 CSS filter 串) ----
struct LookSpec {
    const char* name;
    const char* cat;
    const char* keyword;
    const char* css;    // 按书写序解析执行,精确对齐设计(Codex review)
    bool lut;
};

const LookSpec kLooks[] = {
    {"CLARENDON",     "经典", "高对比 · 冷青", "contrast(1.18) saturate(1.28) brightness(1.04) hue-rotate(-8deg)", false},
    {"GINGHAM",       "经典", "柔雾 · 暖",     "contrast(0.92) saturate(0.9) brightness(1.08) sepia(0.12)", false},
    {"JUNO",          "经典", "暖红强化",      "contrast(1.12) saturate(1.4) brightness(1.02) sepia(0.1) hue-rotate(-6deg)", false},
    {"LARK",          "经典", "通透 · 降红",   "contrast(1.05) saturate(1.12) brightness(1.06) hue-rotate(4deg)", false},
    {"KODAK GOLD",    "胶片", "金黄暖调",      "contrast(1.08) saturate(1.22) sepia(0.24) brightness(1.04)", false},
    {"PORTRA 400",    "胶片", "低饱 · 肤色",   "contrast(0.96) saturate(0.92) brightness(1.06) sepia(0.1)", false},
    {"FUJI PRO",      "胶片", "青绿冷调",      "contrast(1.06) saturate(1.06) brightness(1.02) hue-rotate(10deg)", false},
    {"CINESTILL",     "胶片", "夜景红霓",      "contrast(1.14) saturate(1.18) brightness(0.98) hue-rotate(-10deg)", false},
    {"VINTAGE",       "胶片", "褪色复古",      "contrast(0.88) saturate(0.78) sepia(0.3) brightness(1.05)", false},
    {"NOIR",          "黑白", "高反差黑白",    "grayscale(1) contrast(1.4) brightness(1.0)", false},
    {"SILVER",        "黑白", "银盐中灰",      "grayscale(1) contrast(1.08) brightness(1.08)", false},
    {"SELENIUM",      "黑白", "冷调黑白",      "grayscale(0.92) contrast(1.2) brightness(1.02) hue-rotate(200deg) saturate(0.4)", false},
    {"SEPIA",         "黑白", "怀旧棕调",      "grayscale(0.4) sepia(0.7) contrast(1.05) brightness(1.04)", false},
    {"TEAL & ORANGE", "电影", "青橙大片",      "contrast(1.16) saturate(1.32) brightness(1.0) hue-rotate(-4deg)", false},
    {"BLOCKBUSTER",   "电影", "暖肤冷影",      "contrast(1.2) saturate(1.18) brightness(0.98)", false},
    {"MOODY",         "电影", "暗调情绪",      "contrast(1.22) saturate(0.86) brightness(0.9)", false},
    {"BLEACH",        "电影", "漂白银盐",      "contrast(1.3) saturate(0.5) brightness(1.08)", false},
    {"NEO TOKYO",     "电影", "霓虹品紫",      "contrast(1.18) saturate(1.5) brightness(0.96) hue-rotate(-18deg)", false},
    {"K-2383",        "LUT",  ".cube · 柯达",  "contrast(1.1) saturate(1.24) sepia(0.18) brightness(1.03)", true},
    {"F-250D",        "LUT",  ".cube · 富士",  "contrast(1.04) saturate(1.0) brightness(1.04) hue-rotate(8deg)", true},
    {"A-7S CINE",     "LUT",  ".cube · S-Log", "contrast(1.24) saturate(1.16) brightness(0.97)", true},
    {"REC709",        "LUT",  ".cube · 标准",  "contrast(1.08) saturate(1.05) brightness(1.0)", true},
};

const LookSpec* lookFor(const QString& name) {
    for (const LookSpec& look : kLooks)
        if (name == QLatin1String(look.name)) return &look;
    return nullptr;
}

// 单步 CSS filter 操作。
struct FilterOp { int kind; double amount; };   // 0 gray 1 sepia 2 hue 3 sat 4 con 5 bri

QVector<FilterOp> parseCssFilters(const QString& css) {
    QVector<FilterOp> ops;
    const QStringList tokens = css.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString& token : tokens) {
        const int open = int(token.indexOf(QLatin1Char('(')));
        if (open <= 0 || !token.endsWith(QLatin1Char(')'))) continue;
        const QString fn = token.left(open);
        QString arg = token.mid(open + 1, token.size() - open - 2);
        arg.remove(QStringLiteral("deg"));
        const double v = arg.toDouble();
        if (fn == QLatin1String("grayscale"))       ops.push_back({0, v});
        else if (fn == QLatin1String("sepia"))      ops.push_back({1, v});
        else if (fn == QLatin1String("hue-rotate")) ops.push_back({2, v});
        else if (fn == QLatin1String("saturate"))   ops.push_back({3, v});
        else if (fn == QLatin1String("contrast"))   ops.push_back({4, v});
        else if (fn == QLatin1String("brightness")) ops.push_back({5, v});
    }
    return ops;
}

// 按书写序执行(与浏览器 CSS filter 语义一致)。
Transform lookTransform(const LookSpec& look) {
    const QVector<FilterOp> ops = parseCssFilters(QLatin1String(look.css));
    return [ops](double r, double g, double b,
                 double& oR, double& oG, double& oB) {
        for (const FilterOp& op : ops) {
            switch (op.kind) {
            case 0: {   // grayscale(a):向 Rec709 luma 插值
                const double l = 0.2126 * r + 0.7152 * g + 0.0722 * b;
                r += (l - r) * op.amount;
                g += (l - g) * op.amount;
                b += (l - b) * op.amount;
                break;
            }
            case 1: {   // sepia(a):W3C 矩阵插值
                const double sr = 0.393 * r + 0.769 * g + 0.189 * b;
                const double sg = 0.349 * r + 0.686 * g + 0.168 * b;
                const double sb = 0.272 * r + 0.534 * g + 0.131 * b;
                r += (sr - r) * op.amount;
                g += (sg - g) * op.amount;
                b += (sb - b) * op.amount;
                break;
            }
            case 2: {   // hue-rotate(deg):W3C 矩阵
                const double rad = op.amount * M_PI / 180.0;
                const double ch = std::cos(rad), sh = std::sin(rad);
                const double nr = r * (0.213 + ch * 0.787 - sh * 0.213)
                                + g * (0.715 - ch * 0.715 - sh * 0.715)
                                + b * (0.072 - ch * 0.072 + sh * 0.928);
                const double ng = r * (0.213 - ch * 0.213 + sh * 0.143)
                                + g * (0.715 + ch * 0.285 + sh * 0.140)
                                + b * (0.072 - ch * 0.072 - sh * 0.283);
                const double nb = r * (0.213 - ch * 0.213 - sh * 0.787)
                                + g * (0.715 - ch * 0.715 + sh * 0.715)
                                + b * (0.072 + ch * 0.928 + sh * 0.072);
                r = nr; g = ng; b = nb;
                break;
            }
            case 3: {   // saturate(s):luma 锚点
                const double l = 0.2126 * r + 0.7152 * g + 0.0722 * b;
                r = l + (r - l) * op.amount;
                g = l + (g - l) * op.amount;
                b = l + (b - l) * op.amount;
                break;
            }
            case 4:     // contrast(c)
                r = (r - 0.5) * op.amount + 0.5;
                g = (g - 0.5) * op.amount + 0.5;
                b = (b - 0.5) * op.amount + 0.5;
                break;
            case 5:     // brightness(b)
                r *= op.amount; g *= op.amount; b *= op.amount;
                break;
            }
        }
        oR = clamp01(r); oG = clamp01(g); oB = clamp01(b);
    };
}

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
    if (const LookSpec* look = lookFor(name)) return lookTransform(*look);
    return nullptr;
}


}  // namespace

QStringList builtinPresetNames() {
    QStringList names;
    for (const LookSpec& look : kLooks) names << QLatin1String(look.name);
    // 兼容旧 6 款(批处理"调色预设"、既有调用按名可达)。
    names << QStringLiteral("黑白") << QStringLiteral("棕褐")
          << QStringLiteral("暖色") << QStringLiteral("冷色")
          << QStringLiteral("高对比") << QStringLiteral("反相");
    return names;
}

QString lookCategory(const QString& name) {
    if (const LookSpec* look = lookFor(name)) return QString::fromUtf8(look->cat);
    // 兼容旧款归"经典"。
    static const QStringList kLegacy{
        QStringLiteral("黑白"), QStringLiteral("棕褐"), QStringLiteral("暖色"),
        QStringLiteral("冷色"), QStringLiteral("高对比"), QStringLiteral("反相")};
    return kLegacy.contains(name) ? QStringLiteral("经典") : QString();
}

QString lookKeyword(const QString& name) {
    if (const LookSpec* look = lookFor(name))
        return QString::fromUtf8(look->keyword);
    return {};
}

bool lookIsLut(const QString& name) {
    const LookSpec* look = lookFor(name);
    return look && look->lut;
}

QStringList lookCategories() {
    return {QStringLiteral("全部"), QStringLiteral("经典"), QStringLiteral("胶片"),
            QStringLiteral("黑白"), QStringLiteral("电影"), QStringLiteral("LUT")};
}

QImage applyGrainVignette(const QImage& src, int grain, int vignette) {
    if (src.isNull() || (grain <= 0 && vignette <= 0)) return src;
    QImage out = src.convertToFormat(QImage::Format_ARGB32);
    const int w = out.width(), h = out.height();
    const double cx = w / 2.0, cy = h / 2.0;
    const double maxDist = std::sqrt(cx * cx + cy * cy);
    const double grainAmp = grain / 100.0 * 26.0;      // 最大 ±26 级
    const double vigAmp = vignette / 100.0 * 0.55;     // 边缘最深压 55%
    for (int y = 0; y < h; ++y) {
        QRgb* row = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            double r = qRed(row[x]), g = qGreen(row[x]), b = qBlue(row[x]);
            if (grain > 0) {
                // 坐标哈希确定性噪声(可测,无全局随机依赖)。
                quint32 n = quint32(x) * 374761393u + quint32(y) * 668265263u;
                n = (n ^ (n >> 13)) * 1274126177u;
                const double noise = (double((n >> 8) & 0xFFFF) / 65535.0 - 0.5)
                                     * 2.0 * grainAmp;
                r += noise; g += noise; b += noise;
            }
            if (vignette > 0) {
                const double dx = x - cx, dy = y - cy;
                const double t = std::sqrt(dx * dx + dy * dy) / maxDist;
                const double factor = 1.0 - vigAmp * t * t;   // 中心不动边缘暗
                r *= factor; g *= factor; b *= factor;
            }
            row[x] = qRgba(int(std::clamp(r, 0.0, 255.0)),
                           int(std::clamp(g, 0.0, 255.0)),
                           int(std::clamp(b, 0.0, 255.0)), qAlpha(row[x]));
        }
    }
    return out;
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
