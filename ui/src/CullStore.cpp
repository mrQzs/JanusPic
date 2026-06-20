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

void CullStore::setRating(const QString& path, int rating) {
    if (path.isEmpty()) return;
    m_records[path].rating = std::clamp(rating, 0, 5);
    save();
}

void CullStore::setVerdict(const QString& path, Verdict v) {
    if (path.isEmpty()) return;
    m_records[path].verdict = v;
    save();
}

void CullStore::setBest(const QString& path) {
    if (path.isEmpty()) return;
    for (auto it = m_records.begin(); it != m_records.end(); ++it)
        it.value().best = false;
    m_records[path].best = true;
    save();
}

void CullStore::clearBest() {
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
    m_records.clear();
    if (!m_config) return;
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
