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

QScreen* matchScreenForMonitor(HMONITOR monitor, const MONITORINFOEXW& info) {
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
    Q_UNUSED(monitor);
    return nullptr;
}

HMONITOR findHMonitorForScreen(QScreen* screen) {
    if (!screen)
        return nullptr;
    struct MatchCtx {
        QString targetName;
        HMONITOR matched = nullptr;
    } ctx;
    ctx.targetName = screen->name();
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
    return ctx.matched;
}

QPoint toLogicalPoint(POINT point) {
    const HMONITOR monitor = MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info))
        return {point.x, point.y};

    QScreen* match = matchScreenForMonitor(monitor, info);
    if (!match)
        return {point.x, point.y};

    const QRect logical = match->geometry();
    const int nativeWidth = info.rcMonitor.right - info.rcMonitor.left;
    const int nativeHeight = info.rcMonitor.bottom - info.rcMonitor.top;
    const qreal sx = logical.width() > 0 ? qreal(nativeWidth) / logical.width() : 1.0;
    const qreal sy = logical.height() > 0 ? qreal(nativeHeight) / logical.height() : 1.0;
    return {logical.left() + qRound((point.x - info.rcMonitor.left) / sx),
            logical.top() + qRound((point.y - info.rcMonitor.top) / sy)};
}

POINT toPhysicalPoint(const QPoint& logicalPt) {
    for (QScreen* screen : QGuiApplication::screens()) {
        if (!screen || !screen->geometry().contains(logicalPt))
            continue;
        HMONITOR hmon = findHMonitorForScreen(screen);
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (hmon && GetMonitorInfoW(hmon, &info)) {
            const QRect logRect = screen->geometry();
            const double sx = logRect.width() > 0
                ? double(info.rcMonitor.right - info.rcMonitor.left) / double(logRect.width())
                : screen->devicePixelRatio();
            const double sy = logRect.height() > 0
                ? double(info.rcMonitor.bottom - info.rcMonitor.top) / double(logRect.height())
                : screen->devicePixelRatio();
            return POINT{
                info.rcMonitor.left + static_cast<LONG>(std::llround((logicalPt.x() - logRect.left()) * sx)),
                info.rcMonitor.top + static_cast<LONG>(std::llround((logicalPt.y() - logRect.top()) * sy))
            };
        }
    }
    POINT cursor{};
    if (GetCursorPos(&cursor))
        return cursor;
    return POINT{logicalPt.x(), logicalPt.y()};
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
    RECT ext{};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &ext, sizeof(ext)))) {
        if (!GetWindowRect(hwnd, &ext))
            return {};
    }
    const int w = ext.right - ext.left;
    const int h = ext.bottom - ext.top;
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384)
        return {};

    HDC screenDc = GetDC(nullptr);
    if (!screenDc)
        return {};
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
    janus::spi::PixelBuffer out;
    if (dib && bits) {
        HGDIOBJ oldBmp = SelectObject(memDc, dib);
        BOOL ok = BitBlt(memDc, 0, 0, w, h, screenDc, ext.left, ext.top, SRCCOPY);
        if (!ok)
            ok = PrintWindow(hwnd, memDc, PW_RENDERFULLCONTENT);
        if (ok) {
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

                const QPoint topLeft = toLogicalPoint(POINT{rect.left, rect.top});
                const QPoint bottomRight = toLogicalPoint(POINT{rect.right, rect.bottom});
                const QRect logical = QRect(topLeft,
                                            QSize(bottomRight.x() - topLeft.x(),
                                                  bottomRight.y() - topLeft.y())).normalized();
                if (logical.isEmpty()) return TRUE;

                janus::spi::WindowHitRect hr;
                hr.x = logical.x();
                hr.y = logical.y();
                hr.w = logical.width();
                hr.h = logical.height();
                hr.scale = hr.w > 0 ? double(rect.right - rect.left) / double(hr.w) : 1.0;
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

    bool uiElementAtPoint(int32_t globalLogicalX,
                          int32_t globalLogicalY,
                          const janus::spi::NativeWindowHandle& excludeSelf,
                          janus::spi::WindowHitRect& outRect) const override {
        const POINT phys = toPhysicalPoint(QPoint(globalLogicalX, globalLogicalY));
        const uintptr_t excludeHwnd =
            (excludeSelf.kind == janus::spi::NativeWindowHandle::Kind::Win32Hwnd)
                ? static_cast<uintptr_t>(excludeSelf.handle)
                : 0;

        if (isRealWindowsGuiPlatform()) {
            if (!m_uiDetector)
                m_uiDetector = std::make_unique<UiElementDetectorWin>();
            NativeElementRectWin elem;
            if (m_uiDetector->queryElementAtPhysicalPoint(phys.x, phys.y, excludeHwnd, 35, elem)) {
                const QPoint tl = toLogicalPoint(POINT{elem.left, elem.top});
                const QPoint br = toLogicalPoint(POINT{elem.right, elem.bottom});
                const QRect logical = QRect(tl, QSize(br.x() - tl.x(), br.y() - tl.y())).normalized();
                if (!logical.isEmpty()) {
                    outRect.x = logical.x();
                    outRect.y = logical.y();
                    outRect.w = logical.width();
                    outRect.h = logical.height();
                    outRect.scale = outRect.w > 0
                        ? double(elem.right - elem.left) / double(outRect.w)
                        : 1.0;
                    outRect.title = std::move(elem.title);
                    outRect.ownerApp = std::move(elem.ownerApp);
                    outRect.nativeWindowId = static_cast<uint64_t>(elem.hwnd);
                    outRect.isSubElement = elem.isSubElement;
                    return true;
                }
            }
        }
        return topLevelWindowAtPhysicalPoint(phys, excludeSelf, outRect);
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
            const QPoint tl = toLogicalPoint(POINT{ext.left, ext.top});
            const QPoint br = toLogicalPoint(POINT{ext.right, ext.bottom});
            const int logW = std::max(1, br.x() - tl.x());
            scale = std::clamp(double(img.width()) / double(logW), 1.0, 4.0);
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

            janus::spi::PixelBuffer pixels;
            double dpr = screen->devicePixelRatio() > 0.0 ? screen->devicePixelRatio() : 1.0;

            if (tryModernWgc) {
                if (HMONITOR hmon = findHMonitorForScreen(screen)) {
                    pixels = ensureWgcEngine().captureMonitor(reinterpret_cast<uintptr_t>(hmon));
                    if (!pixels.empty()) {
                        usedWgc = true;
                        if (screen->geometry().width() > 0)
                            dpr = double(pixels.width) / double(screen->geometry().width());
                    }
                }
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
            const QRect g = screen->geometry();
            f.x = g.x();
            f.y = g.y();
            f.w = g.width();
            f.h = g.height();
            f.dpr = dpr;
            const QByteArray nameUtf8 = screen->name().toUtf8();
            f.name.assign(nameUtf8.constData(), size_t(nameUtf8.size()));
            f.pixels = std::move(pixels);
            out.push_back(std::move(f));
        }

        if (usedWgc)
            scheduleIdleRelease();
        return out;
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

        const QPoint topLeft = toLogicalPoint(POINT{search.rect.left, search.rect.top});
        const QPoint bottomRight = toLogicalPoint(POINT{search.rect.right, search.rect.bottom});
        const QRect logical = QRect(topLeft,
                                    QSize(bottomRight.x() - topLeft.x(),
                                          bottomRight.y() - topLeft.y())).normalized();
        outRect.x = logical.x();
        outRect.y = logical.y();
        outRect.w = logical.width();
        outRect.h = logical.height();
        const int physW = search.rect.right - search.rect.left;
        outRect.scale = outRect.w > 0 ? double(physW) / double(outRect.w) : 1.0;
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

    void scheduleIdleRelease() {
        QCoreApplication* app = QCoreApplication::instance();
        if (!app)
            return;
        std::weak_ptr<Win32ScreenCaptureBackend> weakSelf = shared_from_this();
        QTimer::singleShot(kWgcIdleReleaseMs + 250, app, [weakSelf] {
            if (auto self = weakSelf.lock()) {
                if (self->m_wgcEngine
                    && self->m_wgcEngine->idleElapsedMs() >= static_cast<uint64_t>(kWgcIdleReleaseMs)) {
                    self->m_wgcEngine->releaseIdleResources();
                }
            }
        });
    }

    std::unique_ptr<WgcCaptureEngineWin>         m_wgcEngine;
    mutable std::unique_ptr<UiElementDetectorWin> m_uiDetector;
};

}  // namespace

std::shared_ptr<janus::spi::IScreenCaptureBackend> createDefaultScreenCaptureBackend() {
    return std::make_shared<Win32ScreenCaptureBackend>();
}

}  // namespace janus::uikit::platform
