// Adapted from Snow Image Viewer platform/windows_background.h at
// mg-chao/snow-apps@4079db7160efcf9dff2c4ba413131dbe74659bb2.
// JanusPic changes: lock-screen-only API, Qt PNG staging, and a non-Windows
// failure future. The desktop-wallpaper path remains in WallpaperSetter.
#pragma once

#include <QFuture>
#include <QImage>
#include <QString>

#include "janus/ui/janus_ui_export.h"

namespace janus::ui {

struct JANUS_UI_API WindowsLockScreenResult {
    bool changed = false;
    QString errorMessage;
};

class JANUS_UI_API WindowsLockScreenController final {
public:
    WindowsLockScreenController() = default;
    ~WindowsLockScreenController() = default;

    WindowsLockScreenController(const WindowsLockScreenController&) = delete;
    WindowsLockScreenController& operator=(const WindowsLockScreenController&) = delete;

    // Encodes the supplied display image to an app-data PNG and applies it as
    // the Windows lock-screen image on a worker thread. The successful file is
    // intentionally retained because Windows stores the path as its source.
    QFuture<WindowsLockScreenResult> setImage(QImage image);
};

} // namespace janus::ui
