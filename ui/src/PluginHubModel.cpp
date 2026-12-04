#include <QCoreApplication>
#include "PluginHubModel.h"
#include <QDir>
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
    if (item.missing) return qtTrId("未找到");
    // 运行态(非期望):state 才是本会话实际状态；enabled 仅是「下次启动是否加载」。
    if (item.state == PluginState::Error) return qtTrId("加载失败");
    if (item.state == PluginState::Active) return qtTrId("已启用");
    // 未加载:设成启用的要等下次启动(与快捷编辑菜单「启用后需重启」同一说法)。
    return item.enabled ? qtTrId("启用后需重启") : qtTrId("已禁用");
}

QString hubStatusTone(const HubItem& item) {
    if (item.missing) return QStringLiteral("missing");
    if (item.state == PluginState::Error) return QStringLiteral("fail");
    if (item.state == PluginState::Active) return QStringLiteral("on");
    return item.enabled ? QStringLiteral("restart") : QStringLiteral("off");
}

static QString resolveHubPluginsDir();

QString hubPluginsDir() { return resolveHubPluginsDir(); }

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
        case HubView::Disabled:  // 没在运行、也没设为启用、也不是加载失败或找不到
            return item.state != PluginState::Active && item.state != PluginState::Error
                && !item.enabled && !item.missing;
        case HubView::Problem:   // 加载失败、找不到,或设为启用却还没加载(需重启)
            return item.missing || item.state == PluginState::Error
                || (item.state != PluginState::Active && item.enabled);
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

QString hubCategoryLabel(const HubItem& item) {
    if (item.id.startsWith(QLatin1String("com.janus.ai-"))) return qtTrId("本地 AI");
    // 清单 category 是 edit / tool / experience;老清单与测试夹具写的是中文名,一并认。
    const QString c = item.category.trimmed().toLower();
    if (c == QLatin1String("edit") || c == QString::fromUtf8("编辑")) return qtTrId("编辑");
    if (c == QLatin1String("tool") || c == QString::fromUtf8("工具")) return qtTrId("工具");
    if (c == QLatin1String("experience") || c == QString::fromUtf8("体验")) return qtTrId("体验");
    return item.category.trimmed().isEmpty() ? qtTrId("其他") : item.category.trimmed();
}

QVector<HubTierGroup> groupHubByCategory(const QVector<HubItem>& items) {
    const QStringList order{qtTrId("编辑"), qtTrId("本地 AI"), qtTrId("工具"), qtTrId("体验")};
    QVector<HubTierGroup> groups;
    for (const HubItem& h : items) {
        const QString title = hubCategoryLabel(h);
        HubTierGroup* g = nullptr;
        for (HubTierGroup& cand : groups)
            if (cand.title == title) { g = &cand; break; }
        if (!g) {
            const int rank = order.indexOf(title);
            groups.push_back({rank < 0 ? int(order.size()) : rank, title, {}});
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
    for (const HubItem& h : items) {
        if (h.missing) continue;   // 没扫到的不算「已扫描」
        ++s.scanned;
        if (h.state == PluginState::Active) ++s.enabled;   // 统计运行中数(非期望启停)
        else ++s.disabled;
    }
    return s;
}

QVariantMap rememberPlugins(const QVector<HubItem>& present, QVariantMap known) {
    for (const HubItem& h : present) {
        if (h.missing || h.id.isEmpty()) continue;
        known.insert(h.id, QVariantMap{
            {QStringLiteral("name"), h.name},
            {QStringLiteral("version"), h.version},
            {QStringLiteral("category"), h.category},
            {QStringLiteral("library"), h.libraryPath},
        });
    }
    return known;
}

QVector<HubItem> missingPlugins(const QVector<HubItem>& present, const QVariantMap& known) {
    QVector<HubItem> out;
    for (auto it = known.constBegin(); it != known.constEnd(); ++it) {
        const bool found = std::any_of(present.cbegin(), present.cend(),
                                       [&](const HubItem& h) { return h.id == it.key(); });
        if (found) continue;
        const QVariantMap rec = it.value().toMap();
        HubItem h;
        h.id = it.key();
        h.name = rec.value(QStringLiteral("name")).toString();
        if (h.name.isEmpty()) h.name = h.id;
        h.version = rec.value(QStringLiteral("version")).toString();
        h.category = rec.value(QStringLiteral("category")).toString();
        h.libraryPath = rec.value(QStringLiteral("library")).toString();
        h.missing = true;
        h.enabled = true;
        out.push_back(h);
    }
    return out;
}

static QString resolveHubPluginsDir() {
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
#ifdef Q_OS_MACOS
        QDir(appDir).absoluteFilePath(QStringLiteral("../PlugIns/plugins")),
#endif
        QDir(appDir).absoluteFilePath(QStringLiteral("plugins")),
#ifdef Q_OS_LINUX
        QDir(appDir).absoluteFilePath(QStringLiteral("../lib/januspic/plugins")),
        QStringLiteral("/usr/lib/januspic/plugins"),
#endif
    };
    for (const QString& candidate : candidates) {
        if (QDir(candidate).exists()) return candidate;
    }
    return QDir(appDir).absoluteFilePath(QStringLiteral("plugins"));
}

}  // namespace janus::ui
