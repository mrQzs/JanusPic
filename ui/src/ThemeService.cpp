#include "janus/ui/ThemeService.h"

#include "janus/uikit/ThemeStyleSheet.h"
#include "janus/uikit/ThemeTokens.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/EventBus.h"

#include <QApplication>
#include <QStyle>
#include <QStyleFactory>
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
        // accent 是运行时状态(编辑对话框在开才品红),冷启动恒 Viewer;
        // 忽略旧版曾持久化的 theme/accent 残留。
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
    broadcast();   // 不持久化:品红只属于编辑会话期
}

QColor ThemeService::color(janus::plugin::ThemeToken token) const {
    return janus::uikit::tokenColor(token, m_mode);
}

void ThemeService::apply() {
    if (auto* app = qApp) {
#ifdef Q_OS_MACOS
        // QMacStyle injects Aqua native margins / focus rings into QToolButton,
        // QComboBox, QSpinBox, QTabBar and QToolBar, breaking the box-model QSS
        // tuned on Windows. Fusion is the same orthogonal base style; the native
        // screen menu bar and native file dialogs are unaffected by setStyle.
        if (app->style()->objectName().compare(QLatin1String("fusion"), Qt::CaseInsensitive) != 0) {
            app->setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
        }
        // macOS logical DPI is 72 (9pt = 9px) vs Windows 96 (9pt = 12px): the
        // app-level QSS pins every widget to the 13px baseline on both platforms,
        // so fontMetrics()-driven layout stays pixel-consistent. The application
        // font itself keeps the shared point-based scaling contract (pristine
        // point size x percent) exercised by MainWindowFontScaleTest.
#endif
        app->setPalette(janus::uikit::buildPalette(m_mode, m_accent));
        // 字号缩放随每次重应用从 config 取现值:明暗切换/品红编辑态重生成
        // QSS 时缩放不丢失,启动首次 apply 即生效持久化缩放。
        app->setStyleSheet(janus::uikit::generateStyleSheet(
            m_mode, m_accent, fontScalePercent()));
    }
}

int ThemeService::fontScalePercent() const {
    if (!m_config) return 100;
    return qBound(85,
        m_config->get(QStringLiteral("ui/appearance/fontScale"), 100).toInt(), 130);
}

QStringList ThemeService::loadBundledFonts() {
    // 片F1(启动内存):NotoSansSC 变量字体已从打包移除——DirectWrite 对
    // addApplicationFontFromData 的内存字体按命名权重实例(Noto ~9 个)多重
    // 驻留,16.9MB 实测放大 ~186MB Private(诊断与替代方案证伪记录见
    // docs/perf/2026-07-07-startup-memory.md;文件注册同样驻留,勿再试)。
    // 中文回退系统雅黑:各处字体链已显式列 "Microsoft YaHei"。
    // Space Grotesk 是静态字重:GDI 字体枚举(main.cpp)只认可变字体的默认实例 Light。
    static const char* kFiles[] = {
        ":/janus/fonts/SpaceGrotesk-Light.ttf",
        ":/janus/fonts/SpaceGrotesk-Regular.ttf",
        ":/janus/fonts/SpaceGrotesk-Medium.ttf",
        ":/janus/fonts/SpaceGrotesk-SemiBold.ttf",
        ":/janus/fonts/SpaceGrotesk-Bold.ttf",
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
