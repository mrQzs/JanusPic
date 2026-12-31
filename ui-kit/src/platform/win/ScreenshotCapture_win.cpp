#include "UiKitPlatformBackend.h"

#include "UiElementDetector_win.h"
#include "WgcCaptureEngine_win.h"

#include "janus/core/ImageFilterSimd.h"

#include <QCoreApplication>
#include <QCursor>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QPixmap>
#include <QScreen>
#include <QThread>
#include <QTimer>

#include <dwmapi.h>
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

#ifndef PW_RENDERFULLCONTENT
#define PW_RENDERFULLCONTENT 0x00000002
#endif

#ifndef WDA_NONE
#define WDA_NONE 0x00000000
#endif

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

namespace janus::uikit::platform {
namespace {

constexpr int kWgcIdleReleaseMs = 15000;

bool isRealWindowsGuiPlatform() {
    if (!QGuiApplication::instance())
        return false;
    return QGuiApplication::platformName().compare(QLatin1String("windows"), Qt::CaseInsensitive) == 0;
}

bool isOwnProcessWindow(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    return pid == GetCurrentProcessId();
}

bool isCloaked(HWND hwnd) {
    DWORD cloaked = 0;
    return SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))
           && cloaked != 0;
}

HMONITOR findHMonitorForScreen(const QScreen* screen) {
    if (!screen)
        return nullptr;
    if (isRealWindowsGuiPlatform()) {
        if (auto* winScreen = const_cast<QScreen*>(screen)
                                  ->nativeInterface<QNativeInterface::QWindowsScreen>()) {
            if (HMONITOR nativeHmon = winScreen->handle())
                return nativeHmon;
        }
    }
    struct MatchCtx {
        QString targetName;
        QPoint  qtTopLeft;
        HMONITOR matched = nullptr;
        HMONITOR originFallback = nullptr;
    } ctx;
    ctx.targetName = screen->name();
    ctx.qtTopLeft  = screen->geometry().topLeft();
    if (ctx.targetName.startsWith(QStringLiteral("\\\\.\\")))
        ctx.targetName.remove(0, 4);

    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR hmon, HDC, LPRECT, LPARAM lparam) -> BOOL {
            auto* c = reinterpret_cast<MatchCtx*>(lparam);
            MONITORINFOEXW mi{};
            mi.cbSize = sizeof(mi);
            if (!GetMonitorInfoW(hmon, &mi))
                return TRUE;
            if (mi.rcMonitor.left == c->qtTopLeft.x() && mi.rcMonitor.top == c->qtTopLeft.y())
                c->originFallback = hmon;
            QString dev = QString::fromWCharArray(mi.szDevice);
            if (dev.startsWith(QStringLiteral("\\\\.\\")))
                dev.remove(0, 4);
            if (dev.compare(c->targetName, Qt::CaseInsensitive) == 0) {
                c->matched = hmon;
                return FALSE;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));
    return ctx.matched ? ctx.matched : ctx.originFallback;
}

QScreen* matchScreenForMonitor(HMONITOR monitor, const MONITORINFOEXW& info) {
    if (monitor && isRealWindowsGuiPlatform()) {
        for (QScreen* screen : QGuiApplication::screens()) {
            if (!screen)
                continue;
            if (auto* winScreen = screen->nativeInterface<QNativeInterface::QWindowsScreen>()) {
                if (winScreen->handle() == monitor)
                    return screen;
            }
        }
    }
    const QString device = QString::fromWCharArray(info.szDevice);
    const auto normalizedDeviceName = [](QString name) {
        if (name.startsWith(QStringLiteral("\\\\.\\")))
            name.remove(0, 4);
        return name;
    };
    for (QScreen* screen : QGuiApplication::screens()) {
        if (screen
            && normalizedDeviceName(screen->name()).compare(
                   normalizedDeviceName(device), Qt::CaseInsensitive) == 0) {
            return screen;
        }
    }
    for (QScreen* screen : QGuiApplication::screens()) {
        if (screen
            && screen->geometry().left() == info.rcMonitor.left
            && screen->geometry().top() == info.rcMonitor.top) {
            return screen;
        }
    }
    return nullptr;
}

// Converts a Win32 physical RECT to a Qt global logical QRect anchored to its owning HMONITOR
// via MonitorFromRect (avoiding exclusive-right/bottom jumps onto neighboring monitors and
// avoiding Qt6's disjoint inter-screen logical gaps).
QRect physicalRectToLogicalRect(const RECT& physRect, double* outScale = nullptr) {
    const int physW = physRect.right - physRect.left;
    const int physH = physRect.bottom - physRect.top;
    if (physW <= 0 || physH <= 0) {
        if (outScale) *outScale = 1.0;
        return {};
    }
    const HMONITOR monitor = MonitorFromRect(&physRect, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!monitor || !GetMonitorInfoW(monitor, &info)) {
        if (outScale) *outScale = 1.0;
        return QRect(physRect.left, physRect.top, physW, physH);
    }

    QScreen* match = matchScreenForMonitor(monitor, info);
    if (!match || match->geometry().isEmpty()) {
        if (outScale) *outScale = 1.0;
        return QRect(physRect.left, physRect.top, physW, physH);
    }

    const QRect logical = match->geometry();
    const int nativeWidth = info.rcMonitor.right - info.rcMonitor.left;
    const int nativeHeight = info.rcMonitor.bottom - info.rcMonitor.top;
    const double sx = logical.width() > 0 ? double(nativeWidth) / double(logical.width()) : 1.0;
    const double sy = logical.height() > 0 ? double(nativeHeight) / double(logical.height()) : 1.0;
    if (outScale)
        *outScale = (sx > 0.0) ? sx : 1.0;
    const int lx = logical.left() + qRound((physRect.left - info.rcMonitor.left) / sx);
    const int ly = logical.top()  + qRound((physRect.top  - info.rcMonitor.top)  / sy);
    const int lw = std::max(1, qRound(physW / sx));
    const int lh = std::max(1, qRound(physH / sy));
    return QRect(lx, ly, lw, lh);
}

POINT toPhysicalPoint(const QPoint& logicalPt) {
    QScreen* bestScreen = nullptr;
    qint64 bestDistSq = LLONG_MAX;
    for (QScreen* screen : QGuiApplication::screens()) {
        if (!screen || screen->geometry().isEmpty())
            continue;
        const QRect g = screen->geometry();
        if (g.contains(logicalPt)) {
            bestScreen = screen;
            break;
        }
        const int dx = (logicalPt.x() < g.left()) ? (g.left() - logicalPt.x())
                     : (logicalPt.x() > g.right() ? (logicalPt.x() - g.right()) : 0);
        const int dy = (logicalPt.y() < g.top())  ? (g.top() - logicalPt.y())
                     : (logicalPt.y() > g.bottom() ? (logicalPt.y() - g.bottom()) : 0);
        const qint64 d2 = qint64(dx) * dx + qint64(dy) * dy;
        if (d2 < bestDistSq) {
            bestDistSq = d2;
            bestScreen = screen;
        }
    }
    if (bestScreen) {
        HMONITOR hmon = findHMonitorForScreen(bestScreen);
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (hmon && GetMonitorInfoW(hmon, &info)) {
            const QRect logRect = bestScreen->geometry();
            const double sx = logRect.width() > 0
                ? double(info.rcMonitor.right - info.rcMonitor.left) / double(logRect.width())
                : bestScreen->devicePixelRatio();
            const double sy = logRect.height() > 0
                ? double(info.rcMonitor.bottom - info.rcMonitor.top) / double(logRect.height())
                : bestScreen->devicePixelRatio();
            return POINT{
                info.rcMonitor.left + static_cast<LONG>(std::llround((logicalPt.x() - logRect.left()) * sx)),
                info.rcMonitor.top  + static_cast<LONG>(std::llround((logicalPt.y() - logRect.top())  * sy))
            };
        }
    }
    return POINT{logicalPt.x(), logicalPt.y()};
}

janus::spi::PixelBuffer captureMonitorViaGdiBitBlt(const RECT& rcMon) {
    janus::spi::PixelBuffer out;
    const int w = rcMon.right - rcMon.left;
    const int h = rcMon.bottom - rcMon.top;
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384)
        return out;
    HDC screenDc = GetDC(nullptr);
    if (!screenDc)
        return out;
    HDC memDc = CreateCompatibleDC(screenDc);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(memDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (dib && bits) {
        HGDIOBJ oldBmp = SelectObject(memDc, dib);
        if (BitBlt(memDc, 0, 0, w, h, screenDc, rcMon.left, rcMon.top, SRCCOPY | CAPTUREBLT)) {
            out.width = static_cast<uint32_t>(w);
            out.height = static_cast<uint32_t>(h);
            out.strideBytes = static_cast<uint32_t>(w) * 4u;
            out.format = janus::spi::PixelFormat::Rgba8888;
            out.bytes.resize(static_cast<size_t>(out.strideBytes) * static_cast<size_t>(h));
            const auto* src = static_cast<const uint8_t*>(bits);
            uint8_t* dst = out.bytes.data();
            const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
            for (size_t i = 0; i < n; ++i) {
                dst[i * 4 + 0] = src[i * 4 + 2];
                dst[i * 4 + 1] = src[i * 4 + 1];
                dst[i * 4 + 2] = src[i * 4 + 0];
                dst[i * 4 + 3] = 255u;
            }
        }
        SelectObject(memDc, oldBmp);
        DeleteObject(dib);
    }
    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);
    return out;
}

janus::spi::PixelBuffer pixelBufferFromImage(const QImage& img) {
    janus::spi::PixelBuffer out;
    if (img.isNull())
        return out;
    const QImage rgba = img.format() == QImage::Format_RGBA8888
        ? img
        : img.convertToFormat(QImage::Format_RGBA8888);
    if (rgba.isNull())
        return out;
    out.width = uint32_t(rgba.width());
    out.height = uint32_t(rgba.height());
    out.strideBytes = uint32_t(rgba.width()) * 4u;
    out.format = janus::spi::PixelFormat::Rgba8888;
    out.bytes.resize(size_t(out.strideBytes) * size_t(out.height));
    for (uint32_t y = 0; y < out.height; ++y) {
        std::memcpy(out.bytes.data() + size_t(y) * out.strideBytes,
                    rgba.constScanLine(int(y)),
                    out.strideBytes);
    }
    return out;
}

QImage imageFromRgbaBuffer(const janus::spi::PixelBuffer& buf) {
    if (buf.empty() || buf.format != janus::spi::PixelFormat::Rgba8888)
        return {};
    QImage out(static_cast<int>(buf.width), static_cast<int>(buf.height), QImage::Format_RGBA8888);
    if (out.isNull())
        return {};
    const size_t rowBytes = static_cast<size_t>(buf.width) * 4u;
    const size_t srcStride = buf.strideBytes > 0 ? static_cast<size_t>(buf.strideBytes) : rowBytes;
    if (srcStride * static_cast<size_t>(buf.height) > buf.bytes.size())
        return {};
    for (uint32_t y = 0; y < buf.height; ++y) {
        std::memcpy(out.scanLine(static_cast<int>(y)),
                    buf.bytes.data() + static_cast<size_t>(y) * srcStride,
                    rowBytes);
    }
    return out;
}

double windowCornerRadiusPx(HWND hwnd, double dprScale) noexcept {
    if (!hwnd || IsZoomed(hwnd))
        return 0.0;
    // DWMWA_WINDOW_CORNER_PREFERENCE = 33 (Win11 22000+)
    DWORD pref = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, 33, &pref, sizeof(pref)))) {
        if (pref == 1 /*DWMWCP_DONOTROUND*/)
            return 0.0;
        if (pref == 3 /*DWMWCP_ROUNDSMALL*/)
            return 4.0 * dprScale;
        if (pref == 2 /*DWMWCP_ROUND*/)
            return 8.0 * dprScale;
    }
    // Check Windows 11 default top-level frame rounding via OS build >= 22000.
    OSVERSIONINFOEXW osvi{};
    osvi.dwOSVersionInfoSize = sizeof(osvi);
    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    static const auto rtlGetVersion = reinterpret_cast<RtlGetVersionFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"));
    if (rtlGetVersion && rtlGetVersion(reinterpret_cast<PRTL_OSVERSIONINFOW>(&osvi)) == 0) {
        if (osvi.dwBuildNumber >= 22000) {
            const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
            if ((style & WS_CAPTION) != 0 || (style & WS_THICKFRAME) != 0)
                return 8.0 * dprScale;
        }
    }
    return 0.0;
}

// Applies 4x4 analytical supersampled rounded-corner straight-RGBA alpha mask.
void applyRoundedCornerAlphaMask(QImage& rgba, double radiusPx) {
    if (rgba.isNull() || radiusPx < 1.0 || rgba.format() != QImage::Format_RGBA8888)
        return;
    const int w = rgba.width();
    const int h = rgba.height();
    const double r = std::min({radiusPx, w * 0.5, h * 0.5});
    const int rCeil = static_cast<int>(std::ceil(r));
    if (rCeil <= 0)
        return;

    const auto cornerCoverage = [r](double localX, double localY) -> double {
        // Distance from corner circle center (r, r) for top-left quadrant [0..r, 0..r].
        int inside = 0;
        for (int sy = 0; sy < 4; ++sy) {
            const double py = localY + (sy + 0.5) * 0.25;
            const double dy = r - py;
            for (int sx = 0; sx < 4; ++sx) {
                const double px = localX + (sx + 0.5) * 0.25;
                const double dx = r - px;
                if (dx <= 0.0 || dy <= 0.0 || (dx * dx + dy * dy <= r * r))
                    ++inside;
            }
        }
        return inside / 16.0;
    };

    for (int y = 0; y < rCeil; ++y) {
        uchar* topRow = rgba.scanLine(y);
        uchar* botRow = rgba.scanLine(h - 1 - y);
        for (int x = 0; x < rCeil; ++x) {
            const double cov = cornerCoverage(static_cast<double>(x), static_cast<double>(y));
            const auto scaleAlpha = [cov](uchar* px) {
                const int newA = std::clamp(static_cast<int>(std::lround(px[3] * cov)), 0, 255);
                px[3] = static_cast<uchar>(newA);
                if (newA == 0) {
                    px[0] = 0;
                    px[1] = 0;
                    px[2] = 0;
                }
            };
            scaleAlpha(topRow + x * 4);
            scaleAlpha(topRow + (w - 1 - x) * 4);
            scaleAlpha(botRow + x * 4);
            scaleAlpha(botRow + (w - 1 - x) * 4);
        }
    }
}

// Synthesizes a 4-channel straight-RGBA soft Gaussian drop shadow around a captured window.
QImage composeWindowDropShadow(const QImage& windowRgba, double dprScale) {
    if (windowRgba.isNull() || windowRgba.format() != QImage::Format_RGBA8888)
        return windowRgba;

    const int blurRadius = std::clamp(static_cast<int>(std::lround(10.0 * dprScale)), 4, 32);
    const int pad = blurRadius * 2 + std::max(4, static_cast<int>(std::lround(6.0 * dprScale)));
    const int offsetY = std::max(2, static_cast<int>(std::lround(5.0 * dprScale)));

    const int outW = windowRgba.width() + pad * 2;
    const int outH = windowRgba.height() + pad * 2;
    if (outW <= 0 || outH <= 0 || static_cast<qint64>(outW) * outH > 64LL * 1024LL * 1024LL)
        return windowRgba;

    // Build shadow silhouette in ARGB32 red channel and blur with SIMD 3-pass box blur (~Gaussian).
    QImage shadowSilhouette(outW, outH, QImage::Format_ARGB32);
    if (shadowSilhouette.isNull())
        return windowRgba;
    shadowSilhouette.fill(0xFF000000u);
    for (int y = 0; y < windowRgba.height(); ++y) {
        const int sy = y + pad + offsetY;
        if (sy < 0 || sy >= outH)
            continue;
        const uchar* winRow = windowRgba.constScanLine(y);
        auto* mRow = reinterpret_cast<QRgb*>(shadowSilhouette.scanLine(sy)) + pad;
        for (int x = 0; x < windowRgba.width(); ++x) {
            const uint32_t a = (static_cast<uint32_t>(winRow[x * 4 + 3]) * 108u + 127u) / 255u;
            mRow[x] = qRgba(static_cast<int>(a), 0, 0, 255);
        }
    }

    const QImage blurredShadow = janus::core::boxBlurRgb3Pass(shadowSilhouette, blurRadius);
    if (blurredShadow.isNull())
        return windowRgba;

    QImage composed(outW, outH, QImage::Format_RGBA8888);
    if (composed.isNull())
        return windowRgba;
    composed.fill(Qt::transparent);

    for (int y = 0; y < outH; ++y) {
        uchar* dst = composed.scanLine(y);
        const auto* shRow = reinterpret_cast<const QRgb*>(blurredShadow.constScanLine(y));
        const bool inWinY = (y >= pad && y < pad + windowRgba.height());
        const uchar* winRow = inWinY ? windowRgba.constScanLine(y - pad) : nullptr;

        for (int x = 0; x < outW; ++x) {
            const uint32_t shA = static_cast<uint32_t>(qRed(shRow[x])); // Shadow RGB is (0, 0, 0)
            const bool inWinX = inWinY && (x >= pad && x < pad + windowRgba.width());
            if (!inWinX) {
                dst[x * 4 + 0] = 0;
                dst[x * 4 + 1] = 0;
                dst[x * 4 + 2] = 0;
                dst[x * 4 + 3] = static_cast<uchar>(shA);
                continue;
            }

            const uchar* fg = winRow + (x - pad) * 4;
            const uint32_t fgA = fg[3];
            if (fgA == 255u) {
                dst[x * 4 + 0] = fg[0];
                dst[x * 4 + 1] = fg[1];
                dst[x * 4 + 2] = fg[2];
                dst[x * 4 + 3] = 255u;
            } else if (fgA == 0u) {
                dst[x * 4 + 0] = 0;
                dst[x * 4 + 1] = 0;
                dst[x * 4 + 2] = 0;
                dst[x * 4 + 3] = static_cast<uchar>(shA);
            } else {
                // Straight-alpha Porter-Duff Source-Over where background RGB == (0,0,0):
                // outA = fgA + shA * (1 - fgA/255), outRGB = (fgRGB * fgA) / outA.
                const uint32_t outA = fgA + ((shA * (255u - fgA) + 127u) / 255u);
                dst[x * 4 + 0] = static_cast<uchar>(std::min<uint32_t>(255u, (fg[0] * fgA + outA / 2u) / outA));
                dst[x * 4 + 1] = static_cast<uchar>(std::min<uint32_t>(255u, (fg[1] * fgA + outA / 2u) / outA));
                dst[x * 4 + 2] = static_cast<uchar>(std::min<uint32_t>(255u, (fg[2] * fgA + outA / 2u) / outA));
                dst[x * 4 + 3] = static_cast<uchar>(std::min<uint32_t>(255u, outA));
            }
        }
    }
    return composed;
}

janus::spi::PixelBuffer captureWindowViaPrintWindowFallback(HWND hwnd) {
    RECT winRect{};
    if (!GetWindowRect(hwnd, &winRect))
        return {};
    RECT ext = winRect;
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &ext, sizeof(ext))))
        ext = winRect;

    const int winW = winRect.right - winRect.left;
    const int winH = winRect.bottom - winRect.top;
    const int w = ext.right - ext.left;
    const int h = ext.bottom - ext.top;
    if (winW <= 0 || winH <= 0 || winW > 16384 || winH > 16384
        || w <= 0 || h <= 0 || w > winW || h > winH) {
        return {};
    }
    const int cropX = std::clamp<int>(ext.left - winRect.left, 0, winW - w);
    const int cropY = std::clamp<int>(ext.top - winRect.top, 0, winH - h);

    HDC screenDc = GetDC(nullptr);
    if (!screenDc)
        return {};
    HDC memDc = CreateCompatibleDC(screenDc);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = winW;
    bmi.bmiHeader.biHeight = -winH; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(memDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    janus::spi::PixelBuffer out;
    if (dib && bits) {
        HGDIOBJ oldBmp = SelectObject(memDc, dib);
        // Never BitBlt from live screenDc here: ScreenshotOverlay is HWND_TOPMOST while
        // confirming capture, so screenDc would capture the overlay's own dark mask & toolbar.
        // If PrintWindow fails, returning empty lets finishCapture fall back to the clean
        // pre-overlay desktop snapshot.
        BOOL ok = PrintWindow(hwnd, memDc, PW_RENDERFULLCONTENT);
        if (!ok)
            ok = PrintWindow(hwnd, memDc, 0);
        if (ok) {
            out.width = static_cast<uint32_t>(w);
            out.height = static_cast<uint32_t>(h);
            out.strideBytes = static_cast<uint32_t>(w) * 4u;
            out.format = janus::spi::PixelFormat::Rgba8888;
            out.bytes.resize(static_cast<size_t>(out.strideBytes) * static_cast<size_t>(h));
            const auto* srcBase = static_cast<const uint8_t*>(bits);
            const size_t srcStride = static_cast<size_t>(winW) * 4u;
            for (int y = 0; y < h; ++y) {
                const uint8_t* srcRow = srcBase + static_cast<size_t>(cropY + y) * srcStride
                                      + static_cast<size_t>(cropX) * 4u;
                uint8_t* dstRow = out.bytes.data() + static_cast<size_t>(y) * out.strideBytes;
                for (int x = 0; x < w; ++x) {
                    dstRow[x * 4 + 0] = srcRow[x * 4 + 2];
                    dstRow[x * 4 + 1] = srcRow[x * 4 + 1];
                    dstRow[x * 4 + 2] = srcRow[x * 4 + 0];
                    dstRow[x * 4 + 3] = 255u;
                }
            }
        }
        SelectObject(memDc, oldBmp);
        DeleteObject(dib);
    }
    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);
    return out;
}

class Win32ScreenCaptureBackend final
    : public janus::spi::IScreenCaptureBackend,
      public std::enable_shared_from_this<Win32ScreenCaptureBackend> {
public:
    bool requiresUserPermissionGrant() const noexcept override { return false; }
    bool hasCapturePermission() const override { return true; }

    std::vector<janus::spi::WindowHitRect> enumerateVisibleWindows(
        const janus::spi::NativeWindowHandle& excludeSelf) const override {
        struct EnumCtx {
            HWND excludeHwnd = nullptr;
            std::vector<janus::spi::WindowHitRect> hits;
        } ctx;
        if (excludeSelf.kind == janus::spi::NativeWindowHandle::Kind::Win32Hwnd && excludeSelf.handle != 0) {
            ctx.excludeHwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(excludeSelf.handle));
        }
        EnumWindows(
            [](HWND hwnd, LPARAM data) -> BOOL {
                auto* c = reinterpret_cast<EnumCtx*>(data);
                if (hwnd == c->excludeHwnd || !IsWindowVisible(hwnd) || IsIconic(hwnd)
                    || isOwnProcessWindow(hwnd) || isCloaked(hwnd)) {
                    return TRUE;
                }
                RECT rect{};
                if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect)))) {
                    if (!GetWindowRect(hwnd, &rect)) return TRUE;
                }
                if (rect.right <= rect.left || rect.bottom <= rect.top) return TRUE;

                double scale = 1.0;
                const QRect logical = physicalRectToLogicalRect(rect, &scale);
                if (logical.isEmpty()) return TRUE;

                janus::spi::WindowHitRect hr;
                hr.x = logical.x();
                hr.y = logical.y();
                hr.w = logical.width();
                hr.h = logical.height();
                hr.scale = scale;
                hr.physX = rect.left;
                hr.physY = rect.top;
                hr.physW = rect.right - rect.left;
                hr.physH = rect.bottom - rect.top;
                hr.hasPhysicalBounds = true;
                hr.nativeWindowId = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(hwnd));
                hr.ownerApp = UiElementDetectorWin::queryWindowProcessName(reinterpret_cast<uintptr_t>(hwnd));
                wchar_t title[256] = {};
                const int length = GetWindowTextW(hwnd, title, 256);
                const QByteArray titleUtf8 = QString::fromWCharArray(title, std::max(0, length)).toUtf8();
                hr.title.assign(titleUtf8.constData(), size_t(titleUtf8.size()));
                c->hits.push_back(std::move(hr));
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&ctx));
        return ctx.hits;
    }

    bool windowAtCursor(const janus::spi::NativeWindowHandle& excludeSelf,
                        janus::spi::WindowHitRect& outRect) const override {
        POINT cursor{};
        if (!GetCursorPos(&cursor))
            return false;
        return topLevelWindowAtPhysicalPoint(cursor, excludeSelf, outRect);
    }

    bool uiElementAtPhysicalPoint(int32_t physX,
                                  int32_t physY,
                                  const janus::spi::NativeWindowHandle& excludeSelf,
                                  janus::spi::WindowHitRect& outRect) const override {
        const POINT phys{physX, physY};
        const uintptr_t excludeHwnd =
            (excludeSelf.kind == janus::spi::NativeWindowHandle::Kind::Win32Hwnd)
                ? static_cast<uintptr_t>(excludeSelf.handle)
                : 0;

        if (isRealWindowsGuiPlatform()) {
            if (!m_uiDetector)
                m_uiDetector = std::make_unique<UiElementDetectorWin>();
            NativeElementRectWin elem;
            if (m_uiDetector->queryElementAtPhysicalPoint(phys.x, phys.y, excludeHwnd, 35, elem)) {
                const RECT er{elem.left, elem.top, elem.right, elem.bottom};
                double scale = 1.0;
                const QRect logical = physicalRectToLogicalRect(er, &scale);
                if (!logical.isEmpty()) {
                    outRect.x = logical.x();
                    outRect.y = logical.y();
                    outRect.w = logical.width();
                    outRect.h = logical.height();
                    outRect.scale = scale;
                    outRect.title = std::move(elem.title);
                    outRect.ownerApp = std::move(elem.ownerApp);
                    outRect.nativeWindowId = static_cast<uint64_t>(elem.hwnd);
                    outRect.isSubElement = elem.isSubElement;
                    outRect.physX = elem.left;
                    outRect.physY = elem.top;
                    outRect.physW = elem.right - elem.left;
                    outRect.physH = elem.bottom - elem.top;
                    outRect.hasPhysicalBounds = true;
                    return true;
                }
            }
        }
        return topLevelWindowAtPhysicalPoint(phys, excludeSelf, outRect);
    }

    bool uiElementAtPoint(int32_t globalLogicalX,
                          int32_t globalLogicalY,
                          const janus::spi::NativeWindowHandle& excludeSelf,
                          janus::spi::WindowHitRect& outRect) const override {
        const POINT phys = toPhysicalPoint(QPoint(globalLogicalX, globalLogicalY));
        return uiElementAtPhysicalPoint(phys.x, phys.y, excludeSelf, outRect);
    }

    bool queryPhysicalCursorPos(int32_t& outPhysX, int32_t& outPhysY) const override {
        if (!isRealWindowsGuiPlatform())
            return false;
        POINT pt{};
        if (!GetCursorPos(&pt))
            return false;
        outPhysX = pt.x;
        outPhysY = pt.y;
        return true;
    }

    bool setPhysicalCursorPos(int32_t physX, int32_t physY) const override {
        if (!isRealWindowsGuiPlatform())
            return false;
        return SetCursorPos(physX, physY) != FALSE;
    }

    bool configureVirtualDesktopOverlayWindow(const janus::spi::NativeWindowHandle& window,
                                              int32_t physX,
                                              int32_t physY,
                                              int32_t physW,
                                              int32_t physH) override {
        if (!isRealWindowsGuiPlatform()
            || window.kind != janus::spi::NativeWindowHandle::Kind::Win32Hwnd
            || window.handle == 0 || physW <= 0 || physH <= 0) {
            return false;
        }
        const HWND hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(window.handle));
        if (!IsWindow(hwnd))
            return false;
        return SetWindowPos(hwnd, HWND_TOPMOST, physX, physY, physW, physH,
                            SWP_NOACTIVATE)
            != FALSE;
    }

    janus::spi::PixelBuffer captureWindow(uint64_t nativeWindowId,
                                          bool includeShadow,
                                          bool roundedCorners) override {
        if (nativeWindowId == 0 || !isRealWindowsGuiPlatform())
            return {};
        const HWND hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(nativeWindowId));
        if (!IsWindow(hwnd) || !IsWindowVisible(hwnd) || IsIconic(hwnd))
            return {};

        janus::spi::PixelBuffer raw = ensureWgcEngine().captureWindow(static_cast<uintptr_t>(nativeWindowId));
        scheduleIdleRelease();
        if (raw.empty())
            raw = captureWindowViaPrintWindowFallback(hwnd);
        if (raw.empty())
            return {};

        QImage img = imageFromRgbaBuffer(raw);
        if (img.isNull())
            return raw;

        RECT ext{};
        double scale = 1.0;
        if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &ext, sizeof(ext)))) {
            double monScale = 1.0;
            const QRect logRect = physicalRectToLogicalRect(ext, &monScale);
            if (!logRect.isEmpty())
                scale = std::clamp(double(img.width()) / double(logRect.width()), 1.0, 4.0);
            else
                scale = std::clamp(monScale, 1.0, 4.0);
        }

        if (roundedCorners) {
            const double radiusPx = windowCornerRadiusPx(hwnd, scale);
            if (radiusPx >= 1.0)
                applyRoundedCornerAlphaMask(img, radiusPx);
        }
        if (includeShadow) {
            img = composeWindowDropShadow(img, scale);
        }
        return pixelBufferFromImage(img);
    }

    bool setWindowExcludedFromCapture(const janus::spi::NativeWindowHandle& window,
                                      bool excluded) override {
        if (window.kind != janus::spi::NativeWindowHandle::Kind::Win32Hwnd || window.handle == 0)
            return false;
        const HWND hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(window.handle));
        if (!IsWindow(hwnd))
            return false;
        return SetWindowDisplayAffinity(hwnd, excluded ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE) != FALSE;
    }

    bool setWindowClickThrough(const janus::spi::NativeWindowHandle& window,
                               bool clickThrough) override {
        if (window.kind != janus::spi::NativeWindowHandle::Kind::Win32Hwnd || window.handle == 0)
            return false;
        const HWND hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(window.handle));
        if (!IsWindow(hwnd))
            return false;
        LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if (clickThrough) {
            exStyle |= static_cast<LONG_PTR>(WS_EX_TRANSPARENT | WS_EX_LAYERED);
        } else {
            exStyle &= ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT);
        }
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        return true;
    }

    janus::spi::PixelBuffer captureDisplayOrPortal(bool /*interactivePortalPreferred*/) override {
        const auto all = captureAllDisplays();
        if (!all.empty())
            return all.front().pixels;
        if (QScreen* primary = QGuiApplication::primaryScreen()) {
            const QPixmap pm = primary->grabWindow(0);
            if (!pm.isNull())
                return pixelBufferFromImage(pm.toImage());
        }
        return {};
    }

    std::vector<janus::spi::CapturedDisplayFrame> captureAllDisplays() override {
        std::vector<janus::spi::CapturedDisplayFrame> out;
        const bool tryModernWgc = isRealWindowsGuiPlatform()
            && qEnvironmentVariableIntValue("JANUS_SCREENSHOT_FORCE_GDI") != 1;
        bool usedWgc = false;

        for (QScreen* screen : QGuiApplication::screens()) {
            if (!screen || screen->geometry().isEmpty())
                continue;

            const QRect g = screen->geometry();
            HMONITOR hmon = findHMonitorForScreen(screen);
            MONITORINFOEXW mi{};
            mi.cbSize = sizeof(mi);
            const bool haveMonInfo = hmon && GetMonitorInfoW(hmon, &mi)
                && (mi.rcMonitor.right > mi.rcMonitor.left)
                && (mi.rcMonitor.bottom > mi.rcMonitor.top);

            janus::spi::PixelBuffer pixels;
            double dpr = screen->devicePixelRatio() > 0.0 ? screen->devicePixelRatio() : 1.0;

            if (tryModernWgc && hmon) {
                pixels = ensureWgcEngine().captureMonitor(reinterpret_cast<uintptr_t>(hmon));
                if (!pixels.empty()) {
                    usedWgc = true;
                    if (g.width() > 0)
                        dpr = double(pixels.width) / double(g.width());
                }
            }

            if (pixels.empty() && isRealWindowsGuiPlatform() && haveMonInfo) {
                pixels = captureMonitorViaGdiBitBlt(mi.rcMonitor);
                if (!pixels.empty() && g.width() > 0)
                    dpr = double(pixels.width) / double(g.width());
            }

            if (pixels.empty()) {
                const QPixmap pixmap = screen->grabWindow(0);
                if (pixmap.isNull())
                    continue;
                if (pixmap.devicePixelRatio() > 0.0)
                    dpr = pixmap.devicePixelRatio();
                pixels = pixelBufferFromImage(pixmap.toImage());
            }
            if (pixels.empty())
                continue;

            janus::spi::CapturedDisplayFrame f;
            f.x = g.x();
            f.y = g.y();
            f.w = g.width();
            f.h = g.height();
            f.dpr = dpr;
            const QByteArray nameUtf8 = screen->name().toUtf8();
            f.name.assign(nameUtf8.constData(), size_t(nameUtf8.size()));
            if (isRealWindowsGuiPlatform() && haveMonInfo) {
                f.physX = mi.rcMonitor.left;
                f.physY = mi.rcMonitor.top;
                f.physW = mi.rcMonitor.right - mi.rcMonitor.left;
                f.physH = mi.rcMonitor.bottom - mi.rcMonitor.top;
                f.hasPhysicalBounds = true;
            }
            f.pixels = std::move(pixels);
            out.push_back(std::move(f));
        }

        if (usedWgc)
            scheduleIdleRelease();
        return out;
    }

    void releaseCaptureSession() noexcept override {
        if (m_wgcEngine)
            m_wgcEngine->closeActiveSessions();
    }

    bool injectMouseWheelAtGlobalPoint(int32_t globalLogicalX,
                                       int32_t globalLogicalY,
                                       int32_t wheelDelta) override {
        if (!isRealWindowsGuiPlatform() || wheelDelta == 0)
            return false;
        const POINT pt = toPhysicalPoint(QPoint(globalLogicalX, globalLogicalY));
        const HWND target = WindowFromPoint(pt);
        if (!target || isOwnProcessWindow(target))
            return false;

        POINT curPt{};
        if (GetCursorPos(&curPt)) {
            const HWND underCursor = WindowFromPoint(curPt);
            // SendInput(MOUSEEVENTF_WHEEL) always targets the live OS cursor position curPt.
            // Only use SendInput when the cursor is on the exact target HWND AND within 36 px
            // of the ROI target center; otherwise PostMessageW delivers exact (pt.x, pt.y) screen
            // coordinates so multi-pane single-HWND apps (Electron/Chromium/Qt/chat windows)
            // never scroll a neighboring sidebar, terminal, or input box under the cursor.
            if (underCursor == target
                && std::abs(curPt.x - pt.x) <= 36
                && std::abs(curPt.y - pt.y) <= 36) {
                INPUT input{};
                input.type = INPUT_MOUSE;
                input.mi.dwFlags = MOUSEEVENTF_WHEEL;
                input.mi.mouseData = static_cast<DWORD>(static_cast<int>(wheelDelta));
                return SendInput(1, &input, sizeof(INPUT)) == 1;
            }
        }
        return PostMessageW(
                   target,
                   WM_MOUSEWHEEL,
                   MAKEWPARAM(0, static_cast<SHORT>(wheelDelta)),
                   MAKELPARAM(pt.x, pt.y))
            != FALSE;
    }

private:
    bool topLevelWindowAtPhysicalPoint(POINT cursor,
                                       const janus::spi::NativeWindowHandle& excludeSelf,
                                       janus::spi::WindowHitRect& outRect) const {
        struct Search {
            POINT cursor;
            HWND excludeHwnd = nullptr;
            RECT rect{};
            HWND hwnd = nullptr;
            bool found = false;
        } search{cursor};

        if (excludeSelf.kind == janus::spi::NativeWindowHandle::Kind::Win32Hwnd && excludeSelf.handle != 0) {
            search.excludeHwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(excludeSelf.handle));
        }

        EnumWindows(
            [](HWND hwnd, LPARAM data) -> BOOL {
                auto* s = reinterpret_cast<Search*>(data);
                if (hwnd == s->excludeHwnd || !IsWindowVisible(hwnd) || IsIconic(hwnd)
                    || isOwnProcessWindow(hwnd) || isCloaked(hwnd)) {
                    return TRUE;
                }
                RECT rect{};
                if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect)))) {
                    if (!GetWindowRect(hwnd, &rect))
                        return TRUE;
                }
                if (rect.right <= rect.left || rect.bottom <= rect.top
                    || !PtInRect(&rect, s->cursor)) {
                    return TRUE;
                }
                s->rect = rect;
                s->hwnd = hwnd;
                s->found = true;
                return FALSE;
            },
            reinterpret_cast<LPARAM>(&search));
        if (!search.found)
            return false;

        double scale = 1.0;
        const QRect logical = physicalRectToLogicalRect(search.rect, &scale);
        outRect.x = logical.x();
        outRect.y = logical.y();
        outRect.w = logical.width();
        outRect.h = logical.height();
        outRect.scale = scale;
        outRect.physX = search.rect.left;
        outRect.physY = search.rect.top;
        outRect.physW = search.rect.right - search.rect.left;
        outRect.physH = search.rect.bottom - search.rect.top;
        outRect.hasPhysicalBounds = true;
        outRect.nativeWindowId = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(search.hwnd));
        outRect.ownerApp = UiElementDetectorWin::queryWindowProcessName(
            reinterpret_cast<uintptr_t>(search.hwnd));
        outRect.isSubElement = false;

        wchar_t title[256] = {};
        const int length = GetWindowTextW(search.hwnd, title, 256);
        const QByteArray titleUtf8 = QString::fromWCharArray(title, std::max(0, length)).toUtf8();
        outRect.title.assign(titleUtf8.constData(), size_t(titleUtf8.size()));
        return true;
    }

    WgcCaptureEngineWin& ensureWgcEngine() {
        if (!m_wgcEngine)
            m_wgcEngine = std::make_unique<WgcCaptureEngineWin>();
        return *m_wgcEngine;
    }

    static int effectiveWgcIdleReleaseMs() noexcept {
        bool ok = false;
        const int envMs = qEnvironmentVariableIntValue("JANUS_TEST_WGC_IDLE_RELEASE_MS", &ok);
        if (ok && envMs > 0)
            return std::clamp(envMs, 40, 60000);
        return kWgcIdleReleaseMs;
    }

    void armIdleReleaseTimerOnAppThread(int delayMs) {
        QCoreApplication* app = QCoreApplication::instance();
        if (!app || m_idleTimerArmed)
            return;
        m_idleTimerArmed = true;
        std::weak_ptr<Win32ScreenCaptureBackend> weakSelf = shared_from_this();
        // Must use Qt::PreciseTimer AND reschedule when elapsed < timeout: Qt::CoarseTimer has ±5%
        // jitter (±762 ms on 15.25 s), which previously fired early at ~14.5 s, saw elapsed < 15 s,
        // and exited without rescheduling—leaking live WGC/D3D11 resources until process exit.
        QTimer::singleShot(std::max(10, delayMs), Qt::PreciseTimer, app, [weakSelf] {
            auto self = weakSelf.lock();
            if (!self)
                return;
            self->m_idleTimerArmed = false;
            if (!self->m_wgcEngine)
                return;
            const uint64_t elapsed = self->m_wgcEngine->idleElapsedMs();
            if (elapsed == UINT64_MAX)
                return;
            const uint64_t timeoutMs = static_cast<uint64_t>(effectiveWgcIdleReleaseMs());
            if (elapsed >= timeoutMs) {
                self->m_wgcEngine->releaseIdleResources();
            } else {
                const int remainingMs = static_cast<int>(
                    std::min<uint64_t>(timeoutMs - elapsed + 50ULL, 60000ULL));
                self->armIdleReleaseTimerOnAppThread(remainingMs);
            }
        });
    }

    void scheduleIdleRelease() {
        QCoreApplication* app = QCoreApplication::instance();
        if (!app)
            return;
        const int initialDelayMs = effectiveWgcIdleReleaseMs() + 50;
        if (QThread::currentThread() == app->thread()) {
            armIdleReleaseTimerOnAppThread(initialDelayMs);
            return;
        }
        std::weak_ptr<Win32ScreenCaptureBackend> weakSelf = shared_from_this();
        QMetaObject::invokeMethod(
            app,
            [weakSelf, initialDelayMs] {
                if (auto self = weakSelf.lock())
                    self->armIdleReleaseTimerOnAppThread(initialDelayMs);
            },
            Qt::QueuedConnection);
    }

    std::unique_ptr<WgcCaptureEngineWin>          m_wgcEngine;
    mutable std::unique_ptr<UiElementDetectorWin> m_uiDetector;
    bool                                          m_idleTimerArmed = false;
};

}  // namespace

std::shared_ptr<janus::spi::IScreenCaptureBackend> createDefaultScreenCaptureBackend() {
    return std::make_shared<Win32ScreenCaptureBackend>();
}

}  // namespace janus::uikit::platform
