#include "CullStore.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <utility>

namespace janus::ui {

CullStore::CullStore(janus::base::IConfigStore* config, QString key)
    : m_config(config), m_key(std::move(key)) {
    load();
}

CullRecord CullStore::record(const QString& path) const {
    return m_records.value(path);   // 缺省构造 = {0, None, false}
}

// 写路径统一"写前重载合并":多窗口(浏览器信息面板/对比选片)各持
// 实例同 key,不重载会以旧内存快照全量覆盖别窗新写(Codex 审核中级
// 项)。GUI 单线程,重载→改→存原子于事件循环内,无需锁;读侧
// record() 保持内存快照(对比选片 delegate 每帧调用,不可加 IO),
// 跨窗口显示新鲜度由调用方按需 reload()。

void CullStore::setRating(const QString& path, int rating) {
    if (path.isEmpty()) return;
    load();   // 合并别窗新写
    m_records[path].rating = std::clamp(rating, 0, 5);
    save();
}

void CullStore::setVerdict(const QString& path, Verdict v) {
    if (path.isEmpty()) return;
    load();
    m_records[path].verdict = v;
    save();
}

void CullStore::setBest(const QString& path) {
    if (path.isEmpty()) return;
    load();   // best 全局唯一:基于最新集清旧立新
    for (auto it = m_records.begin(); it != m_records.end(); ++it)
        it.value().best = false;
    m_records[path].best = true;
    save();
}

void CullStore::clearBest() {
    load();
    for (auto it = m_records.begin(); it != m_records.end(); ++it)
        it.value().best = false;
    save();
}

int CullStore::adoptedCount() const {
    int n = 0;
    for (const auto& r : m_records) if (r.verdict == Verdict::Adopt) ++n;
    return n;
}

int CullStore::rejectedCount() const {
    int n = 0;
    for (const auto& r : m_records) if (r.verdict == Verdict::Reject) ++n;
    return n;
}

void CullStore::load() {
    if (!m_config) return;   // 纯内存模式:无后备存储,保持现有记录(勿清)
    m_records.clear();
    const QString js = m_config->get(m_key, QString()).toString();
    if (js.isEmpty()) return;
    const QJsonDocument doc = QJsonDocument::fromJson(js.toUtf8());
    if (!doc.isObject()) return;
    const QJsonObject obj = doc.object();
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        const QJsonArray a = it.value().toArray();   // [rating, verdictInt, best]
        if (a.size() < 3) continue;
        CullRecord r;
        r.rating = std::clamp(a[0].toInt(), 0, 5);
        const int vi = a[1].toInt();
        r.verdict = (vi >= 0 && vi <= 2) ? static_cast<Verdict>(vi) : Verdict::None;
        r.best = a[2].toBool();
        m_records.insert(it.key(), r);
    }
}

void CullStore::save() const {
    if (!m_config) return;
    QJsonObject obj;
    for (auto it = m_records.cbegin(); it != m_records.cend(); ++it) {
        const CullRecord& r = it.value();
        if (r.rating == 0 && r.verdict == Verdict::None && !r.best) continue;   // 不存空记录
        obj.insert(it.key(), QJsonArray{r.rating, int(r.verdict), r.best});
    }
    m_config->set(m_key, QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact)));
}

}  // namespace janus::ui
