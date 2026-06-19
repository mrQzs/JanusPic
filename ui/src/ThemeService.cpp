#include "janus/ui/ThemeService.h"

#include "janus/core/ThemeStyleSheet.h"
#include "janus/core/ThemeTokens.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/EventBus.h"

#include <QApplication>
#include <QByteArray>
#include <QFile>
#include <QFontDatabase>
#include <QVariantMap>

namespace janus::ui {

namespace {
using janus::plugin::ThemeAccent;
using janus::plugin::ThemeMode;

ThemeMode modeFromInt(int v) { return v == 1 ? ThemeMode::Dark : ThemeMode::Light; }
ThemeAccent accentFromInt(int v) { return v == 1 ? ThemeAccent::Editor : ThemeAccent::Viewer; }
}  // namespace

ThemeService::ThemeService(janus::base::IConfigStore* config,
                           janus::plugin::IEventBus* bus,
                           janus::base::ILogger* logger)
    : m_config(config), m_bus(bus), m_logger(logger),
      m_mode(ThemeMode::Light), m_accent(ThemeAccent::Viewer) {
    if (m_config) {
        m_mode = modeFromInt(m_config->get(QStringLiteral("theme/mode"), 0).toInt());
        m_accent = accentFromInt(m_config->get(QStringLiteral("theme/accent"), 0).toInt());
    }
}

ThemeService::~ThemeService() = default;

ThemeMode   ThemeService::mode() const   { return m_mode; }
ThemeAccent ThemeService::accent() const { return m_accent; }

void ThemeService::setMode(ThemeMode mode) {
    if (mode == m_mode) return;
    m_mode = mode;
    apply();
    persist();
    broadcast();
}

void ThemeService::setAccent(ThemeAccent accent) {
    if (accent == m_accent) return;
    m_accent = accent;
    apply();
    persist();
    broadcast();
}

QColor ThemeService::color(janus::plugin::ThemeToken token) const {
    return janus::core::tokenColor(token, m_mode);
}

void ThemeService::apply() {
    if (auto* app = qApp) {
        app->setPalette(janus::core::buildPalette(m_mode, m_accent));
        app->setStyleSheet(janus::core::generateStyleSheet(m_mode, m_accent));
    }
}

QStringList ThemeService::loadBundledFonts() {
    static const char* kFiles[] = {
        ":/janus/fonts/SpaceGrotesk-VariableFont_wght.ttf",
        ":/janus/fonts/NotoSansSC-VariableFont_wght.ttf",
        ":/janus/fonts/JetBrainsMono-Regular.ttf",
        ":/janus/fonts/JetBrainsMono-Medium.ttf",
    };
    QStringList families;
    for (const char* path : kFiles) {
        QFile f(QString::fromLatin1(path));
        if (!f.open(QIODevice::ReadOnly)) {
            if (m_logger)
                m_logger->warn("janus.theme",
                    QStringLiteral("font resource missing: %1").arg(path));
            continue;
        }
        const int id = QFontDatabase::addApplicationFontFromData(f.readAll());
        if (id < 0) {
            if (m_logger)
                m_logger->warn("janus.theme",
                    QStringLiteral("font failed to register: %1").arg(path));
            continue;
        }
        families += QFontDatabase::applicationFontFamilies(id);
    }
    if (m_logger)
        m_logger->info("janus.theme",
            QStringLiteral("loaded %1 font family(ies): %2")
                .arg(families.size()).arg(families.join(QStringLiteral(", "))));
    return families;
}

void ThemeService::persist() {
    if (!m_config) return;
    m_config->set(QStringLiteral("theme/mode"), static_cast<int>(m_mode));
    m_config->set(QStringLiteral("theme/accent"), static_cast<int>(m_accent));
    m_config->sync();
}

void ThemeService::broadcast() {
    if (!m_bus) return;
    QVariantMap p;
    p.insert(QStringLiteral("mode"), static_cast<int>(m_mode));
    p.insert(QStringLiteral("accent"), static_cast<int>(m_accent));
    m_bus->publish(QString::fromLatin1(janus::plugin::kThemeChangedTopic), p);
}

}  // namespace janus::ui
