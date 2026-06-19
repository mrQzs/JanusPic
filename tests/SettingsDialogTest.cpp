#include "SettingsDialog.h"

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/plugin/CommandRegistry.h"

#include <QRadioButton>
#include <QtTest/QtTest>

using janus::ui::SettingsDialog;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeAccent;
using janus::plugin::ThemeToken;

// 最小 IThemeService 桩:记录 mode,够 SettingsDialog 用(只调 mode()/setMode())。
class FakeThemeService final : public janus::plugin::IThemeService {
public:
    ThemeMode   mode()   const override { return m_mode; }
    ThemeAccent accent() const override { return ThemeAccent::Viewer; }
    void setMode(ThemeMode m) override { m_mode = m; }
    void setAccent(ThemeAccent) override {}
    QColor color(ThemeToken) const override { return QColor(); }
    ThemeMode m_mode = ThemeMode::Light;
};

class SettingsDialogTest : public QObject {
    Q_OBJECT
    janus::base::ConfigStore* m_cfg = nullptr;
    janus::core::CoreContext* m_ctx = nullptr;
    FakeThemeService* m_theme = nullptr;
private slots:
    void init() {   // 每用例独立 ctx + config
        m_cfg = new janus::base::ConfigStore(QStringLiteral("JanusPicTest"), QStringLiteral("Settings"));
        m_ctx = new janus::core::CoreContext(&janus::base::Logger::instance(), m_cfg);
        m_theme = new FakeThemeService;
        m_ctx->services()->registerService<janus::plugin::IThemeService>(m_theme);
    }
    void cleanup() {
        m_ctx->services()->unregisterService<janus::plugin::IThemeService>();
        delete m_ctx; delete m_cfg; delete m_theme;
        m_ctx = nullptr; m_cfg = nullptr; m_theme = nullptr;
    }

    void hasThreeBasePagesNoKeysWhenCommandAbsent() {
        SettingsDialog dlg(m_ctx);
        QCOMPARE(dlg.pageCountForTest(), 3);     // 外观/性能/常规
        QVERIFY(!dlg.hasKeysPageForTest());      // 未注册命令 → 无快捷键区
    }
    void keysPageAppearsWhenCommandRegistered() {
        janus::plugin::Command c;
        c.id = QStringLiteral("com.janus.keybindings.manager");
        c.title = QStringLiteral("快捷键管理器");
        c.trigger = [] {};
        m_ctx->commands()->registerCommand(c);
        SettingsDialog dlg(m_ctx);
        QVERIFY(dlg.hasKeysPageForTest());
        QCOMPARE(dlg.pageCountForTest(), 4);
    }

    void performanceWritesMemoryConfig() {
        SettingsDialog dlg(m_ctx);
        auto* perf = dlg.findChild<QWidget*>(QStringLiteral("perfPage"));
        QVERIFY(perf);
        auto* low = perf->findChild<QRadioButton*>(QStringLiteral("memLow"));
        QVERIFY(low);
        low->click();
        QCOMPARE(m_ctx->config()->get(QStringLiteral("memory/preset")).toString(), QStringLiteral("low"));
        QCOMPARE(m_ctx->config()->get(QStringLiteral("memory/cacheBudgetMB")).toInt(), 128);
        QCOMPARE(m_ctx->config()->get(QStringLiteral("memory/maxFrameMP")).toInt(), 16);
    }
};

QTEST_MAIN(SettingsDialogTest)
#include "SettingsDialogTest.moc"
