#include "janus/ui/MainWindow.h"
#include "janus/ui/ThemeService.h"
#include "janus/core/CoreContext.h"
#include "janus/core/ThemeTokens.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"

#include <QtTest/QtTest>
#include <QApplication>
#include <QAction>
#include <QHash>

using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

class FakeConfig final : public janus::base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& d = {}) const override { return m.value(k, d); }
    void set(const QString& k, const QVariant& v) override { m.insert(k, v); }
    void remove(const QString& k) override { m.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> m;
};

static QAction* findActionByText(QObject* root, const QString& text) {
    const auto actions = root->findChildren<QAction*>();
    for (QAction* a : actions)
        if (a->text() == text) return a;
    return nullptr;
}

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

        QAction* dark = findActionByText(&window, QStringLiteral("深色"));
        QVERIFY2(dark, "未找到 外观>深色 菜单项");
        dark->trigger();

        QCOMPARE(theme.mode(), ThemeMode::Dark);
        QVERIFY(qApp->styleSheet().contains(
            janus::core::tokenColor(ThemeToken::Surface, ThemeMode::Dark).name()));
        QCOMPARE(cfg.get("theme/mode", 0).toInt(), 1);
    }
};

QTEST_MAIN(ThemeToggleE2ETest)
#include "ThemeToggleE2ETest.moc"
