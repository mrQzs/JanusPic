#pragma once

#include "janus/plugin/ThemeTypes.h"

#include <QColor>
#include <QCoreApplication>
#include <QFont>
#include <QGuiApplication>
#include <QPalette>
#include <QStringList>

namespace janus::plugin {

// Event-bus topic published when the theme changes. Payload (QVariantMap):
//   "mode"   -> int (ThemeMode)   "accent" -> int (ThemeAccent)
inline constexpr const char* kThemeChangedTopic = "theme.changed";

// The active-theme query/control surface. Registered into the ServiceLocator by
// the app; plugins reach it via ctx->services()->get<IThemeService>().
// Header-only interface (no export macro), like IAutoEnhanceService.
class IThemeService {
public:
    static constexpr const char* kInterfaceId = "janus.plugin.IThemeService";

    virtual ~IThemeService() = default;

    virtual ThemeMode   mode()   const = 0;
    virtual ThemeAccent accent() const = 0;

    virtual void setMode(ThemeMode mode) = 0;
    virtual void setAccent(ThemeAccent accent) = 0;

    // Resolve a token to its sRGB value for the *current* mode.
    virtual QColor color(ThemeToken token) const = 0;
};

// Authoritative active theme mode: prefer explicit IThemeService when available,
// otherwise read the application palette (never a child widget's palette, which
// QSS "background: transparent" overwrites to alpha=0; AGENT_LEARNINGS #55).
inline ThemeMode themeMode(const IThemeService* theme = nullptr) {
    if (theme) return theme->mode();
    if (qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        return QGuiApplication::palette().color(QPalette::Window).lightness() < 128
            ? ThemeMode::Dark
            : ThemeMode::Light;
    }
    return ThemeMode::Light;
}

inline const QStringList& monoFontFamilies() {
    static const QStringList kFamilies{
        QStringLiteral("JetBrains Mono"),
        QStringLiteral("SF Mono"),
        QStringLiteral("Menlo"),
        QStringLiteral("Cascadia Mono"),
        QStringLiteral("Consolas"),
        QStringLiteral("Noto Sans Mono"),
        QStringLiteral("Liberation Mono"),
        QStringLiteral("DejaVu Sans Mono"),
        QStringLiteral("PingFang SC"),
        QStringLiteral("Noto Sans CJK SC"),
        QStringLiteral("Microsoft YaHei UI"),
        QStringLiteral("Microsoft YaHei"),
    };
    return kFamilies;
}

inline QFont monoFont(const QFont& base, int pixelSize = -1) {
    QFont f = base;
    f.setFamilies(monoFontFamilies());
    f.setStyleHint(QFont::Monospace);
    if (pixelSize > 0) f.setPixelSize(pixelSize);
    return f;
}

inline QFont monoFont(const QFont& base, int pixelSize, QFont::Weight weight) {
    QFont f = monoFont(base, pixelSize);
    f.setWeight(weight);
    return f;
}

inline QFont monoFont(int pixelSize = -1, QFont::Weight weight = QFont::Normal) {
    return monoFont(QFont(), pixelSize, weight);
}

}  // namespace janus::plugin
