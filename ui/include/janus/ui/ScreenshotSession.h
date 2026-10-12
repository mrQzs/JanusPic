#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QImage>
#include <QObject>
#include <QString>
#include <memory>

class QWidget;

namespace janus::ui {

enum class ScreenshotMode { Region, Window, FullScreen };

// GUI-thread capture session. The owner is hidden during capture and restored
// before a result signal; destroying the session cancels pending work and
// restores the owner. The session does not own the owner widget.
//
// Screen acquisition, mixed-DPI composition and selection widgets stay private
// to janus-ui. Consumers decide how to store or import the resulting image.
class JANUS_UI_API ScreenshotSession final : public QObject {
    Q_OBJECT
public:
    explicit ScreenshotSession(QWidget* owner, QObject* parent = nullptr);
    ~ScreenshotSession() override;

    // Returns false while another capture in this session is active.
    bool begin(ScreenshotMode mode = ScreenshotMode::Region);
    bool isActive() const noexcept;
    QWidget* owner() const noexcept;

signals:
    void captured(const QImage& image);
    void cancelled();
    void failed(const QString& message);

private:
    class Private;
    std::unique_ptr<Private> d;
};

}  // namespace janus::ui
