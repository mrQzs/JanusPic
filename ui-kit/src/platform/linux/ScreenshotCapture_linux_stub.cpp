#include "UiKitPlatformBackend.h"

#include <QCursor>
#include <QGuiApplication>
#include <QImage>
#include <QPixmap>
#include <QScreen>

#include <cstring>

namespace janus::uikit::platform {
namespace {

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

class LinuxScreenCaptureStubBackend final : public janus::spi::IScreenCaptureBackend {
public:
    bool requiresUserPermissionGrant() const noexcept override { return false; }
    bool hasCapturePermission() const override { return true; }

    std::vector<janus::spi::WindowHitRect> enumerateVisibleWindows(
        const janus::spi::NativeWindowHandle& /*excludeSelf*/) const override {
        return {};
    }

    bool windowAtCursor(const janus::spi::NativeWindowHandle& /*excludeSelf*/,
                        janus::spi::WindowHitRect& outRect) const override {
        if (QScreen* screen = QGuiApplication::screenAt(QCursor::pos())) {
            const QRect g = screen->geometry();
            outRect.x = g.x();
            outRect.y = g.y();
            outRect.w = g.width();
            outRect.h = g.height();
            outRect.scale = screen->devicePixelRatio();
            return true;
        }
        return false;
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
    return std::make_shared<LinuxScreenCaptureStubBackend>();
}

}  // namespace janus::uikit::platform
