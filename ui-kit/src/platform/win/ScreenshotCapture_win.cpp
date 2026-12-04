#include "UiKitPlatformBackend.h"

#include <QCursor>
#include <QGuiApplication>
#include <QImage>
#include <QPixmap>
#include <QScreen>

#include <dwmapi.h>
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace janus::uikit::platform {
namespace {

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

QPoint toLogicalPoint(POINT point) {
    const HMONITOR monitor = MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) return {point.x, point.y};

    QScreen* match = nullptr;
    const QString device = QString::fromWCharArray(info.szDevice);
    const auto normalizedDeviceName = [](QString name) {
        if (name.startsWith(QStringLiteral("\\\\.\\"))) name.remove(0, 4);
        return name;
    };
    for (QScreen* screen : QGuiApplication::screens()) {
        if (screen
            && normalizedDeviceName(screen->name()).compare(
                   normalizedDeviceName(device), Qt::CaseInsensitive) == 0) {
            match = screen;
            break;
        }
    }
    if (!match) {
        return {point.x, point.y};
    }
    const QRect logical = match->geometry();
    const int nativeWidth = info.rcMonitor.right - info.rcMonitor.left;
    const int nativeHeight = info.rcMonitor.bottom - info.rcMonitor.top;
    const qreal sx = logical.width() > 0 ? qreal(nativeWidth) / logical.width() : 1.0;
    const qreal sy = logical.height() > 0 ? qreal(nativeHeight) / logical.height() : 1.0;
    return {logical.left() + qRound((point.x - info.rcMonitor.left) / sx),
            logical.top() + qRound((point.y - info.rcMonitor.top) / sy)};
}

janus::spi::PixelBuffer pixelBufferFromImage(const QImage& img) {
    janus::spi::PixelBuffer out;
    if (img.isNull()) return out;
    const QImage rgba = img.format() == QImage::Format_RGBA8888
        ? img
        : img.convertToFormat(QImage::Format_RGBA8888);
    if (rgba.isNull()) return out;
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

class Win32ScreenCaptureBackend final : public janus::spi::IScreenCaptureBackend {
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

    bool windowAtCursor(const janus::spi::NativeWindowHandle& /*excludeSelf*/,
                        janus::spi::WindowHitRect& outRect) const override {
        POINT cursor{};
        if (!GetCursorPos(&cursor)) return false;

        struct Search {
            POINT cursor;
            RECT rect{};
            HWND hwnd = nullptr;
            bool found = false;
        } search{cursor};
        EnumWindows(
            [](HWND hwnd, LPARAM data) -> BOOL {
                auto* s = reinterpret_cast<Search*>(data);
                if (!IsWindowVisible(hwnd) || IsIconic(hwnd) || isOwnProcessWindow(hwnd)
                    || isCloaked(hwnd)) {
                    return TRUE;
                }
                RECT rect{};
                if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS,
                                                 &rect, sizeof(rect)))) {
                    if (!GetWindowRect(hwnd, &rect)) return TRUE;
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
        if (!search.found) return false;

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

        wchar_t title[256] = {};
        const int length = GetWindowTextW(search.hwnd, title, 256);
        const QByteArray titleUtf8 = QString::fromWCharArray(title, std::max(0, length)).toUtf8();
        outRect.title.assign(titleUtf8.constData(), size_t(titleUtf8.size()));
        return true;
    }

    janus::spi::PixelBuffer captureDisplayOrPortal(bool /*interactivePortalPreferred*/) override {
        if (QScreen* primary = QGuiApplication::primaryScreen()) {
            const QPixmap pm = primary->grabWindow(0);
            if (!pm.isNull()) return pixelBufferFromImage(pm.toImage());
        }
        return {};
    }

    std::vector<janus::spi::CapturedDisplayFrame> captureAllDisplays() override {
        std::vector<janus::spi::CapturedDisplayFrame> out;
        for (QScreen* screen : QGuiApplication::screens()) {
            if (!screen || screen->geometry().isEmpty()) continue;
            const QPixmap pixmap = screen->grabWindow(0);
            if (pixmap.isNull()) continue;

            janus::spi::CapturedDisplayFrame f;
            const QRect g = screen->geometry();
            f.x = g.x();
            f.y = g.y();
            f.w = g.width();
            f.h = g.height();
            f.dpr = pixmap.devicePixelRatio() > 0.0 ? pixmap.devicePixelRatio() : screen->devicePixelRatio();
            const QByteArray nameUtf8 = screen->name().toUtf8();
            f.name.assign(nameUtf8.constData(), size_t(nameUtf8.size()));
            f.pixels = pixelBufferFromImage(pixmap.toImage());
            out.push_back(std::move(f));
        }
        return out;
    }
};

}  // namespace

std::shared_ptr<janus::spi::IScreenCaptureBackend> createDefaultScreenCaptureBackend() {
    return std::make_shared<Win32ScreenCaptureBackend>();
}

}  // namespace janus::uikit::platform
