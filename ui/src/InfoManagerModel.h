#pragma once

#include "janus/core/ImageMetadata.h"
#include "janus/core/RecentFiles.h"
#include "janus/plugin/PluginManager.h"

#include <QDate>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVector>

// 信息与管理对话框的纯函数模型层：把属性 EXIF / 浏览历史 / 已装插件
// 整理成可直接渲染的分组结构。全部无 I/O、无 widget，离线可测。
namespace janus::ui {

// ---- 属性 ----
struct PropertyRow   { QString key; QString value; bool mono = false; };
struct PropertyGroup { QString title; QVector<PropertyRow> rows; };
// 「基本」组恒在且文件名为首行；其余按 ExifGroup{基本/相机/镜头/GPS/杂项}，空组不产出。
QVector<PropertyGroup> groupImageProperties(const QString& fileName,
                                            const janus::core::ImageMetadata& meta);
// 可派生标签：格式（扩展名大写，JPG→JPEG）+「含 GPS」。
QStringList deriveTags(const janus::core::ImageMetadata& meta, const QString& fileName);
// 字节 → "512 B" / "1.5 KB" / "3.8 MB" / "2.0 GB"（纯格式化）。
QString formatFileSize(qint64 bytes);

// ---- 历史 ----
enum class HistoryBucket { Today, Yesterday, ThisWeek, Earlier };
struct HistoryRow   { QString path; QString fileName; QString timeText; };
struct HistoryGroup { HistoryBucket bucket; QString title; QVector<HistoryRow> rows; };
// 4 桶对齐设计：days<=0 今天（含异常未来）/ ==1 昨天 / 2..7 本周 / 其余及无效 更早。
HistoryBucket historyBucketOf(const QDateTime& when, const QDate& today);
QVector<HistoryGroup> groupRecent(const QList<janus::core::RecentEntry>& entries,
                                  const QDate& today);

// ---- 插件 ----
struct PluginRow {
    QString id, name, version, author, category, statusText, error, libraryPath;
    bool enabled = false;
};
struct PluginGroup { int tier = 0; QString title; QVector<PluginRow> rows; };
// 按 metadata.tier 升序分组，组内保序；标题 "Tier N"。
QVector<PluginGroup> groupPluginsByTier(const QList<janus::plugin::PluginEntry>& entries);
// PluginState → 中文（自 PluginManagerDialog 迁入）。
QString pluginStateText(janus::plugin::PluginState state);

}  // namespace janus::ui
