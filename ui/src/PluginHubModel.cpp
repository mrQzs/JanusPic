#include <QCoreApplication>
#include "PluginHubModel.h"
#include <algorithm>

namespace janus::ui {

using janus::plugin::PluginEntry;
using janus::plugin::PluginState;

PluginKind kindForTier(int tier) {
    return tier <= 0 ? PluginKind::View : PluginKind::Edit;
}

QString hubStatusText(const HubItem& item) {
    // 运行态(非期望):state 才是本会话实际状态；enabled 仅是「下次启动是否加载」。
    if (item.state == PluginState::Error) return qtTrId("加载失败");
    return item.state == PluginState::Active ? qtTrId("已启用") : qtTrId("已禁用");
}

QVector<HubItem> toHubItems(const QList<PluginEntry>& entries) {
    QVector<HubItem> out;
    out.reserve(entries.size());
    for (const PluginEntry& e : entries) {
        HubItem h;
        h.id = e.metadata.id;
        h.name = e.metadata.name.isEmpty() ? e.metadata.id : e.metadata.name;
        h.version = e.metadata.version;
        h.author = e.metadata.author;
        h.category = e.metadata.category;
        h.libraryPath = e.libraryPath;
        h.error = e.error;
        h.permissions = e.metadata.permissions;
        h.dependsOn = e.metadata.depends_on;
        h.tier = e.metadata.tier;
        h.kind = kindForTier(e.metadata.tier);
        h.state = e.state;
        h.enabled = e.enabled;
        out.push_back(h);
    }
    return out;
}

bool matchesView(const HubItem& item, HubView view) {
    switch (view) {
        case HubView::Installed: return true;
        case HubView::Enabled:   return item.state == PluginState::Active;   // 本会话运行中
        case HubView::Disabled:  return item.state != PluginState::Active;   // 未加载 / 加载失败
        case HubView::Market:    return false;   // 市场不含已装条目
    }
    return false;
}

bool matchesQuery(const HubItem& item, const QString& query) {
    const QString q = query.trimmed();
    if (q.isEmpty()) return true;
    const QString needle = q.toLower();
    return item.name.toLower().contains(needle)
        || item.id.toLower().contains(needle)
        || item.author.toLower().contains(needle)
        || item.category.toLower().contains(needle);
}

QVector<HubItem> filterHub(const QVector<HubItem>& items, HubView view, const QString& query) {
    QVector<HubItem> out;
    for (const HubItem& h : items)
        if (matchesView(h, view) && matchesQuery(h, query))
            out.push_back(h);
    return out;
}

QVector<HubTierGroup> groupHubByTier(const QVector<HubItem>& items) {
    QVector<HubTierGroup> groups;                 // 保持首次出现的 tier 顺序，最后按 tier 升序稳定排序
    for (const HubItem& h : items) {
        HubTierGroup* g = nullptr;
        for (HubTierGroup& cand : groups)
            if (cand.tier == h.tier) { g = &cand; break; }
        if (!g) {
            groups.push_back({h.tier, QStringLiteral("Tier %1").arg(h.tier), {}});
            g = &groups.back();
        }
        g->rows.push_back(h);
    }
    std::stable_sort(groups.begin(), groups.end(),
                     [](const HubTierGroup& a, const HubTierGroup& b) { return a.tier < b.tier; });
    return groups;
}

HubStats hubStats(const QVector<HubItem>& items) {
    HubStats s;
    s.scanned = int(items.size());
    for (const HubItem& h : items) {
        if (h.state == PluginState::Active) ++s.enabled;   // 统计运行中数(非期望启停)
        else ++s.disabled;
    }
    return s;
}

}  // namespace janus::ui
