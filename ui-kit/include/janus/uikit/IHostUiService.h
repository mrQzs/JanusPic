#pragma once

#include <QString>

class QWidget;

namespace janus::uikit {

class IHostUiService {
public:
    static constexpr const char* kInterfaceId = "janus.uikit.IHostUiService";

    virtual ~IHostUiService() = default;

    virtual QWidget* hostWindow() const = 0;
    virtual void showStatusMessage(const QString& text, int timeoutMs = 0) = 0;
    virtual void queuePluginCommand(const QString& commandId) = 0;
    virtual void showEditFeedback(const QString& kind, const QString& title,
                                  const QString& detail = {},
                                  const QString& commandId = {}) = 0;
    virtual bool showCaptureBusy() = 0;
    virtual void showKeptCapture(const QString& path) = 0;
};

}  // namespace janus::uikit
