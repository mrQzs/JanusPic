#pragma once

#include "janus/ui/janus_ui_export.h"

#include "janus/plugin/IThemeService.h"

namespace janus::base   { class IConfigStore; class ILogger; }
namespace janus::plugin { class IEventBus; }

namespace janus::ui {

// Concrete theme controller. Owns no Qt parent; lives for the app lifetime
// (constructed in main.cpp). apply() touches qApp, so a QApplication must exist.
class JANUS_UI_API ThemeService final : public janus::plugin::IThemeService {
public:
    ThemeService(janus::base::IConfigStore* config,
                 janus::plugin::IEventBus* bus,
                 janus::base::ILogger* logger = nullptr);
    ~ThemeService() override;

    janus::plugin::ThemeMode   mode()   const override;
    janus::plugin::ThemeAccent accent() const override;
    void setMode(janus::plugin::ThemeMode mode) override;
    void setAccent(janus::plugin::ThemeAccent accent) override;
    QColor color(janus::plugin::ThemeToken token) const override;

    // Apply the current mode+accent to qApp (stylesheet + palette).
    void apply();

    // Load bundled design fonts from the :/janus/fonts resource (Task 8).
    // Returns the families successfully registered. Safe no-op if absent.
    QStringList loadBundledFonts();

private:
    void persist();
    void broadcast();
    // P25 字号缩放:config 的 ui/appearance/fontScale 为单一真值源(设置页
    // 先落键再触发重应用),夹取策略域 85–130;无 config/无键 = 100。
    int  fontScalePercent() const;

    janus::base::IConfigStore* m_config = nullptr;
    janus::plugin::IEventBus*  m_bus    = nullptr;
    janus::base::ILogger*      m_logger = nullptr;
    janus::plugin::ThemeMode   m_mode;
    janus::plugin::ThemeAccent m_accent;
};

}  // namespace janus::ui
