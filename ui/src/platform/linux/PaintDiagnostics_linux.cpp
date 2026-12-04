#include "UiShellBackend.h"

namespace janus::ui::platform {

bool probeNativePaintMessage(const QByteArray& /*eventType*/,
                             void* /*message*/,
                             NativePaintProbe& out) {
    out = {};
    return false;
}

}  // namespace janus::ui::platform
