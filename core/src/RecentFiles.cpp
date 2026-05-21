#include "janus/core/RecentFiles.h"

#include "janus/base/ConfigStore.h"

#include <QDir>
#include <QFileInfo>

#include <utility>

namespace janus::core {

namespace {
QString normalize(const QString& path) {
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}
}  // namespace

RecentFiles::RecentFiles(janus::base::IConfigStore* config, int maxItems, QString key)
    : m_config(config), m_max(maxItems > 0 ? maxItems : 5), m_key(std::move(key)) {}

QStringList RecentFiles::items() const {
    if (!m_config) return {};
    QStringList list = m_config->get(m_key, QStringList{}).toStringList();
    if (list.size() > m_max) list = list.mid(0, m_max);   // 容忍旧/手改配置超限
    return list;
}

void RecentFiles::add(const QString& path) {
    if (!m_config || path.isEmpty()) return;
    const QString norm = normalize(path);

    QStringList list = items();
    for (int i = list.size() - 1; i >= 0; --i) {
        if (QString::compare(normalize(list.at(i)), norm, Qt::CaseInsensitive) == 0)
            list.removeAt(i);
    }
    list.prepend(norm);
    while (list.size() > m_max) list.removeLast();

    m_config->set(m_key, list);
    m_config->sync();
}

void RecentFiles::clear() {
    if (!m_config) return;
    m_config->remove(m_key);
    m_config->sync();
}

}  // namespace janus::core
