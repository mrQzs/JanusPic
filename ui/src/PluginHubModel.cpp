#include <QCoreApplication>
#include "PluginHubModel.h"
#include <algorithm>

namespace janus::ui {

using janus::plugin::PluginEntry;
using janus::plugin::PluginState;

EditToolAvailability editToolAvailability(const HubItem* item, EditDocumentState document,
                                          bool commandRegistered, bool commandEnabled) {
    if (document == EditDocumentState::NoImage)
        return {EditToolBlocker::NoImage, qtTrId("请先打开图片"), qtTrId("打开图片后即可使用编辑工具。")};
    if (document == EditDocumentState::Busy)
        return {EditToolBlocker::Busy, qtTrId("正在加载或编辑"), qtTrId("请等待图片加载完成，或先完成当前编辑、保存操作。")};
    if (item && item->state == PluginState::Error)
        return {EditToolBlocker::LoadFailed, qtTrId("插件加载失败"), item->error.isEmpty()
            ? qtTrId("请在插件中心查看加载状态，检查插件后重启应用。") : item->error};
    // 'enabled' is the next-launch preference. Turning off an active plugin
    // does not unload it or invalidate its command during this session.
    if (item && item->state != PluginState::Active) {
        if (!item->enabled)
            return {EditToolBlocker::DisabledPlugin, qtTrId("插件已禁用"), qtTrId("请在插件中心启用此插件，然后重启应用。")};
        return {EditToolBlocker::RestartRequired, qtTrId("启用后需重启"), qtTrId("插件已设为启用，但本次会话尚未加载。请重启应用。")};
    }
    // A registered host/test command can exist without a scanned plugin entry.
    // In particular OCR's language-pack recovery stays inside its real command.
    if (commandRegistered && commandEnabled)
        return {EditToolBlocker::None, qtTrId("可使用"), qtTrId("此工具已就绪；可在插件中心查看和管理。")};
    if (!item && !commandRegistered)
        return {EditToolBlocker::MissingPlugin, qtTrId("未找到插件"), qtTrId("请在插件中心检查此插件是否已安装，或重新扫描本地插件。")};
    return {EditToolBlocker::CommandUnavailable, qtTrId("工具暂不可用"), commandRegistered
        ? qtTrId("此工具在当前状态下暂不可用，请完成当前操作后重试。")
        : qtTrId("插件未提供此工具命令，请在插件中心检查加载状态或重启应用。")};
}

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
