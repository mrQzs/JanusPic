// 插件中心 · 纯函数模型:kind 推断 / 状态文本 / 投影 / 视图过滤 / 搜索 / tier 分组 / 统计。
// PluginHubModel 为 ui/src 私有类,直接编译其源文件。GUILESS,无 I/O。

#include "PluginHubModel.h"

#include <QtTest>

using namespace janus::ui;
using janus::plugin::PluginEntry;
using janus::plugin::PluginState;

namespace {
HubItem mkItem(const QString& id, int tier, bool enabled,
               PluginState st = PluginState::Active) {
    HubItem h;
    h.id = id; h.name = id; h.tier = tier; h.kind = kindForTier(tier);
    h.enabled = enabled; h.state = st;
    return h;
}
}  // namespace

class PluginHubModelTest : public QObject {
    Q_OBJECT
private slots:
    void kindForTier_byTier();
    void hubStatusText_threeStates();
    void toHubItems_projects();
    void matchesView_enabled();
    void matchesView_disabled();
    void matchesView_installedAll();
    void matchesView_byRuntimeNotEnabled();
    void matchesQuery_caseInsensitive();
    void filterHub_viewAndSearch();
    void groupHubByTier_sortedStable();
    void hubStats_counts();
};

void PluginHubModelTest::kindForTier_byTier() {
    QVERIFY(kindForTier(0) == PluginKind::View);
    QVERIFY(kindForTier(1) == PluginKind::Edit);
    QVERIFY(kindForTier(2) == PluginKind::Edit);
}

void PluginHubModelTest::hubStatusText_threeStates() {
    QCOMPARE(hubStatusText(mkItem("a", 0, true,  PluginState::Active)), QStringLiteral("已启用"));
    QCOMPARE(hubStatusText(mkItem("b", 0, false, PluginState::Loaded)), QStringLiteral("已禁用"));
    QCOMPARE(hubStatusText(mkItem("c", 0, true,  PluginState::Error)),  QStringLiteral("加载失败"));
}

void PluginHubModelTest::toHubItems_projects() {
    PluginEntry e;
    e.metadata.id = QStringLiteral("P13");
    e.metadata.name = QStringLiteral("调色");
    e.metadata.version = QStringLiteral("2.5.0");
    e.metadata.author = QStringLiteral("JanusPic 官方");
    e.metadata.category = QStringLiteral("编辑");
    e.metadata.tier = 1;
    e.metadata.permissions = {QStringLiteral("修改显示图(非破坏)")};
    e.metadata.depends_on = {QStringLiteral("core.image")};
    e.state = PluginState::Active;
    e.enabled = true;
    e.error = QString();
    e.libraryPath = QStringLiteral("/plugins/color/color.dll");

    const QVector<HubItem> items = toHubItems({e});
    QCOMPARE(items.size(), 1);
    const HubItem& h = items[0];
    QCOMPARE(h.id, QStringLiteral("P13"));
    QCOMPARE(h.name, QStringLiteral("调色"));
    QCOMPARE(h.version, QStringLiteral("2.5.0"));
    QCOMPARE(h.author, QStringLiteral("JanusPic 官方"));
    QCOMPARE(h.category, QStringLiteral("编辑"));
    QCOMPARE(h.tier, 1);
    QVERIFY(h.kind == PluginKind::Edit);                 // tier 1 → Edit
    QCOMPARE(h.permissions, QStringList{QStringLiteral("修改显示图(非破坏)")});
    QCOMPARE(h.dependsOn, QStringList{QStringLiteral("core.image")});
    QVERIFY(h.state == PluginState::Active);
    QVERIFY(h.enabled);
    QCOMPARE(h.libraryPath, QStringLiteral("/plugins/color/color.dll"));
}

void PluginHubModelTest::matchesView_enabled() {
    QVERIFY(matchesView(mkItem("a", 0, true, PluginState::Active), HubView::Enabled));
    QVERIFY(!matchesView(mkItem("b", 0, false, PluginState::Loaded), HubView::Enabled));
    QVERIFY(!matchesView(mkItem("c", 0, true, PluginState::Error), HubView::Enabled));  // 错误不算启用
}

void PluginHubModelTest::matchesView_disabled() {
    QVERIFY(matchesView(mkItem("a", 0, false, PluginState::Loaded), HubView::Disabled));
    QVERIFY(matchesView(mkItem("b", 0, true, PluginState::Error), HubView::Disabled));  // 错误归入禁用·异常
    QVERIFY(!matchesView(mkItem("c", 0, true, PluginState::Active), HubView::Disabled));
}

void PluginHubModelTest::matchesView_installedAll() {
    QVERIFY(matchesView(mkItem("a", 0, true, PluginState::Active), HubView::Installed));
    QVERIFY(matchesView(mkItem("b", 0, false, PluginState::Error), HubView::Installed));
}

void PluginHubModelTest::matchesView_byRuntimeNotEnabled() {
    // 关键语义:toggle off 一个仍在运行(Active)的插件 → enabled=false 但 state=Active。
    // 视图/状态须按运行态(state),不按期望(enabled),故它仍属「已启用」,不立即移出。
    const HubItem h = mkItem("x", 1, /*enabled*/ false, PluginState::Active);
    QVERIFY(matchesView(h, HubView::Enabled));
    QVERIFY(!matchesView(h, HubView::Disabled));
    QCOMPARE(hubStatusText(h), QStringLiteral("已启用"));
}

void PluginHubModelTest::matchesQuery_caseInsensitive() {
    HubItem h;
    h.name = QStringLiteral("Color Adjust");
    h.id = QStringLiteral("P13");
    h.author = QStringLiteral("JanusPic");
    h.category = QStringLiteral("Edit");
    QVERIFY(matchesQuery(h, QStringLiteral("color")));    // name 大小写不敏
    QVERIFY(matchesQuery(h, QStringLiteral("p13")));      // id 不敏
    QVERIFY(matchesQuery(h, QStringLiteral("janus")));    // author
    QVERIFY(matchesQuery(h, QStringLiteral("edit")));     // category
    QVERIFY(matchesQuery(h, QString()));                  // 空 query 命中全部
    QVERIFY(!matchesQuery(h, QStringLiteral("watermark")));
}

void PluginHubModelTest::filterHub_viewAndSearch() {
    QVector<HubItem> items = {
        mkItem("调色", 1, true, PluginState::Active),
        mkItem("水印", 1, false, PluginState::Loaded),
        mkItem("调色Pro", 1, true, PluginState::Active),
    };
    const QVector<HubItem> r = filterHub(items, HubView::Enabled, QStringLiteral("调色"));
    QCOMPARE(r.size(), 2);                                // 启用 ∩ 含“调色”
    for (const HubItem& h : r) QVERIFY(h.name.contains(QStringLiteral("调色")));
}

void PluginHubModelTest::groupHubByTier_sortedStable() {
    QVector<HubItem> items = {
        mkItem("e1", 1, true), mkItem("v1", 0, true),
        mkItem("e2", 1, true), mkItem("v2", 0, true),
    };
    const QVector<HubTierGroup> groups = groupHubByTier(items);
    QCOMPARE(groups.size(), 2);
    QCOMPARE(groups[0].tier, 0);                          // tier 升序
    QCOMPARE(groups[1].tier, 1);
    QCOMPARE(groups[0].title, QStringLiteral("Tier 0"));
    QCOMPARE(groups[0].rows[0].id, QStringLiteral("v1")); // 组内保持输入序
    QCOMPARE(groups[0].rows[1].id, QStringLiteral("v2"));
    QCOMPARE(groups[1].rows[0].id, QStringLiteral("e1"));
    QCOMPARE(groups[1].rows[1].id, QStringLiteral("e2"));
}

void PluginHubModelTest::hubStats_counts() {
    QVector<HubItem> items = {
        mkItem("a", 0, true, PluginState::Active),
        mkItem("b", 0, false, PluginState::Loaded),
        mkItem("c", 1, true, PluginState::Error),         // 启用但错误 → 不计 enabled
    };
    const HubStats s = hubStats(items);
    QCOMPARE(s.scanned, 3);
    QCOMPARE(s.enabled, 1);                               // 仅 a
    QCOMPARE(s.disabled, 2);                              // b + c
}

QTEST_GUILESS_MAIN(PluginHubModelTest)
#include "PluginHubModelTest.moc"
