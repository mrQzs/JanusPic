// 插件中心 · 窗口:本地管理 / 市场切换与共用搜索 / 详情抽屉 / 统计。
// PluginHubWindow 为 ui/src 私有类,直接编译其源文件。offscreen。注入 FakePluginManager。

#include "PluginHubWindow.h"
#include "PluginHubModel.h"
#include "PluginMarketWidget.h"

#include "janus/base/ConfigStore.h"
#include "janus/uikit/ThemeStyleSheet.h"
#include "janus/plugin/PluginManager.h"

#include <QtTest>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCoreApplication>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHash>
#include <QLabel>
#include <QPushButton>
#include <QLineEdit>
#include <QListWidget>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTreeWidget>

using namespace janus::ui;
using janus::plugin::IPluginManager;
using janus::plugin::PluginEntry;
using janus::plugin::PluginState;

namespace {
PluginEntry mkEntry(const QString& id, const QString& name, int tier, bool enabled,
                    PluginState st = PluginState::Active) {
    PluginEntry e;
    e.metadata.id = id;
    e.metadata.name = name;
    e.metadata.tier = tier;
    e.metadata.category = (tier == 0) ? QStringLiteral("体验") : QStringLiteral("编辑");
    e.metadata.permissions = {QStringLiteral("修改显示图(非破坏)")};
    e.enabled = enabled;
    e.state = st;
    return e;
}

// 测试桩:实现 IPluginManager,持 entries 并记录 setPluginEnabled 调用。
class FakePluginManager : public IPluginManager {
public:
    QList<PluginEntry> ents;
    QHash<QString, bool> calls;
    int scans = 0, loads = 0, unloads = 0;
    void scan(const QString&) override { ++scans; }
    int loadAll() override { ++loads; return 0; }
    void unloadAll() override { ++unloads; }
    QList<PluginEntry> entries() const override { return ents; }
    void setPluginEnabled(const QString& id, bool en) override {
        calls[id] = en;
        for (auto& e : ents) if (e.metadata.id == id) e.enabled = en;
    }
    bool isPluginEnabled(const QString& id) const override {
        for (const auto& e : ents) if (e.metadata.id == id) return e.enabled;
        return false;
    }
};

FakePluginManager makeFake() {
    FakePluginManager f;
    f.ents = {
        mkEntry(QStringLiteral("P01"), QStringLiteral("排序筛选"), 0, true),
        mkEntry(QStringLiteral("P13"), QStringLiteral("调色"), 1, true),
        mkEntry(QStringLiteral("P20"), QStringLiteral("红眼消除"), 1, false, PluginState::Error),
    };
    return f;
}
}  // namespace

class PluginHubWindowTest : public QObject {
    Q_OBJECT
private slots:
    void constructsWithDefaults();
    void searchFiltersRows();
    void viewSwitchFiltersRows();
    void toggleCallsSetEnabled();
    void marketShowsStoreAndKeepsLocalViewsSeparate();
    void drawerFillsOnSelect();
    void footStatsText();
    void toggleKeepsActiveVisible();
    void hintMentionsRestart();
    void focusPluginReplacesFiltersAndSelectsExactRow();
    void focusPluginMissingClearsOldDetail();
    void focusPluginRefreshesManagerSnapshot();
    void focusedPluginToggleAcceptsKeyboard();
    void recoveryRescanFindsNewPluginAndReplacesMissingDetail();
    void manualFiltersRemainAfterRecoveryRescan();
    void clearDetailTransitionsAllFiveButtonsAndKvGridCleanup();
    void selectRowUnknownAndDuringMarketView();

    // B11-01「未找到」:窗口记下扫到的插件;记录里有、这次没扫到的列成「未找到」(归异常,
    // 没有启停开关),抽屉给「重新扫描 / 从列表移除」,移除后记录与行都没了。
    void missingPluginListedAndForgettable() {
        class MemConfig final : public janus::base::IConfigStore {
        public:
            QVariant get(const QString& k, const QVariant& d = {}) const override { return m.value(k, d); }
            void set(const QString& k, const QVariant& v) override { m.insert(k, v); }
            void remove(const QString& k) override { m.remove(k); }
            void sync() override {}
            QHash<QString, QVariant> m;
        } cfg;
        cfg.set(QStringLiteral("plugins/known"), QVariantMap{
            {QStringLiteral("com.janus.favorites"),
             QVariantMap{{QStringLiteral("name"), QStringLiteral("收藏")},
                         {QStringLiteral("version"), QStringLiteral("2.0.0")},
                         {QStringLiteral("library"), QStringLiteral("D:/x/favorites.dll")}}}});
        FakePluginManager f = makeFake();
        PluginHubWindow w(&f, nullptr, &cfg);
        QCOMPARE(w.visibleRowCount(), 4);   // 3 个扫到的 + 1 个未找到
        QCOMPARE(cfg.get(QStringLiteral("plugins/known")).toMap().size(), 4);   // 扫到的也记下
        w.setView(HubView::Problem);
        QCOMPARE(w.visibleRowCount(), 2);   // P20(加载失败)+ 收藏(未找到)
        for (QCheckBox* c : w.findChildren<QCheckBox*>())
            QVERIFY(c->property("pluginId").toString() != QStringLiteral("com.janus.favorites"));
        w.selectRow(QStringLiteral("com.janus.favorites"));
        QVERIFY(w.detailText().contains(QStringLiteral("未找到插件")));
        QVERIFY(w.detailText().contains(QStringLiteral("文件不存在")));
        auto* forget = w.findChild<QPushButton*>(QStringLiteral("hubDrawerForget"));
        QVERIFY(forget && forget->isVisibleTo(&w));
        w.selectRow(QStringLiteral("P13"));
        QVERIFY(!forget->isVisibleTo(&w));
        w.selectRow(QStringLiteral("P20"));
        QVERIFY(!forget->isVisibleTo(&w));
        w.selectRow(QStringLiteral("com.janus.favorites"));
        QVERIFY(forget->isVisibleTo(&w));
        w.focusPlugin(QStringLiteral("nonexistent.id"));
        QVERIFY(!forget->isVisibleTo(&w));
        w.setView(HubView::Problem);
        w.setSearch(QString());
        w.selectRow(QStringLiteral("com.janus.favorites"));
        QVERIFY(forget->isVisibleTo(&w));
        forget->click();
        QVERIFY(!forget->isVisibleTo(&w));
        QVERIFY(!cfg.get(QStringLiteral("plugins/known")).toMap().contains(QStringLiteral("com.janus.favorites")));
        QCOMPARE(w.visibleRowCount(), 1);   // 只剩 P20
        // Clicking forget directly when detail is cleared/non-missing must be a no-op.
        w.selectRow(QStringLiteral("P13"));
        forget->click();
        QVERIFY(cfg.get(QStringLiteral("plugins/known")).toMap().contains(QStringLiteral("P13")));
    }

    // P09 底栏:打开插件目录/重新扫描按钮存在,重扫不崩且列表保持。
    void footerActionButtons() {
        FakePluginManager plugins;
        janus::ui::PluginHubWindow w(&plugins);
        auto* openDir = w.findChild<QPushButton*>(QStringLiteral("hubOpenDir"));
        auto* rescan = w.findChild<QPushButton*>(QStringLiteral("hubRescan"));
        QVERIFY(openDir);
        QVERIFY(rescan);
        rescan->click();   // FakePluginManager::scan no-op,重建列表不崩
        QVERIFY(w.findChild<QLabel*>(QStringLiteral("hubFoot")));
    }

    void themeSwitchRefreshesWithoutRecursion() {
        const QPalette origPal = qApp->palette();
        const auto restorePal = qScopeGuard([&] { qApp->setPalette(origPal); });
        FakePluginManager f = makeFake();
        PluginHubWindow w(&f);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.selectRow(QStringLiteral("P13"));
        qApp->setPalette(janus::uikit::buildPalette(janus::plugin::ThemeMode::Dark,
                                                   janus::plugin::ThemeAccent::Viewer));
        QCoreApplication::processEvents();
        qApp->setPalette(janus::uikit::buildPalette(janus::plugin::ThemeMode::Light,
                                                   janus::plugin::ThemeAccent::Viewer));
        QCoreApplication::processEvents();
        auto* icon = w.findChild<QLabel*>(QStringLiteral("hubDrawerIcon"));
        QVERIFY(icon && !icon->pixmap().isNull());
    }
};

void PluginHubWindowTest::constructsWithDefaults() {
    FakePluginManager f = makeFake();
    PluginHubWindow w(&f);
    QCOMPARE(w.visibleRowCount(), 3);                    // 默认 Installed 视图,全部 3 个
    QVERIFY(w.findChild<QListWidget*>(QStringLiteral("hubNav")));
    QVERIFY(w.findChild<QLineEdit*>(QStringLiteral("hubSearch")));
    QVERIFY(w.findChild<QTreeWidget*>(QStringLiteral("hubList")));
    QVERIFY(w.findChild<QLabel*>(QStringLiteral("hubFoot")));
}

void PluginHubWindowTest::searchFiltersRows() {
    FakePluginManager f = makeFake();
    PluginHubWindow w(&f);
    w.setSearch(QStringLiteral("调色"));
    QCOMPARE(w.visibleRowCount(), 1);                    // 仅“调色”命中
}

void PluginHubWindowTest::viewSwitchFiltersRows() {
    FakePluginManager f = makeFake();
    PluginHubWindow w(&f);
    w.setView(HubView::Enabled);
    QCOMPARE(w.visibleRowCount(), 2);                    // P01 + P13 启用非错(P20 Error 排除)
    // B11-01:加载失败归「异常」,「已禁用」只剩没设为启用的。
    w.setView(HubView::Disabled);
    QCOMPARE(w.visibleRowCount(), 0);
    w.setView(HubView::Problem);
    QCOMPARE(w.visibleRowCount(), 1);                    // P20(Error)
}

void PluginHubWindowTest::toggleCallsSetEnabled() {
    FakePluginManager f = makeFake();
    PluginHubWindow w(&f);
    // 找到 P13 行的启停开关并取消勾选
    QCheckBox* sw = nullptr;
    for (QCheckBox* c : w.findChildren<QCheckBox*>())
        if (c->property("pluginId").toString() == QStringLiteral("P13")) { sw = c; break; }
    QVERIFY(sw);
    sw->click();                                         // 由勾选→取消
    QVERIFY(f.calls.contains(QStringLiteral("P13")));
    QCOMPARE(f.calls.value(QStringLiteral("P13")), false);
}

void PluginHubWindowTest::marketShowsStoreAndKeepsLocalViewsSeparate() {
    FakePluginManager f = makeFake();
    PluginHubWindow w(&f);
    QVERIFY(!w.marketShown());
    w.setView(HubView::Market);
    QVERIFY(w.marketShown());
    auto* market = w.findChild<PluginMarketWidget*>(QStringLiteral("pluginMarketWidget"));
    QVERIFY(market);
    QVERIFY(!w.findChild<QWidget*>(QStringLiteral("hubMarketStub")));
    QVERIFY(w.findChild<QWidget*>(QStringLiteral("hubDrawer"))->isHidden());
    QVERIFY(w.findChild<QWidget*>(QStringLiteral("hubLocalFooter"))->isHidden());
    w.setSearch(QStringLiteral("catalog query"));
    QCOMPARE(market->searchText(), QStringLiteral("catalog query"));
    QVERIFY(!w.detailText().contains(QStringLiteral("修改显示图")));
    w.setSearch(QString());
    w.setView(HubView::Installed);
    QVERIFY(!w.marketShown());
    QVERIFY(!w.findChild<QWidget*>(QStringLiteral("hubDrawer"))->isHidden());
    QVERIFY(!w.findChild<QWidget*>(QStringLiteral("hubLocalFooter"))->isHidden());
    QCOMPARE(w.visibleRowCount(), 3);
    w.selectRow(QStringLiteral("P13"));
    QVERIFY(w.detailText().contains(QStringLiteral("修改显示图")));
}

void PluginHubWindowTest::drawerFillsOnSelect() {
    FakePluginManager f = makeFake();
    PluginHubWindow w(&f);
    w.selectRow(QStringLiteral("P13"));
    const QString d = w.detailText();
    QVERIFY(d.contains(QStringLiteral("调色")) || d.contains(QStringLiteral("编辑")));  // 名称或分类
    QVERIFY(d.contains(QStringLiteral("修改显示图(非破坏)")));                          // 权限
    QVERIFY(d.contains(QStringLiteral("进程内完全信任")));
    QVERIFY(d.contains(QStringLiteral("尚非沙箱强制")));
}

void PluginHubWindowTest::footStatsText() {
    FakePluginManager f = makeFake();
    PluginHubWindow w(&f);
    const QString s = w.statsText();
    QVERIFY(s.contains(QStringLiteral("已扫描 3")));
    QVERIFY(s.contains(QStringLiteral("2 已启用")));     // P01 + P13
}

void PluginHubWindowTest::toggleKeepsActiveVisible() {
    // 启停只改「下次启动期望」,不卸载本会话已加载插件:仍 Active 的插件不被立即移出「已启用」。
    FakePluginManager f = makeFake();
    PluginHubWindow w(&f);
    w.setView(HubView::Enabled);
    QCOMPARE(w.visibleRowCount(), 2);            // P01 + P13(state Active）
    QCheckBox* sw = nullptr;
    for (QCheckBox* c : w.findChildren<QCheckBox*>())
        if (c->property("pluginId").toString() == QStringLiteral("P13")) { sw = c; break; }
    QVERIFY(sw);
    sw->click();                                 // 期望关闭 P13(下次启动生效）
    QCoreApplication::processEvents();
    QCOMPARE(f.calls.value(QStringLiteral("P13")), false);   // 期望已持久化
    w.setView(HubView::Enabled);                 // 强制重排,仍按运行态
    QCOMPARE(w.visibleRowCount(), 2);            // P13 本会话仍 Active → 不被移出
}

void PluginHubWindowTest::hintMentionsRestart() {
    FakePluginManager f = makeFake();
    PluginHubWindow w(&f);
    auto* hint = w.findChild<QLabel*>(QStringLiteral("hubHint"));
    QVERIFY(hint);
    QVERIFY(hint->text().contains(QStringLiteral("启动")));    // 明确「下次启动生效」语义
}

void PluginHubWindowTest::focusPluginReplacesFiltersAndSelectsExactRow() {
    auto f = makeFake();
    // A prefix match must not steal selection from the stable requested ID.
    f.ents.prepend(mkEntry(QStringLiteral("P130"), QStringLiteral("Other tool"), 1, true));
    PluginHubWindow w(&f);
    w.setView(HubView::Disabled);
    w.setSearch(QStringLiteral("unrelated old query"));
    QCOMPARE(w.visibleRowCount(), 0);
    w.focusPlugin(QStringLiteral("P13"));
    auto* nav = w.findChild<QListWidget*>(QStringLiteral("hubNav"));
    auto* search = w.findChild<QLineEdit*>(QStringLiteral("hubSearch"));
    auto* list = w.findChild<QTreeWidget*>(QStringLiteral("hubList"));
    QVERIFY(nav); QVERIFY(search); QVERIFY(list);
    QCOMPARE(nav->currentRow(), 0); QCOMPARE(search->text(), QStringLiteral("P13"));
    QCOMPARE(w.visibleRowCount(), 2); QVERIFY(!w.marketShown());
    QVERIFY(list->currentItem());
    QCOMPARE(list->currentItem()->data(0, Qt::UserRole + 1).toString(), QStringLiteral("P13"));
    QVERIFY(list->currentItem()->isSelected());
    QVERIFY(w.detailText().contains(QStringLiteral("调色")));
    QVERIFY(!w.detailText().contains(QStringLiteral("Other tool")));
    QCOMPARE(w.focusWidget(), list);
    QVERIFY(f.calls.isEmpty()); QCOMPARE(f.scans, 0); QCOMPARE(f.loads, 0); QCOMPARE(f.unloads, 0);
}

void PluginHubWindowTest::focusPluginMissingClearsOldDetail() {
    auto f = makeFake();
    f.ents[1].error = QStringLiteral("previous diagnostic must not remain");
    PluginHubWindow w(&f);
    w.focusPlugin(QStringLiteral("P13"));
    QVERIFY(w.detailText().contains(f.ents[1].error));
    w.focusPlugin(QStringLiteral("com.janus.missing"));
    auto* list = w.findChild<QTreeWidget*>(QStringLiteral("hubList"));
    auto* search = w.findChild<QLineEdit*>(QStringLiteral("hubSearch"));
    QVERIFY(list); QVERIFY(search);
    QCOMPARE(w.visibleRowCount(), 0); QVERIFY(!list->currentItem());
    QVERIFY(w.detailText().contains(QStringLiteral("com.janus.missing")));
    QVERIFY(w.detailText().contains(QStringLiteral("未找到插件")));
    QVERIFY(!w.detailText().contains(f.ents[1].error));
    QVERIFY(!w.detailText().contains(QStringLiteral("调色")));
    QCOMPARE(w.focusWidget(), search);
    QVERIFY(f.calls.isEmpty()); QCOMPARE(f.scans, 0);

    PluginHubWindow withoutManager(nullptr);
    withoutManager.focusPlugin(QStringLiteral("com.janus.missing"));
    QCOMPARE(withoutManager.visibleRowCount(), 0);
    QVERIFY(withoutManager.detailText().contains(QStringLiteral("com.janus.missing")));
}

void PluginHubWindowTest::focusPluginRefreshesManagerSnapshot() {
    auto f = makeFake();
    PluginHubWindow w(&f);
    w.focusPlugin(QStringLiteral("P13"));
    QVERIFY(w.detailText().contains(QStringLiteral("已启用")));
    f.ents[1].state = PluginState::Error;
    f.ents[1].enabled = false;
    f.ents[1].metadata.version = QStringLiteral("9.8.7");
    f.ents[1].error = QStringLiteral("new dependency error");
    f.ents.append(mkEntry(QStringLiteral("P99"), QStringLiteral("Newly scanned"), 0, true));
    w.focusPlugin(QStringLiteral("P13"));
    auto* list = w.findChild<QTreeWidget*>(QStringLiteral("hubList"));
    QVERIFY(list); QVERIFY(list->currentItem());
    // B11-01 列:插件 / 分类 / 版本 / 状态(3) / 启用(4)。
    QCOMPARE(list->currentItem()->text(3), QStringLiteral("加载失败"));
    auto* toggle = qobject_cast<QCheckBox*>(list->itemWidget(list->currentItem(), 4));
    QVERIFY(toggle); QVERIFY(!toggle->isChecked());
    QVERIFY(w.detailText().contains(QStringLiteral("9.8.7")));
    QVERIFY(w.detailText().contains(f.ents[1].error));
    QVERIFY(w.statsText().contains(QStringLiteral("已扫描 4")));
    QVERIFY(w.statsText().contains(QStringLiteral("2 已启用")));
    QVERIFY(f.calls.isEmpty()); QCOMPARE(f.scans, 0); QCOMPARE(f.loads, 0); QCOMPARE(f.unloads, 0);
}

void PluginHubWindowTest::focusedPluginToggleAcceptsKeyboard() {
    auto f = makeFake();
    f.ents[1].state = PluginState::Unloaded;
    f.ents[1].enabled = false;
    PluginHubWindow w(&f);
    w.focusPlugin(QStringLiteral("P13"));
    auto* list = w.findChild<QTreeWidget*>(QStringLiteral("hubList"));
    QVERIFY(list); QVERIFY(list->currentItem());
    auto* toggle = qobject_cast<QCheckBox*>(list->itemWidget(list->currentItem(), 4));
    QVERIFY(toggle); QVERIFY(toggle->focusPolicy() & Qt::TabFocus);
    QVERIFY(!toggle->isChecked());
    QTest::keyClick(toggle, Qt::Key_Space);
    QCOMPARE(f.calls.size(), 1); QCOMPARE(f.calls.value(QStringLiteral("P13")), true);
    QCOMPARE(f.ents[1].state, PluginState::Unloaded);
    QCOMPARE(f.loads, 0); QCOMPARE(f.unloads, 0);
    // B11-01:没加载的插件设为启用后,状态字即时改成「启用后需重启」(仍不加载、不重排)。
    QCOMPARE(list->currentItem()->text(3), QStringLiteral("启用后需重启"));
    auto* hint = w.findChild<QLabel*>(QStringLiteral("hubHint"));
    QVERIFY(hint); QVERIFY(hint->text().contains(QStringLiteral("下次启动")));
}

void PluginHubWindowTest::recoveryRescanFindsNewPluginAndReplacesMissingDetail() {
    auto f = makeFake();
    PluginHubWindow w(&f);
    const auto id = QStringLiteral("com.janus.missing");
    w.focusPlugin(id);
    QVERIFY(w.detailText().contains(QStringLiteral("未找到插件")));
    f.ents.append(mkEntry(id, QStringLiteral("Recovered edit tool"), 1, true, PluginState::Loaded));
    auto* rescan = w.findChild<QPushButton*>(QStringLiteral("hubRescan"));
    QVERIFY(rescan); rescan->click();
    auto* list = w.findChild<QTreeWidget*>(QStringLiteral("hubList"));
    QVERIFY(list); QVERIFY(list->currentItem());
    QCOMPARE(list->currentItem()->data(0, Qt::UserRole + 1).toString(), id);
    QCOMPARE(w.visibleRowCount(), 1); QCOMPARE(f.scans, 1);
    QVERIFY(w.detailText().contains(QStringLiteral("Recovered edit tool")));
    QVERIFY(!w.detailText().contains(QStringLiteral("未找到插件")));
    QVERIFY(w.statsText().contains(QStringLiteral("已扫描 4")));
    QVERIFY(w.statsText().contains(QStringLiteral("2 已启用")));
    QVERIFY(f.calls.isEmpty()); QCOMPARE(f.loads, 0); QCOMPARE(f.unloads, 0);
}

void PluginHubWindowTest::manualFiltersRemainAfterRecoveryRescan() {
    auto f = makeFake();
    PluginHubWindow w(&f);
    auto* nav = w.findChild<QListWidget*>(QStringLiteral("hubNav"));
    auto* search = w.findChild<QLineEdit*>(QStringLiteral("hubSearch"));
    auto* rescan = w.findChild<QPushButton*>(QStringLiteral("hubRescan"));
    QVERIFY(nav); QVERIFY(search); QVERIFY(rescan);
    w.focusPlugin(QStringLiteral("P13"));
    nav->setCurrentRow(2); // Real navigation signal, not the host's setView helper.
    rescan->click();
    QCOMPARE(nav->currentRow(), 2);
    QCOMPARE(search->text(), QStringLiteral("P13"));
    QCOMPARE(w.visibleRowCount(), 0);

    w.focusPlugin(QStringLiteral("P13"));
    search->setText(QStringLiteral("P01")); // Real user search must end recovery pinning too.
    rescan->click();
    QCOMPARE(nav->currentRow(), 0);
    QCOMPARE(search->text(), QStringLiteral("P01"));
    QCOMPARE(w.visibleRowCount(), 1);
    QCOMPARE(f.scans, 2); QVERIFY(f.calls.isEmpty());
}

void PluginHubWindowTest::clearDetailTransitionsAllFiveButtonsAndKvGridCleanup() {
    const QString origClip = QGuiApplication::clipboard()->text();
    const auto restoreClip = qScopeGuard([&] { QGuiApplication::clipboard()->setText(origClip); });

    class MemConfig final : public janus::base::IConfigStore {
    public:
        QVariant get(const QString& k, const QVariant& d = {}) const override { return m.value(k, d); }
        void set(const QString& k, const QVariant& v) override { m.insert(k, v); }
        void remove(const QString& k) override { m.remove(k); }
        void sync() override {}
        QHash<QString, QVariant> m;
    } cfg;
    cfg.set(QStringLiteral("plugins/known"), QVariantMap{
        {QStringLiteral("missing.plugin"),
         QVariantMap{{QStringLiteral("name"), QStringLiteral("LostTool")},
                     {QStringLiteral("version"), QStringLiteral("1.0.0")},
                     {QStringLiteral("library"), QStringLiteral("D:/missing/lost.dll")}}}});

    FakePluginManager f;
    PluginEntry disabledUnloaded = mkEntry(QStringLiteral("u.disabled"), QStringLiteral("DisabledTool"),
                                           1, false, PluginState::Unloaded);
    disabledUnloaded.metadata.author = QStringLiteral("Alice");
    disabledUnloaded.metadata.version = QStringLiteral("1.2.3");
    disabledUnloaded.metadata.depends_on = {QStringLiteral("dep.a")};
    disabledUnloaded.libraryPath = QStringLiteral("D:/plugins/disabled.dll");

    PluginEntry enabledUnloaded = mkEntry(QStringLiteral("u.enabled"), QStringLiteral("PendingRestart"),
                                          1, true, PluginState::Unloaded);

    PluginEntry errPlugin = mkEntry(QStringLiteral("err.plugin"), QStringLiteral("BrokenTool"),
                                    1, false, PluginState::Error);
    errPlugin.error = QStringLiteral("DLL load error 193");

    PluginEntry activeMinimal;
    activeMinimal.metadata.id = QStringLiteral("active.minimal");
    activeMinimal.metadata.name = QStringLiteral("MinimalTool");
    activeMinimal.metadata.tier = 0;
    activeMinimal.enabled = true;
    activeMinimal.state = PluginState::Active;
    activeMinimal.error = QStringLiteral("non-fatal warning");

    f.ents = {disabledUnloaded, enabledUnloaded, errPlugin, activeMinimal};
    PluginHubWindow w(&f, nullptr, &cfg);

    auto* btnEnable = w.findChild<QPushButton*>(QStringLiteral("hubDrawerEnable"));
    auto* btnCopy = w.findChild<QPushButton*>(QStringLiteral("hubDrawerCopy"));
    auto* btnRescan = w.findChild<QPushButton*>(QStringLiteral("hubDrawerRescan"));
    auto* btnRestart = w.findChild<QPushButton*>(QStringLiteral("hubDrawerRestart"));
    auto* btnForget = w.findChild<QPushButton*>(QStringLiteral("hubDrawerForget"));
    auto* trustLbl = w.findChild<QLabel*>(QStringLiteral("hubDrawerTrust"));
    QVERIFY(btnEnable && btnCopy && btnRescan && btnRestart && btnForget && trustLbl);

    auto* kvGrid = trustLbl->parentWidget()->findChild<QGridLayout*>();
    QVERIFY(kvGrid && kvGrid->parentWidget());
    QWidget* kvBox = kvGrid->parentWidget();

    // 1) Unloaded + disabled -> only hubDrawerEnable visible, KV grid populated
    w.selectRow(QStringLiteral("u.disabled"));
    QVERIFY(btnEnable->isVisibleTo(&w));
    QVERIFY(!btnCopy->isVisibleTo(&w));
    QVERIFY(!btnRescan->isVisibleTo(&w));
    QVERIFY(!btnRestart->isVisibleTo(&w));
    QVERIFY(!btnForget->isVisibleTo(&w));
    QVERIFY(kvGrid->count() > 0);
    QVERIFY(!kvBox->isHidden());

    // 2) Unloaded + enabled -> only hubDrawerRestart visible, emits restartRequested
    w.selectRow(QStringLiteral("u.enabled"));
    QVERIFY(!btnEnable->isVisibleTo(&w));
    QVERIFY(btnRestart->isVisibleTo(&w));
    QSignalSpy restartSpy(&w, &PluginHubWindow::restartRequested);
    btnRestart->click();
    QCOMPARE(restartSpy.count(), 1);

    // 3) Error -> hubDrawerRescan + hubDrawerCopy visible, copies error text
    w.selectRow(QStringLiteral("err.plugin"));
    QVERIFY(btnRescan->isVisibleTo(&w));
    QVERIFY(btnCopy->isVisibleTo(&w));
    QVERIFY(!btnEnable->isVisibleTo(&w));
    QVERIFY(!btnRestart->isVisibleTo(&w));
    QVERIFY(!btnForget->isVisibleTo(&w));
    btnCopy->click();
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("DLL load error 193"));

    // 4) Missing -> hubDrawerRescan + hubDrawerForget visible
    w.selectRow(QStringLiteral("missing.plugin"));
    QVERIFY(btnRescan->isVisibleTo(&w));
    QVERIFY(btnForget->isVisibleTo(&w));
    QVERIFY(!btnCopy->isVisibleTo(&w));

    // 5) Active with empty optional KV metadata + warning error -> KV hidden, Copy visible
    w.selectRow(QStringLiteral("active.minimal"));
    QVERIFY(btnCopy->isVisibleTo(&w));
    QVERIFY(!btnEnable->isVisibleTo(&w));
    QVERIFY(!btnRescan->isVisibleTo(&w));
    QVERIFY(!btnRestart->isVisibleTo(&w));
    QVERIFY(!btnForget->isVisibleTo(&w));
    QCOMPARE(kvGrid->count(), 0);
    QVERIFY(kvBox->isHidden());
    QVERIFY(w.detailText().contains(QStringLiteral("未声明")));
    QVERIFY(w.detailText().contains(QStringLiteral("non-fatal warning")));
    QVERIFY(!w.detailText().contains(QStringLiteral("DLL load error 193")));
    btnCopy->click();
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("non-fatal warning"));

    // 6) Clicking hubDrawerEnable enables plugin and transitions drawer to hubDrawerRestart
    w.selectRow(QStringLiteral("u.disabled"));
    QVERIFY(btnEnable->isVisibleTo(&w));
    btnEnable->click();
    QCOMPARE(f.calls.value(QStringLiteral("u.disabled")), true);
    QVERIFY(!btnEnable->isVisibleTo(&w));
    QVERIFY(btnRestart->isVisibleTo(&w));
    btnRestart->click();
    QCOMPARE(restartSpy.count(), 2);
}

void PluginHubWindowTest::selectRowUnknownAndDuringMarketView() {
    FakePluginManager f = makeFake();
    PluginHubWindow w(&f);
    w.selectRow(QStringLiteral("P13"));
    const QString before = w.detailText();
    QVERIFY(before.contains(QStringLiteral("调色")));

    // Unknown ID must leave existing detail intact
    w.selectRow(QStringLiteral("unknown.plugin.id"));
    QCOMPARE(w.detailText(), before);

    // While Market view is active, selectRow delegates to Market without mutating local drawer
    w.setView(HubView::Market);
    QVERIFY(w.marketShown());
    w.selectRow(QStringLiteral("P20"));
    w.setView(HubView::Installed);
    QVERIFY(!w.marketShown());
    QCOMPARE(w.detailText(), before);
    w.close();
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(PluginHubWindow, PluginHubWindowTest)
#include "PluginHubWindowTest.moc"
