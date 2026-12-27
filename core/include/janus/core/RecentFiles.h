#pragma once

#include "janus/core/janus_core_export.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

namespace janus::base { class IConfigStore; }

namespace janus::core {

// 最近浏览的一条记录：路径 + 最近一次打开时间。
// 旧配置（无时间映射）读出的条目 lastOpened 为 invalid，调用方归入"更早"。
struct RecentEntry {
    QString   path;
    QDateTime lastOpened;
};

// 最近文件 MRU 列表，持久化到 IConfigStore（默认上限 5）。
// 路径列表存于 key；与之对应的"最近打开时间"映射存于 key+"Times"（路径 -> epoch ms）。
class JANUS_CORE_API RecentFiles {
public:
    explicit RecentFiles(janus::base::IConfigStore* config,
                         int maxItems = 5,
                         QString key = QStringLiteral("recentFiles"));

    void               add(const QString& path, bool syncNow = true);   // 规范化 -> 置顶 -> 去重(忽略大小写) -> 截断 -> 记录时间 -> 持久化
    QStringList        items() const;               // 由近到远（仅路径）
    QList<RecentEntry> entries() const;             // 由近到远（路径 + 最近打开时间，供按时间分组）
    void               clear();
    void               remove(const QString& path);   // 忽略大小写去掉一条(B3-11「从最近列表移除」)

private:
    QString timeKey() const;

    janus::base::IConfigStore* m_config = nullptr;
    int                        m_max = 5;
    QString                    m_key;
};

}  // namespace janus::core
