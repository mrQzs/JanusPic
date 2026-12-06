#include "UiShellBackend.h"
#include "janus/base/ConfigStore.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QWindow>

namespace janus::ui::platform {
namespace {

bool readLinuxCustomChromeEnabled() {
    if (qEnvironmentVariableIsSet("JANUS_LINUX_CUSTOM_CHROME")) {
        return qEnvironmentVariableIntValue("JANUS_LINUX_CUSTOM_CHROME") != 0;
    }
    if (!QCoreApplication::instance()) {
        return true;
    }
    janus::base::ConfigStore cfg(QStringLiteral("JanusPic"), QStringLiteral("JanusPic"));
    return cfg.get(QStringLiteral("ui/linux/customTitleBar"), true).toBool();
}

QWindow* findTopLevelWindow(const janus::spi::NativeWindowHandle& handle) {
    if (!QGuiApplication::instance() || handle.handle == 0) return nullptr;
    for (QWindow* w : QGuiApplication::topLevelWindows()) {
        if (w && w->handle() && w->winId() == static_cast<WId>(handle.handle)) {
            return w;
        }
    }
    return nullptr;
}

class LinuxWindowChromeBridge final : public janus::spi::IWindowChromeBridge {
public:
    bool usesCustomFramelessChrome() const noexcept override {
        return readLinuxCustomChromeEnabled();
    }

    bool usesNativeTrafficLights() const noexcept override {
        return false;
    }

    bool applyFramelessChrome(const janus::spi::NativeWindowHandle& window,
                              bool /*darkTheme*/) override {
        if (!readLinuxCustomChromeEnabled()) {
            return false;
        }
        QWindow* qwin = findTopLevelWindow(window);
        if (!qwin) {
            return false;
        }
        const Qt::WindowFlags desired = qwin->flags() | Qt::FramelessWindowHint;
        if (qwin->flags() != desired) {
            qwin->setFlags(desired);
        }
        return true;
    }

    bool beginSystemMove(const janus::spi::NativeWindowHandle& window) override {
        QWindow* qwin = findTopLevelWindow(window);
        if (!qwin) return false;
        return qwin->startSystemMove();
    }

    bool beginSystemResize(const janus::spi::NativeWindowHandle& window,
                           uint32_t edgeMask) override {
        QWindow* qwin = findTopLevelWindow(window);
        if (!qwin || edgeMask == 0) return false;
        return qwin->startSystemResize(Qt::Edges(edgeMask));
    }
};

}  // namespace

std::shared_ptr<janus::spi::IWindowChromeBridge> createDefaultWindowChromeBridge() {
    return std::make_shared<LinuxWindowChromeBridge>();
}

}  // namespace janus::ui::platform
