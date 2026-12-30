#pragma once

#include "janus/uikit/janus_uikit_export.h"

#include <cstdint>
#include <memory>
#include <string>

namespace janus::uikit::platform {

struct NativeElementRectWin {
    int32_t     left = 0;
    int32_t     top = 0;
    int32_t     right = 0;
    int32_t     bottom = 0;
    uintptr_t   hwnd = 0;
    std::string title;
    std::string ownerApp;
    bool        isSubElement = false;
};

// Hang-protected UIA + MSAA sub-element hit-tester running COM calls on a dedicated
// background worker thread with a 40 ms IsHungAppWindow/SendMessageTimeoutW probe.
class JANUS_UI_KIT_API UiElementDetectorWin final {
public:
    UiElementDetectorWin();
    ~UiElementDetectorWin();

    UiElementDetectorWin(const UiElementDetectorWin&) = delete;
    UiElementDetectorWin& operator=(const UiElementDetectorWin&) = delete;

    // Resolves process executable basename (e.g. "Code.exe") via PROCESS_QUERY_LIMITED_INFORMATION.
    static std::string queryWindowProcessName(uintptr_t hwndHandle);

    // Queries UIA / MSAA element bounding rect in physical screen coordinates within budgetMs.
    // Returns false if target window is hung, excluded, or probe has not settled within budgetMs
    // (caller seamlessly falls back to L0 pre-snapshotted HWND bounds).
    bool queryElementAtPhysicalPoint(int32_t physX,
                                     int32_t physY,
                                     uintptr_t excludeHwnd,
                                     int timeoutMs,
                                     NativeElementRectWin& outElement);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

}  // namespace janus::uikit::platform
