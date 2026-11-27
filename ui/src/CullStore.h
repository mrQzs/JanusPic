#pragma once

#include "janus/base/ConfigStore.h"

#include <QHash>
#include <QString>

namespace janus::ui {

enum class Verdict { None, Adopt, Reject };
struct CullRecord { int rating = 0; Verdict verdict = Verdict::None; bool best = false; };

// 对比选片裁决存储：路径 -> {评分/采用淘汰/最佳}，经 IConfigStore 单键 JSON 持久化。
// config==nullptr 时纯内存（不持久，不崩）。多实例同 key 并存安全:
// 写路径先重载合并再保存;读侧为内存快照,需要跨窗口新鲜度时 reload()。
class CullStore {
public:
    explicit CullStore(janus::base::IConfigStore* config,
                       QString key = QStringLiteral("compareCull"));
    void reload() { load(); }   // 拉取别窗口的最新写入(读侧按需)
    CullRecord record(const QString& path) const;
    void setRating(const QString& path, int rating);   // 钳 0..5
    void setVerdict(const QString& path, Verdict v);
    void setBest(const QString& path);                 // 互斥：清其余
    void clearBest();
    int  adoptedCount() const;
    int  rejectedCount() const;
    const QHash<QString, CullRecord>& allRecords() const noexcept { return m_records; }

private:
    void load();
    void save() const;
    janus::base::IConfigStore* m_config = nullptr;
    QString m_key;
    QHash<QString, CullRecord> m_records;
};

}  // namespace janus::ui
