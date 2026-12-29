#include "janus/core/RecentFiles.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/PathSemantics.h"

#include <QDir>
#include <QFileInfo>
#include <QVariantMap>

#include <utility>

namespace janus::core {

namespace {
QString normalize(const QString& path) {
    if (path.size() >= 3 && path.at(0).isLetter() && path.at(1) == QLatin1Char(':')
        && (path.at(2) == QLatin1Char('/') || path.at(2) == QLatin1Char('\\'))) {
        QString unified = path;
        unified.replace(QLatin1Char('\\'), QLatin1Char('/'));
        return QDir::cleanPath(unified);
    }
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}
}  // namespace

RecentFiles::RecentFiles(janus::base::IConfigStore* config, int maxItems, QString key)
    : m_config(config), m_max(maxItems > 0 ? maxItems : 5), m_key(std::move(key)) {}

QString RecentFiles::timeKey() const { return m_key + QStringLiteral("Times"); }

QStringList RecentFiles::items() const {
    if (!m_config) return {};
    QStringList list = m_config->get(m_key, QStringList{}).toStringList();
    if (list.size() > m_max) list = list.mid(0, m_max);   // 容忍旧/手改配置超限
    return list;
}

QList<RecentEntry> RecentFiles::entries() const {
    QList<RecentEntry> out;
    if (!m_config) return out;
    const QStringList list = items();
    const QVariantMap times = m_config->get(timeKey(), QVariantMap{}).toMap();
    out.reserve(list.size());
    for (const QString& p : list) {
        RecentEntry e;
        e.path = p;
        const auto it = times.constFind(p);
        if (it != times.constEnd()) {
            bool ok = false;
            const qint64 ms = it.value().toLongLong(&ok);
            if (ok && ms > 0) e.lastOpened = QDateTime::fromMSecsSinceEpoch(ms);
        }
        out.append(e);
    }
    return out;
}

void RecentFiles::add(const QString& path, bool syncNow) {
    if (!m_config || path.isEmpty()) return;
    const QString norm = normalize(path);

    QStringList list = items();
    for (int i = list.size() - 1; i >= 0; --i) {
        if (janus::base::PathSemantics::samePath(normalize(list.at(i)), norm))
            list.removeAt(i);
    }
    list.prepend(norm);
    while (list.size() > m_max) list.removeLast();

    // 时间映射：记录本次打开时间，并裁剪到当前列表（键为列表中的规范化路径）。
    QVariantMap times = m_config->get(timeKey(), QVariantMap{}).toMap();
    times.insert(norm, QDateTime::currentDateTime().toMSecsSinceEpoch());
    QVariantMap pruned;
    for (const QString& p : list) {
        const auto it = times.constFind(p);
        if (it != times.constEnd()) pruned.insert(p, it.value());
    }

    m_config->set(m_key, list);
    m_config->set(timeKey(), pruned);
    if (syncNow) m_config->sync();
}

void RecentFiles::remove(const QString& path) {
    if (!m_config || path.isEmpty()) return;
    const QString norm = normalize(path);
    QStringList list = items();
    bool changed = false;
    for (int i = list.size() - 1; i >= 0; --i) {
        if (janus::base::PathSemantics::samePath(normalize(list.at(i)), norm)) {
            list.removeAt(i);
            changed = true;
        }
    }
    if (!changed) return;
    QVariantMap times = m_config->get(timeKey(), QVariantMap{}).toMap();
    QVariantMap pruned;
    for (const QString& p : list) {
        const auto it = times.constFind(p);
        if (it != times.constEnd()) pruned.insert(p, it.value());
    }
    m_config->set(m_key, list);
    m_config->set(timeKey(), pruned);
    m_config->sync();
}

void RecentFiles::clear() {
    if (!m_config) return;
    m_config->remove(m_key);
    m_config->remove(timeKey());
    m_config->sync();
}

}  // namespace janus::core
