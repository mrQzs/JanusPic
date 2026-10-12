#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QObject>
#include <memory>

namespace janus::core { class ICoreContext; }

namespace janus::ui {

class MainWindow;

// GUI-thread application integration for the tray, residency settings and
// global activation hotkey. Keep one instance per main window, and keep the
// core context alive until this object is destroyed.
//
// The application retains ownership of auxiliary windows and startup intent;
// tray menus, hotkeys and close-to-tray policy remain implementation details.
class JANUS_UI_API ApplicationTray final : public QObject {
    Q_OBJECT
public:
    ApplicationTray(MainWindow& window, janus::core::ICoreContext& context,
                    QObject* parent = nullptr);
    ~ApplicationTray() override;

    bool isAvailable() const;

signals:
    // Emitted before the resident icon/balloon is updated. The application may
    // synchronously release auxiliary windows and their caches here.
    void residencyEntered();

private:
    void applyConfig();
    class Private;
    std::unique_ptr<Private> d;
};

}  // namespace janus::ui
