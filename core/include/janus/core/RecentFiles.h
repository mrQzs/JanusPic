#pragma once

#include "janus/core/janus_core_export.h"

#include <QString>
#include <QStringList>

namespace janus::base { class IConfigStore; }

namespace janus::core {

// 最近文件 MRU 列表，持久化到 IConfigStore（默认上限 5）。
class JANUS_CORE_API RecentFiles {
public:
    explicit RecentFiles(janus::base::IConfigStore* config,
                         int maxItems = 5,
                         QString key = QStringLiteral("recentFiles"));

    void        add(const QString& path);   // 规范化 -> 置顶 -> 去重(忽略大小写) -> 截断 -> 持久化
    QStringList items() const;               // 由近到远
    void        clear();

private:
    janus::base::IConfigStore* m_config = nullptr;
    int                        m_max = 5;
    QString                    m_key;
};

}  // namespace janus::core
