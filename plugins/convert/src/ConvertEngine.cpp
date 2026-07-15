#include "ConvertEngine.h"

#include "janus/core/Precision.h"   // 16f:位深分派 + 行级归一化读写

#if JANUS_CONVERT_HAS_LIBRAW
#include <libraw/libraw.h>
#include "janus/core/DecodePolicy.h"   // H5a:全尺寸冲洗前像素闸(同 512MP 口径)
#endif

#include <QBuffer>
#include <QColorSpace>
#include <QFile>
#include <QFileInfo>
#include <QImageWriter>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <vector>

namespace convert_engine {

namespace {

inline double clamp01(double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

inline double smoothstepd(double a, double b, double x) {
    const double t = clamp01((x - a) / (b - a));
    return t * t * (3.0 - 2.0 * t);
}

inline double lumaOf(double r, double g, double b) {
    return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

// 单趟水平 + 垂直滑动窗口盒式模糊；重复三次近似高斯。radius<1 原样返回。
QImage boxBlur(const QImage& src, int radius) {
    if (radius < 1 || src.isNull()) return src;
    QImage img = src.convertToFormat(QImage::Format_ARGB32);
    const int w = img.width(), h = img.height();
    QImage tmp(w, h, QImage::Format_ARGB32);
    for (int pass = 0; pass < 3; ++pass) {
        // 水平
        for (int y = 0; y < h; ++y) {
            const QRgb* in = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            QRgb* out = reinterpret_cast<QRgb*>(tmp.scanLine(y));
            int sr = 0, sg = 0, sb = 0;
            const int win = 2 * radius + 1;
            for (int x = -radius; x <= radius; ++x) {
                const QRgb p = in[std::clamp(x, 0, w - 1)];
                sr += qRed(p); sg += qGreen(p); sb += qBlue(p);
            }
            for (int x = 0; x < w; ++x) {
                out[x] = qRgb(sr / win, sg / win, sb / win);
                const QRgb add = in[std::clamp(x + radius + 1, 0, w - 1)];
                const QRgb sub = in[std::clamp(x - radius, 0, w - 1)];
                sr += qRed(add) - qRed(sub);
                sg += qGreen(add) - qGreen(sub);
                sb += qBlue(add) - qBlue(sub);
            }
        }
        // 垂直
        for (int x = 0; x < w; ++x) {
            int sr = 0, sg = 0, sb = 0;
            const int win = 2 * radius + 1;
            for (int y = -radius; y <= radius; ++y) {
                const QRgb p = reinterpret_cast<const QRgb*>(
                    tmp.constScanLine(std::clamp(y, 0, h - 1)))[x];
                sr += qRed(p); sg += qGreen(p); sb += qBlue(p);
            }
            for (int y = 0; y < h; ++y) {
                reinterpret_cast<QRgb*>(img.scanLine(y))[x] =
                    qRgb(sr / win, sg / win, sb / win);
                const QRgb add = reinterpret_cast<const QRgb*>(
                    tmp.constScanLine(std::clamp(y + radius + 1, 0, h - 1)))[x];
                const QRgb sub = reinterpret_cast<const QRgb*>(
                    tmp.constScanLine(std::clamp(y - radius, 0, h - 1)))[x];
                sr += qRed(add) - qRed(sub);
                sg += qGreen(add) - qGreen(sub);
                sb += qBlue(add) - qBlue(sub);
            }
        }
    }
    return img;
}

// 16f:16-bit 盒式模糊(与 8-bit 版逐行同构;QRgba64 通道 quint32 累加,
// 窗口 2r+1 有限,65535×win 远离 2^32;无符号差值经模运算自洽)。
// 注意:结果为 RGB-only 临时图(alpha 恒 65535),仅供 USM/降噪读 RGB 差值,
// 最终 alpha 从原像素回写;勿当完整图使用。
QImage boxBlurDeep(const QImage& src, int radius) {
    if (radius < 1 || src.isNull()) return src;
    QImage img = src;
    const int w = img.width(), h = img.height();
    QImage tmp(w, h, QImage::Format_RGBA64);
    for (int pass = 0; pass < 3; ++pass) {
        for (int y = 0; y < h; ++y) {
            const auto* in = reinterpret_cast<const QRgba64*>(img.constScanLine(y));
            auto* out = reinterpret_cast<QRgba64*>(tmp.scanLine(y));
            quint32 sr = 0, sg = 0, sb = 0;
            const int win = 2 * radius + 1;
            for (int x = -radius; x <= radius; ++x) {
                const QRgba64 p = in[std::clamp(x, 0, w - 1)];
                sr += p.red(); sg += p.green(); sb += p.blue();
            }
            for (int x = 0; x < w; ++x) {
                out[x] = qRgba64(quint16(sr / win), quint16(sg / win),
                                 quint16(sb / win), 65535);
                const QRgba64 add = in[std::clamp(x + radius + 1, 0, w - 1)];
                const QRgba64 sub = in[std::clamp(x - radius, 0, w - 1)];
                sr += add.red()   - sub.red();
                sg += add.green() - sub.green();
                sb += add.blue()  - sub.blue();
            }
        }
        for (int x = 0; x < w; ++x) {
            quint32 sr = 0, sg = 0, sb = 0;
            const int win = 2 * radius + 1;
            for (int y = -radius; y <= radius; ++y) {
                const QRgba64 p = reinterpret_cast<const QRgba64*>(
                    tmp.constScanLine(std::clamp(y, 0, h - 1)))[x];
                sr += p.red(); sg += p.green(); sb += p.blue();
            }
            for (int y = 0; y < h; ++y) {
                reinterpret_cast<QRgba64*>(img.scanLine(y))[x] =
                    qRgba64(quint16(sr / win), quint16(sg / win),
                            quint16(sb / win), 65535);
                const QRgba64 add = reinterpret_cast<const QRgba64*>(
                    tmp.constScanLine(std::clamp(y + radius + 1, 0, h - 1)))[x];
                const QRgba64 sub = reinterpret_cast<const QRgba64*>(
                    tmp.constScanLine(std::clamp(y - radius, 0, h - 1)))[x];
                sr += add.red()   - sub.red();
                sg += add.green() - sub.green();
                sb += add.blue()  - sub.blue();
            }
        }
    }
    return img;
}

// 位深分派:deep 走 16-bit 模糊(8-bit 版入口会 convertToFormat(ARGB32)
// 杀位深),8-bit 走原实现。
QImage blurFor(const QImage& src, int radius) {
    return janus::core::isDeepColor(src) ? boxBlurDeep(src, radius)
                                         : boxBlur(src, radius);
}

// USM：out = base + (base − blur(base, radius)) × amount。amount 可负（柔化）。
// 16f:行级归一化读写统一 8/16 位深——数学只有一份,位深适配在两端(D3)。
void unsharpInPlace(QImage& base, int radius, double amount) {
    if (radius < 1 || qFuzzyIsNull(amount)) return;
    const QImage blurred = blurFor(base, radius);
    const int w = base.width(), h = base.height();
    std::vector<float> rowP(size_t(w) * 4), rowQ(size_t(w) * 4);
    for (int y = 0; y < h; ++y) {
        janus::core::readNormalizedRow(base, y, rowP.data());
        janus::core::readNormalizedRow(blurred, y, rowQ.data());
        for (int x = 0; x < w; ++x) {
            for (int c = 0; c < 3; ++c) {   // alpha(c=3)原样
                const float p = rowP[size_t(x) * 4 + size_t(c)];
                const float q = rowQ[size_t(x) * 4 + size_t(c)];
                rowP[size_t(x) * 4 + size_t(c)] = float(p + (p - q) * amount);
            }
        }
        janus::core::writeNormalizedRow(base, y, rowP.data());   // 写入端钳制
    }
}

// RAW 扩展名（与内核 RawImageSource::rawExtensions 同表；插件不可达其私有源，
// 此处独立维护，改动需两处同步）。
const QSet<QString>& rawExtensionSet() {
    static const QSet<QString> kSet = {
        QStringLiteral("3fr"), QStringLiteral("ari"), QStringLiteral("arw"),
        QStringLiteral("bay"), QStringLiteral("cr2"), QStringLiteral("cr3"),
        QStringLiteral("crw"), QStringLiteral("dcr"), QStringLiteral("dng"),
        QStringLiteral("erf"), QStringLiteral("fff"), QStringLiteral("iiq"),
        QStringLiteral("k25"), QStringLiteral("kdc"), QStringLiteral("mef"),
        QStringLiteral("mos"), QStringLiteral("mrw"), QStringLiteral("nef"),
        QStringLiteral("nrw"), QStringLiteral("orf"), QStringLiteral("pef"),
        QStringLiteral("raf"), QStringLiteral("raw"), QStringLiteral("rwl"),
        QStringLiteral("rw2"), QStringLiteral("sr2"), QStringLiteral("srf"),
        QStringLiteral("srw"), QStringLiteral("x3f"),
    };
    return kSet;
}

QByteArray writerFormatFor(const QString& fmt) {
    if (fmt == QLatin1String("jpg"))  return QByteArrayLiteral("jpg");
    if (fmt == QLatin1String("tiff")) return QByteArrayLiteral("tiff");
    if (fmt == QLatin1String("heic")) return QByteArrayLiteral("heic");
    return {};
}

QColorSpace colorSpaceFor(const QString& name) {
    if (name == QLatin1String("Adobe RGB"))    return QColorSpace(QColorSpace::AdobeRgb);
    if (name == QLatin1String("Display P3"))   return QColorSpace(QColorSpace::DisplayP3);
    if (name == QLatin1String("ProPhoto RGB")) return QColorSpace(QColorSpace::ProPhotoRgb);
    return QColorSpace(QColorSpace::SRgb);
}

// (16f:prepareForEncode 提升公开,定义移至匿名 namespace 之后。)

}  // namespace

bool DevelopParams::isNeutral() const {
    return qFuzzyCompare(temperature, 5200.0) && qFuzzyIsNull(tint)
        && qFuzzyIsNull(exposure) && qFuzzyIsNull(contrast)
        && qFuzzyIsNull(highlights) && qFuzzyIsNull(shadows)
        && qFuzzyIsNull(whites) && qFuzzyIsNull(blacks)
        && qFuzzyIsNull(texture) && qFuzzyIsNull(clarity)
        && qFuzzyIsNull(dehaze) && qFuzzyIsNull(vibrance)
        && qFuzzyIsNull(saturation) && qFuzzyIsNull(sharpen)
        && qFuzzyIsNull(lumaNR) && qFuzzyIsNull(chromaNR) && !monochrome;
}

QVector<Preset> builtinPresets() {
    // 设计稿 raw.js PRESETS 逐字段转录（顺序即 chips 顺序）。
    auto make = [](double ex, double co, double hi, double sh, double wh,
                   double bl, double tex, double cl, double dh, double vi,
                   double sa) {
        DevelopParams p;
        p.exposure = ex; p.contrast = co; p.highlights = hi; p.shadows = sh;
        p.whites = wh; p.blacks = bl; p.texture = tex; p.clarity = cl;
        p.dehaze = dh; p.vibrance = vi; p.saturation = sa;
        return p;
    };
    return {
        {QStringLiteral("自动冲洗"), make(35, 18, -58, 44, 10, -14, 14, 20, 16, 28, 6)},
        {QStringLiteral("中性"),     make(8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)},
        {QStringLiteral("风光增强"), make(20, 30, -70, 50, 24, -28, 30, 42, 38, 44, 14)},
        {QStringLiteral("人像"),     make(28, 8, -34, 30, 6, -8, -12, -8, 4, 20, 4)},
        {QStringLiteral("高动态"),   make(24, 6, -88, 78, 18, -22, 22, 30, 30, 30, 8)},
        {QStringLiteral("黑白"),     make(22, 26, -40, 36, 14, -20, 24, 34, 18, -100, -100)},
    };
}

namespace {

// 参数入口规整：sidecar 是外部输入面，越界值（如 dehaze=2000）会造成
// 除零/inf 传播（Codex review 中级项）。非有限值回退默认。
double clampFinite(double v, double lo, double hi, double fallback) {
    if (!std::isfinite(v)) return fallback;
    return std::clamp(v, lo, hi);
}

DevelopParams sanitized(const DevelopParams& in) {
    DevelopParams p = in;
    p.temperature = clampFinite(p.temperature, 2000.0, 12000.0, 5200.0);
    for (double* bipolar : {&p.tint, &p.exposure, &p.contrast, &p.highlights,
                            &p.shadows, &p.whites, &p.blacks, &p.texture,
                            &p.clarity, &p.dehaze, &p.vibrance, &p.saturation})
        *bipolar = clampFinite(*bipolar, -100.0, 100.0, 0.0);
    for (double* unipolar : {&p.sharpen, &p.lumaNR, &p.chromaNR})
        *unipolar = clampFinite(*unipolar, 0.0, 100.0, 0.0);
    return p;
}

}  // namespace

// 编码准备：色彩空间转换 + 位深规整。developed 视为 sRGB 像素。
// 16f(D11 根治):16-bit TIFF 目标全程高位深——旧实现先 convertToFormat
// (RGB32) 把 16-bit 冲洗结果杀成 8-bit 再升回 RGBX64,是「假 16-bit」根源;
// 现高位深直通,8-bit 输入的升格行为(v×257)与旧实现等价。
QImage prepareForEncode(const QImage& developed, const QString& fmt,
                        int bitDepth, const QString& colorSpace) {
    const QColorSpace target = colorSpaceFor(colorSpace);
    if (fmt == QLatin1String("tiff") && bitDepth == 16) {
        QImage img = developed.convertToFormat(QImage::Format_RGBX64);
        img.setColorSpace(QColorSpace(QColorSpace::SRgb));
        if (target != img.colorSpace())
            img = img.convertedToColorSpace(target);   // 64 位上做色彩空间转换
        return img;
    }
    QImage img = developed.convertToFormat(QImage::Format_RGB32);
    img.setColorSpace(QColorSpace(QColorSpace::SRgb));
    if (target != img.colorSpace())
        img = img.convertedToColorSpace(target);
    return img;
}

QImage develop(const QImage& src, const DevelopParams& params) {
    if (src.isNull()) return {};
    // 16f:高位深源统一 RGBA64 工作格式,8-bit 维持 ARGB32;主循环与降噪
    // 循环经行级归一化读写(janus::core)通吃两种位深——七阶段数学核只有
    // 一份(设计 D3「归一化浮点在中间、位深适配在两端」)。
    QImage img = janus::core::isDeepColor(src)
        ? janus::core::toWorkingFormat(src)
        : src.convertToFormat(QImage::Format_ARGB32);
    const DevelopParams p = sanitized(params);
    if (p.isNeutral()) return img;

    // 预计算各阶段系数。
    const double td = (p.temperature - 5200.0) / 5200.0;   // 暖正冷负（raw.js 同式）
    const double rGain = 1.0 + 0.30 * td;
    const double bGain = 1.0 - 0.30 * td;
    const double tg = p.tint / 100.0;                       // 品红正 / 绿负
    const double gGain  = 1.0 - 0.12 * tg;
    const double rbTint = 1.0 + 0.06 * tg;
    const double expMul = std::pow(2.0, p.exposure / 100.0 * 1.5);
    const double dz = p.dehaze / 100.0;
    const double dzBlack = 0.05 * dz;                       // 去雾：黑点下压
    const double contrastF =
        1.0 + p.contrast / 100.0 * 0.85 + std::max(0.0, dz) * 0.15;
    const double satBase = std::max(0.0, 1.0 + p.saturation / 100.0)
        * (1.0 + std::max(0.0, dz) * 0.10);
    const double vib = p.vibrance / 100.0;

    const int w = img.width(), h = img.height();
    std::vector<float> rowBuf(size_t(w) * 4);
    for (int y = 0; y < h; ++y) {
        janus::core::readNormalizedRow(img, y, rowBuf.data());
        for (int x = 0; x < w; ++x) {
            float* px = rowBuf.data() + size_t(x) * 4;   // RGBA;alpha 原样回写
            double r = px[0], g = px[1], b = px[2];
            // 1. 白平衡
            r *= rGain * rbTint; g *= gGain; b *= bGain * rbTint;
            // 2. 曝光
            r *= expMul; g *= expMul; b *= expMul;
            // 3. 去雾黑点
            if (!qFuzzyIsNull(dzBlack)) {
                const double d = 1.0 - dzBlack;
                r = (r - dzBlack) / d; g = (g - dzBlack) / d; b = (b - dzBlack) / d;
            }
            // 4. 影调还原（按亮度权重整体平移，保色相）
            const double luma = clamp01(lumaOf(r, g, b));
            const double hiW = smoothstepd(0.45, 0.95, luma);
            const double shW = 1.0 - smoothstepd(0.05, 0.55, luma);
            const double whW = luma * luma * luma;
            const double blW = (1.0 - luma) * (1.0 - luma) * (1.0 - luma);
            const double delta = p.highlights / 100.0 * 0.35 * hiW
                               + p.shadows    / 100.0 * 0.35 * shW
                               + p.whites     / 100.0 * 0.15 * whW
                               + p.blacks     / 100.0 * 0.15 * blW;
            r += delta; g += delta; b += delta;
            // 5. 对比度（围绕中灰）
            r = (r - 0.5) * contrastF + 0.5;
            g = (g - 0.5) * contrastF + 0.5;
            b = (b - 0.5) * contrastF + 0.5;
            // 6. 饱和度 / 自然饱和度（低饱和像素受 vibrance 加权更强）
            const double l2 = lumaOf(r, g, b);
            const double satLevel = clamp01(std::max({r, g, b}) - std::min({r, g, b}));
            const double f = satBase * std::max(0.0, 1.0 + vib * (1.0 - satLevel));
            r = l2 + (r - l2) * f;
            g = l2 + (g - l2) * f;
            b = l2 + (b - l2) * f;
            // 7. 单色（相机配置）
            if (p.monochrome) { const double m = lumaOf(r, g, b); r = g = b = m; }
            px[0] = float(clamp01(r));
            px[1] = float(clamp01(g));
            px[2] = float(clamp01(b));
        }
        janus::core::writeNormalizedRow(img, y, rowBuf.data());
    }

    // 细节多趟（参数非零才做，避免无谓卷积）。
    const int clarityR = std::max(2, std::min(w, h) / 48);
    if (!qFuzzyIsNull(p.clarity))
        unsharpInPlace(img, clarityR, p.clarity / 100.0 * 0.55);
    if (!qFuzzyIsNull(p.texture))
        unsharpInPlace(img, 2, p.texture / 100.0 * 0.45);
    if (p.sharpen > 0.0)
        unsharpInPlace(img, 1, p.sharpen / 100.0 * 0.8);
    if (p.lumaNR > 0.0 || p.chromaNR > 0.0) {
        // 降噪：往模糊图回混。明度/色度分离的简化实现——明度用小半径、
        // 色度用大半径分别混合。行级归一化读写,位深无关。
        const QImage soft1 = blurFor(img, 1);
        const QImage soft2 = (p.chromaNR > 0.0) ? blurFor(img, 3) : QImage();
        const double lm = p.lumaNR / 100.0 * 0.6;
        const double cm = p.chromaNR / 100.0 * 0.8;
        std::vector<float> rowS1(size_t(w) * 4), rowS2(size_t(w) * 4);
        for (int y = 0; y < h; ++y) {
            janus::core::readNormalizedRow(img, y, rowBuf.data());
            janus::core::readNormalizedRow(soft1, y, rowS1.data());
            if (!soft2.isNull()) janus::core::readNormalizedRow(soft2, y, rowS2.data());
            for (int x = 0; x < w; ++x) {
                float* px = rowBuf.data() + size_t(x) * 4;
                double r = px[0], g = px[1], b = px[2];
                if (lm > 0.0) {
                    const float* s1 = rowS1.data() + size_t(x) * 4;
                    const double ln = lumaOf(s1[0], s1[1], s1[2]);
                    const double lc = lumaOf(r, g, b);
                    const double dl = (ln - lc) * lm;
                    r += dl; g += dl; b += dl;
                }
                if (!soft2.isNull() && cm > 0.0) {
                    const float* s2 = rowS2.data() + size_t(x) * 4;
                    const double lc = lumaOf(r, g, b);
                    const double l2s = lumaOf(s2[0], s2[1], s2[2]);
                    const double nr = s2[0] - l2s;
                    const double ng = s2[1] - l2s;
                    const double nb = s2[2] - l2s;
                    r = lc + ((r - lc) * (1.0 - cm) + nr * cm);
                    g = lc + ((g - lc) * (1.0 - cm) + ng * cm);
                    b = lc + ((b - lc) * (1.0 - cm) + nb * cm);
                }
                px[0] = float(clamp01(r));
                px[1] = float(clamp01(g));
                px[2] = float(clamp01(b));
            }
            janus::core::writeNormalizedRow(img, y, rowBuf.data());
        }
    }
    return img;
}

bool isRawFile(const QString& path) {
    return rawExtensionSet().contains(QFileInfo(path).suffix().toLower());
}

QImage loadRawFullSize(const QString& path) {
#if JANUS_CONVERT_HAS_LIBRAW
    if (!isRawFile(path)) return {};
    LibRaw raw;
#ifdef Q_OS_WIN
    if (raw.open_file(reinterpret_cast<const wchar_t*>(path.utf16()))
        != LIBRAW_SUCCESS) return {};
#else
    const QByteArray bytes = path.toUtf8();
    if (raw.open_file(bytes.constData()) != LIBRAW_SUCCESS) return {};
#endif
    // H5a:解码前像素闸(审查发现 H5,Codex 复核 P1)——按【传感器缓冲】
    // raw_width×raw_height(unpack 分配的真实驱动)判超限,而非裁切后的
    // iwidth/iheight(畸形头可声称极小 active 区却保留巨大缓冲绕过);零/非法
    // 尺寸一并拒绝。超 512MP 直接返回空,防 demosaic 巨额分配 OOM。合法相机
    // RAW(含中画幅约 1 亿像素)远低于上限。
    const int rawW = int(raw.imgdata.sizes.raw_width);
    const int rawH = int(raw.imgdata.sizes.raw_height);
    if (rawW <= 0 || rawH <= 0
        || janus::core::chooseTarget(QSize(rawW, rawH), {}).action
               == janus::core::DecodeDecision::Reject)
        return {};
    if (raw.unpack() != LIBRAW_SUCCESS) return {};
    raw.imgdata.params.use_camera_wb = 1;   // 冲洗基底用相机白平衡
    // 16f:16-bit 冲洗基底(设计 D7 同源)。布局假设(native 序紧凑行)与
    // core RawImageSource 一致,留真实样张人工验证;8-bit 分支保留作容错。
    // 与 core 的差异:此处只接冲洗后的 3 通道 RGB bitmap(dcraw_process 输出
    // 形态),core 侧另支持 1/4 通道——覆盖面收窄是有意为之,勿盲目同步。
    raw.imgdata.params.output_bps   = 16;
    if (raw.dcraw_process() != LIBRAW_SUCCESS) return {};
    int status = LIBRAW_SUCCESS;
    libraw_processed_image_t* mem = raw.dcraw_make_mem_image(&status);
    if (!mem || status != LIBRAW_SUCCESS) {
        if (mem) LibRaw::dcraw_clear_mem(mem);
        return {};
    }
    QImage out;
    if (mem->type == LIBRAW_IMAGE_BITMAP && mem->colors == 3 && mem->bits == 16
        && qsizetype(mem->width) * mem->height * 3 * 2 <= qsizetype(mem->data_size)) {
        QImage img(mem->width, mem->height, QImage::Format_RGBA64);
        if (!img.isNull()) {
            const auto* srcPx = reinterpret_cast<const quint16*>(mem->data);
            for (int y = 0; y < int(mem->height); ++y) {
                auto* dst = reinterpret_cast<QRgba64*>(img.scanLine(y));
                const quint16* row = srcPx + qsizetype(y) * mem->width * 3;
                for (int x = 0; x < int(mem->width); ++x)
                    dst[x] = qRgba64(row[x * 3], row[x * 3 + 1], row[x * 3 + 2], 0xFFFF);
            }
            out = img;
        }
    } else if (mem->type == LIBRAW_IMAGE_BITMAP && mem->colors == 3 && mem->bits == 8
               && qsizetype(mem->width) * mem->height * 3 <= qsizetype(mem->data_size)) {
        out = QImage(mem->data, mem->width, mem->height, mem->width * 3,
                     QImage::Format_RGB888).copy();
    }
    LibRaw::dcraw_clear_mem(mem);
    return out;
#else
    Q_UNUSED(path);
    return {};   // 无 LibRaw 构建（引擎单测）：降级为不可全尺寸解码
#endif
}

QList<int> allowedBitDepths(const QString& fmt) {
    if (fmt == QLatin1String("jpg"))  return {8};
    // 设计稿 FMT_BIT 写 heic:[8,10]，但位深段选只有 8/16 且 Qt 编码器无
    // 10-bit HEIC 输出——按 UI 与真实编码能力收敛为 8（Codex review 高级项）。
    if (fmt == QLatin1String("heic")) return {8};
    if (fmt == QLatin1String("tiff")) return {8, 16};
    if (fmt == QLatin1String("dng"))  return {16};
    return {8};
}

bool formatWritable(const QString& fmt) {
    const QByteArray wf = writerFormatFor(fmt);
    if (wf.isEmpty()) return false;   // dng：无编码器
    return QImageWriter::supportedImageFormats().contains(wf);
}

QStringList colorSpaceNames() {
    return {QStringLiteral("sRGB"), QStringLiteral("Adobe RGB"),
            QStringLiteral("Display P3"), QStringLiteral("ProPhoto RGB")};
}

bool encodeTo(const QString& targetPath, const QImage& developed,
              const QString& fmt, int bitDepth, int quality,
              const QString& colorSpace) {
    if (developed.isNull() || !formatWritable(fmt)) return false;
    const QImage out = prepareForEncode(developed, fmt, bitDepth, colorSpace);
    QSaveFile file(targetPath);   // 原子提交：失败不触碰既有目标
    if (!file.open(QIODevice::WriteOnly)) return false;
    QImageWriter writer(&file, writerFormatFor(fmt));
    if (fmt == QLatin1String("jpg") || fmt == QLatin1String("heic"))
        writer.setQuality(std::clamp(quality, 1, 100));
    if (!writer.write(out)) return false;
    return file.commit();
}

qint64 estimateBytes(const QImage& preview, qint64 fullPixelCount,
                     const QString& fmt, int bitDepth, int quality) {
    if (preview.isNull() || fullPixelCount <= 0 || !formatWritable(fmt)) return 0;
    const QImage out = prepareForEncode(preview, fmt, bitDepth,
                                        QStringLiteral("sRGB"));
    QBuffer buf;
    buf.open(QIODevice::WriteOnly);
    QImageWriter writer(&buf, writerFormatFor(fmt));
    if (fmt == QLatin1String("jpg") || fmt == QLatin1String("heic"))
        writer.setQuality(std::clamp(quality, 1, 100));
    if (!writer.write(out)) return 0;
    const qint64 previewPixels =
        qint64(preview.width()) * qint64(preview.height());
    if (previewPixels <= 0) return 0;
    return qint64(double(buf.data().size()) * double(fullPixelCount)
                  / double(previewPixels));
}

QString sidecarPathFor(const QString& sourcePath) {
    return sourcePath + QStringLiteral(".janusdev.json");
}

bool saveSidecar(const QString& sourcePath, const DevelopParams& p) {
    QJsonObject o;
    o[QStringLiteral("temperature")] = p.temperature;
    o[QStringLiteral("tint")]        = p.tint;
    o[QStringLiteral("exposure")]    = p.exposure;
    o[QStringLiteral("contrast")]    = p.contrast;
    o[QStringLiteral("highlights")]  = p.highlights;
    o[QStringLiteral("shadows")]     = p.shadows;
    o[QStringLiteral("whites")]      = p.whites;
    o[QStringLiteral("blacks")]      = p.blacks;
    o[QStringLiteral("texture")]     = p.texture;
    o[QStringLiteral("clarity")]     = p.clarity;
    o[QStringLiteral("dehaze")]      = p.dehaze;
    o[QStringLiteral("vibrance")]    = p.vibrance;
    o[QStringLiteral("saturation")]  = p.saturation;
    o[QStringLiteral("sharpen")]     = p.sharpen;
    o[QStringLiteral("lumaNR")]      = p.lumaNR;
    o[QStringLiteral("chromaNR")]    = p.chromaNR;
    o[QStringLiteral("monochrome")]  = p.monochrome;
    QSaveFile file(sidecarPathFor(sourcePath));
    if (!file.open(QIODevice::WriteOnly)) return false;
    file.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
    return file.commit();
}

bool loadSidecar(const QString& sourcePath, DevelopParams* out) {
    if (!out) return false;
    QFile file(sidecarPathFor(sourcePath));
    if (!file.open(QIODevice::ReadOnly)) return false;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject()) return false;
    const QJsonObject o = doc.object();
    DevelopParams p;
    p.temperature = o.value(QStringLiteral("temperature")).toDouble(5200.0);
    p.tint        = o.value(QStringLiteral("tint")).toDouble();
    p.exposure    = o.value(QStringLiteral("exposure")).toDouble();
    p.contrast    = o.value(QStringLiteral("contrast")).toDouble();
    p.highlights  = o.value(QStringLiteral("highlights")).toDouble();
    p.shadows     = o.value(QStringLiteral("shadows")).toDouble();
    p.whites      = o.value(QStringLiteral("whites")).toDouble();
    p.blacks      = o.value(QStringLiteral("blacks")).toDouble();
    p.texture     = o.value(QStringLiteral("texture")).toDouble();
    p.clarity     = o.value(QStringLiteral("clarity")).toDouble();
    p.dehaze      = o.value(QStringLiteral("dehaze")).toDouble();
    p.vibrance    = o.value(QStringLiteral("vibrance")).toDouble();
    p.saturation  = o.value(QStringLiteral("saturation")).toDouble();
    p.sharpen     = o.value(QStringLiteral("sharpen")).toDouble();
    p.lumaNR      = o.value(QStringLiteral("lumaNR")).toDouble();
    p.chromaNR    = o.value(QStringLiteral("chromaNR")).toDouble();
    p.monochrome  = o.value(QStringLiteral("monochrome")).toBool();
    *out = p;
    return true;
}

}  // namespace convert_engine
