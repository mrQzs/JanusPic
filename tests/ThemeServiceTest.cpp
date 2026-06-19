#include "janus/ui/ThemeService.h"
#include "janus/core/ThemeTokens.h"

#include "janus/base/ConfigStore.h"
#include "janus/plugin/EventBus.h"

#include <QtTest/QtTest>
#include <QApplication>
#include <QHash>

using janus::plugin::ThemeAccent;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

// In-memory IConfigStore so the test never touches the registry.
class FakeConfig final : public janus::base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& d = {}) const override {
        return m.value(k, d);
    }
    void set(const QString& k, const QVariant& v) override { m.insert(k, v); }
    void remove(const QString& k) override { m.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> m;
};

class ThemeServiceTest : public QObject {
    Q_OBJECT
private slots:
    void defaultsToLightViewer() {
        FakeConfig cfg; janus::plugin::EventBus bus;
        janus::ui::ThemeService svc(&cfg, &bus);
        QCOMPARE(svc.mode(), ThemeMode::Light);
        QCOMPARE(svc.accent(), ThemeAccent::Viewer);
    }
    void applyPopulatesAppStyleSheet() {
        FakeConfig cfg; janus::plugin::EventBus bus;
        janus::ui::ThemeService svc(&cfg, &bus);
        svc.apply();
        QVERIFY(!qApp->styleSheet().isEmpty());
        QVERIFY(qApp->styleSheet().contains(
            janus::core::tokenColor(ThemeToken::Surface, ThemeMode::Light).name()));
    }
    void setModePersistsAppliesAndPublishes() {
        FakeConfig cfg; janus::plugin::EventBus bus;
        janus::ui::ThemeService svc(&cfg, &bus);
        svc.apply();
        int events = 0; QVariantMap last;
        bus.subscribe(janus::plugin::kThemeChangedTopic,
                      [&](const QVariantMap& p) { ++events; last = p; });
        svc.setMode(ThemeMode::Dark);
        QCOMPARE(svc.mode(), ThemeMode::Dark);
        QCOMPARE(cfg.get("theme/mode", 0).toInt(), 1);
        QCOMPARE(events, 1);
        QCOMPARE(last.value("mode").toInt(), 1);
        QVERIFY(qApp->styleSheet().contains(
            janus::core::tokenColor(ThemeToken::Surface, ThemeMode::Dark).name()));
    }
    void constructorReadsPersistedValues() {
        FakeConfig cfg; janus::plugin::EventBus bus;
        cfg.set("theme/mode", 1);     // Dark
        cfg.set("theme/accent", 1);   // Editor
        janus::ui::ThemeService svc(&cfg, &bus);
        QCOMPARE(svc.mode(), ThemeMode::Dark);
        QCOMPARE(svc.accent(), ThemeAccent::Editor);
    }
    void colorResolvesForCurrentMode() {
        FakeConfig cfg; janus::plugin::EventBus bus;
        janus::ui::ThemeService svc(&cfg, &bus);
        svc.setMode(ThemeMode::Dark);
        QCOMPARE(svc.color(ThemeToken::Surface),
                 janus::core::tokenColor(ThemeToken::Surface, ThemeMode::Dark));
    }
    void redundantSetDoesNotPublish() {
        // No-op guard: setting the already-current mode/accent must not restyle
        // or fire a spurious theme.changed event.
        FakeConfig cfg; janus::plugin::EventBus bus;
        janus::ui::ThemeService svc(&cfg, &bus);   // defaults Light/Viewer
        int events = 0;
        bus.subscribe(janus::plugin::kThemeChangedTopic,
                      [&](const QVariantMap&) { ++events; });
        svc.setMode(ThemeMode::Light);
        svc.setAccent(ThemeAccent::Viewer);
        QCOMPARE(events, 0);
    }
};

QTEST_MAIN(ThemeServiceTest)
#include "ThemeServiceTest.moc"
