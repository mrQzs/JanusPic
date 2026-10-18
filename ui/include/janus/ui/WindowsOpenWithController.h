#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QString>
#include <QtGlobal>

// Adapted from Snow Image Viewer platform/windows_open_with.{h,cpp} at
// mg-chao/snow-apps@4079db7160efcf9dff2c4ba413131dbe74659bb2.
// JanusPic keeps the Shell chooser API while adding Qt path/error guards and
// a QDesktopServices fallback for non-Windows builds.
namespace janus::ui {

// Opens the Windows app chooser for an existing local image. The helper keeps
// all Shell/COM details out of MainWindow and returns a localized error rather
// than throwing. Other platforms return false with a safe explanatory error.
class JANUS_UI_API WindowsOpenWithController {
public:
    static bool show(quintptr ownerWindowId, const QString& filePath,
                     QString* errorMessage = nullptr);
};

} // namespace janus::ui
