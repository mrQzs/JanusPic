#include "janus/ui/ThemeService.h"
#include "janus/uikit/EditToolKit.h"
#include "janus/uikit/ThemeStyleSheet.h"
#include "janus/uikit/ThemeTokens.h"

#include "janus/base/ConfigStore.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IThemeService.h"

#include <QtTest/QtTest>
#include <QApplication>
#include <QHash>
#include <QLabel>
#include <QScopeGuard>
#include <QWidget>

using janus::plugin::ThemeAccent;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

namespace {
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
}  // namespace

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
            janus::uikit::tokenColor(ThemeToken::Surface, ThemeMode::Light).name()));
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
            janus::uikit::tokenColor(ThemeToken::Surface, ThemeMode::Dark).name()));
    }
    void constructorReadsPersistedValues() {
        // mode 持久化恢复;accent 是运行时状态(一体两面:编辑对话框
        // 在开才品红),冷启动恒 Viewer——陈旧的 theme/accent 残留被忽略。
        FakeConfig cfg; janus::plugin::EventBus bus;
        cfg.set("theme/mode", 1);     // Dark
        cfg.set("theme/accent", 1);   // 旧版残留(曾持久化)
        janus::ui::ThemeService svc(&cfg, &bus);
        QCOMPARE(svc.mode(), ThemeMode::Dark);
        QCOMPARE(svc.accent(), ThemeAccent::Viewer);
    }
    void setAccentAppliesWithoutPersisting() {
        // 编辑态品红只作用于当前会话:重样式+广播,但不写 theme/accent。
        FakeConfig cfg; janus::plugin::EventBus bus;
        janus::ui::ThemeService svc(&cfg, &bus);
        svc.apply();
        int events = 0; QVariantMap last;
        bus.subscribe(janus::plugin::kThemeChangedTopic,
                      [&](const QVariantMap& p) { ++events; last = p; });
        svc.setAccent(ThemeAccent::Editor);
        QCOMPARE(svc.accent(), ThemeAccent::Editor);
        QCOMPARE(events, 1);
        QCOMPARE(last.value("accent").toInt(), 1);
        QCOMPARE(cfg.get("theme/accent", -1).toInt(), -1);   // 未落盘
    }
    void colorResolvesForCurrentMode() {
        FakeConfig cfg; janus::plugin::EventBus bus;
        janus::ui::ThemeService svc(&cfg, &bus);
        svc.setMode(ThemeMode::Dark);
        QCOMPARE(svc.color(ThemeToken::Surface),
                 janus::uikit::tokenColor(ThemeToken::Surface, ThemeMode::Dark));
    }
    void applyScalesFontSizeFromConfig() {
        // P25 字号缩放:apply() 以 config 的 ui/appearance/fontScale 为单一
        // 真值源生成缩放后的 QSS(13px 基准 ×130% → 17px)。
        FakeConfig cfg; janus::plugin::EventBus bus;
        cfg.set("ui/appearance/fontScale", 130);
        janus::ui::ThemeService svc(&cfg, &bus);
        svc.apply();
        QVERIFY(qApp->styleSheet().contains(QStringLiteral("font-size: 17px")));
        // 基准声明(QWidget 块)须被参数化:设计对齐片2起多档字号令牌并存
        // (text-2xs 10px @130% = 13px 合法),全局无 13px 的断言改钉基准块。
        const QString qss = qApp->styleSheet();
        const int blockAt = qss.indexOf(QStringLiteral("QWidget {"));
        QVERIFY(blockAt >= 0);
        const QString baseBlock =
            qss.mid(blockAt, qss.indexOf(QLatin1Char('}'), blockAt) - blockAt);
        QVERIFY(baseBlock.contains(QStringLiteral("font-size: 17px")));
        QVERIFY(!baseBlock.contains(QStringLiteral("font-size: 13px")));
        // 主题明暗切换重生成 QSS 时缩放不得丢失。
        svc.setMode(ThemeMode::Dark);
        QVERIFY(qApp->styleSheet().contains(QStringLiteral("font-size: 17px")));
    }
    void applyClampsFontScaleToPolicyRange() {
        // 越界配置按设置页策略域 85–130 夹取;无键 = 100% 基准。
        FakeConfig cfg; janus::plugin::EventBus bus;
        janus::ui::ThemeService svc(&cfg, &bus);
        svc.apply();
        QVERIFY(qApp->styleSheet().contains(QStringLiteral("font-size: 13px")));
        cfg.set("ui/appearance/fontScale", 9999);
        svc.apply();
        QVERIFY(qApp->styleSheet().contains(QStringLiteral("font-size: 17px")));
        cfg.set("ui/appearance/fontScale", 1);
        svc.apply();
        QVERIFY(qApp->styleSheet().contains(QStringLiteral("font-size: 11px")));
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
    void themeModePrefersServiceAndIgnoresTransparentWidgetPalette() {
        const QPalette origPal = qApp->palette();
        const QString origQss = qApp->styleSheet();
        const auto restoreApp = qScopeGuard([&] {
            qApp->setPalette(origPal);
            qApp->setStyleSheet(origQss);
        });

        FakeConfig cfg; janus::plugin::EventBus bus;
        janus::ui::ThemeService svc(&cfg, &bus);
        svc.apply();
        QCOMPARE(janus::plugin::themeMode(), ThemeMode::Light);

        // AGENT_LEARNINGS #55 negative regression: a translucent child widget styled
        // with "background: transparent;" receives alpha=0 Window (lightness == 0),
        // which previously fooled widget-palette lightness checks into Dark mode.
        QWidget host;
        host.setAttribute(Qt::WA_TranslucentBackground);
        host.setStyleSheet(QStringLiteral("background: transparent;"));
        host.ensurePolished();
        QCOMPARE(host.palette().color(QPalette::Window).lightness(), 0);
        QCOMPARE(janus::plugin::themeMode(), ThemeMode::Light);

        janus::uikit::EditNote note(&host);
        note.setMessage(QStringLiteral("W"), QStringLiteral("body"), janus::uikit::EditNote::Tone::Warn);
        QLabel* iconLabel = nullptr;
        for (QLabel* lbl : note.findChildren<QLabel*>()) {
            if (lbl != note.textLabel()) { iconLabel = lbl; break; }
        }
        QVERIFY(iconLabel != nullptr);
        QVERIFY(!iconLabel->pixmap().isNull());
        QCOMPARE(janus::plugin::themeMode(&svc), ThemeMode::Light);

        // Explicit IThemeService takes precedence over app palette.
        qApp->setPalette(janus::uikit::buildPalette(ThemeMode::Dark, ThemeAccent::Viewer));
        QCOMPARE(janus::plugin::themeMode(), ThemeMode::Dark);
        QCOMPARE(janus::plugin::themeMode(&svc), ThemeMode::Light);
    }
    void monoFontBuildsAuthoritativeStack() {
        const QFont def = janus::plugin::monoFont();
        QCOMPARE(def.families(), janus::plugin::monoFontFamilies());
        QCOMPARE(def.styleHint(), QFont::Monospace);

        const QFont boldSized = janus::plugin::monoFont(12, QFont::Bold);
        QCOMPARE(boldSized.families(), janus::plugin::monoFontFamilies());
        QCOMPARE(boldSized.pixelSize(), 12);
        QCOMPARE(boldSized.weight(), QFont::Bold);

        QFont base;
        base.setItalic(true);
        const QFont derived = janus::plugin::monoFont(base, 11);
        QCOMPARE(derived.families(), janus::plugin::monoFontFamilies());
        QCOMPARE(derived.pixelSize(), 11);
        QVERIFY(derived.italic());
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ThemeService, ThemeServiceTest)
#include "ThemeServiceTest.moc"
