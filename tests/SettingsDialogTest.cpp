#include "SettingsDialog.h"
#include "SettingsForm.h"        // 设计对齐片3a:JanusSwitch 开关形态
#include "FileAssociation.h"     // F34 片2:格式目录三分组 + 汇总环
#include "janus/ui/GpuProbe.h"   // 片8:GPU 开关可用性按探测分支断言
#include "SegmentedControl.h"    // 设计对齐片3b:二元选项分段控件
#include "PrintOptionsStore.h"   // F06 片2：设置页默认值往返校验

#include "janus/core/CoreContext.h"
#include "janus/uikit/ThemeStyleSheet.h"   // 视觉快照:真全局 QSS+调色板
#include "janus/uikit/ThemeTokens.h"       // 品牌色块像素取样:tokenColor
#include "janus/base/AutostartManager.h"  // F14 片4:自启三态注入
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/base/TranslationManager.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QOperatingSystemVersion>
#include <QFile>
#include <QFocusEvent>
#include <QFrame>
#include <QGuiApplication>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QUrl>
#include <QSlider>
#include <QLabel>
#include <QSpinBox>
#include <QToolButton>
#include <QValidator>
#include <QVBoxLayout>
#include <QRegularExpression>
#include <QtTest/QtTest>
#include <QMenu>
#include <QSystemTrayIcon>

#include <memory>   // 片3 复核修正:可变探测谓词(shared_ptr 捕获)

using janus::ui::SettingsDialog;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeAccent;
using janus::plugin::ThemeToken;

namespace {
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

// 文件关联用例的失败安全清理(Codex 复核二轮中3):断言中途退出也要
// 解除进程级 URL handler 并清掉注册表测试键;根带 pid 防跨进程碰撞。
struct AssocTestGuard {
    QString root;
    bool handler = false;
    ~AssocTestGuard() {
        if (handler)
            QDesktopServices::unsetUrlHandler(QStringLiteral("ms-settings"));
        QSettings(root, QSettings::NativeFormat).clear();
    }
};
}  // namespace

class SettingsDialogTest : public QObject {
    Q_OBJECT
    janus::base::ConfigStore* m_cfg = nullptr;
    janus::core::CoreContext* m_ctx = nullptr;
    FakeThemeService* m_theme = nullptr;
    QList<QUrl> m_msSettingsUrls;   // 文件关联深链捕获(setUrlHandler)
public slots:
    // QDesktopServices::setUrlHandler 收口:拦 ms-settings 深链免开系统页。
    void captureMsSettings(const QUrl& url) { m_msSettingsUrls << url; }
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

    void hasFourBasePagesNoKeysWhenCommandAbsent() {
        SettingsDialog dlg(m_ctx);
        QCOMPARE(dlg.pageCountForTest(), 7);     // 常规/托盘/手势/外观/关联/性能/打印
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
        QCOMPARE(dlg.pageCountForTest(), 8);     // +快捷键
    }

    // ---- F35 片4:鼠标手势页 ----

    void gesturePageTogglesPersistAndSignal() {
        for (const char* k : {"ui/gestures/enabled", "ui/gestures/triggerButton",
                              "ui/gestures/sensitivity", "ui/gestures/mappings",
                              "ui/gestures/initialized"})
            m_cfg->remove(QLatin1String(k));
        SettingsDialog dlg(m_ctx);
        QSignalSpy spy(&dlg, &SettingsDialog::gestureConfigChanged);
        auto* enabled = dlg.findChild<QCheckBox*>(QStringLiteral("gestureEnabled"));
        auto* trigger = dlg.findChild<janus::ui::SegmentedControl*>(
            QStringLiteral("gestureTrigger"));
        auto* sens = dlg.findChild<janus::ui::SegmentedControl*>(
            QStringLiteral("gestureSensitivity"));
        QVERIFY(enabled); QVERIFY(trigger); QVERIFY(sens);
        QVERIFY(enabled->isChecked());          // 默认开
        QCOMPARE(trigger->currentIndex(), 0);   // 默认右键
        QCOMPARE(sens->currentIndex(), 1);      // 默认中

        enabled->setChecked(false);
        trigger->setCurrentIndex(1);
        sens->setCurrentIndex(2);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/gestures/enabled"), true).toBool(), false);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/gestures/triggerButton"),
                            QStringLiteral("right")).toString(),
                 QStringLiteral("middle"));
        QCOMPARE(m_cfg->get(QStringLiteral("ui/gestures/sensitivity"), 1).toInt(), 2);
        QCOMPARE(spy.count(), 3);
    }

    void displayColorControlsPersistAndSignal() {
        for (const char* k : {"ui/display/iccEnabled", "ui/display/hdrToneMap",
                              "ui/display/hdrToneMapMode"})
            m_cfg->remove(QLatin1String(k));
        SettingsDialog dlg(m_ctx);
        QSignalSpy spy(&dlg, &SettingsDialog::displayColorChanged);
        auto* iccSw = dlg.findChild<QCheckBox*>(QStringLiteral("displayIccEnabled"));
        auto* hdrSw = dlg.findChild<QCheckBox*>(QStringLiteral("hdrToneMapEnabled"));
        auto* modeCb = dlg.findChild<QComboBox*>(QStringLiteral("hdrToneMapMode"));
        auto* statusLbl = dlg.findChild<QLabel*>(QStringLiteral("displayIccStatusLabel"));
        QVERIFY(iccSw && hdrSw && modeCb && statusLbl);
        QVERIFY(iccSw->isChecked());
        QVERIFY(hdrSw->isChecked());
        QCOMPARE(modeCb->currentData().toString(), QStringLiteral("aces"));
        QVERIFY(!statusLbl->text().isEmpty());

        iccSw->setChecked(false);
        hdrSw->setChecked(false);
        QVERIFY(!modeCb->isEnabled());
        hdrSw->setChecked(true);
        QVERIFY(modeCb->isEnabled());
        modeCb->setCurrentIndex(1);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/display/iccEnabled"), true).toBool(), false);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/display/hdrToneMap"), false).toBool(), true);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/display/hdrToneMapMode"), QString()).toString(),
                 QStringLiteral("reinhard"));
        QVERIFY(spy.count() >= 4);
    }

    void gestureMappingRowsRenderAndDelete() {
        for (const char* k : {"ui/gestures/mappings", "ui/gestures/initialized"})
            m_cfg->remove(QLatin1String(k));
        SettingsDialog dlg(m_ctx);
        // 首次:默认 7 行(R=下一张在册)。
        QVERIFY(dlg.findChild<QLabel*>(QStringLiteral("gestureMapSeq0")));
        QVERIFY(dlg.findChild<QWidget*>(QStringLiteral("gestureMapRow6")));
        QVERIFY(!dlg.findChild<QWidget*>(QStringLiteral("gestureMapRow7")));
        QSignalSpy spy(&dlg, &SettingsDialog::gestureConfigChanged);
        // B10-04「编辑」菜单:换动作(当前的打勾)/ 删除此映射。
        auto* edit0 = dlg.findChild<QToolButton*>(QStringLiteral("gestureMapEdit0"));
        QVERIFY(edit0 && edit0->menu());
        QAction* current = nullptr;
        QAction* other = nullptr;
        for (QAction* a : edit0->menu()->actions()) {
            if (!a->isCheckable()) continue;
            if (a->isChecked()) current = a;
            else if (!other) other = a;
        }
        QVERIFY(current && other);
        const QString name0 = dlg.findChild<QLabel*>(QStringLiteral("gestureMapName0"))->text();
        QCOMPARE(current->text(), name0);
        const QString otherTitle = other->text();   // 菜单随行重建会被删,先记下
        edit0->menu()->triggered(other);
        QCOMPARE(spy.count(), 1);
        QTRY_COMPARE(dlg.findChild<QLabel*>(QStringLiteral("gestureMapName0"))->text(), otherTitle);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/gestures/mappings"), QStringList{})
                     .toStringList().size(), 7);   // 改动作不增不减
        auto* edit = dlg.findChild<QToolButton*>(QStringLiteral("gestureMapEdit0"));
        QVERIFY(edit && edit->menu());
        QAction* del = edit->menu()->findChild<QAction*>(QStringLiteral("gestureMapDelete"));
        QVERIFY(del);
        edit->menu()->triggered(del);
        QCOMPARE(spy.count(), 2);
        // 旧行在下一轮事件里重建、经 deleteLater 回收,冲洗后断言行数。
        QTRY_VERIFY(!dlg.findChild<QWidget*>(QStringLiteral("gestureMapRow6")));
        QCOMPARE(m_cfg->get(QStringLiteral("ui/gestures/mappings"), QStringList{})
                     .toStringList().size(), 6);
    }

    // B7-T4 性能与缓存 ▸ 编辑记录:自动套用开关、占用上限写配置。
    void editRecordGroupWritesConfig() {
        m_cfg->remove(QStringLiteral("edit/autoRestore"));
        m_cfg->remove(QStringLiteral("edit/recordCapMB"));
        SettingsDialog dlg(m_ctx);
        auto* autoRestore = dlg.findChild<QCheckBox*>(QStringLiteral("editRecordAutoRestore"));
        auto* cap = dlg.findChild<QComboBox*>(QStringLiteral("editRecordCap"));
        QVERIFY(autoRestore && cap);
        QVERIFY(autoRestore->isChecked());                       // 默认开
        QCOMPARE(cap->currentData().toInt(), 2048);              // 默认 2 GB
        autoRestore->setChecked(false);
        QCOMPARE(m_cfg->get(QStringLiteral("edit/autoRestore"), true).toBool(), false);
        cap->setCurrentIndex(cap->findData(5 * 1024));
        QCOMPARE(m_cfg->get(QStringLiteral("edit/recordCapMB"), 0).toInt(), 5 * 1024);
        QVERIFY(dlg.findChild<QLabel*>(QStringLiteral("editRecordUsed")));
    }

    void gestureRestoreDefaultsResetsKeysAndMappings() {
        for (const char* k : {"ui/gestures/enabled", "ui/gestures/triggerButton",
                              "ui/gestures/sensitivity", "ui/gestures/mappings",
                              "ui/gestures/initialized"})
            m_cfg->remove(QLatin1String(k));
        m_cfg->set(QStringLiteral("ui/gestures/enabled"), false);
        m_cfg->set(QStringLiteral("ui/gestures/triggerButton"),
                   QStringLiteral("middle"));
        m_cfg->set(QStringLiteral("ui/gestures/sensitivity"), 2);
        m_cfg->set(QStringLiteral("ui/gestures/initialized"), true);
        m_cfg->set(QStringLiteral("ui/gestures/mappings"),
                   QStringList{QStringLiteral("ULD=delete")});
        SettingsDialog dlg(m_ctx);
        QSignalSpy spy(&dlg, &SettingsDialog::gestureConfigChanged);
        dlg.restoreDefaults();
        QCOMPARE(m_cfg->get(QStringLiteral("ui/gestures/enabled"), false).toBool(), true);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/gestures/triggerButton"),
                            QStringLiteral("x")).toString(),
                 QStringLiteral("right"));
        QCOMPARE(m_cfg->get(QStringLiteral("ui/gestures/sensitivity"), 9).toInt(), 1);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/gestures/mappings"), QStringList{})
                     .toStringList().size(), 7);   // 映射重置默认
        QVERIFY(dlg.findChild<QCheckBox*>(QStringLiteral("gestureEnabled"))->isChecked());
        QVERIFY(spy.count() >= 1);
    }

    // ---- F14 片4:托盘与后台页 ----

    // B10 「刚刚改动」:改了哪一行,哪一行标题旁亮徽标(随「已自动保存」一起收);
    // 徽标文字不参与设置搜索。
    void changedRowShowsJustChangedBadge() {
        m_cfg->remove(QStringLiteral("ui/tray/closeToTray"));
        SettingsDialog dlg(m_ctx);
        auto* sw = dlg.findChild<QCheckBox*>(QStringLiteral("trayCloseToTray"));
        QVERIFY(sw);
        QWidget* row = sw;
        while (row && !row->property("janusSettingsRow").toBool()) row = row->parentWidget();
        QVERIFY(row);
        auto* badge = row->findChild<QLabel*>(QStringLiteral("settingsRowBadge"));
        QVERIFY(badge);
        QVERIFY(badge->isHidden());
        sw->setChecked(!sw->isChecked());
        QVERIFY(!badge->isHidden());
        QVERIFY(row->property("janusRowChanged").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(badge->isHidden(), 4000);
        QVERIFY(!row->property("janusRowChanged").toBool());
        auto* search = dlg.findChild<QLineEdit*>(QStringLiteral("settingsSearch"));
        QVERIFY(search);
        search->setText(QStringLiteral("刚刚改动"));
        QVERIFY(row->isHidden());
        m_cfg->remove(QStringLiteral("ui/tray/closeToTray"));
    }

    // B10-03 状态组:托盘胶囊跟着「始终显示托盘图标」走;系统没有通知区域时恒为不可用。
    void trayStatusPillFollowsAlwaysShow() {
        m_cfg->remove(QStringLiteral("ui/tray/alwaysShowIcon"));
        SettingsDialog dlg(m_ctx);
        auto* pill = dlg.findChild<QLabel*>(QStringLiteral("trayStatusPill"));
        auto* always = dlg.findChild<QCheckBox*>(QStringLiteral("trayAlwaysShow"));
        QVERIFY(pill && always);
        if (!QSystemTrayIcon::isSystemTrayAvailable()) {
            QCOMPARE(pill->text(), QStringLiteral("不可用"));
            QCOMPARE(pill->property("janusTone").toString(), QStringLiteral("fail"));
            return;
        }
        QCOMPARE(pill->text(), QStringLiteral("运行中"));
        always->setChecked(false);
        QCOMPARE(pill->text(), QStringLiteral("驻留时显示"));
        QCOMPARE(pill->property("janusTone").toString(), QStringLiteral("off"));
        always->setChecked(true);
        QCOMPARE(pill->property("janusTone").toString(), QStringLiteral("on"));
    }

    void trayPageSwitchesPersistAndSignal() {
        for (const char* k : {"ui/tray/closeToTray", "ui/tray/alwaysShowIcon",
                              "ui/tray/clipboardCard", "ui/tray/hotkeyEnabled"})
            m_cfg->remove(QLatin1String(k));   // 防跨次自污染(项目教训)
        SettingsDialog dlg(m_ctx);
        // 建页回填不发信号,spy 从零起算。
        QSignalSpy spy(&dlg, &SettingsDialog::trayConfigChanged);
        auto* close = dlg.findChild<QCheckBox*>(QStringLiteral("trayCloseToTray"));
        auto* always = dlg.findChild<QCheckBox*>(QStringLiteral("trayAlwaysShow"));
        auto* clip = dlg.findChild<QCheckBox*>(QStringLiteral("trayClipboardCard"));
        auto* hotkey = dlg.findChild<QCheckBox*>(QStringLiteral("trayHotkey"));
        QVERIFY(close); QVERIFY(always); QVERIFY(clip); QVERIFY(hotkey);
        QVERIFY(!close->isChecked());    // 默认 false
        QVERIFY(always->isChecked());    // 默认 true
        QVERIFY(clip->isChecked());      // 默认 true
        QVERIFY(!hotkey->isChecked());   // 默认 false(不默抢键)

        close->setChecked(true);
        hotkey->setChecked(true);
        always->setChecked(false);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/tray/closeToTray"), false).toBool(), true);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/tray/hotkeyEnabled"), false).toBool(), true);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/tray/alwaysShowIcon"), true).toBool(), false);
        QCOMPARE(spy.count(), 3);   // 每次变更一发(装配层重读应用)
    }

    void trayAutostartRowThreeStates() {
        auto dir = std::make_shared<QTemporaryDir>();
        auto factory = [dir]() {
            return std::make_unique<QSettings>(
                dir->filePath(QStringLiteral("run.ini")), QSettings::IniFormat);
        };
        SettingsDialog dlg(m_ctx);
        dlg.setAutostartManagerForTest(
            std::make_unique<janus::base::AutostartManager>(
                QStringLiteral("JanusPic"),
                QCoreApplication::applicationFilePath(), factory));
        auto* sw    = dlg.findChild<QCheckBox*>(QStringLiteral("trayAutostart"));
        auto* note  = dlg.findChild<QLabel*>(QStringLiteral("trayAutostartNote"));
        auto* clear = dlg.findChild<QToolButton*>(QStringLiteral("trayAutostartClear"));
        QVERIFY(sw); QVERIFY(note); QVERIFY(clear);

        // Absent:开关关、无残留提示。
        QVERIFY(!sw->isChecked());
        QVERIFY(note->isHidden());
        QVERIFY(clear->isHidden());

        // 开:写 ini 后端 → EnabledHere(值=「"exe" --tray-start」)。
        sw->setChecked(true);
        QVERIFY(sw->isChecked());
        QVERIFY(factory()->value(QStringLiteral("JanusPic")).toString()
                    .contains(QStringLiteral("--tray-start")));

        // 残留:手写别程序值 → 刷新即 StaleOrForeign(开关关+提示+清除钮)。
        factory()->setValue(QStringLiteral("JanusPic"),
                            QStringLiteral("\"C:\\Old\\viewer.exe\" /auto"));
        dlg.setAutostartManagerForTest(
            std::make_unique<janus::base::AutostartManager>(
                QStringLiteral("JanusPic"),
                QCoreApplication::applicationFilePath(), factory));
        QVERIFY(!sw->isChecked());
        QVERIFY(!note->isHidden());
        QVERIFY(!clear->isHidden());

        // 清除:值删 → 回 Absent。
        clear->click();
        QVERIFY(factory()->value(QStringLiteral("JanusPic")).toString().isEmpty());
        QVERIFY(note->isHidden());
        QVERIFY(clear->isHidden());
    }

    void trayAutostartFailureRebounds() {
        SettingsDialog dlg(m_ctx);
        // 空后端工厂:setEnabled 恒败(组策略锁同路径)→ 开关回弹+提示。
        dlg.setAutostartManagerForTest(
            std::make_unique<janus::base::AutostartManager>(
                QStringLiteral("JanusPic"),
                QCoreApplication::applicationFilePath(),
                []() { return std::unique_ptr<QSettings>(); }));
        auto* sw   = dlg.findChild<QCheckBox*>(QStringLiteral("trayAutostart"));
        auto* note = dlg.findChild<QLabel*>(QStringLiteral("trayAutostartNote"));
        sw->setChecked(true);
        QVERIFY(!sw->isChecked());   // 回弹:呈现=注册表实态(未写成)
        QVERIFY(!note->isHidden());
        QVERIFY(note->text().contains(QStringLiteral("失败")));
        // 复核修正回归(片4低2):失败不得同框闪「已自动保存」(blocker 回弹
        // 不触通配 flashSaved,已闪的撤下)。
        auto* saved = dlg.findChild<QWidget*>(QStringLiteral("savedTag"));
        QVERIFY(saved);
        QVERIFY(!saved->isVisible());
    }

    void trayRestoreDefaultsResetsKeysAndSwitches() {
        // 复核修正回归(片4中):「恢复默认」原漏托盘四键——置非默认后恢复,
        // 键/开关/信号三面断言。
        for (const char* k : {"ui/tray/closeToTray", "ui/tray/alwaysShowIcon",
                              "ui/tray/clipboardCard", "ui/tray/hotkeyEnabled"})
            m_cfg->remove(QLatin1String(k));
        m_cfg->set(QStringLiteral("ui/tray/closeToTray"), true);
        m_cfg->set(QStringLiteral("ui/tray/alwaysShowIcon"), false);
        m_cfg->set(QStringLiteral("ui/tray/clipboardCard"), false);
        m_cfg->set(QStringLiteral("ui/tray/hotkeyEnabled"), true);
        SettingsDialog dlg(m_ctx);
        QSignalSpy spy(&dlg, &SettingsDialog::trayConfigChanged);
        dlg.restoreDefaults();
        QCOMPARE(m_cfg->get(QStringLiteral("ui/tray/closeToTray"), true).toBool(), false);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/tray/alwaysShowIcon"), false).toBool(), true);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/tray/clipboardCard"), false).toBool(), true);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/tray/hotkeyEnabled"), true).toBool(), false);
        QVERIFY(!dlg.findChild<QCheckBox*>(QStringLiteral("trayCloseToTray"))->isChecked());
        QVERIFY(dlg.findChild<QCheckBox*>(QStringLiteral("trayAlwaysShow"))->isChecked());
        QVERIFY(dlg.findChild<QCheckBox*>(QStringLiteral("trayClipboardCard"))->isChecked());
        QVERIFY(!dlg.findChild<QCheckBox*>(QStringLiteral("trayHotkey"))->isChecked());
        QVERIFY(spy.count() >= 1);   // 装配层收到一次重应用
    }

    void printPageWritesAndRestoresDefaults() {
        // 用例开头显式复位所写键,防跨次自污染(项目教训;联动锁用例同键)。
        for (const char* k : {"print/default/paperIndex", "print/default/copies",
                              "print/default/marginTop", "print/default/marginBottom",
                              "print/default/marginLeft", "print/default/marginRight"})
            m_cfg->remove(QLatin1String(k));
        SettingsDialog dlg(m_ctx);
        auto* pp = dlg.findChild<QWidget*>(QStringLiteral("printPage"));
        QVERIFY(pp);
        auto* paper  = pp->findChild<QComboBox*>(QStringLiteral("printDefaultPaper"));
        auto* mT     = pp->findChild<QLineEdit*>(QStringLiteral("printDefaultMarginTop"));
        auto* copies = pp->findChild<QSpinBox*>(QStringLiteral("printDefaultCopies"));
        QVERIFY(paper); QVERIFY(mT); QVERIFY(copies);

        // 初值 = 出厂 Options{}：A4(索引 2) / 12mm / 1 份。
        QCOMPARE(paper->currentIndex(), 2);
        QCOMPARE(mT->text(), QStringLiteral("12"));
        QCOMPARE(copies->value(), 1);

        // 改动即时写入 print/default/*(边距为裸输入框:textChanged 即落库)。
        paper->setCurrentIndex(4);   // Letter
        mT->setText(QStringLiteral("20"));
        copies->setValue(3);
        auto* cfg = m_ctx->config();
        QCOMPARE(cfg->get(QStringLiteral("print/default/paperIndex")).toInt(), 4);
        QCOMPARE(cfg->get(QStringLiteral("print/default/marginTop")).toDouble(), 20.0);
        QCOMPARE(cfg->get(QStringLiteral("print/default/copies")).toInt(), 3);

        // 经 loadPrintOptions 往返一致（= 工作台 baseline 注入路径）。
        const auto def =
            janus::ui::loadPrintOptions(*m_cfg, QStringLiteral("print/default/"));
        QCOMPARE(def.paperIndex, 4);
        QCOMPARE(def.marginTop, 20.0);
        QCOMPARE(def.copies, 3);

        // 恢复默认 → 打印默认值回出厂并同步 UI。
        auto* restore =
            dlg.findChild<QPushButton*>(QStringLiteral("btnRestoreDefaults"));
        QVERIFY(restore);
        dlg.restoreDefaults(QStringLiteral("printPage"));   // B10-10:按钮先问范围;这里只恢复打印页
        QCOMPARE(paper->currentIndex(), 2);
        QCOMPARE(copies->value(), 1);
        QCOMPARE(cfg->get(QStringLiteral("print/default/copies")).toInt(), 1);
        QCOMPARE(cfg->get(QStringLiteral("print/default/paperIndex")).toInt(), 2);
    }

    void performanceWritesMemoryConfig() {
        // 片7:内存策略 radio 竖排改设计 .sseg 四段(省内存/平衡/流畅/自定义)。
        m_cfg->set(QStringLiteral("memory/preset"), QStringLiteral("balanced"));
        SettingsDialog dlg(m_ctx);
        auto* perf = dlg.findChild<QWidget*>(QStringLiteral("perfPage"));
        QVERIFY(perf);
        auto* seg = perf->findChild<janus::ui::SegmentedControl*>(
            QStringLiteral("memPresetSeg"));
        QVERIFY(seg);
        QCOMPARE(seg->count(), 4);
        QCOMPARE(seg->currentIndex(), 1);   // balanced
        seg->setCurrentIndex(0);            // 省内存
        QCOMPARE(m_ctx->config()->get(QStringLiteral("memory/preset")).toString(), QStringLiteral("low"));
        QCOMPARE(m_ctx->config()->get(QStringLiteral("memory/cacheBudgetMB")).toInt(), 128);
        QCOMPARE(m_ctx->config()->get(QStringLiteral("memory/maxFrameMP")).toInt(), 16);
        // 自定义段启用配额并落库 custom;回平衡后配额复禁用。
        auto* budget = perf->findChild<QSpinBox*>(QStringLiteral("memBudget"));
        QVERIFY(budget);
        QVERIFY(!budget->isEnabled());
        seg->setCurrentIndex(3);
        QVERIFY(budget->isEnabled());
        QCOMPARE(m_ctx->config()->get(QStringLiteral("memory/preset")).toString(),
                 QStringLiteral("custom"));
        seg->setCurrentIndex(1);            // 复位防跨用例污染
        QVERIFY(!budget->isEnabled());
    }

    void safeSaveStrategyWritesConfig() {
        SettingsDialog dlg(m_ctx);
        auto* gp = dlg.findChild<QWidget*>(QStringLiteral("generalPage"));
        QVERIFY(gp);
        auto* seg = gp->findChild<janus::ui::SegmentedControl*>(
            QStringLiteral("safeSaveSeg"));
        QVERIFY(seg);
        if (seg->isSegmentEnabled(1)) {   // 无 libexif 构建禁段,跳过
            seg->setCurrentIndex(1);
            QCOMPARE(m_ctx->config()->get(QStringLiteral("ui/safeSaveStrategy")).toString(),
                     QStringLiteral("keepShooting"));
        }
        seg->setCurrentIndex(0);
        QCOMPARE(m_ctx->config()->get(QStringLiteral("ui/safeSaveStrategy")).toString(),
                 QStringLiteral("all"));
    }

    void checkUpdateViaFileEndpoint() {   // A4:file:// 模拟端点全链路
        // 测试 exe 未设版本号:空版本会误判"有新版"弹模态框卡死,
        // 与 app main() 对齐显式设置。
        QCoreApplication::setApplicationVersion(QStringLiteral("2.0.0"));
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString manifest = QDir(tmp.path()).filePath(QStringLiteral("m.json"));
        {
            QFile f(manifest);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("{\"version\":\"1.0.0\"}");   // 低于 2.0.0 → 已是最新
        }
        m_cfg->set(QStringLiteral("update/endpoint"),
                   QUrl::fromLocalFile(manifest).toString());
        SettingsDialog dlg(m_ctx);
        auto* gp = dlg.findChild<QWidget*>(QStringLiteral("generalPage"));
        QVERIFY(gp);
        auto* btn = gp->findChild<QPushButton*>(QStringLiteral("checkUpdate"));
        auto* note = gp->findChild<QLabel*>(QStringLiteral("updateNote"));
        QVERIFY(btn); QVERIFY(note);
        btn->click();
        QTRY_VERIFY_WITH_TIMEOUT(
            note->text().contains(QStringLiteral("已是最新")), 5000);

        // 端点失联:提示失败,不阻塞(异步回调落地即通过)。
        m_cfg->set(QStringLiteral("update/endpoint"),
                   QUrl::fromLocalFile(QDir(tmp.path()).filePath(
                       QStringLiteral("gone.json"))).toString());
        btn->click();
        QTRY_VERIFY_WITH_TIMEOUT(
            note->text().contains(QStringLiteral("检查失败")), 5000);
    }

    void checkOnLaunchToggleWritesConfig() {   // 片3:启动时自动检查更新开关
        m_cfg->remove(QStringLiteral("update/checkOnLaunch"));
        SettingsDialog dlg(m_ctx);
        auto* gp = dlg.findChild<QWidget*>(QStringLiteral("generalPage"));
        QVERIFY(gp);
        auto* box = gp->findChild<QCheckBox*>(QStringLiteral("checkUpdateOnLaunch"));
        QVERIFY(box);
        QVERIFY(!box->isChecked());   // 默认关(不做未经同意的网络请求)
        box->click();
        QCOMPARE(m_ctx->config()->get(QStringLiteral("update/checkOnLaunch"),
                                      false).toBool(), true);
        box->click();
        QCOMPARE(m_ctx->config()->get(QStringLiteral("update/checkOnLaunch"),
                                      false).toBool(), false);
    }

    void perfDecodeAndRawWriteConfig() {   // A6:解码线程数+RAW 打开方式
        m_cfg->set(QStringLiteral("perf/decodeThreads"), 2);      // 复位
        m_cfg->set(QStringLiteral("perf/rawFullDecode"), false);
        SettingsDialog dlg(m_ctx);
        auto* perf = dlg.findChild<QWidget*>(QStringLiteral("perfPage"));
        QVERIFY(perf);
        // 片7:解码线程改设计 .sslider 滑杆。
        auto* threads = perf->findChild<QSlider*>(QStringLiteral("decodeThreads"));
        QVERIFY(threads);
        QCOMPARE(threads->value(), 2);   // 默认
        threads->setValue(6);
        QCOMPARE(m_ctx->config()->get(QStringLiteral("perf/decodeThreads")).toInt(), 6);

        auto* rawSeg = perf->findChild<janus::ui::SegmentedControl*>(
            QStringLiteral("rawDecodeSeg"));
        QVERIFY(rawSeg);
        QCOMPARE(rawSeg->currentIndex(), 0);   // 默认嵌入预览
        rawSeg->setCurrentIndex(1);
        QCOMPARE(m_ctx->config()->get(QStringLiteral("perf/rawFullDecode"),
                                      false).toBool(), true);
        rawSeg->setCurrentIndex(0);
        QCOMPARE(m_ctx->config()->get(QStringLiteral("perf/rawFullDecode"),
                                      false).toBool(), false);
    }

    void deleteModeAndOverwriteWriteConfig() {   // A5:删除策略+覆盖确认
        m_cfg->set(QStringLiteral("ui/general/deleteMode"), QStringLiteral("trash"));
        m_cfg->set(QStringLiteral("ui/general/confirmOverwrite"), true);   // 复位
        SettingsDialog dlg(m_ctx);
        auto* gp = dlg.findChild<QWidget*>(QStringLiteral("generalPage"));
        QVERIFY(gp);
        auto* delSeg = gp->findChild<janus::ui::SegmentedControl*>(
            QStringLiteral("deleteModeSeg"));
        QVERIFY(delSeg);
        QCOMPARE(delSeg->currentIndex(), 0);   // 默认回收站
        delSeg->setCurrentIndex(1);
        QCOMPARE(m_ctx->config()->get(QStringLiteral("ui/general/deleteMode")).toString(),
                 QStringLiteral("permanent"));
        delSeg->setCurrentIndex(0);
        QCOMPARE(m_ctx->config()->get(QStringLiteral("ui/general/deleteMode")).toString(),
                 QStringLiteral("trash"));

        auto* confirm = gp->findChild<QCheckBox*>(QStringLiteral("confirmOverwrite"));
        QVERIFY(confirm);
        QVERIFY(confirm->isChecked());   // 默认开
        confirm->click();
        QCOMPARE(m_ctx->config()->get(QStringLiteral("ui/general/confirmOverwrite"),
                                      true).toBool(), false);

        // B2-11:删除确认框里勾「不再询问」后,这里能把回收站确认再打开。
        m_cfg->set(QStringLiteral("ui/general/confirmTrash"), false);
        SettingsDialog again(m_ctx);
        auto* trash = again.findChild<QCheckBox*>(QStringLiteral("confirmTrash"));
        QVERIFY(trash);
        QVERIFY(!trash->isChecked());
        trash->click();
        QCOMPARE(m_ctx->config()->get(QStringLiteral("ui/general/confirmTrash"), false).toBool(),
                 true);
    }

    void singleInstanceTogglesConfig() {   // A3:单实例开关写 ui/general/singleInstance
        m_cfg->set(QStringLiteral("ui/general/singleInstance"), true);   // 用例开头复位
        SettingsDialog dlg(m_ctx);
        auto* gp = dlg.findChild<QWidget*>(QStringLiteral("generalPage"));
        QVERIFY(gp);
        auto* si = gp->findChild<QCheckBox*>(QStringLiteral("singleInstance"));
        QVERIFY(si);
        QVERIFY(si->isChecked());   // 默认开
        si->click();
        QCOMPARE(m_ctx->config()->get(QStringLiteral("ui/general/singleInstance"), true).toBool(),
                 false);
        si->click();
        QCOMPARE(m_ctx->config()->get(QStringLiteral("ui/general/singleInstance"), true).toBool(),
                 true);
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
        dlg.restoreDefaults();   // B10-10:按钮先弹范围确认;全部页恢复直接调用
        QCOMPARE(m_theme->mode(), ThemeMode::Light);
        QCOMPARE(m_ctx->config()->get(QStringLiteral("memory/preset")).toString(), QStringLiteral("balanced"));
        QCOMPARE(m_ctx->config()->get(QStringLiteral("ui/safeSaveStrategy")).toString(), QStringLiteral("all"));
        QCOMPARE(sizeSpy.count(), 1);
        QCOMPARE(sizeSpy.at(0).at(0).toInt(), 96);
        QCOMPARE(hudSpy.count(), 1);
        QCOMPARE(hudSpy.at(0).at(0).toBool(), false);
        QCOMPARE(stripSpy.count(), 1);
        QCOMPARE(stripSpy.at(0).at(0).toBool(), true);
    }

    // ---- P25 扩容 ----
    void generalBrowseControlsWriteConfigAndEmit() {
        // 用例开头显式复位所写键,防跨次自污染(项目教训)。
        m_cfg->set(QStringLiteral("ui/general/wheelNavigates"), true);
        m_cfg->set(QStringLiteral("ui/general/wrapAround"), true);
        m_cfg->set(QStringLiteral("ui/general/restoreSession"), true);
        m_cfg->set(QStringLiteral("ui/slideshow/intervalSec"), 5);
        SettingsDialog dlg(m_ctx);
        QSignalSpy wheelSpy(&dlg, &SettingsDialog::wheelNavigatesChanged);
        QSignalSpy wrapSpy(&dlg, &SettingsDialog::wrapAroundChanged);
        auto* wheelSeg = dlg.findChild<janus::ui::SegmentedControl*>(
            QStringLiteral("wheelBehaviorSeg"));
        QVERIFY(wheelSeg);
        QCOMPARE(wheelSeg->currentIndex(), 0);   // 预置 wheelNavigates=true
        wheelSeg->setCurrentIndex(1);            // 切到「缩放」
        QCOMPARE(m_cfg->get(QStringLiteral("ui/general/wheelNavigates"), true).toBool(),
                 false);
        QCOMPARE(wheelSpy.count(), 1);
        auto* wrap = dlg.findChild<QCheckBox*>(QStringLiteral("wrapAround"));
        QVERIFY(wrap);
        wrap->setChecked(false);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/general/wrapAround"), true).toBool(),
                 false);
        QCOMPARE(wrapSpy.count(), 1);
        // 片7:幻灯片间隔改设计 .sslider 滑杆(1–30 秒)。
        auto* interval = dlg.findChild<QSlider*>(QStringLiteral("slideIntervalSec"));
        QVERIFY(interval);
        interval->setValue(12);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/slideshow/intervalSec"), 5).toInt(), 12);
    }

    // ---- S-SETTINGS 片2:启动三选下拉(设计 常规·启动时) ----
    void startupModeComboWritesConfigAndMigratesLegacy() {
        // 旧档迁移:无 startupMode 时按 restoreSession 折算(false→blank)。
        m_cfg->remove(QStringLiteral("ui/general/startupMode"));
        m_cfg->set(QStringLiteral("ui/general/restoreSession"), false);
        m_cfg->set(QStringLiteral("ui/general/startupFolder"), QString());
        {
            SettingsDialog dlg(m_ctx);
            auto* combo = dlg.findChild<QComboBox*>(QStringLiteral("startupMode"));
            QVERIFY(combo);
            QCOMPARE(combo->count(), 3);
            QCOMPARE(combo->currentData().toString(), QStringLiteral("blank"));
            // 非 folder 模式:文件夹行停用。
            auto* folder = dlg.findChild<QLineEdit*>(QStringLiteral("startupFolder"));
            auto* browse =
                dlg.findChild<QPushButton*>(QStringLiteral("startupFolderBrowse"));
            QVERIFY(folder); QVERIFY(browse);
            QVERIFY(!folder->isEnabled());
            QVERIFY(!browse->isEnabled());
            // 选「打开指定文件夹」→ 写 startupMode + 旧键同步 false,行启用。
            combo->setCurrentIndex(combo->findData(QStringLiteral("folder")));
            QCOMPARE(m_cfg->get(QStringLiteral("ui/general/startupMode"), {})
                         .toString(),
                     QStringLiteral("folder"));
            QCOMPARE(m_cfg->get(QStringLiteral("ui/general/restoreSession"), true)
                         .toBool(),
                     false);
            QVERIFY(folder->isEnabled());
            QVERIFY(browse->isEnabled());
            // 选「恢复上次的图片」→ 旧键同步 true。
            combo->setCurrentIndex(combo->findData(QStringLiteral("restore")));
            QCOMPARE(m_cfg->get(QStringLiteral("ui/general/startupMode"), {})
                         .toString(),
                     QStringLiteral("restore"));
            QCOMPARE(m_cfg->get(QStringLiteral("ui/general/restoreSession"), false)
                         .toBool(),
                     true);
        }
        // 已有 startupMode 时不再看旧键(显式档优先)。
        m_cfg->set(QStringLiteral("ui/general/startupMode"),
                   QStringLiteral("folder"));
        m_cfg->set(QStringLiteral("ui/general/restoreSession"), true);
        m_cfg->set(QStringLiteral("ui/general/startupFolder"),
                   QStringLiteral("D:/pics"));
        SettingsDialog dlg2(m_ctx);
        auto* combo2 = dlg2.findChild<QComboBox*>(QStringLiteral("startupMode"));
        QCOMPARE(combo2->currentData().toString(), QStringLiteral("folder"));
        QCOMPARE(dlg2.findChild<QLineEdit*>(QStringLiteral("startupFolder"))
                     ->text(),
                 QStringLiteral("D:/pics"));
    }

    // ---- S-SETTINGS 片2:缩略图栏位置(底/顶)+ 透明棋盘格 ----
    void thumbAreaSegAndCheckerboardWriteConfigAndEmit() {
        m_cfg->set(QStringLiteral("ui/thumbStripArea"), QStringLiteral("bottom"));
        m_cfg->set(QStringLiteral("ui/appearance/checkerboard"), true);
        SettingsDialog dlg(m_ctx);
        QSignalSpy areaSpy(&dlg, &SettingsDialog::thumbStripAreaChanged);
        QSignalSpy checkerSpy(&dlg, &SettingsDialog::checkerboardChanged);
        auto* seg = dlg.findChild<janus::ui::SegmentedControl*>(
            QStringLiteral("thumbStripAreaSeg"));
        QVERIFY(seg);
        QCOMPARE(seg->currentIndex(), 0);   // bottom
        seg->setCurrentIndex(1);            // → top
        QCOMPARE(m_cfg->get(QStringLiteral("ui/thumbStripArea"), {}).toString(),
                 QStringLiteral("top"));
        QCOMPARE(areaSpy.count(), 1);
        QCOMPARE(areaSpy.at(0).at(0).value<Qt::DockWidgetArea>(),
                 Qt::TopDockWidgetArea);
        auto* checker = dlg.findChild<QCheckBox*>(QStringLiteral("checkerboard"));
        QVERIFY(checker);
        QVERIFY(checker->isChecked());      // 保留已保存的开启设置
        checker->setChecked(false);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/appearance/checkerboard"), true)
                     .toBool(),
                 false);
        QCOMPARE(checkerSpy.count(), 1);
        QCOMPARE(checkerSpy.at(0).at(0).toBool(), false);
        // 预置 top 档的初值往返。
        m_cfg->set(QStringLiteral("ui/thumbStripArea"), QStringLiteral("top"));
        SettingsDialog dlg2(m_ctx);
        QCOMPARE(dlg2.findChild<janus::ui::SegmentedControl*>(
                         QStringLiteral("thumbStripAreaSeg"))->currentIndex(),
                 1);
    }

    void appearanceExtrasWriteConfigAndEmit() {
        m_cfg->set(QStringLiteral("ui/appearance/statusBar"), true);
        m_cfg->set(QStringLiteral("ui/theme/followSystem"), false);
        m_cfg->remove(QStringLiteral("ui/theme/followMode"));
        SettingsDialog dlg(m_ctx);
        QSignalSpy sbSpy(&dlg, &SettingsDialog::statusBarVisibleChanged);
        auto* sb = dlg.findChild<QCheckBox*>(QStringLiteral("statusBarVisible"));
        QVERIFY(sb);
        sb->setChecked(false);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/appearance/statusBar"), true).toBool(),
                 false);
        QCOMPARE(sbSpy.count(), 1);
        // 没有 followMode 键 = 默认跟随使用模式。
        auto* byMode = dlg.findChild<QRadioButton*>(QStringLiteral("themeByMode"));
        QVERIFY(byMode && byMode->isChecked());
        auto* autoTheme = dlg.findChild<QRadioButton*>(QStringLiteral("themeAuto"));
        QVERIFY(autoTheme);
        autoTheme->setChecked(true);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/theme/followSystem"), false).toBool(),
                 true);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/theme/followMode"), true).toBool(), false);
        // 手选深色退出跟随。
        dlg.findChild<QRadioButton*>(QStringLiteral("themeDark"))->setChecked(true);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/theme/followSystem"), false).toBool(),
                 false);
        // 选回跟随使用模式:键写回,主题按当前模式(修图与创作 → 红黑)。
        m_cfg->set(QStringLiteral("ui/usageMode"), QStringLiteral("create"));
        byMode->setChecked(true);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/theme/followMode"), false).toBool(), true);
        QCOMPARE(m_theme->mode(), ThemeMode::Dark);
        m_cfg->remove(QStringLiteral("ui/usageMode"));
        auto* fontScale = dlg.findChild<QSlider*>(QStringLiteral("fontScale"));
        QVERIFY(fontScale);
        QCOMPARE(fontScale->minimum(), 85);
        QCOMPARE(fontScale->maximum(), 130);
    }

    // 无障碍:键盘方向键/PageUp 调「字号缩放」不经 sliderReleased,也须
    // 持久化并应用(防抖合并提交),且保持「先写 config 再发信号」次序
    // (ThemeService::apply 按 config 重生成 QSS 依赖该次序,a8f3a1f)。
    void fontScaleKeyboardCommitsConfigAndEmits() {
        m_cfg->set(QStringLiteral("ui/appearance/fontScale"), 100);
        SettingsDialog dlg(m_ctx);
        auto* slider = dlg.findChild<QSlider*>(QStringLiteral("fontScale"));
        QVERIFY(slider);
        QCOMPARE(slider->value(), 100);
        QSignalSpy spy(&dlg, &SettingsDialog::fontScalePercentChanged);
        // 发信号那一刻 config 必须已写入(次序断言:收信端按 config 应用)。
        int cfgAtEmit = -1;
        connect(&dlg, &SettingsDialog::fontScalePercentChanged, this, [&](int) {
            cfgAtEmit = m_cfg->get(QStringLiteral("ui/appearance/fontScale"), -1).toInt();
        });

        QTest::keyClick(slider, Qt::Key_Right);   // 100→101,纯键盘路径
        QCOMPARE(slider->value(), 101);
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
        QCOMPARE(spy.at(0).at(0).toInt(), 101);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/appearance/fontScale"), 0).toInt(), 101);
        QCOMPARE(cfgAtEmit, 101);

        // PageUp 连击:事件间不跑事件循环,防抖应合并为一次提交(终值一致)。
        QTest::keyClick(slider, Qt::Key_PageUp);
        QTest::keyClick(slider, Qt::Key_PageUp);
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 2, 5000);
        const int v = slider->value();
        QVERIFY(v > 101);
        QCOMPARE(spy.at(1).at(0).toInt(), v);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/appearance/fontScale"), 0).toInt(), v);
        QCOMPARE(cfgAtEmit, v);
        QTest::qWait(300);   // 防抖静默期后不得补发第三次
        QCOMPARE(spy.count(), 2);
    }

    // Codex 复核 P2:键盘调值后 200ms 内关闭对话框(done:关闭钮/Esc/X),
    // 须立即冲洗未到期提交——对话框是 MainWindow 栈局部,exec 返回即析构,
    // 不冲洗会静默丢用户最后一次调值。
    void fontScalePendingCommitFlushedOnClose() {
        m_cfg->set(QStringLiteral("ui/appearance/fontScale"), 100);
        SettingsDialog dlg(m_ctx);
        auto* slider = dlg.findChild<QSlider*>(QStringLiteral("fontScale"));
        QVERIFY(slider);
        QSignalSpy spy(&dlg, &SettingsDialog::fontScalePercentChanged);
        QTest::keyClick(slider, Qt::Key_Right);   // 100→101,防抖未到期
        dlg.reject();                             // Esc 路径:同步冲洗
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toInt(), 101);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/appearance/fontScale"), 0).toInt(), 101);
        QTest::qWait(300);   // 防抖表已停,不得补发
        QCOMPARE(spy.count(), 1);
    }

    // Codex 复核 P2:键盘调值后随即按住手柄拖动,已挂防抖须取消——否则
    // 到期会在拖动中途提交中间值并触发全局 QSS 重排,违背「释放才应用」。
    void fontScaleDragCancelsPendingDebounce() {
        m_cfg->set(QStringLiteral("ui/appearance/fontScale"), 100);
        SettingsDialog dlg(m_ctx);
        auto* slider = dlg.findChild<QSlider*>(QStringLiteral("fontScale"));
        QVERIFY(slider);
        QSignalSpy spy(&dlg, &SettingsDialog::fontScalePercentChanged);
        QTest::keyClick(slider, Qt::Key_Right);   // 100→101,防抖表已启动
        slider->setSliderDown(true);              // 随即开始拖动(sliderPressed)
        slider->setValue(110);                    // 拖动中间值
        QTest::qWait(300);                        // 若未取消,防抖在此提交 110
        QCOMPARE(spy.count(), 0);                 // 拖动期间不得提交
        slider->setValue(120);
        slider->setSliderDown(false);             // 释放(sliderReleased)→ 立即提交
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toInt(), 120);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/appearance/fontScale"), 0).toInt(), 120);
    }

    void prefetchSliderWritesConfig() {
        // 片7:预加载改设计 .sslider 滑杆(0–8),即时落库+发信号不变。
        m_cfg->set(QStringLiteral("ui/perf/prefetchNeighbors"), 1);
        SettingsDialog dlg(m_ctx);
        QSignalSpy spy(&dlg, &SettingsDialog::prefetchNeighborsChanged);
        auto* slider = dlg.findChild<QSlider*>(QStringLiteral("prefetchNeighbors"));
        QVERIFY(slider);
        QCOMPARE(slider->maximum(), 8);
        slider->setValue(4);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/perf/prefetchNeighbors"), 1).toInt(), 4);
        QCOMPARE(spy.count(), 1);
    }

    // ---- P13 视图锁定 ----
    void viewerLockTogglesWriteConfigAndEmit() {
        m_cfg->set(QStringLiteral("ui/viewer/lockZoom"), true);
        m_cfg->set(QStringLiteral("ui/viewer/lockPan"), true);
        SettingsDialog dlg(m_ctx);
        QSignalSpy zoomSpy(&dlg, &SettingsDialog::lockZoomChanged);
        QSignalSpy panSpy(&dlg, &SettingsDialog::lockPanChanged);
        auto* lockZoom = dlg.findChild<QCheckBox*>(QStringLiteral("lockZoom"));
        auto* lockPan  = dlg.findChild<QCheckBox*>(QStringLiteral("lockPan"));
        QVERIFY(lockZoom); QVERIFY(lockPan);
        QVERIFY(lockZoom->isChecked());
        QVERIFY(lockPan->isChecked());
        QVERIFY(lockPan->isEnabled());

        lockZoom->setChecked(false);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/viewer/lockZoom"), true).toBool(),
                 false);
        QCOMPARE(zoomSpy.count(), 1);
        QCOMPARE(zoomSpy.at(0).at(0).toBool(), false);
        QVERIFY(!lockPan->isEnabled());   // 锁缩放关闭时,保持平移无意义 → 置灰

        lockZoom->setChecked(true);
        QVERIFY(lockPan->isEnabled());

        lockPan->setChecked(false);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/viewer/lockPan"), true).toBool(),
                 false);
        QCOMPARE(panSpy.count(), 1);
        QCOMPARE(panSpy.at(0).at(0).toBool(), false);
    }

    void viewerLockDefaultsOnWhenUnset() {   // 需求:人性化设置默认勾选
        m_cfg->remove(QStringLiteral("ui/viewer/lockZoom"));
        m_cfg->remove(QStringLiteral("ui/viewer/lockPan"));
        SettingsDialog dlg(m_ctx);
        auto* lockZoom = dlg.findChild<QCheckBox*>(QStringLiteral("lockZoom"));
        auto* lockPan  = dlg.findChild<QCheckBox*>(QStringLiteral("lockPan"));
        QVERIFY(lockZoom); QVERIFY(lockPan);
        QVERIFY(lockZoom->isChecked());
        QVERIFY(lockPan->isChecked());
    }

    void upscaleSmallToggleWritesConfigAndEmit() {   // P13c:小图放大适应窗口
        m_cfg->remove(QStringLiteral("ui/viewer/upscaleSmall"));
        SettingsDialog dlg(m_ctx);
        QSignalSpy spy(&dlg, &SettingsDialog::upscaleSmallChanged);
        auto* box = dlg.findChild<QCheckBox*>(QStringLiteral("upscaleSmall"));
        QVERIFY(box);
        QVERIFY(!box->isChecked());   // 默认不勾:小图 1:1 是看图器通行默认
        box->setChecked(true);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/viewer/upscaleSmall"), false).toBool(),
                 true);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toBool(), true);
    }

    void perImageViewToggleWritesConfigAndEmit() {   // P13d:每图视图状态记忆
        m_cfg->remove(QStringLiteral("ui/viewer/perImageView"));
        SettingsDialog dlg(m_ctx);
        QSignalSpy spy(&dlg, &SettingsDialog::perImageViewChanged);
        auto* box = dlg.findChild<QCheckBox*>(QStringLiteral("perImageView"));
        QVERIFY(box);
        QVERIFY(box->isChecked());   // 默认勾选(人性化设置需求)
        box->setChecked(false);
        QCOMPARE(m_cfg->get(QStringLiteral("ui/viewer/perImageView"), true).toBool(),
                 false);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toBool(), false);
    }

    // P13 顺带补债:restoreDefaults 此前遗漏浏览/查看/外观扩容/性能扩容/文件操作键。
    void restoreDefaultsCoversAllPages() {
        // 滚轮出厂默认已翻转为缩放(false):先写反值 true,验证恢复默认落回 false。
        m_cfg->set(QStringLiteral("ui/general/wheelNavigates"), true);
        m_cfg->set(QStringLiteral("ui/general/wrapAround"), false);
        m_cfg->set(QStringLiteral("ui/slideshow/intervalSec"), 12);
        m_cfg->set(QStringLiteral("ui/viewer/lockZoom"), false);
        m_cfg->set(QStringLiteral("ui/viewer/lockPan"), false);
        m_cfg->set(QStringLiteral("ui/viewer/upscaleSmall"), true);
        m_cfg->set(QStringLiteral("ui/viewer/perImageView"), false);
        m_cfg->set(QStringLiteral("ui/general/deleteMode"), QStringLiteral("permanent"));
        m_cfg->set(QStringLiteral("ui/general/confirmOverwrite"), false);
        m_cfg->set(QStringLiteral("ui/general/restoreSession"), false);
        m_cfg->set(QStringLiteral("ui/general/startupMode"), QStringLiteral("folder"));
        m_cfg->set(QStringLiteral("ui/general/startupFolder"), QStringLiteral("D:/x"));
        m_cfg->set(QStringLiteral("ui/thumbStripArea"), QStringLiteral("top"));
        m_cfg->set(QStringLiteral("ui/appearance/checkerboard"), true);
        m_cfg->set(QStringLiteral("ui/general/singleInstance"), false);
        m_cfg->set(QStringLiteral("update/checkOnLaunch"), true);
        m_cfg->set(QStringLiteral("ui/theme/followSystem"), true);
        m_cfg->set(QStringLiteral("ui/appearance/fontScale"), 120);
        m_cfg->set(QStringLiteral("ui/appearance/statusBar"), false);
        m_cfg->set(QStringLiteral("perf/decodeThreads"), 6);
        m_cfg->set(QStringLiteral("perf/rawFullDecode"), true);
        m_cfg->set(QStringLiteral("ui/perf/prefetchNeighbors"), 4);
        SettingsDialog dlg(m_ctx);
        QSignalSpy zoomSpy(&dlg, &SettingsDialog::lockZoomChanged);
        QSignalSpy wheelSpy(&dlg, &SettingsDialog::wheelNavigatesChanged);
        QSignalSpy fontSpy(&dlg, &SettingsDialog::fontScalePercentChanged);
        QSignalSpy checkerSpy(&dlg, &SettingsDialog::checkerboardChanged);
        dlg.restoreDefaults();

        auto* cfg = m_ctx->config();   // 接口指针:get 带缺省参,键缺失时取反默认值使断言失败
        QCOMPARE(cfg->get(QStringLiteral("ui/general/wheelNavigates"), true).toBool(), false);
        QCOMPARE(cfg->get(QStringLiteral("ui/general/wrapAround"), false).toBool(), true);
        QCOMPARE(cfg->get(QStringLiteral("ui/slideshow/intervalSec"), 0).toInt(), 5);
        QCOMPARE(cfg->get(QStringLiteral("ui/viewer/lockZoom"), false).toBool(), true);
        QCOMPARE(cfg->get(QStringLiteral("ui/viewer/lockPan"), false).toBool(), true);
        QCOMPARE(cfg->get(QStringLiteral("ui/viewer/upscaleSmall"), true).toBool(), false);
        QCOMPARE(cfg->get(QStringLiteral("ui/viewer/perImageView"), false).toBool(), true);
        QCOMPARE(cfg->get(QStringLiteral("ui/general/deleteMode")).toString(),
                 QStringLiteral("trash"));
        QCOMPARE(cfg->get(QStringLiteral("ui/general/confirmOverwrite"), false).toBool(), true);
        QCOMPARE(cfg->get(QStringLiteral("ui/general/restoreSession"), false).toBool(), true);
        // 片2:启动三选/文件夹/坞位置/棋盘格随恢复默认复位。
        QCOMPARE(cfg->get(QStringLiteral("ui/general/startupMode")).toString(),
                 QStringLiteral("restore"));
        QVERIFY(cfg->get(QStringLiteral("ui/general/startupFolder"),
                         QStringLiteral("residue")).toString().isEmpty());
        QCOMPARE(cfg->get(QStringLiteral("ui/thumbStripArea")).toString(),
                 QStringLiteral("bottom"));
        QCOMPARE(cfg->get(QStringLiteral("ui/appearance/checkerboard"), true).toBool(), false);
        QCOMPARE(cfg->get(QStringLiteral("ui/general/singleInstance"), false).toBool(), true);
        QCOMPARE(cfg->get(QStringLiteral("update/checkOnLaunch"), true).toBool(), false);
        QCOMPARE(cfg->get(QStringLiteral("ui/theme/followSystem"), true).toBool(), false);
        QCOMPARE(cfg->get(QStringLiteral("ui/theme/followMode"), false).toBool(), true);
        QCOMPARE(cfg->get(QStringLiteral("ui/appearance/fontScale"), 0).toInt(), 100);
        QCOMPARE(cfg->get(QStringLiteral("ui/appearance/statusBar"), false).toBool(), true);
        QCOMPARE(cfg->get(QStringLiteral("perf/decodeThreads"), 0).toInt(), 2);
        QCOMPARE(cfg->get(QStringLiteral("perf/rawFullDecode"), true).toBool(), false);
        QCOMPARE(cfg->get(QStringLiteral("ui/perf/prefetchNeighbors"), 0).toInt(), 1);

        QCOMPARE(zoomSpy.count(), 1);
        QCOMPARE(zoomSpy.at(0).at(0).toBool(), true);
        QCOMPARE(wheelSpy.count(), 1);
        QCOMPARE(wheelSpy.at(0).at(0).toBool(), false);   // 出厂默认:滚轮=缩放
        QCOMPARE(checkerSpy.count(), 1);
        QCOMPARE(checkerSpy.at(0).at(0).toBool(), false);
        QCOMPARE(fontSpy.count(), 1);
        QCOMPARE(fontSpy.at(0).at(0).toInt(), 100);
        QTest::qWait(300);   // 防抖静默期后不得补发(恢复默认已显式发过一次)
        QCOMPARE(fontSpy.count(), 1);

        // UI 同步抽查(config 与控件一致,防"看着没恢复"错觉)
        QVERIFY(dlg.findChild<QCheckBox*>(QStringLiteral("lockZoom"))->isChecked());
        QVERIFY(dlg.findChild<QCheckBox*>(QStringLiteral("lockPan"))->isEnabled());
        QCOMPARE(dlg.findChild<janus::ui::SegmentedControl*>(
                     QStringLiteral("wheelBehaviorSeg"))->currentIndex(), 1);   // 缩放
        QCOMPARE(dlg.findChild<QSlider*>(QStringLiteral("slideIntervalSec"))->value(), 5);
        QCOMPARE(dlg.findChild<janus::ui::SegmentedControl*>(
                     QStringLiteral("memPresetSeg"))->currentIndex(), 1);       // 平衡
        // 片2:启动回「恢复上次的图片」且文件夹行停用;坞位回底;棋盘格回关。
        QCOMPARE(dlg.findChild<QComboBox*>(QStringLiteral("startupMode"))
                     ->currentData().toString(),
                 QStringLiteral("restore"));
        QVERIFY(!dlg.findChild<QLineEdit*>(QStringLiteral("startupFolder"))
                     ->isEnabled());
        QCOMPARE(dlg.findChild<janus::ui::SegmentedControl*>(
                     QStringLiteral("thumbStripAreaSeg"))->currentIndex(), 0);
        QVERIFY(!dlg.findChild<QCheckBox*>(QStringLiteral("checkerboard"))
                    ->isChecked());
    }

    void binaryChoicesUseSegmentedControls() {
        // 片3b:四处二元选项走分段控件(设计 .sseg)。
        SettingsDialog dlg(m_ctx);
        for (const char* n : {"wheelBehaviorSeg", "deleteModeSeg",
                              "rawDecodeSeg", "safeSaveSeg"}) {
            auto* seg = dlg.findChild<janus::ui::SegmentedControl*>(QLatin1String(n));
            QVERIFY2(seg, n);
            QCOMPARE(seg->count(), 2);
        }
    }

    // 片1 磁贴富卡化:卡=格式条目(13 卡辖 15 扩展),计数按卡口径。
    void fileAssocTilesAndBulkOps() {
        m_cfg->set(QStringLiteral("ui/assoc/extensions"), QStringList{});
        SettingsDialog dlg(m_ctx);
        int entryTotal = 0, mainEntries = 0;
        for (const auto& g : janus::ui::fileassoc::formatCatalog()) {
            entryTotal += int(g.entries.size());
            if (g.main) mainEntries = int(g.entries.size());
        }
        const auto tiles = dlg.findChildren<QToolButton*>(
            QRegularExpression(QStringLiteral("^assoc_")));
        QCOMPARE(tiles.size(), entryTotal);   // 13 格式卡(辖 15 扩展)
        auto* count = dlg.findChild<QLabel*>(QStringLiteral("assocCount"));
        QVERIFY(count);
        dlg.findChild<QPushButton*>(QStringLiteral("assocSelectAll"))->click();
        QCOMPARE(count->text(), QStringLiteral("已选 %1 / %2 个格式族")
                                    .arg(entryTotal).arg(entryTotal));
        dlg.findChild<QPushButton*>(QStringLiteral("assocSelectNone"))->click();
        QCOMPARE(count->text(), QStringLiteral("已选 0 / %1 个格式族").arg(entryTotal));
        // F34 片2:「全选主格式」范围 = 目录主格式组,且为精确集——先全选
        // 再点,非主格式必须被清掉。片1 后按卡计数(主组 5 卡辖 6 扩展)。
        dlg.findChild<QPushButton*>(QStringLiteral("assocSelectAll"))->click();
        dlg.findChild<QPushButton*>(QStringLiteral("assocSelectCommon"))->click();
        const QStringList common = janus::ui::fileassoc::commonFormats();
        QCOMPARE(count->text(), QStringLiteral("已选 %1 / %2 个格式族")
                                    .arg(mainEntries).arg(entryTotal));
        for (auto* t : tiles) {
            // objectName 契约 = assoc_<首扩展>;条目不跨组,首扩展判归属。
            const QString ext =
                t->objectName().mid(QStringLiteral("assoc_").size());
            QCOMPARE(t->isChecked(), common.contains(ext));
        }
        // 注册/系统设置按钮存在(注册写 HKCU,单测不触发)。
        QVERIFY(dlg.findChild<QPushButton*>(QStringLiteral("assocRegister")));
        QVERIFY(dlg.findChild<QPushButton*>(
            QStringLiteral("assocOpenSystemDefaults")));
    }

    // 片1:族卡辖多扩展——旧存档只含族内部分扩展也应勾卡(升级兼容),
    // 卡的扩展集与目录条目一致。
    void assocFamilyTileCoversMultiExtensions() {
        m_cfg->set(QStringLiteral("ui/assoc/extensions"),
                   QStringList{QStringLiteral("jpeg"), QStringLiteral("tiff")});
        SettingsDialog dlg(m_ctx);
        auto* jpegTile = dlg.findChild<janus::ui::AssocFormatTile*>(
            QStringLiteral("assoc_jpg"));
        QVERIFY(jpegTile);
        QCOMPARE(jpegTile->formatName(), QStringLiteral("JPEG"));
        QCOMPARE(jpegTile->extensions(),
                 (QStringList{QStringLiteral("jpg"), QStringLiteral("jpeg")}));
        QVERIFY2(jpegTile->isChecked(), "存档含 jpeg → JPEG 族卡应选中");
        auto* tiffTile = dlg.findChild<janus::ui::AssocFormatTile*>(
            QStringLiteral("assoc_tif"));
        QVERIFY(tiffTile);
        QVERIFY2(tiffTile->isChecked(), "存档含 tiff → TIFF 族卡应选中");
        QVERIFY(!dlg.findChild<janus::ui::AssocFormatTile*>(
                        QStringLiteral("assoc_png"))->isChecked());
        // 文本口径:搜索/读屏读「名 + .扩展名串」。
        QVERIFY(jpegTile->text().contains(QStringLiteral(".jpeg")));
    }

    void fileAssocPageGroupsMatchCatalog() {
        // F34 片2:三分组(常用/现代/RAW),磁贴按 formatCatalog 归组,组头带
        // 组计数标签。片1 后卡=格式条目(objectName = assoc_<首扩展>)。
        SettingsDialog dlg(m_ctx);
        const auto& cat = janus::ui::fileassoc::formatCatalog();
        QCOMPARE(int(cat.size()), 3);
        int tileTotal = 0;
        for (const auto& g : cat) {
            auto* grp = dlg.findChild<QWidget*>(
                QStringLiteral("assocGroup_") + g.id);
            QVERIFY2(grp, qPrintable(g.id));
            const auto tiles = grp->findChildren<QToolButton*>(
                QRegularExpression(QStringLiteral("^assoc_")));
            QCOMPARE(tiles.size(), int(g.entries.size()));
            QSet<QString> got, want;
            for (auto* t : tiles)
                got.insert(t->objectName().mid(QStringLiteral("assoc_").size()));
            for (const auto& e : g.entries) want.insert(e.exts.first());
            QCOMPARE(got, want);
            tileTotal += tiles.size();
            QVERIFY2(grp->findChild<QLabel*>(
                         QStringLiteral("assocGroupCount_") + g.id),
                     qPrintable(g.id));
        }
        QCOMPARE(tileTotal, 13);   // 13 卡辖 15 扩展
    }

    void fileAssocSummaryRingTracksRegisteredState() {
        // F34 片2(复核修正 High):汇总环/组计数由注册表回读驱动(注册
        // 事实)——config 谎报、外部删除关联都不得进环;勾选只是草稿。
#ifndef Q_OS_WIN
        QSKIP("Windows 注册表专属");
#else
        const QString root =
            QStringLiteral("HKEY_CURRENT_USER\\Software\\JanusPicTestRing%1")
                .arg(QCoreApplication::applicationPid());
        AssocTestGuard guard{root};
        QSettings(root, QSettings::NativeFormat).clear();
        // 注册事实:jpg/png/heic(与生产同函数写入)。
        QVERIFY(janus::ui::fileassoc::registerFileAssociations(
            {QStringLiteral("jpg"), QStringLiteral("png"),
             QStringLiteral("heic")},
            janus::ui::fileassoc::allFormats(),
            QStringLiteral("C:\\App\\JanusPic.exe"), root));
        // config 故意背离(空)——环仍按注册表报 3。
        m_cfg->set(QStringLiteral("ui/assoc/extensions"), QStringList{});
        SettingsDialog dlg(m_ctx);
        dlg.setAssocRegistryRootForTest(root);   // 换根即回读重算
        auto* ring = dlg.findChild<janus::ui::AssocSummaryRing*>(
            QStringLiteral("assocSummaryRing"));
        QVERIFY(ring);
        QCOMPARE(ring->registeredCount(), 3);
        QCOMPARE(ring->totalCount(), 15);
        // 组计数 = 注册事实按目录分组:common 2(jpg/png)/ modern 1(heic)/ raw 0。
        const auto& cat = janus::ui::fileassoc::formatCatalog();
        const QList<int> expect{2, 1, 0};
        for (int i = 0; i < 3; ++i) {
            auto* lbl = dlg.findChild<QLabel*>(
                QStringLiteral("assocGroupCount_") + cat[size_t(i)].id);
            QVERIFY(lbl);
            QCOMPARE(lbl->text(),
                     QStringLiteral("已关联 %1 / %2 个扩展名")
                         .arg(expect[i]).arg(cat[size_t(i)].exts.size()));
        }
        // 勾选全部磁贴 → 「已选」变满(13 卡口径),环保持注册事实 3。
        dlg.findChild<QPushButton*>(QStringLiteral("assocSelectAll"))->click();
        QCOMPARE(dlg.findChild<QLabel*>(QStringLiteral("assocCount"))->text(),
                 QStringLiteral("已选 13 / 13 个格式族"));
        QCOMPARE(ring->registeredCount(), 3);
        // 外部删除关联(资源管理器/清理工具)→ 下次刷新(任一勾选变化)
        // 环回真,不再显示幽灵计数。
        QSettings(root, QSettings::NativeFormat).remove(QStringLiteral(
            "Classes/.heic/OpenWithProgids/JanusPic.Image"));
        dlg.findChild<QToolButton*>(QStringLiteral("assoc_jpg"))
            ->setChecked(false);   // 触发 refresh
        QCOMPARE(ring->registeredCount(), 2);
#endif
    }

    void fileAssocRingZeroWhenNeverRegistered() {
        // 复核修正:环由注册表回读驱动——config 残留 {jpg,png} 而注册表
        // 干净时,环必须报 0(config 谎报/推荐勾选不得显示成已关联)。
        m_cfg->set(QStringLiteral("ui/assoc/extensions"),
                   QStringList{QStringLiteral("jpg"), QStringLiteral("png")});
        const QString root =
            QStringLiteral("HKEY_CURRENT_USER\\Software\\JanusPicTestRing0%1")
                .arg(QCoreApplication::applicationPid());
        AssocTestGuard guard{root};
        QSettings(root, QSettings::NativeFormat).clear();
        SettingsDialog dlg(m_ctx);
        dlg.setAssocRegistryRootForTest(root);
        auto* ring = dlg.findChild<janus::ui::AssocSummaryRing*>(
            QStringLiteral("assocSummaryRing"));
        QVERIFY(ring);
        QCOMPARE(ring->registeredCount(), 0);
        QCOMPARE(ring->totalCount(), 15);
        // 勾选草稿仍由 config 驱动(二者职责分离);卡口径 2/13。
        QCOMPARE(dlg.findChild<QLabel*>(QStringLiteral("assocCount"))->text(),
                 QStringLiteral("已选 2 / 13 个格式族"));
    }

    void assocOnboardingBannerCountsPendingByProbe() {
        // F34 片3:横幅计数用「有效默认探测态」(非注册/勾选态)——已设默认
        // 后不得反复提示;全默认 → 横幅自动隐藏。
        SettingsDialog::resetAssocOnboardSessionForTest();
        m_cfg->remove(QStringLiteral("ui/assoc/onboardDismissed"));
        m_cfg->set(QStringLiteral("ui/assoc/extensions"), QStringList{});
        SettingsDialog dlg(m_ctx);
        dlg.setDefaultProbeForTest(
            [](const QString& e) { return e == QLatin1String("jpg"); });
        auto* banner = dlg.findChild<QFrame*>(
            QStringLiteral("assocOnboardBanner"));
        QVERIFY(banner);
        QVERIFY(!banner->isHidden());
        auto* text = banner->findChild<QLabel*>(
            QStringLiteral("assocOnboardText"));
        QVERIFY(text);
        // 确认轮修正(低):计数聚合到格式族口径——jpg 已默认但 jpeg 未默认,
        // JPEG 族仍在列 → 待接管族数 = 主组全部条目数(5)。
        int mainEntries = 0;
        for (const auto& g : janus::ui::fileassoc::formatCatalog())
            if (g.main) mainEntries = int(g.entries.size());
        QVERIFY2(text->text().contains(QString::number(mainEntries)),
                 qPrintable(text->text()));
        // 全部主格式已是本程序默认 → 横幅隐藏。
        dlg.setDefaultProbeForTest([](const QString&) { return true; });
        QVERIFY(banner->isHidden());
    }

    void assocOnboardingLaterHidesForSession() {
        // 「稍后」= 进程级会话态:本对话框隐藏,且同会话新开的设置窗也隐藏;
        // 不写持久键。
        SettingsDialog::resetAssocOnboardSessionForTest();
        m_cfg->remove(QStringLiteral("ui/assoc/onboardDismissed"));
        SettingsDialog dlg(m_ctx);
        dlg.setDefaultProbeForTest([](const QString&) { return false; });
        auto* banner = dlg.findChild<QFrame*>(
            QStringLiteral("assocOnboardBanner"));
        QVERIFY(banner);
        QVERIFY(!banner->isHidden());
        banner->findChild<QPushButton*>(
            QStringLiteral("assocOnboardLater"))->click();
        QVERIFY(banner->isHidden());
        QVERIFY(!m_cfg->get(QStringLiteral("ui/assoc/onboardDismissed"), false)
                     .toBool());
        SettingsDialog dlg2(m_ctx);
        dlg2.setDefaultProbeForTest([](const QString&) { return false; });
        auto* banner2 = dlg2.findChild<QFrame*>(
            QStringLiteral("assocOnboardBanner"));
        QVERIFY(banner2);
        QVERIFY(banner2->isHidden());
        SettingsDialog::resetAssocOnboardSessionForTest();   // 不污染后续用例
    }

    void assocOnboardingDismissForeverWritesConfig() {
        // 「不再提示」= 持久键 ui/assoc/onboardDismissed;跨会话(复位会话态
        // 后)仍隐藏。
        SettingsDialog::resetAssocOnboardSessionForTest();
        m_cfg->remove(QStringLiteral("ui/assoc/onboardDismissed"));
        SettingsDialog dlg(m_ctx);
        dlg.setDefaultProbeForTest([](const QString&) { return false; });
        auto* banner = dlg.findChild<QFrame*>(
            QStringLiteral("assocOnboardBanner"));
        QVERIFY(banner);
        QVERIFY(!banner->isHidden());
        banner->findChild<QPushButton*>(
            QStringLiteral("assocOnboardDismiss"))->click();
        QVERIFY(banner->isHidden());
        QVERIFY(m_cfg->get(QStringLiteral("ui/assoc/onboardDismissed"), false)
                    .toBool());
        SettingsDialog::resetAssocOnboardSessionForTest();
        SettingsDialog dlg2(m_ctx);
        dlg2.setDefaultProbeForTest([](const QString&) { return false; });
        QVERIFY(dlg2.findChild<QFrame*>(QStringLiteral("assocOnboardBanner"))
                    ->isHidden());
        m_cfg->remove(QStringLiteral("ui/assoc/onboardDismissed"));   // 清理
    }

    void assocBannerAcceptOpensHandoffWithPendingChips() {
        // 横幅「设为默认」→ 交接对话框:芯片集 = 勾选草稿 ∪ 待接管主格式;
        // 对话框零注册表副作用(确认才注册,取消无痕)。
        SettingsDialog::resetAssocOnboardSessionForTest();
        m_cfg->remove(QStringLiteral("ui/assoc/onboardDismissed"));
        m_cfg->set(QStringLiteral("ui/assoc/extensions"), QStringList{});
        SettingsDialog dlg(m_ctx);
        dlg.setDefaultProbeForTest([](const QString&) { return false; });
        // 勾选草稿:仅 heic(非主格式)→ 目标集 = heic + 6 主格式。
        dlg.findChild<QPushButton*>(QStringLiteral("assocSelectNone"))->click();
        dlg.findChild<QToolButton*>(QStringLiteral("assoc_heic"))
            ->setChecked(true);
        dlg.findChild<QFrame*>(QStringLiteral("assocOnboardBanner"))
            ->findChild<QPushButton*>(QStringLiteral("assocOnboardAccept"))
            ->click();
        auto* handoff = dlg.findChild<QDialog*>(
            QStringLiteral("assocHandoffDialog"));
        QVERIFY(handoff);
        QVERIFY(handoff->isVisible());
        const auto chips = handoff->findChildren<QFrame*>(
            QRegularExpression(QStringLiteral("^assocChip_")));
        QCOMPARE(chips.size(),
                 janus::ui::fileassoc::commonFormats().size() + 1);
        QVERIFY(handoff->findChild<QFrame*>(QStringLiteral("assocChip_heic")));
        QVERIFY(handoff->findChild<QFrame*>(QStringLiteral("assocChip_jpg")));
        // 取消:对话框关闭,config 未动。
        handoff->findChild<QPushButton*>(
            QStringLiteral("assocHandoffCancel"))->click();
        QVERIFY(!handoff->isVisible());
        QCOMPARE(m_cfg->get(QStringLiteral("ui/assoc/extensions"),
                            QStringList{}).toStringList(),
                 QStringList{});
    }

    void assocStaleBannerEmptyTargetMustNotUnregister() {
        // 片3 复核修正 H1:横幅过期(系统侧已全部设默认)+ 磁贴全不选时,
        // 「设为默认」的目标集为空——旧实现会打开零芯片交接框,确认后以
        // 空集注册 = 反向注销全部关联。修正:空目标终止交接并立即刷新横幅;
        // 确认层同样拒空。已注册项必须原封不动。
#ifndef Q_OS_WIN
        QSKIP("Windows 注册表专属");
#else
        const QString root =
            QStringLiteral("HKEY_CURRENT_USER\\Software\\JanusPicTestStale%1")
                .arg(QCoreApplication::applicationPid());
        AssocTestGuard guard{root};
        QSettings(root, QSettings::NativeFormat).clear();
        QVERIFY(janus::ui::fileassoc::registerFileAssociations(
            {QStringLiteral("jpg")}, janus::ui::fileassoc::allFormats(),
            QStringLiteral("C:\\App\\JanusPic.exe"), root));
        SettingsDialog::resetAssocOnboardSessionForTest();
        m_cfg->remove(QStringLiteral("ui/assoc/onboardDismissed"));
        SettingsDialog dlg(m_ctx);
        dlg.setAssocRegistryRootForTest(root);
        // 可变探测:构造「横幅可见时探测态已翻转」的过期窗口。
        auto allDefault = std::make_shared<bool>(false);
        dlg.setDefaultProbeForTest(
            [allDefault](const QString&) { return *allDefault; });
        auto* banner = dlg.findChild<QFrame*>(
            QStringLiteral("assocOnboardBanner"));
        QVERIFY(banner);
        QVERIFY(!banner->isHidden());
        dlg.findChild<QPushButton*>(QStringLiteral("assocSelectNone"))->click();
        *allDefault = true;   // 用户已在系统设置全部接管,横幅未刷新
        banner->findChild<QPushButton*>(
            QStringLiteral("assocOnboardAccept"))->click();
        // 不弹交接框;横幅借势刷新隐藏。
        auto* handoff = dlg.findChild<QDialog*>(
            QStringLiteral("assocHandoffDialog"));
        QVERIFY(!handoff || !handoff->isVisible());
        QVERIFY(banner->isHidden());
        // 已注册项原封不动(未发生空集注册)。
        QSettings sw(root, QSettings::NativeFormat);
        QVERIFY(sw.contains(
            QStringLiteral("Classes/.jpg/OpenWithProgids/JanusPic.Image")));
        QVERIFY(sw.contains(
            QStringLiteral("JanusPic/Capabilities/FileAssociations/.jpg")));
        auto* ring = dlg.findChild<janus::ui::AssocSummaryRing*>(
            QStringLiteral("assocSummaryRing"));
        QCOMPARE(ring->registeredCount(), 1);
#endif
    }

    void assocBannerRefreshesOnActivationChange() {
        // 片3 复核修正 H1(补):从系统设置返回(窗口激活变化)即重探测,
        // 过期横幅自愈,环同步回读。
        SettingsDialog::resetAssocOnboardSessionForTest();
        m_cfg->remove(QStringLiteral("ui/assoc/onboardDismissed"));
        SettingsDialog dlg(m_ctx);
        auto allDefault = std::make_shared<bool>(false);
        dlg.setDefaultProbeForTest(
            [allDefault](const QString&) { return *allDefault; });
        auto* banner = dlg.findChild<QFrame*>(
            QStringLiteral("assocOnboardBanner"));
        QVERIFY(banner);
        QVERIFY(!banner->isHidden());
        *allDefault = true;   // 系统侧已全部接管
        QEvent ev(QEvent::ActivationChange);
        QApplication::sendEvent(&dlg, &ev);
        QVERIFY(banner->isHidden());
    }

    void assocSummaryRingClampsAndPaints() {
        // 环控件契约:非法入参夹取不崩;尺寸按字高派生非零;离屏渲染冒烟。
        janus::ui::AssocSummaryRing ring;
        ring.setSummary(-3, -1);
        QCOMPARE(ring.registeredCount(), 0);
        QCOMPARE(ring.totalCount(), 0);
        ring.setSummary(99, 15);   // 超上限夹到 total
        QCOMPARE(ring.registeredCount(), 15);
        QCOMPARE(ring.totalCount(), 15);
        ring.setSummary(3, 15);
        QVERIFY(ring.sizeHint().width() > 0);
        QVERIFY(ring.sizeHint().height() > 0);
        ring.resize(ring.sizeHint());
        QImage img(ring.size(), QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        ring.render(&img);
        QVERIFY(!img.isNull());
    }

    void fileAssocRegisterWritesSystemCapabilities() {
        // Windows「默认应用」列表只枚举 RegisteredApplications+Capabilities;
        // 只写 OpenWithProgids 时系统设置里看不到本程序(用户实报)。
        // 注入隔离注册表根,断言注册全貌与取消勾选后的移除。
#ifndef Q_OS_WIN
        QSKIP("Windows 注册表专属");
#else
        const QString root =
            QStringLiteral("HKEY_CURRENT_USER\\Software\\JanusPicTestAssoc%1")
                .arg(QCoreApplication::applicationPid());
        AssocTestGuard guard{root};   // 失败中途退出也清理
        QSettings(root, QSettings::NativeFormat).clear();   // 清上次残留
        const QString exe = QStringLiteral("C:\\App\\JanusPic.exe");
        const QStringList all{QStringLiteral("jpg"), QStringLiteral("png"),
                              QStringLiteral("gif")};
        QVERIFY(janus::ui::fileassoc::registerFileAssociations(
            {QStringLiteral("jpg"), QStringLiteral("png")}, all, exe, root));

        QSettings sw(root, QSettings::NativeFormat);
        // ProgId + 「打开方式」候选(原有语义保持)
        QCOMPARE(
            sw.value(QStringLiteral("Classes/JanusPic.Image/shell/open/command/."))
                .toString(),
            QStringLiteral("\"C:\\App\\JanusPic.exe\" \"%1\""));
        // 类型图标 = exe 第二图标组(扁平版文件类型图标,设计稿 B1-03),与安装器
        // 一致;应用自身图标(ApplicationIcon,系统「默认应用」列表用)是第一组。
        QCOMPARE(sw.value(QStringLiteral("Classes/JanusPic.Image/DefaultIcon/."))
                     .toString(),
                 QStringLiteral("\"C:\\App\\JanusPic.exe\",1"));
        QCOMPARE(sw.value(QStringLiteral("JanusPic/Capabilities/ApplicationIcon"))
                     .toString(),
                 QStringLiteral("\"C:\\App\\JanusPic.exe\",0"));
        QVERIFY(sw.contains(
            QStringLiteral("Classes/.jpg/OpenWithProgids/JanusPic.Image")));
        QVERIFY(!sw.contains(
            QStringLiteral("Classes/.gif/OpenWithProgids/JanusPic.Image")));
        // 系统「默认应用」入口:能力清单 + 注册指针(相对路径随注入根派生)
        QCOMPARE(sw.value(QStringLiteral("RegisteredApplications/JanusPic"))
                     .toString(),
                 root.mid(root.indexOf(QLatin1Char('\\')) + 1)
                     + QStringLiteral("\\JanusPic\\Capabilities"));
        QCOMPARE(
            sw.value(QStringLiteral("JanusPic/Capabilities/ApplicationName"))
                .toString(),
            QStringLiteral("JanusPic"));
        QVERIFY(!sw.value(QStringLiteral(
                              "JanusPic/Capabilities/ApplicationDescription"))
                     .toString().isEmpty());
        QCOMPARE(
            sw.value(QStringLiteral("JanusPic/Capabilities/FileAssociations/.jpg"))
                .toString(),
            QStringLiteral("JanusPic.Image"));
        QVERIFY(!sw.contains(QStringLiteral(
            "JanusPic/Capabilities/FileAssociations/.gif")));

        // 取消勾选 png 后再注册 → 两处条目同步移除
        QVERIFY(janus::ui::fileassoc::registerFileAssociations(
            {QStringLiteral("jpg")}, all, exe, root));
        sw.sync();
        QVERIFY(!sw.contains(QStringLiteral(
            "JanusPic/Capabilities/FileAssociations/.png")));
        QVERIFY(!sw.contains(
            QStringLiteral("Classes/.png/OpenWithProgids/JanusPic.Image")));
        QVERIFY(sw.contains(QStringLiteral(
            "JanusPic/Capabilities/FileAssociations/.jpg")));
        // 清理由 guard 析构承担(断言失败路径同样生效)
#endif
    }

    void defaultAppsUriPicksByBuild() {
        // 官方支持矩阵:21H2 22000.1817+/22H2 22621.1555+/23H2 及以后
        // (Codex 复核三轮低1:UBR 从 HKLM 读,按矩阵精确判定)。
        const QString plain = QStringLiteral("ms-settings:defaultapps");
        const QString deep = QStringLiteral(
            "ms-settings:defaultapps?registeredAppUser=JanusPic");
        QCOMPARE(SettingsDialog::defaultAppsUri(19045, 99999), plain);  // Win10
        QCOMPARE(SettingsDialog::defaultAppsUri(22000, 1816), plain);   // 21H2 未更
        QCOMPARE(SettingsDialog::defaultAppsUri(22000, 1817), deep);    // 21H2 已更
        QCOMPARE(SettingsDialog::defaultAppsUri(22621, 1554), plain);   // 22H2 未更
        QCOMPARE(SettingsDialog::defaultAppsUri(22621, 1555), deep);    // 22H2 已更
        QCOMPARE(SettingsDialog::defaultAppsUri(22631, 0), deep);       // 23H2
        QCOMPARE(SettingsDialog::defaultAppsUri(26100, 0), deep);       // 24H2
    }

    void fileAssocButtonsDriveRegistryAndDeepLink() {
        // Codex 复核中2:走真实按钮流程(非直调辅助函数),防"按钮忘了
        // 注册/漏持久化/深链错拼"这类回归。注册表根注入隔离键,
        // ms-settings 深链用 setUrlHandler 拦截,不真开系统设置。
#ifndef Q_OS_WIN
        QSKIP("Windows 注册表专属");
#else
        const QString root =
            QStringLiteral("HKEY_CURRENT_USER\\Software\\JanusPicTestAssocUi%1")
                .arg(QCoreApplication::applicationPid());
        AssocTestGuard guard{root};   // 失败中途退出也解除 handler+清键
        QSettings(root, QSettings::NativeFormat).clear();
        m_cfg->set(QStringLiteral("ui/assoc/extensions"), QStringList{});
        SettingsDialog dlg(m_ctx);
        dlg.setAssocRegistryRootForTest(root);
        m_msSettingsUrls.clear();
        QDesktopServices::setUrlHandler(
            QStringLiteral("ms-settings"), this, "captureMsSettings");
        guard.handler = true;

        // 只勾 JPEG 族卡 → 注册按钮:片1 后族卡展开整族(jpg+jpeg)注册,
        // 注册表+config 持久化+成功文案按扩展数。
        dlg.findChild<QPushButton*>(QStringLiteral("assocSelectNone"))->click();
        dlg.findChild<QToolButton*>(QStringLiteral("assoc_jpg"))->setChecked(true);
        dlg.findChild<QPushButton*>(QStringLiteral("assocRegister"))->click();
        QSettings sw(root, QSettings::NativeFormat);
        QVERIFY(sw.contains(
            QStringLiteral("Classes/.jpg/OpenWithProgids/JanusPic.Image")));
        QVERIFY(sw.contains(   // 族内 jpeg 一并注册
            QStringLiteral("Classes/.jpeg/OpenWithProgids/JanusPic.Image")));
        QCOMPARE(
            sw.value(QStringLiteral("JanusPic/Capabilities/FileAssociations/.jpg"))
                .toString(),
            QStringLiteral("JanusPic.Image"));
        QCOMPARE(m_cfg->get(QStringLiteral("ui/assoc/extensions"), QStringList{})
                     .toStringList(),
                 (QStringList{QStringLiteral("jpg"), QStringLiteral("jpeg")}));
        auto* note = dlg.findChild<QLabel*>(QStringLiteral("assocNote"));
        QVERIFY(note);
        QVERIFY(note->text().contains(QStringLiteral("已注册 2 个扩展名类型")));
        // F34 片2:注册成功 → 汇总环同步注册态(扩展粒度:jpg+jpeg)。
        auto* ring = dlg.findChild<janus::ui::AssocSummaryRing*>(
            QStringLiteral("assocSummaryRing"));
        QVERIFY(ring);
        QCOMPARE(ring->registeredCount(), 2);

        // 补勾 png → 设为默认:F34 片3 改走交接对话框(列芯片,确认才
        // 注册+深链;点击本身零副作用)。
        dlg.findChild<QToolButton*>(QStringLiteral("assoc_png"))->setChecked(true);
        QSignalSpy toastSpy(&dlg, &SettingsDialog::statusToastRequested);
        dlg.findChild<QPushButton*>(
               QStringLiteral("assocOpenSystemDefaults"))->click();
        auto* handoff = dlg.findChild<QDialog*>(
            QStringLiteral("assocHandoffDialog"));
        QVERIFY(handoff);
        QVERIFY(handoff->isVisible());
        QCOMPARE(m_msSettingsUrls.size(), 0);   // 确认前不深链
        const auto chips = handoff->findChildren<QFrame*>(
            QRegularExpression(QStringLiteral("^assocChip_")));
        QCOMPARE(chips.size(), 3);   // jpg + jpeg + png(族展开后扩展粒度)
        handoff->findChild<QPushButton*>(
            QStringLiteral("assocHandoffConfirm"))->click();
        QVERIFY(!handoff->isVisible());
        QCOMPARE(toastSpy.count(), 1);   // 成功交接 → 状态栏 toast 信号
        QCOMPARE(m_msSettingsUrls.size(), 1);
        const int ubr =
            QSettings(QStringLiteral("HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft"
                                     "\\Windows NT\\CurrentVersion"),
                      QSettings::NativeFormat)
                .value(QStringLiteral("UBR"), 0).toInt();
        QCOMPARE(m_msSettingsUrls.first().toString(),
                 SettingsDialog::defaultAppsUri(
                     QOperatingSystemVersion::current().microVersion(), ubr));
        sw.sync();
        QVERIFY(sw.contains(
            QStringLiteral("JanusPic/Capabilities/FileAssociations/.png")));
        QCOMPARE(m_cfg->get(QStringLiteral("ui/assoc/extensions"), QStringList{})
                     .toStringList(),
                 (QStringList{QStringLiteral("jpg"), QStringLiteral("jpeg"),
                              QStringLiteral("png")}));
        // 成功文案按本次数量刷新(不残留旧数量文案)
        QVERIFY(note->text().contains(QStringLiteral("已注册 3 个扩展名类型")));
        QCOMPARE(ring->registeredCount(), 3);   // 环随第二次注册再同步

        // 全不选 → 设为默认被拦:不弹交接对话框、不深链、不注册,提示先勾选
        dlg.findChild<QPushButton*>(QStringLiteral("assocSelectNone"))->click();
        dlg.findChild<QPushButton*>(
               QStringLiteral("assocOpenSystemDefaults"))->click();
        QVERIFY(!handoff->isVisible());         // 空集不弹交接
        QCOMPARE(m_msSettingsUrls.size(), 1);   // 未新增
        QVERIFY(note->text().contains(QStringLiteral("请先勾选")));
        sw.sync();
        QVERIFY(sw.contains(QStringLiteral(   // 未执行空集注册(jpg 还在)
            "JanusPic/Capabilities/FileAssociations/.jpg")));
        // handler 解除与键清理由 guard 析构承担
#endif
    }

    void assocBannerHandoffRegistersUnionSet() {
        // F34 片3 全流程(Win):横幅「设为默认」→ 确认 → 注册集 = 勾选草稿
        // ∪ 待接管主格式;磁贴与 config 同步为该集,深链发出。
#ifndef Q_OS_WIN
        QSKIP("Windows 注册表专属");
#else
        const QString root =
            QStringLiteral("HKEY_CURRENT_USER\\Software\\JanusPicTestAssocBn%1")
                .arg(QCoreApplication::applicationPid());
        AssocTestGuard guard{root};
        QSettings(root, QSettings::NativeFormat).clear();
        SettingsDialog::resetAssocOnboardSessionForTest();
        m_cfg->remove(QStringLiteral("ui/assoc/onboardDismissed"));
        m_cfg->set(QStringLiteral("ui/assoc/extensions"), QStringList{});
        SettingsDialog dlg(m_ctx);
        dlg.setAssocRegistryRootForTest(root);
        dlg.setDefaultProbeForTest([](const QString&) { return false; });
        m_msSettingsUrls.clear();
        QDesktopServices::setUrlHandler(
            QStringLiteral("ms-settings"), this, "captureMsSettings");
        guard.handler = true;

        dlg.findChild<QPushButton*>(QStringLiteral("assocSelectNone"))->click();
        dlg.findChild<QToolButton*>(QStringLiteral("assoc_heic"))
            ->setChecked(true);
        dlg.findChild<QFrame*>(QStringLiteral("assocOnboardBanner"))
            ->findChild<QPushButton*>(QStringLiteral("assocOnboardAccept"))
            ->click();
        auto* handoff = dlg.findChild<QDialog*>(
            QStringLiteral("assocHandoffDialog"));
        QVERIFY(handoff);
        handoff->findChild<QPushButton*>(
            QStringLiteral("assocHandoffConfirm"))->click();

        // 注册表:heic + 全部主格式(含 bmp)在案。
        QSettings sw(root, QSettings::NativeFormat);
        QVERIFY(sw.contains(QStringLiteral(
            "JanusPic/Capabilities/FileAssociations/.heic")));
        for (const QString& e : janus::ui::fileassoc::commonFormats())
            QVERIFY2(sw.contains(
                         QStringLiteral(
                             "JanusPic/Capabilities/FileAssociations/.%1")
                             .arg(e)),
                     qPrintable(e));
        // config 与磁贴同步为并集(7 项);未涉及格式保持未勾。
        const QStringList saved =
            m_cfg->get(QStringLiteral("ui/assoc/extensions"), QStringList{})
                .toStringList();
        QCOMPARE(saved.size(),
                 janus::ui::fileassoc::commonFormats().size() + 1);
        QVERIFY(dlg.findChild<QToolButton*>(QStringLiteral("assoc_bmp"))
                    ->isChecked());
        QVERIFY(dlg.findChild<QToolButton*>(QStringLiteral("assoc_heic"))
                    ->isChecked());
        QVERIFY(!dlg.findChild<QToolButton*>(QStringLiteral("assoc_arw"))
                     ->isChecked());
        QCOMPARE(m_msSettingsUrls.size(), 1);
#endif
    }

    void assocBannerHandoffClosesFamilies() {
        // 复核修正(中1):横幅待接管集按扩展名粒度,族内一真一假默认态
        // (.jpeg 已默认、.jpg 未默认)只点名 jpg——注册器是精确集语义,
        // 不闭包会把 .jpeg 既有关联拆掉。交接入口统一族闭包后,芯片/注册/
        // config 都含 jpeg。
#ifndef Q_OS_WIN
        QSKIP("Windows 注册表专属");
#else
        const QString root =
            QStringLiteral("HKEY_CURRENT_USER\\Software\\JanusPicTestClose%1")
                .arg(QCoreApplication::applicationPid());
        AssocTestGuard guard{root};
        QSettings(root, QSettings::NativeFormat).clear();
        // 既有事实:jpeg 已注册(此前用户注册过整族的一半也同理)。
        QVERIFY(janus::ui::fileassoc::registerFileAssociations(
            {QStringLiteral("jpeg")}, janus::ui::fileassoc::allFormats(),
            QStringLiteral("C:\\App\\JanusPic.exe"), root));
        SettingsDialog::resetAssocOnboardSessionForTest();
        m_cfg->remove(QStringLiteral("ui/assoc/onboardDismissed"));
        m_cfg->set(QStringLiteral("ui/assoc/extensions"), QStringList{});
        SettingsDialog dlg(m_ctx);
        dlg.setAssocRegistryRootForTest(root);
        dlg.setDefaultProbeForTest(
            [](const QString& e) { return e == QLatin1String("jpeg"); });
        m_msSettingsUrls.clear();
        QDesktopServices::setUrlHandler(
            QStringLiteral("ms-settings"), this, "captureMsSettings");
        guard.handler = true;

        dlg.findChild<QPushButton*>(QStringLiteral("assocSelectNone"))->click();
        dlg.findChild<QFrame*>(QStringLiteral("assocOnboardBanner"))
            ->findChild<QPushButton*>(QStringLiteral("assocOnboardAccept"))
            ->click();
        auto* handoff = dlg.findChild<QDialog*>(
            QStringLiteral("assocHandoffDialog"));
        QVERIFY(handoff);
        // 芯片集已闭包:jpg 待接管 → jpeg 一并入列。
        QVERIFY(handoff->findChild<QFrame*>(QStringLiteral("assocChip_jpg")));
        QVERIFY(handoff->findChild<QFrame*>(QStringLiteral("assocChip_jpeg")));
        handoff->findChild<QPushButton*>(
            QStringLiteral("assocHandoffConfirm"))->click();
        QSettings sw(root, QSettings::NativeFormat);
        sw.sync();
        // .jpeg 既有关联未被精确集语义拆掉;config 同为闭包集。
        QVERIFY(sw.contains(
            QStringLiteral("Classes/.jpeg/OpenWithProgids/JanusPic.Image")));
        QVERIFY(sw.contains(
            QStringLiteral("Classes/.jpg/OpenWithProgids/JanusPic.Image")));
        const QStringList saved =
            m_cfg->get(QStringLiteral("ui/assoc/extensions"), QStringList{})
                .toStringList();
        QVERIFY(saved.contains(QStringLiteral("jpeg")));
        QVERIFY(saved.contains(QStringLiteral("jpg")));
#endif
    }

    void fileAssocUnregisterButtonClearsRegistryAndRing() {
        // F34 片4:「注销所有关联」与注册对称——清 ProgId/能力清单/注册
        // 指针/逐扩展候选,config 草稿清空,环归零,成功文案。
#ifndef Q_OS_WIN
        QSKIP("Windows 注册表专属");
#else
        const QString root =
            QStringLiteral("HKEY_CURRENT_USER\\Software\\JanusPicTestUnreg%1")
                .arg(QCoreApplication::applicationPid());
        AssocTestGuard guard{root};
        QSettings(root, QSettings::NativeFormat).clear();
        QVERIFY(janus::ui::fileassoc::registerFileAssociations(
            {QStringLiteral("jpg"), QStringLiteral("png")},
            janus::ui::fileassoc::allFormats(),
            QStringLiteral("C:\\App\\JanusPic.exe"), root));
        m_cfg->set(QStringLiteral("ui/assoc/extensions"),
                   QStringList{QStringLiteral("jpg"), QStringLiteral("png")});
        SettingsDialog dlg(m_ctx);
        dlg.setAssocRegistryRootForTest(root);
        auto* ring = dlg.findChild<janus::ui::AssocSummaryRing*>(
            QStringLiteral("assocSummaryRing"));
        QVERIFY(ring);
        QCOMPARE(ring->registeredCount(), 2);

        dlg.findChild<QPushButton*>(
               QStringLiteral("assocUnregisterAll"))->click();
        QSettings sw(root, QSettings::NativeFormat);
        sw.sync();
        QVERIFY(!sw.contains(QStringLiteral("Classes/JanusPic.Image/.")));
        QVERIFY(!sw.contains(
            QStringLiteral("JanusPic/Capabilities/ApplicationName")));
        QVERIFY(!sw.contains(
            QStringLiteral("RegisteredApplications/JanusPic")));
        QVERIFY(!sw.contains(
            QStringLiteral("Classes/.jpg/OpenWithProgids/JanusPic.Image")));
        QVERIFY(!sw.contains(
            QStringLiteral("Classes/.png/OpenWithProgids/JanusPic.Image")));
        QCOMPARE(m_cfg->get(QStringLiteral("ui/assoc/extensions"),
                            QStringList{QStringLiteral("x")}).toStringList(),
                 QStringList{});
        QCOMPARE(ring->registeredCount(), 0);
        auto* note = dlg.findChild<QLabel*>(QStringLiteral("assocNote"));
        QVERIFY(note);
        QVERIFY2(note->text().contains(QStringLiteral("已注销")),
                 qPrintable(note->text()));
        // 确认轮修正(低):磁贴勾选草稿一并清空——不残留「已选 N」误导,
        // 也不给一键原样重注册留口。
        const auto tiles = dlg.findChildren<QToolButton*>(
            QRegularExpression(QStringLiteral("^assoc_")));
        for (auto* t : tiles)
            QVERIFY2(!t->isChecked(), qPrintable(t->objectName()));
        QCOMPARE(dlg.findChild<QLabel*>(QStringLiteral("assocCount"))->text(),
                 QStringLiteral("已选 0 / 13 个格式族"));
#endif
    }

    void showPageSelectsNamedPage() {
        // F34 片4:按导航标题定页(帮助菜单「设为默认看图器…」直达
        // 文件关联页);未知标题不动作不崩。
        SettingsDialog dlg(m_ctx);
        auto* stack = dlg.findChild<QStackedWidget*>();
        QVERIFY(stack);
        dlg.showPage(QStringLiteral("文件关联"));
        QVERIFY(stack->currentWidget()->findChild<QWidget*>(
            QStringLiteral("fileAssocPage")));
        QWidget* cur = stack->currentWidget();
        dlg.showPage(QStringLiteral("不存在的页"));
        QCOMPARE(stack->currentWidget(), cur);
    }

    void fileAssocButtonsSurfaceRegistryFailure() {
        // Codex 复核二轮低3:失败分支——注册写不进时按钮须显示失败文案、
        // 不写 config、不深链。非提权进程写 HKLM 必败,以此构造真实失败;
        // 若测试被提权运行则该分支不可测,跳过(guard 兜底清理)。
#ifndef Q_OS_WIN
        QSKIP("Windows 注册表专属");
#else
        const QString root =
            QStringLiteral("HKEY_LOCAL_MACHINE\\SOFTWARE\\JanusPicTestDeny%1")
                .arg(QCoreApplication::applicationPid());
        AssocTestGuard guard{root};
        // 独立探针(Codex 复核三轮中2):先判根是否可写——提权环境跳过;
        // 确认拒写后,后续任何非失败结果都是真回归,不得再跳过。
        {
            QSettings probe(root, QSettings::NativeFormat);
            probe.setValue(QStringLiteral("probe"), 1);
            probe.sync();
            if (probe.status() == QSettings::NoError)
                QSKIP("提权运行:HKLM 可写,失败分支在此环境不可测");
        }
        m_cfg->set(QStringLiteral("ui/assoc/extensions"),
                   QStringList{QStringLiteral("jpg")});
        SettingsDialog dlg(m_ctx);
        dlg.setAssocRegistryRootForTest(root);
        m_msSettingsUrls.clear();
        QDesktopServices::setUrlHandler(
            QStringLiteral("ms-settings"), this, "captureMsSettings");
        guard.handler = true;

        dlg.findChild<QPushButton*>(QStringLiteral("assocSelectNone"))->click();
        dlg.findChild<QToolButton*>(QStringLiteral("assoc_png"))->setChecked(true);
        dlg.findChild<QPushButton*>(QStringLiteral("assocRegister"))->click();
        auto* note = dlg.findChild<QLabel*>(QStringLiteral("assocNote"));
        QVERIFY(note);
        // 探针已证根不可写:此处非失败文案即真回归,硬断言不跳过
        QVERIFY2(note->text().contains(QStringLiteral("注册失败")),
                 qPrintable(note->text()));
        // 失败不得覆盖既有 config
        QCOMPARE(m_cfg->get(QStringLiteral("ui/assoc/extensions"), QStringList{})
                     .toStringList(),
                 QStringList{QStringLiteral("jpg")});
        // 复核修正:环按注册表回读——config 虽有 {jpg},拒写根下无注册
        // 事实,环报 0(config 快照不得伪装成已关联)。
        auto* ring = dlg.findChild<janus::ui::AssocSummaryRing*>(
            QStringLiteral("assocSummaryRing"));
        QVERIFY(ring);
        QCOMPARE(ring->registeredCount(), 0);

        // 设为默认同样拦截:交接对话框确认后注册失败 → 失败文案、不深链、
        // 不写 config(F34 片3:确认动作在对话框 accepted 后执行)。
        dlg.findChild<QPushButton*>(
               QStringLiteral("assocOpenSystemDefaults"))->click();
        auto* handoff = dlg.findChild<QDialog*>(
            QStringLiteral("assocHandoffDialog"));
        QVERIFY(handoff);
        QVERIFY(handoff->isVisible());
        handoff->findChild<QPushButton*>(
            QStringLiteral("assocHandoffConfirm"))->click();
        QVERIFY(m_msSettingsUrls.isEmpty());
        QVERIFY(note->text().contains(QStringLiteral("注册失败")));
        QCOMPARE(m_cfg->get(QStringLiteral("ui/assoc/extensions"), QStringList{})
                     .toStringList(),
                 QStringList{QStringLiteral("jpg")});
#endif
    }

    // ---- 设计对齐片1:壳(页序/导航/底栏/自适应尺寸,JanusPic 设置.html) ----

    void pageOrderMatchesDesignWithoutKeys() {
        SettingsDialog dlg(m_ctx);
        auto* nav = dlg.findChild<QListWidget*>(QStringLiteral("settingsNav"));
        QVERIFY(nav);
        QVERIFY(nav->property("janusNavRail").toBool());   // 走导航纵栏 QSS
        QStringList titles;
        for (int i = 0; i < nav->count(); ++i) titles << nav->item(i)->text();
        const QStringList expect{
            QStringLiteral("常规"), QStringLiteral("托盘与后台"),   // F14 片4
            QStringLiteral("鼠标手势"),                             // F35 片4
            QStringLiteral("外观与主题"),
            QStringLiteral("文件关联"), QStringLiteral("性能与缓存"),
            QStringLiteral("打印")};
        QCOMPARE(titles, expect);
        QVERIFY(!nav->item(0)->icon().isNull());   // 条目带 icons.js 同源图标
        // 栈页与导航同序:常规页在 0、打印页在末(页可被滚动区包裹)。
        auto* stack = dlg.findChild<QStackedWidget*>();
        QVERIFY(stack);
        auto* general = dlg.findChild<QWidget*>(QStringLiteral("generalPage"));
        auto* print   = dlg.findChild<QWidget*>(QStringLiteral("printPage"));
        QVERIFY(general); QVERIFY(print);
        QVERIFY(stack->widget(0) == general
                || stack->widget(0)->isAncestorOf(general));
        QWidget* last = stack->widget(stack->count() - 1);
        QVERIFY(last == print || last->isAncestorOf(print));
    }

    void pageOrderPutsKeysBeforePrint() {
        janus::plugin::Command c;
        c.id = QStringLiteral("com.janus.keybindings.manager");
        c.title = QStringLiteral("快捷键管理器");
        c.trigger = [] {};
        m_ctx->commands()->registerCommand(c);
        SettingsDialog dlg(m_ctx);
        auto* nav = dlg.findChild<QListWidget*>(QStringLiteral("settingsNav"));
        QVERIFY(nav);
        QCOMPARE(nav->count(), 8);   // F14 +托盘;F35 +手势
        QCOMPARE(nav->item(6)->text(), QStringLiteral("快捷键"));
        QCOMPARE(nav->item(7)->text(), QStringLiteral("打印"));
    }

    void footerChromeMatchesDesign() {
        SettingsDialog dlg(m_ctx);
        QVERIFY(dlg.findChild<QFrame*>(QStringLiteral("settingsFoot")));
        auto* restore =
            dlg.findChild<QPushButton*>(QStringLiteral("btnRestoreDefaults"));
        QVERIFY(restore);
        QVERIFY(restore->property("janusGhostBtn").toBool());   // 幽灵形态
        auto* close =
            dlg.findChild<QPushButton*>(QStringLiteral("settingsCloseBtn"));
        QVERIFY(close);
        QVERIFY(close->isDefault());   // 即时生效模型:单一主按钮「关闭」
        QSignalSpy accepted(&dlg, &QDialog::accepted);
        close->click();
        QCOMPARE(accepted.count(), 1);
    }

    void windowAndNavSizesDeriveFromFont() {
        SettingsDialog dlg(m_ctx);
        const int fh = dlg.fontMetrics().height();
        auto* nav = dlg.findChild<QListWidget*>(QStringLiteral("settingsNav"));
        QVERIFY(nav);
        // 导航宽由字高派生(设计 212px @ fm≈18),极小字号有下限。
        QCOMPARE(nav->minimumWidth(), qMax(160, qRound(fh * 11.8)));
        // 窗口初始尺寸不超屏幕可用区(设计 min(940,100vw-150) 语义)且明显
        // 宽于旧 720 写死值的字高比例下限。
        if (auto* scr = QGuiApplication::primaryScreen()) {
            QVERIFY(dlg.width() <= scr->availableGeometry().width());
            QVERIFY(dlg.height() <= scr->availableGeometry().height());
        }
        QVERIFY(dlg.width() >= fh * 30);
    }

    // ---- 片1 Codex 复核修正:导航图标随强调族/字号缩放 ----

    void navIconSizeFollowsFontChange() {
        // 复核修正(中2):字号变化重渲图标时,QListWidget 的 iconSize 必须
        // 同步,否则视图按旧装饰尺寸把新位图缩回去。
        SettingsDialog dlg(m_ctx);
        auto* nav = dlg.findChild<QListWidget*>(QStringLiteral("settingsNav"));
        QVERIFY(nav);
        const int px0 = nav->iconSize().width();
        QCOMPARE(px0, qMax(14, dlg.fontMetrics().height()));
        QFont f = dlg.font();
        f.setPointSizeF(f.pointSizeF() * 1.8);
        dlg.setFont(f);   // FontChange → retint + iconSize 同步
        QVERIFY(nav->iconSize().width() > px0);
        QCOMPARE(nav->iconSize().width(), qMax(14, dlg.fontMetrics().height()));
    }

    void selectedNavIconUsesPaletteHighlight() {
        // 复核修正(中1):选中行图标强调色取调色板 Highlight(buildPalette
        // 恒等于当前强调族;编辑态品红时 QSS 选中底也是品红),不得写死青系。
        const QPalette saved = qApp->palette();
        QPalette p = saved;
        const QColor magenta(199, 21, 133);
        p.setColor(QPalette::Link, magenta);   // 选中图标 = accent.ink
        qApp->setPalette(p);
        {
            SettingsDialog dlg(m_ctx);
            auto* nav = dlg.findChild<QListWidget*>(QStringLiteral("settingsNav"));
            QVERIFY(nav);
            QCOMPARE(nav->currentRow(), 0);
            const QImage img = nav->item(0)->icon()
                                   .pixmap(QSize(32, 32)).toImage()
                                   .convertToFormat(QImage::Format_ARGB32);
            bool hit = false;
            for (int y = 0; y < img.height() && !hit; ++y)
                for (int x = 0; x < img.width() && !hit; ++x) {
                    const QColor c = img.pixelColor(x, y);
                    if (c.alpha() < 200) continue;
                    if (qAbs(c.red() - magenta.red())
                        + qAbs(c.green() - magenta.green())
                        + qAbs(c.blue() - magenta.blue()) < 60) hit = true;
                }
            QVERIFY2(hit, "选中行图标应以调色板 Link(accent.ink)着色");
        }
        qApp->setPalette(saved);
    }

    // ---- 设计对齐片2:行式分组(.sgroup/.srow)+页滚动 ----

    void pagesUseRowGroupsAndScroll() {
        SettingsDialog dlg(m_ctx);
        auto* stack = dlg.findChild<QStackedWidget*>();
        QVERIFY(stack);
        // 页包进免边框滚动区(设计 .pf-main overflow-y)。
        QVERIFY(qobject_cast<QScrollArea*>(stack->widget(0)));
        auto* general = dlg.findChild<QWidget*>(QStringLiteral("generalPage"));
        QVERIFY(general);
        // 组头:启动/浏览/文件操作(强调色小字,janusRole=groupTitle)。
        QStringList groups;
        for (auto* lab : general->findChildren<QLabel*>())
            if (lab->property("janusRole").toString()
                    == QLatin1String("groupTitle"))
                groups << lab->text();
        QVERIFY(groups.contains(QStringLiteral("启动与更新")));
        QVERIFY(groups.contains(QStringLiteral("使用模式")));
        QVERIFY(groups.contains(QStringLiteral("浏览")));
        QVERIFY(groups.contains(QStringLiteral("文件操作")));
        // 布尔项文本移入行主文(rowTitle),控件本体不再带文本
        // (片3 换开关形态的前置)。片2 后抽查对象换单实例开关,并确认
        // 「启动时」三选行在场。
        auto* singleCb =
            dlg.findChild<QCheckBox*>(QStringLiteral("singleInstance"));
        QVERIFY(singleCb);
        QVERIFY(singleCb->text().isEmpty());
        bool foundRowTitle = false;
        for (auto* lab : general->findChildren<QLabel*>())
            if (lab->property("janusRole").toString() == QLatin1String("rowTitle")
                && lab->text() == QStringLiteral("启动时"))
                foundRowTitle = true;
        QVERIFY(foundRowTitle);
    }

    // ---- 设计对齐片3a:布尔行开关形态(.switch) ----

    void booleanRowsUseSwitchControls() {
        SettingsDialog dlg(m_ctx);
        // 全部布尔设置行换 JanusSwitch(QCheckBox 子类,API/信号契约不变)。
        const QStringList names{
            QStringLiteral("singleInstance"),
            QStringLiteral("checkUpdateOnLaunch"), QStringLiteral("wrapAround"),
            QStringLiteral("lockZoom"), QStringLiteral("lockPan"),
            QStringLiteral("upscaleSmall"), QStringLiteral("perImageView"),
            QStringLiteral("confirmOverwrite"), QStringLiteral("hudDefault"),
            QStringLiteral("thumbStripVisible"), QStringLiteral("statusBarVisible"),
            QStringLiteral("checkerboard")};   // 片2:棋盘格行同走开关形态
        for (const QString& n : names) {
            auto* cb = dlg.findChild<QCheckBox*>(n);
            QVERIFY2(cb, qPrintable(n));
            QVERIFY2(qobject_cast<janus::ui::JanusSwitch*>(cb), qPrintable(n));
        }
    }

    void switchPaintsAccentTrackWhenOn() {
        // 自绘开关:选中轨道取调色板 Highlight;开/关渲染可区分。
        janus::ui::JanusSwitch sw;
        QPalette p = sw.palette();
        const QColor accent(0, 150, 200);
        p.setColor(QPalette::Highlight, accent);
        sw.setPalette(p);
        sw.resize(sw.sizeHint());
        sw.setChecked(true);
        const QImage on = sw.grab().toImage()
                              .convertToFormat(QImage::Format_ARGB32);
        bool hit = false;
        for (int y = 0; y < on.height() && !hit; ++y)
            for (int x = 0; x < on.width() && !hit; ++x) {
                const QColor c = on.pixelColor(x, y);
                if (c.alpha() < 200) continue;
                if (qAbs(c.red() - accent.red()) + qAbs(c.green() - accent.green())
                    + qAbs(c.blue() - accent.blue()) < 60) hit = true;
            }
        QVERIFY2(hit, "开态轨道应含强调色像素");
        sw.setChecked(false);
        QVERIFY(sw.grab().toImage() != on);
        // 尺寸按字高派生(设计 40×23 @ fm≈18)+ 预留焦点环 2px 边距
        // (复核修正:环曾画在部件界外被裁)。
        const int fh = sw.fontMetrics().height();
        QCOMPARE(sw.sizeHint().height(), qMax(18, qRound(fh * 1.28)) + 4);
    }

    // ---- 片3/4 Codex 复核修正 ----

    void switchTogglesOnTrackClick() {
        // 复核修正(高1):QCheckBox 命中区默认只有原生指示器矩形,自绘
        // 轨道大半不可点(ON 态滑钮在右端曾点不动)——hitButton 须覆全件。
        janus::ui::JanusSwitch sw;
        sw.resize(sw.sizeHint());
        sw.setChecked(true);
        QTest::mouseClick(&sw, Qt::LeftButton, {},
                          QPoint(sw.width() - 4, sw.height() / 2));   // 右端滑钮处
        QVERIFY(!sw.isChecked());
        QTest::mouseClick(&sw, Qt::LeftButton, {},
                          QPoint(sw.width() - 4, sw.height() / 2));
        QVERIFY(sw.isChecked());
    }

    void segmentsExposeRadioSemantics() {
        // 复核修正(中1):分段按钮须 autoExclusive——否则读屏把每段当
        // 独立复选框而非互斥单选组。
        SettingsDialog dlg(m_ctx);
        auto* seg = dlg.findChild<janus::ui::SegmentedControl*>(
            QStringLiteral("wheelBehaviorSeg"));
        QVERIFY(seg);
        const auto buttons = seg->findChildren<QPushButton*>();
        QCOMPARE(buttons.size(), 2);
        for (auto* b : buttons) QVERIFY(b->autoExclusive());
    }

    void focusableDescendantsCarryAccessibleNames() {
        // 复核修正(中2):包装容器上的无障碍名到不了真正持焦的子控件。
        SettingsDialog dlg(m_ctx);
        auto* fontScale = dlg.findChild<QSlider*>(QStringLiteral("fontScale"));
        QVERIFY(fontScale);
        QCOMPARE(fontScale->accessibleName(), QStringLiteral("界面字号缩放"));
        auto* budget = dlg.findChild<QSpinBox*>(QStringLiteral("memBudget"));
        auto* maxMp  = dlg.findChild<QSpinBox*>(QStringLiteral("memMaxMp"));
        QVERIFY(budget); QVERIFY(maxMp);
        QVERIFY(!budget->accessibleName().isEmpty());
        QVERIFY(!maxMp->accessibleName().isEmpty());
        QVERIFY(budget->accessibleName() != maxMp->accessibleName());   // 可区分
        auto* search = dlg.findChild<QLineEdit*>(QStringLiteral("settingsSearch"));
        QVERIFY(search);
        QVERIFY(!search->accessibleName().isEmpty());   // 中3:搜索框具名
    }

    void printPageGroupedByDesign() {
        SettingsDialog dlg(m_ctx);
        auto* pp = dlg.findChild<QWidget*>(QStringLiteral("printPage"));
        QVERIFY(pp);
        QStringList groupTitles, rowTitles;
        for (auto* lab : pp->findChildren<QLabel*>()) {
            const QString role = lab->property("janusRole").toString();
            if (role == QLatin1String("groupTitle")) groupTitles << lab->text();
            if (role == QLatin1String("rowTitle"))   rowTitles << lab->text();
        }
        // B10-09:默认纸张(纸张 / 方向)、页边距(示意 + 四向)、份数三组。
        QVERIFY(groupTitles.contains(QStringLiteral("默认纸张")));
        QVERIFY(groupTitles.contains(QStringLiteral("页边距")));
        QVERIFY(groupTitles.contains(QStringLiteral("份数")));
        QVERIFY(rowTitles.contains(QStringLiteral("纸张")));
        QVERIFY(rowTitles.contains(QStringLiteral("方向")));
        QVERIFY(rowTitles.contains(QStringLiteral("默认份数")));
    }

    // ---- 片2 Codex 复核修正:无障碍名/视觉焦点链/窄窗横向可达 ----

    void rowControlsCarryAccessibleNames() {
        // 复核修正(中1):无文本控件以行主文作无障碍名(读屏可辨)。
        // 片2 后启动行换三选下拉,抽查对象随迁。
        SettingsDialog dlg(m_ctx);
        auto* combo = dlg.findChild<QComboBox*>(QStringLiteral("startupMode"));
        QVERIFY(combo);
        QCOMPARE(combo->accessibleName(), QStringLiteral("启动时"));
        auto* hud = dlg.findChild<QCheckBox*>(QStringLiteral("hudDefault"));
        QVERIFY(hud);
        QCOMPARE(hud->accessibleName(), QStringLiteral("默认显示 HUD 信息浮层"));
    }

    void tabOrderFollowsVisualOrder() {
        // 复核修正(中2):焦点链按视觉序。B10 性能页视觉序 = 缓存与内存在前、解码在后,
        // 所以 memLow→threads 的前向距离应短于反向。
        SettingsDialog dlg(m_ctx);
        auto* threads = dlg.findChild<QSlider*>(QStringLiteral("decodeThreads"));
        auto* memSeg  = dlg.findChild<janus::ui::SegmentedControl*>(
            QStringLiteral("memPresetSeg"));
        QVERIFY(threads); QVERIFY(memSeg);
        QWidget* memLow = memSeg->findChildren<QPushButton*>().value(0);
        QVERIFY(memLow);
        const auto distance = [](QWidget* from, QWidget* to) {
            QWidget* w = from;
            for (int i = 1; i < 1000; ++i) {
                w = w->nextInFocusChain();
                if (!w) break;
                if (w == to) return i;
            }
            return 1000;
        };
        QVERIFY(distance(memLow, threads) < distance(threads, memLow));
    }

    void settingsPagesAllowHorizontalReach() {
        // 复核修正(中3):窄窗下超宽内容(关联磁贴栅格等)须可横向滚动到达,
        // 不得被 AlwaysOff 裁掉。
        SettingsDialog dlg(m_ctx);
        auto* stack = dlg.findChild<QStackedWidget*>();
        QVERIFY(stack);
        for (int i = 0; i < stack->count(); ++i) {
            auto* scroll = qobject_cast<QScrollArea*>(stack->widget(i));
            QVERIFY(scroll);
            QCOMPARE(scroll->horizontalScrollBarPolicy(), Qt::ScrollBarAsNeeded);
        }
    }

    // ---- 设计对齐片4:头部行(标题+搜索)+ Ctrl+K + 设置项过滤 ----

    void headerCarriesTitleAndSearch() {
        SettingsDialog dlg(m_ctx);
        QVERIFY(dlg.findChild<QFrame*>(QStringLiteral("settingsHead")));
        QVERIFY(dlg.findChild<QLabel*>(QStringLiteral("settingsHeadIcon")));
        bool titleFound = false, subFound = false;
        for (auto* lab : dlg.findChildren<QLabel*>()) {
            const QString role = lab->property("janusRole").toString();
            if (role == QLatin1String("dialogTitle")
                && lab->text() == QStringLiteral("设置")) titleFound = true;
            if (role == QLatin1String("dialogTitleSub")
                && lab->text() == QStringLiteral("偏好 · 改动即时生效")) subFound = true;
        }
        QVERIFY(titleFound);
        QVERIFY(subFound);
        QVERIFY(dlg.findChild<QLineEdit*>(QStringLiteral("settingsSearch")));
    }

    void ctrlKFocusesSearchField() {
        SettingsDialog dlg(m_ctx);
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        dlg.activateWindow();
        auto* search = dlg.findChild<QLineEdit*>(QStringLiteral("settingsSearch"));
        QVERIFY(search);
        QVERIFY(!search->hasFocus());
        QTest::keyClick(&dlg, Qt::Key_K, Qt::ControlModifier);
        QTRY_VERIFY_WITH_TIMEOUT(search->hasFocus(), 3000);
    }

    void searchFiltersRowsOfCurrentPage() {
        SettingsDialog dlg(m_ctx);
        auto* search = dlg.findChild<QLineEdit*>(QStringLiteral("settingsSearch"));
        QVERIFY(search);
        auto* slide  = dlg.findChild<QSlider*>(QStringLiteral("slideIntervalSec"));
        auto* single = dlg.findChild<QCheckBox*>(QStringLiteral("singleInstance"));
        QVERIFY(slide); QVERIFY(single);
        QVERIFY(single->isVisibleTo(&dlg));
        search->setText(QStringLiteral("幻灯片"));
        // 命中行(幻灯片间隔)保留,未命中行(单实例)与空组(文件操作)隐藏。
        QVERIFY(slide->isVisibleTo(&dlg));
        QVERIFY(!single->isVisibleTo(&dlg));
        bool fileGroupTitleVisible = true;
        for (auto* lab : dlg.findChildren<QLabel*>())
            if (lab->property("janusRole").toString() == QLatin1String("groupTitle")
                && lab->text() == QStringLiteral("文件操作"))
                fileGroupTitleVisible = lab->isVisibleTo(&dlg);
        QVERIFY(!fileGroupTitleVisible);
        // 清空恢复全显。
        search->clear();
        QVERIFY(single->isVisibleTo(&dlg));
        // 跨页定位:搜「份数」会自动跳到打印页。
        search->setText(QStringLiteral("份数"));
        auto* nav = dlg.findChild<QListWidget*>(QStringLiteral("settingsNav"));
        QVERIFY(nav);
        QCOMPARE(nav->currentRow(), nav->count() - 1);   // 打印页
        auto* paper  = dlg.findChild<QComboBox*>(QStringLiteral("printDefaultPaper"));
        auto* copies = dlg.findChild<QSpinBox*>(QStringLiteral("printDefaultCopies"));
        QVERIFY(paper); QVERIFY(copies);
        QVERIFY(!paper->isVisibleTo(&dlg));
        QVERIFY(copies->isVisibleTo(&dlg));
    }

    void settingsGroupSearchCombinesFieldsAndRequiresAllTerms() {
        janus::ui::SettingsGroup group(QStringLiteral("Advanced"), {});
        auto* language = new QComboBox;
        language->addItems({QStringLiteral("English"), QStringLiteral("Chinese")});
        QWidget* languageRow = group.addRow(QStringLiteral("Display language"),
                                            QStringLiteral("Restart required"), language);
        languageRow->setProperty("janusSearchKeywords", QStringList{QStringLiteral("locale")});
        auto* browse = new QPushButton(QStringLiteral("Browse"));
        QWidget* folderRow = group.addRow(QStringLiteral("Folder"),
                                          QStringLiteral("Image destination"), browse);
        QCOMPARE(group.applyFilter(QStringLiteral("DISPLAY　ＬＯＣＡＬＥ\tEnglish restart advanced general"),
                                   QStringLiteral("General")), 1);
        QCOMPARE(group.bestMatchRow(), languageRow);
        QVERIFY(group.bestMatchScore() > 0);
        QVERIFY(!languageRow->isHidden());
        QVERIFY(folderRow->isHidden());
        // Matching some tokens cannot expose an unrelated row.
        QCOMPARE(group.applyFilter(QStringLiteral("display missing-token")), 0);
        QCOMPARE(group.bestMatchScore(), -1);
        QVERIFY(!group.bestMatchRow());
        QCOMPARE(group.applyFilter(QStringLiteral("folder browse destination")), 1);
        QCOMPARE(group.bestMatchRow(), folderRow);
        QCOMPARE(group.applyFilter(QString()), 2);
    }

    void searchCombinesRealLanguageAndPaperOptionFields() {
        SettingsDialog dlg(m_ctx);
        auto* search = dlg.findChild<QLineEdit*>(QStringLiteral("settingsSearch"));
        auto* nav = dlg.findChild<QListWidget*>(QStringLiteral("settingsNav"));
        auto* language = dlg.findChild<QComboBox*>(QStringLiteral("interfaceLanguage"));
        auto* paper = dlg.findChild<QComboBox*>(QStringLiteral("printDefaultPaper"));
        QVERIFY(search && nav && language && paper);
        const int oldLanguage = language->currentIndex();
        const int oldPaper = paper->currentIndex();
        nav->setCurrentRow(3);
        // Page path + English alias + combo option + description, in one query.
        search->setText(QStringLiteral("常规 LANGUAGE\tEnglish 重启"));
        QCOMPARE(nav->currentRow(), 0);
        QVERIFY(language->isVisibleTo(&dlg));
        search->setText(QStringLiteral("打印　ｌｅｔｔｅｒ"));
        QCOMPARE(nav->currentRow(), nav->count() - 1);
        QVERIFY(paper->isVisibleTo(&dlg));
        QVERIFY(!dlg.findChild<QSpinBox*>(QStringLiteral("printDefaultCopies"))->isVisibleTo(&dlg));
        // Finding a nonselected option must not select it or write preferences.
        QCOMPARE(language->currentIndex(), oldLanguage);
        QCOMPARE(paper->currentIndex(), oldPaper);
    }

    void searchChoosesBestPageAndScrollsToBestRow() {
        SettingsDialog dlg(m_ctx);
        dlg.resize(850, 420);
        auto* search = dlg.findChild<QLineEdit*>(QStringLiteral("settingsSearch"));
        auto* nav = dlg.findChild<QListWidget*>(QStringLiteral("settingsNav"));
        auto* stack = dlg.findChild<QStackedWidget*>();
        QVERIFY(search && nav && stack);
        auto* firstPage = qobject_cast<QScrollArea*>(stack->widget(0));
        auto* targetPage = qobject_cast<QScrollArea*>(stack->widget(3));
        QVERIFY(firstPage && targetPage);
        const QString query = QStringLiteral("needle-ranking-fixture");
        auto* incidental = new janus::ui::SettingsGroup(QStringLiteral("Incidental"), {});
        incidental->addRow(QStringLiteral("Unrelated title"), query, new QCheckBox);
        firstPage->widget()->layout()->addWidget(incidental);
        auto* target = new janus::ui::SettingsGroup(QStringLiteral("Search ranking"), {});
        // Matching descriptions remain visible above the exact title match,
        // making scrolling necessary rather than merely checking the page ID.
        for (int i = 0; i < 18; ++i)
            target->addRow(QStringLiteral("Other setting %1").arg(i), query, new QCheckBox);
        QWidget* bestRow = target->addRow(query, {}, new QCheckBox);
        targetPage->widget()->layout()->addWidget(target);
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        nav->setCurrentRow(0);
        search->setText(query);
        QCOMPARE(nav->currentRow(), 3);
        QVERIFY(nav->item(0)->flags() & Qt::ItemIsEnabled);
        QCOMPARE(target->bestMatchRow(), bestRow);
        QVERIFY(target->bestMatchScore() > incidental->bestMatchScore());
        QTRY_VERIFY_WITH_TIMEOUT(targetPage->verticalScrollBar()->value() > 0, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(targetPage->viewport()->rect().intersects(
            QRect(bestRow->mapTo(targetPage->viewport(), QPoint()), bestRow->size())), 3000);
        // Existing matching categories remain selectable; the same query must
        // not immediately force the user back to the strongest category.
        nav->setCurrentRow(0);
        QCOMPARE(nav->currentRow(), 0);
        nav->setCurrentRow(3);
        search->clear();
        QCOMPARE(nav->currentRow(), 3);
        QCOMPARE(stack->currentIndex(), 3);
    }

    void languageSearchAcrossPages_data() {
        QTest::addColumn<QString>("uiLanguage");
        QTest::addColumn<QString>("query");
        QTest::newRow("Chinese UI, English query") << QStringLiteral("zh_CN") << QStringLiteral("  LaNgUaGe  ");
        QTest::newRow("Chinese UI, Chinese query") << QStringLiteral("zh_CN") << QStringLiteral("语言");
        QTest::newRow("English UI, Chinese query") << QStringLiteral("en_US") << QStringLiteral("中文");
        QTest::newRow("English UI, English query") << QStringLiteral("en_US") << QStringLiteral("language");
        QTest::newRow("Chinese UI, full-width English query") << QStringLiteral("zh_CN") << QStringLiteral("　ＬａＮｇＵａＧｅ　");
        QTest::newRow("English UI, full-width English query") << QStringLiteral("en_US") << QStringLiteral("ＬＡＮＧＵＡＧＥ");
    }

    void languageSearchAcrossPages() {
        QFETCH(QString, uiLanguage);
        QFETCH(QString, query);
        janus::base::TranslationManager translations;
        QVERIFY(translations.install(*qApp, uiLanguage));
        m_cfg->set(QStringLiteral("ui/general/language"), QStringLiteral("system"));
        SettingsDialog dlg(m_ctx);
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        auto* nav = dlg.findChild<QListWidget*>(QStringLiteral("settingsNav"));
        auto* search = dlg.findChild<QLineEdit*>(QStringLiteral("settingsSearch"));
        auto* language = dlg.findChild<QComboBox*>(QStringLiteral("interfaceLanguage"));
        QVERIFY(nav && search && language);
        nav->setCurrentRow(3);   // 从外观页搜索常规页里的语言。
        QVERIFY(!language->isVisibleTo(&dlg));
        search->setFocus();
        search->setText(query);
        QCOMPARE(nav->currentRow(), 0);
        QVERIFY(language->isVisibleTo(&dlg));
        QVERIFY(!(nav->item(3)->flags() & Qt::ItemIsEnabled));
        QSignalSpy finished(&dlg, &QDialog::finished);
        for (Qt::Key key : {Qt::Key_Return, Qt::Key_Enter}) {
            QTest::keyClick(search, key);
            QVERIFY(dlg.isVisible());
            QCOMPARE(finished.count(), 0);
        }
        language->setCurrentIndex(language->findData(QStringLiteral("zh_CN")));
        QCOMPARE(m_cfg->get(QStringLiteral("ui/general/language"), {}).toString(), QStringLiteral("zh_CN"));
        QVERIFY(dlg.isVisible());
        QCOMPARE(finished.count(), 0);
        search->clear();
        for (int i = 0; i < nav->count(); ++i)
            QVERIFY(nav->item(i)->flags() & Qt::ItemIsEnabled);
        nav->setCurrentRow(3);
        QVERIFY(dlg.findChild<QRadioButton*>(QStringLiteral("themeLight"))->isVisibleTo(&dlg));
        m_cfg->remove(QStringLiteral("ui/general/language"));
    }

    void unmatchedSearchStaysOpenAndRecovers() {
        SettingsDialog dlg(m_ctx);
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        auto* search = dlg.findChild<QLineEdit*>(QStringLiteral("settingsSearch"));
        auto* empty = dlg.findChild<QLabel*>(QStringLiteral("settingsNoResults"));
        auto* stack = dlg.findChild<QStackedWidget*>();
        QVERIFY(search && empty && stack);
        QSignalSpy finished(&dlg, &QDialog::finished);
        search->setFocus();
        search->setText(QStringLiteral("zzzz-no-matching-setting"));
        QVERIFY(empty->isVisibleTo(&dlg));
        QVERIFY(!stack->isVisibleTo(&dlg));
        QTest::keyClick(search, Qt::Key_Return);
        QVERIFY(dlg.isVisible());
        search->clear();
        QVERIFY(!empty->isVisibleTo(&dlg));
        QVERIFY(stack->isVisibleTo(&dlg));
        QTest::keyClick(search, Qt::Key_Enter);
        QCOMPARE(finished.count(), 0);
        // 明确点「关闭」仍保留原有行为。
        dlg.findChild<QPushButton*>(QStringLiteral("settingsCloseBtn"))->click();
        QCOMPARE(finished.count(), 1);
    }

    // B10-10:搜不到设置项、查询词其实是个功能时,空态下说明它在哪(由宿主注入)。
    void unmatchedSearchExplainsWhereTheCommandIs() {
        SettingsDialog dlg(m_ctx);
        QString asked;
        dlg.setCommandHint([&asked](const QString& q) {
            asked = q;
            return q == QStringLiteral("zzzz-feature") ? QStringLiteral("它在 编辑 ▸ zzzz") : QString();
        });
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        auto* search = dlg.findChild<QLineEdit*>(QStringLiteral("settingsSearch"));
        auto* hint = dlg.findChild<QLabel*>(QStringLiteral("settingsNoResultsHint"));
        QVERIFY(search && hint);
        search->setText(QStringLiteral("zzzz-feature"));
        QCOMPARE(asked, QStringLiteral("zzzz-feature"));
        QVERIFY(hint->isVisibleTo(&dlg));
        QCOMPARE(hint->text(), QStringLiteral("它在 编辑 ▸ zzzz"));
        search->setText(QStringLiteral("zzzz-nothing"));
        QVERIFY(!hint->isVisibleTo(&dlg));   // 宿主说不出来就不显示
    }

    // ---- 设计对齐片5:打印页四向联动锁 + 关联页磁贴/警示条 ----

    void printMarginLockSyncsAllSides() {
        // 用例开头显式复位所写键,防跨次自污染(本用例写四向边距不恢复)。
        for (const char* k : {"print/default/marginTop", "print/default/marginBottom",
                              "print/default/marginLeft", "print/default/marginRight"})
            m_cfg->remove(QLatin1String(k));
        SettingsDialog dlg(m_ctx);
        auto* pp = dlg.findChild<QWidget*>(QStringLiteral("printPage"));
        QVERIFY(pp);
        auto* lock = pp->findChild<QToolButton*>(QStringLiteral("printMarginLock"));
        QVERIFY(lock);
        QVERIFY(lock->isChecked());   // 设计默认联动开
        auto* mT = pp->findChild<QLineEdit*>(QStringLiteral("printDefaultMarginTop"));
        auto* mB = pp->findChild<QLineEdit*>(QStringLiteral("printDefaultMarginBottom"));
        auto* mL = pp->findChild<QLineEdit*>(QStringLiteral("printDefaultMarginLeft"));
        auto* mR = pp->findChild<QLineEdit*>(QStringLiteral("printDefaultMarginRight"));
        QVERIFY(mT); QVERIFY(mB); QVERIFY(mL); QVERIFY(mR);
        mT->setText(QStringLiteral("20"));   // 锁开:一向即四向,且各写各键
        QCOMPARE(mB->text(), QStringLiteral("20"));
        QCOMPARE(mL->text(), QStringLiteral("20"));
        QCOMPARE(mR->text(), QStringLiteral("20"));
        auto* cfg = m_ctx->config();
        QCOMPARE(cfg->get(QStringLiteral("print/default/marginBottom")).toDouble(), 20.0);
        QCOMPARE(cfg->get(QStringLiteral("print/default/marginRight")).toDouble(), 20.0);
        lock->setChecked(false);   // 锁关:各向独立
        mL->setText(QStringLiteral("5"));
        QCOMPARE(mT->text(), QStringLiteral("20"));
        QCOMPARE(mR->text(), QStringLiteral("20"));
        QCOMPARE(cfg->get(QStringLiteral("print/default/marginLeft")).toDouble(), 5.0);
    }

    void printMarginLockOffForAsymmetricDefaults() {
        // 复核修正(高1,与打印预览同口径):非对称持久默认值下联动锁默认
        // 关闭,防首次编辑把其余三向误拉平。
        for (const char* k : {"print/default/marginTop", "print/default/marginBottom",
                              "print/default/marginLeft", "print/default/marginRight"})
            m_cfg->remove(QLatin1String(k));
        m_cfg->set(QStringLiteral("print/default/marginTop"), 5.0);
        {
            SettingsDialog dlg(m_ctx);
            auto* lock = dlg.findChild<QToolButton*>(QStringLiteral("printMarginLock"));
            QVERIFY(lock);
            QVERIFY(!lock->isChecked());
            auto* mT = dlg.findChild<QLineEdit*>(QStringLiteral("printDefaultMarginTop"));
            auto* mB = dlg.findChild<QLineEdit*>(QStringLiteral("printDefaultMarginBottom"));
            QVERIFY(mT); QVERIFY(mB);
            QCOMPARE(mB->text(), QStringLiteral("12"));   // 缺键回退出厂
            mT->setText(QStringLiteral("8"));
            QCOMPARE(mB->text(), QStringLiteral("12"));   // 未被拉平
            QCOMPARE(m_ctx->config()->get(QStringLiteral("print/default/marginBottom"),
                                          -1.0).toDouble(), -1.0);   // 键未被覆写
            // 单位入无障碍名(复核修正 中1:后缀已摘,焦点读屏须报单位)。
            QVERIFY(mT->accessibleName().contains(QStringLiteral("毫米")));
            // 恢复默认:出厂对称 → 锁重回开启,输入框回填 12。
            dlg.restoreDefaults();
            QVERIFY(lock->isChecked());
            QCOMPARE(mT->text(), QStringLiteral("12"));
        }
        for (const char* k : {"print/default/marginTop", "print/default/marginBottom",
                              "print/default/marginLeft", "print/default/marginRight"})
            m_cfg->remove(QLatin1String(k));
    }

    void printMarginsAreBareNumericInputs() {
        // 设计 .mrg 为裸数字输入框(inputmode=numeric,无步进按钮):
        // QSpinBox 下场换 QLineEdit,0–60 校验器拦截键入越界。
        for (const char* k : {"print/default/marginTop", "print/default/marginBottom",
                              "print/default/marginLeft", "print/default/marginRight"})
            m_cfg->remove(QLatin1String(k));
        SettingsDialog dlg(m_ctx);
        auto* pp = dlg.findChild<QWidget*>(QStringLiteral("printPage"));
        QVERIFY(pp);
        QVERIFY(!pp->findChild<QSpinBox*>(QStringLiteral("printDefaultMarginTop")));
        auto* mT = pp->findChild<QLineEdit*>(QStringLiteral("printDefaultMarginTop"));
        QVERIFY(mT);
        QVERIFY(mT->validator());
        // Codex 复核修正(中2):QSpinBox 的数字键盘提示不能丢——虚拟键盘
        // 环境须弹数字面板(设计 inputmode=numeric)。
        QVERIFY(mT->inputMethodHints().testFlag(Qt::ImhDigitsOnly));
        // 键入路径走校验器:清空后敲 "70",第二位越界被拒,只留 "7"。
        mT->clear();
        QTest::keyClicks(mT, QStringLiteral("70"));
        QCOMPARE(mT->text(), QStringLiteral("7"));
        QCOMPARE(m_ctx->config()->get(
            QStringLiteral("print/default/marginTop")).toDouble(), 7.0);
        // 清空后离焦回填最近有效值(editingFinished 仅 Acceptable 才发,
        // 不设防会留空框)。
        mT->clear();
        QCOMPARE(mT->text(), QString());
        QFocusEvent out(QEvent::FocusOut, Qt::OtherFocusReason);
        QCoreApplication::sendEvent(mT, &out);
        QCOMPARE(mT->text(), QStringLiteral("7"));
        // setText 绕过校验器(Qt 语义):处理器守 0–60,越界不落库。
        mT->setText(QStringLiteral("99"));
        QCOMPARE(m_ctx->config()->get(
            QStringLiteral("print/default/marginTop")).toDouble(), 7.0);
        for (const char* k : {"print/default/marginTop", "print/default/marginBottom",
                              "print/default/marginLeft", "print/default/marginRight"})
            m_cfg->remove(QLatin1String(k));
    }

    void printMarginsAcceptLocaleNativeDigits() {
        // Codex 复核修正(中1):QIntValidator 按 locale 收字——波斯语 ۱۴
        // 这类本地数字能过校验留在框里,而 QString::toInt 只认 C locale,
        // 落库/回填基准全被跳过,显示与配置脱节。修正后统一按控件
        // locale 解析(键入端到端:校验器放行 + 处理器落库)。
        for (const char* k : {"print/default/marginTop", "print/default/marginBottom",
                              "print/default/marginLeft", "print/default/marginRight"})
            m_cfg->remove(QLatin1String(k));
        SettingsDialog dlg(m_ctx);
        auto* mT = dlg.findChild<QLineEdit*>(QStringLiteral("printDefaultMarginTop"));
        QVERIFY(mT);
        const QLocale fa(QLocale::Persian);
        mT->setLocale(fa);
        const_cast<QValidator*>(mT->validator())->setLocale(fa);
        // 校验器层:本地数字 ۱۴ 判 Acceptable(QTest::keyClicks 送不了
        // 非 Latin-1 键,拆两层断言:validate 放行 + setText 落库)。
        QString native = fa.toString(14);
        int pos = 0;
        QCOMPARE(mT->validator()->validate(native, pos), QValidator::Acceptable);
        mT->clear();
        mT->setText(fa.toString(14));   // 处理器按控件 locale 解析落库
        QCOMPARE(m_ctx->config()->get(
            QStringLiteral("print/default/marginTop")).toDouble(), 14.0);
        // 清空离焦按控件 locale 回填(基准 14 以本地数字显示)。
        mT->clear();
        QFocusEvent out(QEvent::FocusOut, Qt::OtherFocusReason);
        QCoreApplication::sendEvent(mT, &out);
        QCOMPARE(mT->text(), fa.toString(14));
        for (const char* k : {"print/default/marginTop", "print/default/marginBottom",
                              "print/default/marginLeft", "print/default/marginRight"})
            m_cfg->remove(QLatin1String(k));
    }

    void assocTilesAndNoteBannerCarryDesignProps() {
        // 片1:磁贴改自绘富卡(AssocFormatTile,设计 .fmt)——不再走
        // janusAssocTile QSS 段;卡自带 名称/扩展名 两段与选中重绘。
        SettingsDialog dlg(m_ctx);
        const auto tiles = dlg.findChildren<janus::ui::AssocFormatTile*>(
            QRegularExpression(QStringLiteral("^assoc_")));
        QCOMPARE(tiles.size(), 13);
        for (auto* t : tiles) {
            QVERIFY2(!t->formatName().isEmpty(), qPrintable(t->objectName()));
            QVERIFY2(!t->extensions().isEmpty(), qPrintable(t->objectName()));
            QVERIFY2(t->toolTip().contains(QLatin1Char('.')),
                     qPrintable(t->objectName()));
            // 选中态重绘可区分(勾选框实底+强调名):像素级抽查一卡即可。
        }
        auto* probe = tiles.first();
        probe->resize(probe->sizeHint());
        probe->setChecked(false);
        const QImage off = probe->grab().toImage();
        probe->setChecked(true);
        QVERIFY2(probe->grab().toImage() != off, "选中态应有可见重绘差异");
        auto* banner = dlg.findChild<QFrame*>(QStringLiteral("assocNoteBanner"));
        QVERIFY(banner);
        QVERIFY(banner->property("janusNoteWarn").toBool());
    }

    // 复核修正(中2):键盘焦点环独立于选中态——已选卡间 Tab 也能辨位。
    void assocTileShowsKeyboardFocusRing() {
        QWidget host; host.resize(300, 120); host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        janus::ui::AssocFormatTile tile(
            QStringLiteral("JPEG"),
            {QStringLiteral("jpg"), QStringLiteral("jpeg")}, &host);
        tile.resize(tile.sizeHint());
        tile.show();
        tile.setChecked(true);                        // 最难辨的组合:已选 + 焦点
        const QImage unfocused = tile.grab().toImage();
        tile.setFocus(Qt::TabFocusReason);
        QTRY_VERIFY_WITH_TIMEOUT(tile.hasFocus(), 2000);
        QVERIFY2(tile.grab().toImage() != unfocused,
                 "已选卡获焦应有可见焦点环差异");
        tile.setChecked(false);                       // 未选 + 焦点同样可辨
        const QImage offFocused = tile.grab().toImage();
        host.setFocus(Qt::OtherFocusReason);          // 移走焦点
        QTRY_VERIFY_WITH_TIMEOUT(!tile.hasFocus(), 2000);
        QVERIFY2(tile.grab().toImage() != offFocused,
                 "未选卡失焦应移除焦点环");
    }

    // ---- B10-05:主题选择卡「跟随使用模式 / 绿白 / 红黑 / 跟随系统」 ----

    void themeChoicesUseDesignCards() {
        // 复核修正(中2):followSystem / followMode 是持久键,前次运行残留会让别的卡
        // 选中、浅色卡断言失败——用例开头显式复位成手选。
        m_cfg->set(QStringLiteral("ui/theme/followSystem"), false);
        m_cfg->set(QStringLiteral("ui/theme/followMode"), false);
        SettingsDialog dlg(m_ctx);
        auto* light = dlg.findChild<QRadioButton*>(QStringLiteral("themeLight"));
        auto* dark  = dlg.findChild<QRadioButton*>(QStringLiteral("themeDark"));
        auto* autoC = dlg.findChild<QRadioButton*>(QStringLiteral("themeAuto"));
        auto* byMode = dlg.findChild<QRadioButton*>(QStringLiteral("themeByMode"));
        QVERIFY(light); QVERIFY(dark); QVERIFY(autoC); QVERIFY(byMode);
        QVERIFY(qobject_cast<janus::ui::ThemeCard*>(byMode));
        QCOMPARE(byMode->text(), QStringLiteral("跟随使用模式"));
        QVERIFY(!byMode->isChecked());
        // 三卡都是 ThemeCard(QRadioButton 子类,互斥/信号契约不变)。
        QVERIFY(qobject_cast<janus::ui::ThemeCard*>(light));
        QVERIFY(qobject_cast<janus::ui::ThemeCard*>(dark));
        QVERIFY(qobject_cast<janus::ui::ThemeCard*>(autoC));
        // 全卡可点(hitButton 教训):点预览区左上角即选中并联动主题服务。
        QVERIFY(light->isChecked());
        QVERIFY(!dark->isChecked());
        dark->resize(dark->sizeHint());
        QTest::mouseClick(dark, Qt::LeftButton, {}, QPoint(8, 8));
        QVERIFY(dark->isChecked());
        QCOMPARE(m_theme->mode(), ThemeMode::Dark);
        // 三卡预览可区分(浅/深卡渲染不同——预览用目标模式令牌色)。
        light->resize(light->sizeHint());
        QVERIFY(light->grab().toImage() != dark->grab().toImage());
        // 尺寸按字高派生。
        const int fh = dark->fontMetrics().height();
        QVERIFY(dark->sizeHint().height() >= qRound(fh * 6.0));
        // 卡名可见;说明不画在卡上(AGENTS.md 规则 6),只留给读屏与悬停提示。
        QCOMPARE(light->text(), QStringLiteral("绿白"));
        QCOMPARE(dark->text(), QStringLiteral("红黑"));
        QCOMPARE(autoC->text(), QStringLiteral("跟随系统"));
        for (QAbstractButton* card : {light, dark, autoC}) {
            const QString desc = qobject_cast<janus::ui::ThemeCard*>(card)->description();
            QVERIFY(!desc.isEmpty());
            QCOMPARE(card->accessibleDescription(), desc);
            QCOMPARE(card->toolTip(), desc);
        }
        QVERIFY2(light->sizeHint().height() < qRound(fh * 6.55) + qRound(fh * 3.1),
                 "名称行不再为说明文字留第二行");
        if (const QByteArray dir = qgetenv("JANUS_SNAP_DIR"); !dir.isEmpty()) {
            QWidget* row = light->parentWidget();
            row->resize(qRound(fh * 34.0), row->sizeHint().height());
            row->grab().save(QString::fromLocal8Bit(dir) + QStringLiteral("/theme-cards.png"));
        }
    }

    void brandAccentAnchorRowRemoved() {
        // 简报 §2.8 C:每套主题只有一个强调族,「品牌强调色锚点」行删除。
        SettingsDialog dlg(m_ctx);
        for (auto* lab : dlg.findChildren<QLabel*>()) {
            QVERIFY(!lab->property("janusSwatch").isValid());
            QVERIFY(lab->text() != QStringLiteral("品牌强调色锚点"));
        }
    }

    // ---- 片9:缓存用量条(真数据:会话帧缓存 + 注入的缩略图内存) ----

    void cacheUsageBarShowsLiveNumbers() {
        SettingsDialog dlg(m_ctx);
        auto* bar = dlg.findChild<QWidget*>(QStringLiteral("cacheUsageBar"));
        QVERIFY(bar);
        // 无注入:帧缓存预算来自会话(CoreContext 默认 256MB),图例入无障碍描述。
        QVERIFY(bar->accessibleDescription().contains(QStringLiteral("上限")));
        QVERIFY(bar->accessibleDescription().contains(QStringLiteral("256 MB")));
        // 注入缩略图内存查询 → 立即刷新图例。复核修正(二轮中):上限只
        // 约束帧缓存,缩略图是独立计数 LRU——图例作独立项标注,剩余只对
        // 帧缓存计(0 占用 → 剩余=上限)。
        dlg.setThumbnailUsageProvider([] { return qint64(5) * 1024 * 1024; });
        QVERIFY(bar->accessibleDescription().contains(
            QStringLiteral("缩略图 5 MB(独立缓存)")));
        QVERIFY(bar->accessibleDescription().contains(QStringLiteral("剩余 256 MB")));
    }

    // ---- 片8:GPU 加速渲染(perf/gpuCanvas,重启生效) ----

    void gpuCanvasSwitchWritesConfig() {
        m_cfg->remove(QStringLiteral("perf/gpuCanvas"));
        SettingsDialog dlg(m_ctx);
        auto* sw = dlg.findChild<QCheckBox*>(QStringLiteral("gpuCanvas"));
        QVERIFY(sw);
        QVERIFY(qobject_cast<janus::ui::JanusSwitch*>(sw));   // 设计 .switch 形态
        QVERIFY(!sw->isChecked());   // 默认关，画布选项重启生效。
        // Windows probes D3D11 before creating the canvas; other platforms
        // retain their existing OpenGL availability check.
#ifdef Q_OS_WIN
        const bool supported = QGuiApplication::platformName() == QLatin1String("windows")
            && janus::ui::GpuProbe::d3d11Supported();
#else
        const bool supported = janus::ui::GpuProbe::supported();
#endif
        QCOMPARE(sw->isEnabled(), supported);
        bool descFound = false;
        for (auto* lab : dlg.findChildren<QLabel*>()) {
            if (lab->property("janusRole").toString() != QLatin1String("rowDesc"))
                continue;
            const QString t = lab->text();
#ifdef Q_OS_WIN
            if (supported ? (t.contains(QStringLiteral("Direct3D 11"))
                             && t.contains(QStringLiteral("重启")))
                          : t.contains(QStringLiteral("当前平台无法使用 Direct3D 11")))
#else
            if (supported
                    ? (t.contains(QStringLiteral("检测到:"))
                       && t.contains(QStringLiteral("重启")))
                    : t.contains(QStringLiteral("不支持 GPU 加速")))
#endif
                descFound = true;
        }
        QVERIFY(descFound);
        sw->toggle();   // 程序路径落库(禁用态不挡编程写,用户点击由 enabled 挡)
        QCOMPARE(m_ctx->config()->get(QStringLiteral("perf/gpuCanvas"),
                                      false).toBool(), true);
        // 恢复默认 → 关。
        dlg.restoreDefaults();
        QVERIFY(!sw->isChecked());
        QCOMPARE(m_ctx->config()->get(QStringLiteral("perf/gpuCanvas"),
                                      true).toBool(), false);
    }

    void gpuColorPipelineSwitchFollowsGpuCanvasAndRestoresDefault() {
        m_cfg->remove(QStringLiteral("perf/gpuCanvas"));
        m_cfg->remove(QStringLiteral("perf/gpuColorPipeline"));
        SettingsDialog dlg(m_ctx);
        auto* canvasSw = dlg.findChild<QCheckBox*>(QStringLiteral("gpuCanvas"));
        auto* colorSw = dlg.findChild<QCheckBox*>(QStringLiteral("gpuColorPipeline"));
        QVERIFY(canvasSw && colorSw);
        QVERIFY(qobject_cast<janus::ui::JanusSwitch*>(colorSw));
        QVERIFY(!colorSw->isChecked());
        QVERIFY(!colorSw->isEnabled());

        canvasSw->toggle();
#if defined(JANUS_ENABLE_QRHI_WIDGET)
        QCOMPARE(colorSw->isEnabled(), canvasSw->isEnabled());
#else
        QVERIFY(!colorSw->isEnabled());
#endif
        colorSw->toggle();
        QCOMPARE(m_ctx->config()->get(QStringLiteral("perf/gpuColorPipeline"),
                                      false).toBool(), true);

        dlg.restoreDefaults();
        QVERIFY(!canvasSw->isChecked());
        QVERIFY(!colorSw->isChecked());
        QVERIFY(!colorSw->isEnabled());
        QCOMPARE(m_ctx->config()->get(QStringLiteral("perf/gpuColorPipeline"),
                                      true).toBool(), false);
    }

    // ---- 设计对齐片6:份数步进器(.pstep)+「已自动保存」闪现(.saved) ----

    void copiesStepperMatchesDesign() {
        for (const char* k : {"print/default/copies"})
            m_cfg->remove(QLatin1String(k));
        SettingsDialog dlg(m_ctx);
        auto* stepper = dlg.findChild<QFrame*>(QStringLiteral("printCopiesStepper"));
        QVERIFY(stepper);
        QVERIFY(stepper->property("janusStepper").toBool());
        auto* copies =
            stepper->findChild<QSpinBox*>(QStringLiteral("printDefaultCopies"));
        QVERIFY(copies);
        QCOMPARE(copies->value(), 1);   // 出厂
        QToolButton* plus = nullptr;
        QToolButton* minus = nullptr;
        for (auto* b : stepper->findChildren<QToolButton*>()) {
            if (b->text() == QStringLiteral("+")) plus = b;
            else minus = b;
        }
        QVERIFY(plus); QVERIFY(minus);
        plus->click();
        plus->click();
        QCOMPARE(copies->value(), 3);
        QCOMPARE(m_ctx->config()->get(QStringLiteral("print/default/copies")).toInt(), 3);
        minus->click();
        QCOMPARE(copies->value(), 2);
        copies->setValue(1);
        minus->click();                 // 下界 1 不越界
        QCOMPARE(copies->value(), 1);
        m_cfg->remove(QStringLiteral("print/default/copies"));
    }

    void stepperAdaptsToFontAndSkipsButtonTabStops() {
        // 复核修正(中2):构造期写死的几何须随 FontChange 重算;±钮退出
        // Tab 链(无焦点态可辨,键盘路径走 spin 上下键)。
        janus::ui::JanusStepper stepper;
        const int h0 = stepper.height();
        for (auto* b : stepper.findChildren<QToolButton*>())
            QCOMPARE(b->focusPolicy(), Qt::NoFocus);
        QFont f = stepper.font();
        f.setPointSizeF(f.pointSizeF() * 1.8);
        stepper.setFont(f);
        QVERIFY(stepper.height() > h0);   // FontChange 重算高度
    }

    void savedTagFlashesOnChanges() {
        SettingsDialog dlg(m_ctx);
        auto* tag = dlg.findChild<QWidget*>(QStringLiteral("savedTag"));
        QVERIFY(tag);
        QVERIFY(!tag->isVisibleTo(&dlg));   // 初始隐藏
        auto* wrap = dlg.findChild<QCheckBox*>(QStringLiteral("wrapAround"));
        QVERIFY(wrap);
        wrap->toggle();
        QVERIFY(tag->isVisibleTo(&dlg));    // 开关变更即闪现
        wrap->toggle();                      // 回写原值,防跨用例污染
        QTRY_VERIFY_WITH_TIMEOUT(!tag->isVisibleTo(&dlg), 5000);   // 到时自隐
        // 分段与下拉同样触发。
        auto* seg = dlg.findChild<janus::ui::SegmentedControl*>(
            QStringLiteral("wheelBehaviorSeg"));
        QVERIFY(seg);
        const int segWas = seg->currentIndex();
        seg->setCurrentIndex(segWas == 0 ? 1 : 0);
        QVERIFY(tag->isVisibleTo(&dlg));
        seg->setCurrentIndex(segWas);   // 回写原值,防跨用例污染
    }

    void screenshotHotkeyCustomRecordSyncsKeysAndTrayPages() {
        for (const char* k : {"screenshot/globalHotkeyEnabled",
                              "screenshot/globalHotkeyPreset",
                              "screenshot/globalHotkeySequence",
                              "keybindings/overrides/com.janus.screenshot.capture-region"}) {
            m_cfg->remove(QLatin1String(k));
        }
        janus::plugin::Command mgrCmd;
        mgrCmd.id = QStringLiteral("com.janus.keybindings.manager");
        mgrCmd.title = QStringLiteral("快捷键管理器");
        mgrCmd.trigger = [] {};
        m_ctx->commands()->registerCommand(mgrCmd);

        QList<bool> suspendEvents;
        const auto subId = m_ctx->eventBus()->subscribe(
            QStringLiteral("screenshot.hotkeySuspend"),
            [&suspendEvents](const QVariantMap& payload) {
                suspendEvents.push_back(payload.value(QStringLiteral("suspended")).toBool());
            });
        const auto unsub = qScopeGuard([&] {
            m_ctx->eventBus()->unsubscribe(subId);
            m_ctx->commands()->unregisterCommand(mgrCmd.id);
            for (const char* k : {"screenshot/globalHotkeyEnabled",
                                  "screenshot/globalHotkeyPreset",
                                  "screenshot/globalHotkeySequence",
                                  "keybindings/overrides/com.janus.screenshot.capture-region"}) {
                m_cfg->remove(QLatin1String(k));
            }
        });

        SettingsDialog dlg(m_ctx);
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        dlg.showPage(QStringLiteral("快捷键"));

        auto* traySw    = dlg.findChild<QCheckBox*>(QStringLiteral("screenshotGlobalHotkey"));
        auto* trayCombo = dlg.findChild<QComboBox*>(QStringLiteral("screenshotHotkeyPreset"));
        auto* trayRec   = dlg.findChild<QPushButton*>(QStringLiteral("screenshotHotkeyRecordBtn"));
        auto* trayHint  = dlg.findChild<QLabel*>(QStringLiteral("screenshotHotkeyHint"));
        auto* keysSw    = dlg.findChild<QCheckBox*>(QStringLiteral("keysScreenshotGlobalHotkey"));
        auto* keysCombo = dlg.findChild<QComboBox*>(QStringLiteral("keysScreenshotHotkeyPreset"));
        auto* keysRec   = dlg.findChild<QPushButton*>(QStringLiteral("keysScreenshotHotkeyRecordBtn"));
        auto* keysHint  = dlg.findChild<QLabel*>(QStringLiteral("keysScreenshotHotkeyHint"));
        QVERIFY(traySw && trayCombo && trayRec && trayHint);
        QVERIFY(keysSw && keysCombo && keysRec && keysHint);
        QVERIFY(traySw->isChecked() && keysSw->isChecked());
        QCOMPARE(trayCombo->currentData().toString(), QStringLiteral("ctrl_shift_s"));
        QCOMPARE(keysCombo->currentData().toString(), QStringLiteral("ctrl_shift_s"));

        QSignalSpy traySpy(&dlg, &SettingsDialog::trayConfigChanged);

        // 1. Negative path: bare typing keys ('S', 'Shift+S') must be rejected without hijacking input;
        //    Esc cancels capture without closing SettingsDialog.
        keysRec->click();
        QCOMPARE(suspendEvents, QList<bool>{true});
        QTest::keyClick(keysRec, Qt::Key_S, Qt::NoModifier);
        QCOMPARE(m_cfg->get(QStringLiteral("screenshot/globalHotkeyPreset"),
                            QStringLiteral("ctrl_shift_s")).toString(),
                 QStringLiteral("ctrl_shift_s"));
        QVERIFY(!keysHint->isHidden());
        QVERIFY(!keysHint->text().isEmpty());

        QTest::keyClick(keysRec, Qt::Key_S, Qt::ShiftModifier);
        QCOMPARE(m_cfg->get(QStringLiteral("screenshot/globalHotkeyPreset"),
                            QStringLiteral("ctrl_shift_s")).toString(),
                 QStringLiteral("ctrl_shift_s"));

        QTest::keyClick(keysRec, Qt::Key_Escape, Qt::NoModifier);
        QVERIFY(dlg.isVisible());   // Esc only cancels hotkey capture, never rejects dialog!
        QCOMPARE(suspendEvents, (QList<bool>{true, false}));

        auto* cfg = m_ctx->config();
        // 2. Happy path: shifted number normalization (Ctrl+Shift+1 delivered as Qt::Key_Exclam)
        //    and arbitrary custom chord (Alt+Q) sync across both pages & keybindings override.
        keysRec->click();
        QTest::keyClick(keysRec, Qt::Key_Exclam, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(cfg->get(QStringLiteral("screenshot/globalHotkeyPreset")).toString(),
                 QStringLiteral("custom"));
        QCOMPARE(cfg->get(QStringLiteral("screenshot/globalHotkeySequence")).toString(),
                 QStringLiteral("Ctrl+Shift+1"));
        QCOMPARE(trayCombo->currentData().toString(), QStringLiteral("custom"));
        QCOMPARE(keysCombo->currentData().toString(), QStringLiteral("custom"));

        keysRec->click();
        QTest::keyClick(keysRec, Qt::Key_Q, Qt::AltModifier);
        QCOMPARE(cfg->get(QStringLiteral("screenshot/globalHotkeyPreset")).toString(),
                 QStringLiteral("custom"));
        QCOMPARE(cfg->get(QStringLiteral("screenshot/globalHotkeySequence")).toString(),
                 QStringLiteral("Alt+Q"));
        QCOMPARE(cfg->get(QStringLiteral("keybindings/overrides/com.janus.screenshot.capture-region")).toString(),
                 QStringLiteral("Alt+Q"));
        QVERIFY(trayCombo->currentText().contains(QStringLiteral("自定义")));
        QCOMPARE(trayCombo->currentText(), keysCombo->currentText());
        QVERIFY(keysHint->isHidden() && trayHint->isHidden());
        QVERIFY(traySpy.count() >= 2);

        // 3. Negative path: OS conflict status event surfaces inline warning on both pages.
        m_ctx->eventBus()->publish(
            QStringLiteral("screenshot.hotkeyStatus"),
            QVariantMap{{QStringLiteral("enabled"), true},
                        {QStringLiteral("ok"), false},
                        {QStringLiteral("nativeText"), QStringLiteral("Alt+Q")}});
        QVERIFY(!keysHint->isHidden() && keysHint->text().contains(QStringLiteral("Alt+Q")));
        QVERIFY(!trayHint->isHidden() && trayHint->text().contains(QStringLiteral("Alt+Q")));

        // 4. External KeybindingsDialog edit syncs back into SettingsDialog live.
        m_ctx->eventBus()->publish(
            QStringLiteral("keybindings.changed"),
            QVariantMap{{QStringLiteral("id"), QStringLiteral("com.janus.screenshot.capture-region")},
                        {QStringLiteral("shortcut"), QStringLiteral("F2")}});
        QCOMPARE(cfg->get(QStringLiteral("screenshot/globalHotkeyPreset")).toString(),
                 QStringLiteral("custom"));
        QCOMPARE(cfg->get(QStringLiteral("screenshot/globalHotkeySequence")).toString(),
                 QStringLiteral("F2"));
        QVERIFY(keysCombo->currentText().contains(QStringLiteral("F2")));
        QCOMPARE(trayCombo->currentText(), keysCombo->currentText());

        // 5. Restore defaults clears custom sequence & override and resets both pages to Ctrl+Shift+S.
        dlg.restoreDefaults();
        QCOMPARE(cfg->get(QStringLiteral("screenshot/globalHotkeyPreset")).toString(),
                 QStringLiteral("ctrl_shift_s"));
        QVERIFY(!cfg->get(QStringLiteral("screenshot/globalHotkeySequence")).isValid());
        QVERIFY(!cfg->get(QStringLiteral("keybindings/overrides/com.janus.screenshot.capture-region")).isValid());
        QCOMPARE(trayCombo->currentData().toString(), QStringLiteral("ctrl_shift_s"));
        QCOMPARE(keysCombo->currentData().toString(), QStringLiteral("ctrl_shift_s"));
        QCOMPARE(trayCombo->count(), 4);
        QCOMPARE(keysCombo->count(), 4);
    }

    // ---- 视觉快照导出(人工目检用,非断言) ----
    // 设 JANUS_SNAPSHOT_DIR 后逐页导出明暗两套 PNG:与真机同一
    // generateStyleSheet/buildPalette,offscreen grab 即所见样式。
    // 未设环境变量时静默通过(不进常规回归的噪声)。
    void exportVisualSnapshotsWhenRequested() {
        const QString dir =
            qEnvironmentVariable("JANUS_SNAPSHOT_DIR");
        if (dir.isEmpty()) return;
        const QPalette savedPal = qApp->palette();
        for (ThemeMode mode : {ThemeMode::Light, ThemeMode::Dark}) {
            qApp->setPalette(janus::uikit::buildPalette(
                mode, ThemeAccent::Viewer));
            qApp->setStyleSheet(janus::uikit::generateStyleSheet(
                mode, ThemeAccent::Viewer, 100));
            m_theme->m_mode = mode;
            SettingsDialog dlg(m_ctx);
            dlg.show();
            auto* nav = dlg.findChild<QListWidget*>(QStringLiteral("settingsNav"));
            QVERIFY(nav);
            const QString tag = (mode == ThemeMode::Dark)
                ? QStringLiteral("dark") : QStringLiteral("light");
            for (int i = 0; i < nav->count(); ++i) {
                nav->setCurrentRow(i);
                QCoreApplication::processEvents();
                dlg.grab().save(QStringLiteral("%1/settings-%2-p%3.png")
                                    .arg(dir, tag).arg(i));
            }
        }
        qApp->setStyleSheet(QString());
        qApp->setPalette(savedPal);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(SettingsDialog, SettingsDialogTest)
#include "SettingsDialogTest.moc"
