#pragma once

#include "janus/plugin/PluginManager.h"   // PluginEntry / PluginMetadata / PluginState

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>

// 插件中心的纯函数模型层：把已扫描插件投影为可渲染条目，并提供视图过滤 / 搜索 /
// tier 分组 / 统计。全部无 I/O、无 widget，离线可测。
// 范围限定在真实 IPluginManager 能力（本地扫描 + 启停）内；市场为占位，不在本层。
namespace janus::ui {

// B11-01:「已禁用」与「异常」分开(异常 = 加载失败,或已设为启用但本次会话没加载)。
enum class HubView { Installed, Enabled, Disabled, Problem, Market };
enum class PluginKind { View, Edit };                      // tier 0→View(青) / ≥1→Edit(品红)

struct HubItem {
    QString id, name, version, author, category, libraryPath, error;
    QStringList permissions, dependsOn;
    int tier = 0;
    PluginKind kind = PluginKind::View;
    janus::plugin::PluginState state = janus::plugin::PluginState::Unloaded;
    bool enabled = false;
    bool missing = false;   // B11-01「未找到」:以前扫到过,这次插件文件不在了(数据来自上次的记录)
};
struct HubTierGroup { int tier = 0; QString title; QVector<HubItem> rows; };
struct HubStats { int scanned = 0; int enabled = 0; int disabled = 0; };

// Host-only availability projection. Runtime plugin state and the existing
// command remain authoritative; this does not add a plugin capability ABI.
enum class EditDocumentState { NoImage, Busy, Ready };
enum class EditToolBlocker { None, NoImage, Busy, MissingPlugin, DisabledPlugin,
                             RestartRequired, LoadFailed, CommandUnavailable };
struct EditToolAvailability {
    EditToolBlocker blocker = EditToolBlocker::None;
    QString summary, detail;
    bool available() const { return blocker == EditToolBlocker::None; }
};
EditToolAvailability editToolAvailability(const HubItem* item, EditDocumentState document,
                                         bool commandRegistered, bool commandEnabled);

PluginKind kindForTier(int tier);                          // 0→View,≥1→Edit
QString    hubStatusText(const HubItem& item);             // 加载失败 / 已启用 / 启用后需重启 / 已禁用
QString    hubStatusTone(const HubItem& item);             // 同一判定的色调:fail / on / restart / off
QString    hubPluginsDir();                                // <exe>/plugins:插件中心与信息与管理「重新扫描」共用
// B11-01 插件中心按功能分组:编辑 / 本地 AI / 工具 / 体验(AI 插件按 id 前缀归入本地 AI,
// 其余取清单 category;认不出的归「其他」)。
QString    hubCategoryLabel(const HubItem& item);
QVector<HubTierGroup> groupHubByCategory(const QVector<HubItem>& items);
QVector<HubItem> toHubItems(const QList<janus::plugin::PluginEntry>& entries);
bool matchesView(const HubItem& item, HubView view);       // Enabled: enabled&&!Error；Disabled: !enabled||Error
bool matchesQuery(const HubItem& item, const QString& query);  // name/id/author/category 大小写不敏
QVector<HubItem> filterHub(const QVector<HubItem>& items, HubView view, const QString& query);
QVector<HubTierGroup> groupHubByTier(const QVector<HubItem>& items);  // tier 升序，组内保序
HubStats hubStats(const QVector<HubItem>& items);          // 全量（不受视图/搜索影响）

// B11-01「未找到」:known 是以前扫到过的插件记录(id → 名称 / 版本 / 分类 / 库路径,
// 调用方存在配置键 plugins/known 里)。rememberPlugins 把这次扫到的写进记录;
// missingPlugins 给出记录里有、这次没扫到的条目(missing = true)。本层不做 I/O。
QVariantMap rememberPlugins(const QVector<HubItem>& present, QVariantMap known);
QVector<HubItem> missingPlugins(const QVector<HubItem>& present, const QVariantMap& known);

}  // namespace janus::ui
