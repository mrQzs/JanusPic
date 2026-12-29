#include "janus/core/DisplayColor.h"

#include "janus/base/ParallelStrips.h"
#include "janus/core/Precision.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
// QGuiApplication removed: core is decoupled from GUI screen objects
#include <QRgb>
#include <QRgba64>
#include <QThread>
// QScreen removed: core uses DisplayScreenDescriptor + CorePlatformRegistry

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "janus/core/CorePlatformRegistry.h"

// Platform monitor ICC probing is delegated to IMonitorColorProfileProvider.
// (CorePlatformRegistry resolves OS-specific WCS/ColorSync/X11/OHOS backends.)





namespace janus::core {
namespace {

constexpr qint64 kMaxIccFileBytes = 16LL * 1024 * 1024;
constexpr float  kSdrReferenceWhiteNits = 203.0f;

// SMPTE ST 2084 PQ EOTF -> linear light normalized to SDR reference white (203 nits = 1.0).
inline float pqToLinearSdrRef(float n) noexcept {
    n = std::clamp(n, 0.0f, 1.0f);
    constexpr float m1 = 2610.0f / 16384.0f;
    constexpr float m2 = (2523.0f / 4096.0f) * 128.0f;
    constexpr float c1 = 3424.0f / 4096.0f;
    constexpr float c2 = (2413.0f / 4096.0f) * 32.0f;
    constexpr float c3 = (2392.0f / 4096.0f) * 32.0f;
    const float np = std::pow(n, 1.0f / m2);
    const float num = std::max(0.0f, np - c1);
    const float den = c2 - c3 * np;
    if (den <= 1e-7f) return 10000.0f / kSdrReferenceWhiteNits;
    const float linear01 = std::pow(num / den, 1.0f / m1);
    return (linear01 * 10000.0f) / kSdrReferenceWhiteNits;
}

// ARIB STD-B67 HLG inverse OETF -> linear scene light scaled to ~4.0 peak over SDR white.
inline float hlgToLinearSdrRef(float e) noexcept {
    e = std::clamp(e, 0.0f, 1.0f);
    constexpr float a = 0.17883277f;
    constexpr float b = 0.28466892f;
    constexpr float c = 0.55991073f;
    float linear = 0.0f;
    if (e <= 0.5f) {
        linear = (e * e) / 3.0f;
    } else {
        linear = (std::exp((e - c) / a) + b) / 12.0f;
    }
    return linear * 4.0f;
}

inline void bt2020ToRec709(float& r, float& g, float& b) noexcept {
    const float nr =  1.6604910f * r - 0.5876411f * g - 0.0728499f * b;
    const float ng = -0.1245505f * r + 1.1328999f * g - 0.0083494f * b;
    const float nb = -0.0181508f * r - 0.1005789f * g + 1.1187297f * b;
    r = std::max(0.0f, nr);
    g = std::max(0.0f, ng);
    b = std::max(0.0f, nb);
}

inline float toneMapValue(float x, ToneMapMode mode) noexcept {
    if (!std::isfinite(x) || x <= 0.0f) return 0.0f;
    switch (mode) {
    case ToneMapMode::Aces: {
        constexpr float a = 2.51f;
        constexpr float b = 0.03f;
        constexpr float c = 2.43f;
        constexpr float d = 0.59f;
        constexpr float e = 0.14f;
        const float den = x * (c * x + d) + e;
        return den > 0.0f ? std::clamp((x * (a * x + b)) / den, 0.0f, 1.0f) : 0.0f;
    }
    case ToneMapMode::Reinhard:
        return std::clamp(x / (1.0f + x), 0.0f, 1.0f);
    case ToneMapMode::Linear:
        return std::clamp(x, 0.0f, 1.0f);
    }
    return std::clamp(x, 0.0f, 1.0f);
}

inline quint8 linearToSrgb8(float c) noexcept {
    c = std::clamp(c, 0.0f, 1.0f);
    const float enc = (c <= 0.0031308f)
        ? (12.92f * c)
        : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
    return quint8(std::clamp(int(std::lround(enc * 255.0f)), 0, 255));
}

struct HdrFastTables {
    std::array<float, 256> pq8Linear{};
    std::array<float, 256> hlg8Linear{};
    std::vector<float> pq16Linear;    // 65,536 floats (256 KiB, allocated lazily once)
    std::vector<float> hlg16Linear;   // 65,536 floats (256 KiB, allocated lazily once)
    std::array<float, 256> srgbThresholds{};
    std::array<quint8, 1025> fineSrgb{};
    std::array<quint8, 4097> coarseSrgb{};
};

const HdrFastTables& hdrFastTables() {
    static const HdrFastTables kTab = []() {
        HdrFastTables t{};
        for (int i = 0; i < 256; ++i) {
            const float n = float(i) / 255.0f;
            t.pq8Linear[size_t(i)]  = pqToLinearSdrRef(n);
            t.hlg8Linear[size_t(i)] = hlgToLinearSdrRef(n);
        }
        t.pq16Linear.resize(65536);
        t.hlg16Linear.resize(65536);
        for (int i = 0; i < 65536; ++i) {
            const float n = float(i) / 65535.0f;
            t.pq16Linear[size_t(i)]  = pqToLinearSdrRef(n);
            t.hlg16Linear[size_t(i)] = hlgToLinearSdrRef(n);
        }
        for (int k = 0; k < 255; ++k) {
            const double s = (double(k) + 0.5) / 255.0;
            const double lin = (s <= 0.04045) ? (s / 12.92) : std::pow((s + 0.055) / 1.055, 2.4);
            t.srgbThresholds[size_t(k)] = float(lin);
        }
        t.srgbThresholds[255] = 2.0f;
        for (int i = 0; i <= 1024; ++i) {
            t.fineSrgb[size_t(i)] = linearToSrgb8(float(i) / 32768.0f);
        }
        for (int i = 0; i <= 4096; ++i) {
            t.coarseSrgb[size_t(i)] = linearToSrgb8(float(i) / 4096.0f);
        }
        return t;
    }();
    return kTab;
}

inline quint8 linearToSrgb8Fast(float c, const HdrFastTables& tab) noexcept {
    if (!(c > 0.0f)) return 0;
    if (c >= 1.0f) return 255;
    int est = (c < 0.03125f)
        ? int(tab.fineSrgb[size_t(int(c * 32768.0f))])
        : int(tab.coarseSrgb[size_t(int(c * 4096.0f))]);
    if (est < 255 && c >= tab.srgbThresholds[size_t(est)]) ++est;
    else if (est > 0 && c < tab.srgbThresholds[size_t(est - 1)]) --est;
    return quint8(est);
}

QImage renderPqOrHlgToSrgb8(const QImage& source, HdrTransfer transfer,
                            const DisplayColorSettings& settings) {
    const QImage work = isDeepColor(source)
        ? (source.format() == QImage::Format_RGBA64
               ? source : source.convertToFormat(QImage::Format_RGBA64))
        : (source.format() == QImage::Format_ARGB32
               ? source : source.convertToFormat(QImage::Format_ARGB32));
    if (work.isNull()) return {};

    const int w = work.width();
    const int h = work.height();
    QImage out(w, h, QImage::Format_ARGB32);
    if (out.isNull()) return {};

    const auto srcPrimaries = source.colorSpace().isValid()
        ? source.colorSpace().primaries()
        : QColorSpace::Primaries::SRgb;
    const bool isBt2020 = (srcPrimaries == QColorSpace::Primaries::Bt2020);
    // Preserve non-sRGB/non-BT.2020 HDR primaries (e.g. Display-P3 HLG/PQ) so
    // applyMonitorIccSinglePass converts accurately in one pass.
    if (!isBt2020 && srcPrimaries != QColorSpace::Primaries::SRgb
        && srcPrimaries != QColorSpace::Primaries::Custom) {
        const QColorSpace tagged(srcPrimaries, QColorSpace::TransferFunction::SRgb);
        out.setColorSpace(tagged.isValid() ? tagged : QColorSpace(QColorSpace::SRgb));
    } else {
        out.setColorSpace(QColorSpace::SRgb);
    }
    const ToneMapMode tm = settings.hdrToneMapToSdr
        ? settings.hdrToneMapMode : ToneMapMode::Linear;
    const bool deep = (work.format() == QImage::Format_RGBA64);
    const HdrFastTables& tab = hdrFastTables();
    const float* lin16 = (transfer == HdrTransfer::Pq) ? tab.pq16Linear.data() : tab.hlg16Linear.data();
    const float* lin8  = (transfer == HdrTransfer::Pq) ? tab.pq8Linear.data()  : tab.hlg8Linear.data();

    const uchar* srcBase = work.constBits();
    const qsizetype srcBpl = work.bytesPerLine();
    uchar* dstBase = out.bits();
    const qsizetype dstBpl = out.bytesPerLine();
    const int workers = (qint64(w) * h >= (1 << 16))
        ? std::clamp(QThread::idealThreadCount(), 1, 16)
        : 1;

    if (!isBt2020) {
        // Channel-separable fast path: pre-bake 1D EOTF + toneMap + sRGB8 LUT!
        if (deep) {
            std::vector<quint8> lut16(65536);
            for (int i = 0; i < 65536; ++i)
                lut16[size_t(i)] = linearToSrgb8Fast(toneMapValue(lin16[i], tm), tab);
            janus::base::parallelForStrips(h, workers, [&](int y0, int y1) noexcept {
                const quint8* l = lut16.data();
                for (int y = y0; y < y1; ++y) {
                    const auto* src64 = reinterpret_cast<const QRgba64*>(srcBase + size_t(y) * size_t(srcBpl));
                    auto* dst = reinterpret_cast<QRgb*>(dstBase + size_t(y) * size_t(dstBpl));
                    for (int x = 0; x < w; ++x) {
                        const QRgba64 px = src64[x];
                        const quint8 ao = quint8((int(px.alpha()) * 255 + 32767) / 65535);
                        dst[x] = qRgba(l[px.red()], l[px.green()], l[px.blue()], ao);
                    }
                }
            });
        } else {
            std::array<quint8, 256> lut8{};
            for (int i = 0; i < 256; ++i)
                lut8[size_t(i)] = linearToSrgb8Fast(toneMapValue(lin8[i], tm), tab);
            janus::base::parallelForStrips(h, workers, [&](int y0, int y1) noexcept {
                const quint8* l = lut8.data();
                for (int y = y0; y < y1; ++y) {
                    const auto* src32 = reinterpret_cast<const QRgb*>(srcBase + size_t(y) * size_t(srcBpl));
                    auto* dst = reinterpret_cast<QRgb*>(dstBase + size_t(y) * size_t(dstBpl));
                    for (int x = 0; x < w; ++x) {
                        const QRgb px = src32[x];
                        dst[x] = qRgba(l[qRed(px)], l[qGreen(px)], l[qBlue(px)], qAlpha(px));
                    }
                }
            });
        }
        return out;
    }

    // BT.2020 -> Rec.709 coupled 3x3 matrix path (zero pow/exp per pixel via EOTF & sRGB8 LUTs).
    janus::base::parallelForStrips(h, workers, [&](int y0, int y1) noexcept {
        for (int y = y0; y < y1; ++y) {
            auto* dst = reinterpret_cast<QRgb*>(dstBase + size_t(y) * size_t(dstBpl));
            if (deep) {
                const auto* src64 = reinterpret_cast<const QRgba64*>(srcBase + size_t(y) * size_t(srcBpl));
                for (int x = 0; x < w; ++x) {
                    const QRgba64 px = src64[x];
                    float lr = lin16[px.red()];
                    float lg = lin16[px.green()];
                    float lb = lin16[px.blue()];
                    bt2020ToRec709(lr, lg, lb);
                    const quint8 ao = quint8((int(px.alpha()) * 255 + 32767) / 65535);
                    dst[x] = qRgba(linearToSrgb8Fast(toneMapValue(lr, tm), tab),
                                   linearToSrgb8Fast(toneMapValue(lg, tm), tab),
                                   linearToSrgb8Fast(toneMapValue(lb, tm), tab),
                                   ao);
                }
            } else {
                const auto* src32 = reinterpret_cast<const QRgb*>(srcBase + size_t(y) * size_t(srcBpl));
                for (int x = 0; x < w; ++x) {
                    const QRgb px = src32[x];
                    float lr = lin8[qRed(px)];
                    float lg = lin8[qGreen(px)];
                    float lb = lin8[qBlue(px)];
                    bt2020ToRec709(lr, lg, lb);
                    dst[x] = qRgba(linearToSrgb8Fast(toneMapValue(lr, tm), tab),
                                   linearToSrgb8Fast(toneMapValue(lg, tm), tab),
                                   linearToSrgb8Fast(toneMapValue(lb, tm), tab),
                                   qAlpha(px));
                }
            }
        }
    });
    return out;
}

QImage applyMonitorIccSinglePass(QImage sdrImage, const DisplayProfileInfo& monitor,
                                 const DisplayColorSettings& settings) {
    if (sdrImage.isNull()) return sdrImage;
    if (!settings.iccEnabled) {
        return isDeepColor(sdrImage)
            ? sdrImage.convertToFormat(QImage::Format_ARGB32)
            : sdrImage;
    }
    const QColorSpace targetCs = (monitor.customIcc && !monitor.fallback && monitor.colorSpace.isValidTarget())
        ? monitor.colorSpace
        : QColorSpace(QColorSpace::SRgb);
    const QColorSpace srcCs = sdrImage.colorSpace().isValid()
        ? sdrImage.colorSpace()
        : QColorSpace(QColorSpace::SRgb);

    // Avoid calling setColorSpace() on untagged images when no transform is needed,
    // which would detach QImage COW storage and double PyramidRenderer tile memory.
    if (srcCs != targetCs) {
        if (!sdrImage.colorSpace().isValid())
            sdrImage.setColorSpace(QColorSpace::SRgb);
        const auto fmt = sdrImage.format();
        const bool grayish = fmt == QImage::Format_Grayscale8 || fmt == QImage::Format_Grayscale16
                          || fmt == QImage::Format_Alpha8 || fmt == QImage::Format_Mono
                          || fmt == QImage::Format_MonoLSB;
        if (grayish)
            sdrImage = sdrImage.convertToFormat(QImage::Format_ARGB32);
        QImage converted = sdrImage.convertedToColorSpace(targetCs);
        if (!converted.isNull()) sdrImage = std::move(converted);
    }
    return isDeepColor(sdrImage)
        ? sdrImage.convertToFormat(QImage::Format_ARGB32)
        : sdrImage;
}

DisplayProfileInfo profileFromMonitorIccResult(const janus::spi::MonitorIccResult& res,
                                               const QString& fallbackScreenName) {
    const QString screen = res.screenId.empty()
        ? fallbackScreenName
        : QString::fromUtf8(res.screenId.data(), qsizetype(res.screenId.size()));
    const QString profilePath = QString::fromUtf8(res.profilePath.data(), qsizetype(res.profilePath.size()));
    if (!res.iccBytes.empty()) {
        const QByteArray bytes(reinterpret_cast<const char*>(res.iccBytes.data()),
                               qsizetype(res.iccBytes.size()));
        const QString descHint = QString::fromUtf8(res.description.data(), qsizetype(res.description.size()));
        return loadDisplayProfileFromBytes(bytes, screen, profilePath, descHint);
    }
    if (!profilePath.isEmpty()) {
        return loadDisplayProfileFromFile(profilePath, screen);
    }
    DisplayProfileInfo info;
    info.screenName = screen;
    info.description = QStringLiteral("sRGB");
    info.colorSpace = QColorSpace(QColorSpace::SRgb);
    return info;
}

// Helper for platform-agnostic ICC validation lives in loadDisplayProfileFromBytes below.
// Keeping helper block size aligned for translation source line stability.
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//


}  // namespace

HdrImageInfo inspectHdrImage(const QImage& image) noexcept {
    if (image.isNull()) return {};
    if (isFloatImageFormat(image.format())) return {HdrTransfer::LinearFloat};
    const QColorSpace cs = image.colorSpace();
    if (cs.isValid()) {
        if (cs.transferFunction() == QColorSpace::TransferFunction::St2084)
            return {HdrTransfer::Pq};
        if (cs.transferFunction() == QColorSpace::TransferFunction::Hlg)
            return {HdrTransfer::Hlg};
    }
    return {HdrTransfer::Sdr};
}

DisplayProfileInfo loadDisplayProfileFromFile(const QString& iccPath,
                                              const QString& screenName) {
    DisplayProfileInfo info;
    info.screenName = screenName;
    info.profilePath = iccPath;
    info.description = QStringLiteral("sRGB");
    info.colorSpace = QColorSpace(QColorSpace::SRgb);

    if (iccPath.trimmed().isEmpty()) return info;

    QFile f(iccPath);
    if (!f.open(QIODevice::ReadOnly)) {
        info.fallback = true;
        info.fallbackReason = qtTrId("无法读取显示器 ICC 配置文件，已回退到 sRGB。");
        return info;
    }
    const QByteArray bytes = f.read(kMaxIccFileBytes + 1);
    if (bytes.isEmpty() || bytes.size() > kMaxIccFileBytes) {
        info.fallback = true;
        info.fallbackReason = qtTrId("显示器 ICC 配置文件大小异常，已回退到 sRGB。");
        return info;
    }
    const QColorSpace cs = QColorSpace::fromIccProfile(bytes);
    if (!cs.isValid() || cs.colorModel() != QColorSpace::ColorModel::Rgb || !cs.isValidTarget()) {
        info.fallback = true;
        info.fallbackReason = qtTrId("显示器 ICC 配置文件无效或非 RGB 色彩空间，已回退到 sRGB。");
        return info;
    }
    info.colorSpace = cs;
    info.description = cs.description().trimmed();
    if (info.description.isEmpty())
        info.description = QFileInfo(iccPath).completeBaseName();
    info.customIcc = (cs != QColorSpace(QColorSpace::SRgb));
    info.fallback = false;
    return info;
}

DisplayProfileInfo detectMonitorProfile(const DisplayScreenDescriptor& screen) {
    DisplayProfileInfo info;
    info.screenName = screen.screenName;
    info.description = QStringLiteral("sRGB");
    info.colorSpace = QColorSpace(QColorSpace::SRgb);

    const QString trimmedName = screen.screenName.trimmed();
    if (trimmedName.isEmpty() && screen.nativeDisplayHandle == 0 && screen.platformToken.isEmpty()) {
        return info;
    }

    if (const auto provider = CorePlatformRegistry::monitorColorProfileProvider()) {
        const QByteArray nameUtf8 = trimmedName.toUtf8();
        janus::spi::MonitorQuery q;
        q.screenId = std::string_view(nameUtf8.constData(), size_t(nameUtf8.size()));
        q.nativeDisplayHandle = uint64_t(screen.nativeDisplayHandle);
        q.platformToken = std::string_view(screen.platformToken.constData(), size_t(screen.platformToken.size()));
        const auto res = provider->queryProfileForScreen(q);
        return profileFromMonitorIccResult(res, screen.screenName);
    }
    return info;
    //
    //
    //
}

DisplayProfileInfo detectMonitorProfile(const QString& screenName) {
    DisplayScreenDescriptor desc;
    desc.screenName = screenName;
    return detectMonitorProfile(desc);
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
    //
}

QImage convertImageForDisplay(const QImage& source,
                              const DisplayProfileInfo& monitor,
                              const DisplayColorSettings& settings,
                              const FloatPreviewOptions& floatOpts) {
    if (source.isNull()) return {};
    const HdrImageInfo hdr = inspectHdrImage(source);
    if (hdr.transfer == HdrTransfer::LinearFloat) {
        FloatPreviewOptions eff = floatOpts;
        eff.toneMap = settings.hdrToneMapToSdr ? settings.hdrToneMapMode : ToneMapMode::Linear;
        QImage sdr = renderFloatPreview(source, eff);
        return applyMonitorIccSinglePass(std::move(sdr), monitor, settings);
    }
    if (hdr.transfer == HdrTransfer::Pq || hdr.transfer == HdrTransfer::Hlg) {
        QImage sdr = renderPqOrHlgToSrgb8(source, hdr.transfer, settings);
        return applyMonitorIccSinglePass(std::move(sdr), monitor, settings);
    }
    return applyMonitorIccSinglePass(source, monitor, settings);
}

QString formatDisplayColorBadge(const HdrImageInfo& hdr,
                                const DisplayProfileInfo& monitor,
                                const DisplayColorSettings& settings) {
    QStringList parts;
    if (hdr.isHdr()) {
        const QString kind = hdr.transfer == HdrTransfer::Pq          ? QStringLiteral("PQ")
                           : hdr.transfer == HdrTransfer::Hlg         ? QStringLiteral("HLG")
                                                                      : qtTrId("浮点");
        parts << (settings.hdrToneMapToSdr
                      ? qtTrId("HDR (%1) → SDR").arg(kind)
                      : qtTrId("HDR (%1)").arg(kind));
    }
    if (!settings.iccEnabled) {
        parts << qtTrId("ICC 关");
    } else if (monitor.fallback) {
        parts << qtTrId("sRGB（回退）");
    } else if (monitor.customIcc) {
        QString name = monitor.description;
        if (name.size() > 24) name = name.left(23) + QStringLiteral("…");
        parts << QStringLiteral("ICC: %1").arg(name);
    } else if (!hdr.isHdr()) {
        parts << QStringLiteral("sRGB");
    }
    return parts.join(QStringLiteral(" · "));
}

DisplayProfileInfo loadDisplayProfileFromBytes(const QByteArray& iccBytes,
                                               const QString& screenName,
                                               const QString& profilePath,
                                               const QString& fallbackName) {
    DisplayProfileInfo info;
    info.screenName = screenName;
    info.profilePath = profilePath;
    info.description = QStringLiteral("sRGB");
    info.colorSpace = QColorSpace(QColorSpace::SRgb);

    if (iccBytes.isEmpty() || iccBytes.size() > kMaxIccFileBytes) {
        info.fallback = true;
        info.fallbackReason = QStringLiteral("Invalid monitor ICC byte payload.");
        return info;
    }
    const QColorSpace cs = QColorSpace::fromIccProfile(iccBytes);
    if (!cs.isValid() || cs.colorModel() != QColorSpace::ColorModel::Rgb || !cs.isValidTarget()) {
        info.fallback = true;
        info.fallbackReason = QStringLiteral("Invalid or non-RGB monitor ICC profile.");
        return info;
    }
    info.colorSpace = cs;
    info.description = cs.description().trimmed();
    if (info.description.isEmpty()) {
        info.description = !fallbackName.trimmed().isEmpty()
            ? fallbackName.trimmed()
            : QFileInfo(profilePath).completeBaseName();
    }
    info.customIcc = (cs != QColorSpace(QColorSpace::SRgb));
    info.fallback = false;
    return info;
}

}  // namespace janus::core
