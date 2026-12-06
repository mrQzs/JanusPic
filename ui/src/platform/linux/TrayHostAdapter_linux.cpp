#include "UiShellBackend.h"

#include <QGuiApplication>
#include <QSystemTrayIcon>

namespace janus::ui::platform {
namespace {

bool isWaylandOrEmptyGeom() {
    if (qEnvironmentVariableIntValue("JANUS_TEST_WAYLAND_TRAY_EMPTY_GEOM") == 1) {
        return true;
    }
    if (!QGuiApplication::instance()) return false;
    return QGuiApplication::platformName().startsWith(QLatin1String("wayland"), Qt::CaseInsensitive);
}

class LinuxTrayHostAdapter final : public janus::spi::ITrayHostAdapter {
public:
    bool isTraySupported() const noexcept override {
        if (!QGuiApplication::instance()) return false;
        const QString p = QGuiApplication::platformName().trimmed().toLower();
        if (p == QLatin1String("offscreen") || p == QLatin1String("minimal")) {
            return false;
        }
        return QSystemTrayIcon::isSystemTrayAvailable();
    }

    bool supportsAnchoredFlyout() const noexcept override {
        return !isWaylandOrEmptyGeom();
    }

    bool preparePopupActivation(const janus::spi::NativeWindowHandle& /*popupWindow*/) override {
        return true;
    }
};

}  // namespace

std::shared_ptr<janus::spi::ITrayHostAdapter> createDefaultTrayHostAdapter() {
    return std::make_shared<LinuxTrayHostAdapter>();
}

}  // namespace janus::ui::platform
