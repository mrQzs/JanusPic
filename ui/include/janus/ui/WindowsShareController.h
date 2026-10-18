// Adapted from Snow Image Viewer platform/windows_share.h at
// mg-chao/snow-apps@4079db7160efcf9dff2c4ba413131dbe74659bb2.
// JanusPic changes: namespace/API names and a non-Windows failure stub.
#pragma once

#include <QString>
#include <QtGlobal>

#include <memory>

namespace janus::ui {

class WindowsShareController final {
  public:
    WindowsShareController();
    ~WindowsShareController();

    WindowsShareController(const WindowsShareController&) = delete;
    WindowsShareController& operator=(const WindowsShareController&) = delete;

    bool showShareUI(quintptr ownerWindowId, const QString& filePath, QString* errorMessage);

  private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace janus::ui
