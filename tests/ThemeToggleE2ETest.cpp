#include "janus/ui/MainWindow.h"
#include "janus/plugin/ThemeTypes.h"
#include "janus/ui/ThemeService.h"
#include "janus/core/CoreContext.h"
#include "janus/uikit/ThemeTokens.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"

#include <QtTest/QtTest>
#include <QApplication>
#include <QHash>

using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

namespace {
class FakeConfig final : public janus::base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& d = {}) const override { return m.value(k, d); }
    void set(const QString& k, const QVariant& v) override { m.insert(k, v); }
    void remove(const QString& k) override { m.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> m;
};
}  // namespace

class ThemeToggleE2ETest : public QObject {
    Q_OBJECT
private slots:
    void darkActionSwitchesAppStyleSheet() {
        FakeConfig cfg;
        janus::base::ILogger& logger = janus::base::Logger::instance();
        janus::core::CoreContext ctx(&logger, &cfg);
        janus::ui::ThemeService theme(&cfg, ctx.eventBus(), &logger);
        ctx.services()->registerService<janus::plugin::IThemeService>(&theme);
        theme.apply();

        janus::ui::MainWindow window(&ctx);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        // 主题入口已迁入 SettingsDialog;此处直接验证 IThemeService→app 样式表基建仍工作。
        theme.setMode(ThemeMode::Dark);
        QVERIFY(qApp->styleSheet().contains(
            janus::uikit::tokenColor(ThemeToken::Surface, ThemeMode::Dark).name()));
        QCOMPARE(cfg.get("theme/mode", 0).toInt(), 1);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ThemeToggleE2E, ThemeToggleE2ETest)
#include "ThemeToggleE2ETest.moc"
