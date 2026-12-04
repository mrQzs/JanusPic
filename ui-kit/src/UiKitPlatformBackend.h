#pragma once

#include "janus/core/DisplayColor.h"
#include "janus/spi/UiShellPlatformSpi.h"

#include <memory>

class QScreen;

namespace janus::uikit::platform {

void populateScreenPlatformDescriptor(const QScreen* screen,
                                      janus::core::DisplayScreenDescriptor& outDesc);

std::shared_ptr<janus::spi::IScreenCaptureBackend> createDefaultScreenCaptureBackend();

}  // namespace janus::uikit::platform
