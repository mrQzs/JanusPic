#pragma once

#include "janus/core/ExrDisplay.h"
#include "janus/core/janus_core_export.h"

#include <QByteArray>
#include <QColorSpace>
#include <QImage>
#include <QString>

namespace janus::core {

enum class HdrTransfer {
    Sdr = 0,
    Pq,          // SMPTE ST 2084
    Hlg,         // ARIB STD-B67
    LinearFloat, // OpenEXR / linear floating-point buffer
};

struct JANUS_CORE_API HdrImageInfo {
    HdrTransfer transfer = HdrTransfer::Sdr;

    [[nodiscard]] bool isHdr() const noexcept { return transfer != HdrTransfer::Sdr; }
};

struct JANUS_CORE_API DisplayProfileInfo {
    QString     screenName;
    QString     profilePath;
    QString     description;
    QColorSpace colorSpace = QColorSpace(QColorSpace::SRgb);
    bool        customIcc = false;
    bool        fallback = false;
    QString     fallbackReason;

    [[nodiscard]] bool sameDisplayTransform(const DisplayProfileInfo& other) const noexcept {
        return customIcc == other.customIcc && fallback == other.fallback
            && colorSpace == other.colorSpace;
    }
};

struct DisplayColorSettings {
    bool        iccEnabled = true;
    bool        hdrToneMapToSdr = true;
    ToneMapMode hdrToneMapMode = ToneMapMode::Aces;

    bool operator==(const DisplayColorSettings&) const = default;
};

// Inspects true HDR metadata (ST 2084 PQ, ARIB HLG, or linear floating-point).
// Plain 16-bit SDR containers (Format_RGBA64 / Grayscale16 without PQ/HLG)
// strictly report HdrTransfer::Sdr.
JANUS_CORE_API HdrImageInfo inspectHdrImage(const QImage& image) noexcept;

// Loads and validates a monitor RGB ICC profile file or raw ICC bytes. Invalid,
// unreadable, oversized, or non-RGB profiles return an explicit sRGB fallback with reason.
JANUS_CORE_API DisplayProfileInfo loadDisplayProfileFromFile(const QString& iccPath,
                                                             const QString& screenName = {});
JANUS_CORE_API DisplayProfileInfo loadDisplayProfileFromBytes(const QByteArray& iccBytes,
                                                              const QString& screenName = {},
                                                              const QString& profilePath = {},
                                                              const QString& fallbackName = {});

// Framework-agnostic display target descriptor populated by UI/platform bridges
// (or HarmonyOS ArkUI display queries) without exposing QScreen to core.
struct JANUS_CORE_API DisplayScreenDescriptor {
    QString    screenName;
    quintptr   nativeDisplayHandle = 0; // Win32 HMONITOR / macOS CGDirectDisplayID / X11 screen index
    QByteArray platformToken;           // Wayland output name / OHOS screenId
};

// Probes the OS-assigned ICC profile for the given screen descriptor or screen/device name.
// Uncalibrated/headless screens return clean standard sRGB (fallback = false).
JANUS_CORE_API DisplayProfileInfo detectMonitorProfile(const DisplayScreenDescriptor& screen);
JANUS_CORE_API DisplayProfileInfo detectMonitorProfile(const QString& screenName);

// Single-step display rendering: applies controlled HDR->SDR tone mapping (when
// applicable) and per-monitor ICC conversion strictly to the returned 8-bit
// display buffer without mutating source pixels or double-converting.
JANUS_CORE_API QImage convertImageForDisplay(const QImage& source,
                                             const DisplayProfileInfo& monitor,
                                             const DisplayColorSettings& settings,
                                             const FloatPreviewOptions& floatOpts = {});

// Read-only status bar label describing the active image + display color path.
JANUS_CORE_API QString formatDisplayColorBadge(const HdrImageInfo& hdr,
                                               const DisplayProfileInfo& monitor,
                                               const DisplayColorSettings& settings);

}  // namespace janus::core
