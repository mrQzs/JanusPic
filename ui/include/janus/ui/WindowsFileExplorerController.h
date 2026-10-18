#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QFuture>
#include <QString>

// Adapted from Snow Image Viewer platform/windows_file_explorer.{h,cpp} at
// mg-chao/snow-apps@4079db7160efcf9dff2c4ba413131dbe74659bb2.
// JanusPic keeps asynchronous Shell selection and adds Qt path/error guards,
// COM/PIDL RAII, and a QDesktopServices fallback for non-Windows builds.
namespace janus::ui {

struct JANUS_UI_API WindowsFileExplorerResult {
    bool opened = false;
    QString errorMessage;
};

// Resolves an existing local image through the Windows Shell and opens its
// parent folder with that image selected. The Shell work is off the UI thread.
class JANUS_UI_API WindowsFileExplorerController {
public:
    static QFuture<WindowsFileExplorerResult> open(QString filePath);
};

} // namespace janus::ui
