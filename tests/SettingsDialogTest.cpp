#include "SettingsDialog.h"

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/plugin/CommandRegistry.h"

#include <QCheckBox>
#include <QPushButton>
#include <QRadioButton>
#include <QSlider>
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

    void safeSaveStrategyWritesConfig() {
        SettingsDialog dlg(m_ctx);
        auto* gp = dlg.findChild<QWidget*>(QStringLiteral("generalPage"));
        QVERIFY(gp);
        auto* keep = gp->findChild<QRadioButton*>(QStringLiteral("safeKeep"));
        QVERIFY(keep);
        if (keep->isEnabled()) {   // 无 libexif 构建会禁用,跳过
            keep->click();
            QCOMPARE(m_ctx->config()->get(QStringLiteral("ui/safeSaveStrategy")).toString(),
                     QStringLiteral("keepShooting"));
        }
        auto* all = gp->findChild<QRadioButton*>(QStringLiteral("safeAll"));
        QVERIFY(all);
        all->click();
        QCOMPARE(m_ctx->config()->get(QStringLiteral("ui/safeSaveStrategy")).toString(),
                 QStringLiteral("all"));
    }

    void themeTogglesViaService() {
        SettingsDialog dlg(m_ctx);
        auto* ap = dlg.findChild<QWidget*>(QStringLiteral("appearancePage"));
        QVERIFY(ap);
        auto* dark = ap->findChild<QRadioButton*>(QStringLiteral("themeDark"));
        QVERIFY(dark);
        dark->click();
        QCOMPARE(m_theme->mode(), ThemeMode::Dark);
    }
    void viewerControlsEmitSignals() {
        SettingsDialog dlg(m_ctx);
        dlg.setViewerState(96, false, true);
        auto* ap = dlg.findChild<QWidget*>(QStringLiteral("appearancePage"));
        auto* size = ap->findChild<QSlider*>(QStringLiteral("thumbSize"));
        auto* hud  = ap->findChild<QCheckBox*>(QStringLiteral("hudDefault"));
        QVERIFY(size && hud);
        QSignalSpy sizeSpy(&dlg, &SettingsDialog::thumbnailSizeChanged);
        QSignalSpy hudSpy(&dlg, &SettingsDialog::hudDefaultChanged);
        size->setValue(160);
        hud->setChecked(true);
        QCOMPARE(sizeSpy.count(), 1);
        QCOMPARE(sizeSpy.at(0).at(0).toInt(), 160);
        QCOMPARE(hudSpy.count(), 1);
        QCOMPARE(hudSpy.at(0).at(0).toBool(), true);
    }

    void restoreDefaultsResetsAll() {
        m_ctx->config()->set(QStringLiteral("memory/preset"), QStringLiteral("performance"));
        m_theme->setMode(ThemeMode::Dark);
        SettingsDialog dlg(m_ctx);
        dlg.setViewerState(200, true, false);
        QSignalSpy sizeSpy(&dlg, &SettingsDialog::thumbnailSizeChanged);
        QSignalSpy hudSpy(&dlg, &SettingsDialog::hudDefaultChanged);
        QSignalSpy stripSpy(&dlg, &SettingsDialog::thumbStripVisibleChanged);
        auto* btn = dlg.findChild<QPushButton*>(QStringLiteral("btnRestoreDefaults"));
        QVERIFY(btn);
        btn->click();
        QCOMPARE(m_theme->mode(), ThemeMode::Light);
        QCOMPARE(m_ctx->config()->get(QStringLiteral("memory/preset")).toString(), QStringLiteral("balanced"));
        QCOMPARE(m_ctx->config()->get(QStringLiteral("ui/safeSaveStrategy")).toString(), QStringLiteral("all"));
        QCOMPARE(m_ctx->config()->get(QStringLiteral("ui/quickSaveDirMode")).toString(), QStringLiteral("same"));
        QCOMPARE(sizeSpy.count(), 1);
        QCOMPARE(sizeSpy.at(0).at(0).toInt(), 96);
        QCOMPARE(hudSpy.count(), 1);
        QCOMPARE(hudSpy.at(0).at(0).toBool(), false);
        QCOMPARE(stripSpy.count(), 1);
        QCOMPARE(stripSpy.at(0).at(0).toBool(), true);
    }
};

QTEST_MAIN(SettingsDialogTest)
#include "SettingsDialogTest.moc"
