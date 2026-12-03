#pragma once

#include "janus/uikit/janus_uikit_export.h"

#include <QImage>
#include <QObject>
#include <QString>
#include <memory>

class QWidget;

namespace janus::uikit {

enum class ScreenshotMode { Region, Window, FullScreen };

// B4-01 选区工具条的去向:标注(原流程,发 captured)、只复制、另存为(发 captureRequested)。
enum class ScreenshotAction { Annotate, Copy, Save };

// GUI-thread capture session. The owner is hidden during capture and restored
// before a result signal; destroying the session cancels pending work and
// restores the owner. The session does not own the owner widget.
//
// Screen acquisition, mixed-DPI composition and selection widgets stay internal
// to janus-ui-kit. Consumers decide how to store or import the resulting image.
class JANUS_UI_KIT_API ScreenshotSession final : public QObject {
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
    // 用户在选区工具条上选了「复制」或「保存…」;主窗口已恢复显示。
    void captureRequested(const QImage& image, janus::uikit::ScreenshotAction action);
    void cancelled();
    void failed(const QString& message);

private:
    class Private;
    std::unique_ptr<Private> d;
};

}  // namespace janus::uikit
