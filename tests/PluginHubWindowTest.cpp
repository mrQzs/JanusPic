// 插件中心 · 窗口:本地管理 / 市场切换与共用搜索 / 详情抽屉 / 统计。
// PluginHubWindow 为 ui/src 私有类,直接编译其源文件。offscreen。注入 FakePluginManager。

#include "PluginHubWindow.h"
#include "PluginHubModel.h"
#include "PluginMarketWidget.h"

#include "janus/plugin/PluginManager.h"

#include <QtTest>
#include <QCheckBox>
#include <QCoreApplication>
#include <QHash>
#include <QLabel>
#include <QPushButton>
#include <QLineEdit>
#include <QListWidget>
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
    void scan(const QString&) override {}
    int loadAll() override { return 0; }
    void unloadAll() override {}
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
    w.setView(HubView::Disabled);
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

QTEST_MAIN(PluginHubWindowTest)
#include "PluginHubWindowTest.moc"
