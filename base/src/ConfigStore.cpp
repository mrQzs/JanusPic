#include "janus/base/ConfigStore.h"

#include <QMutexLocker>
#include <QSettings>
#include <utility>

namespace janus::base {

ConfigStore::ConfigStore(QString organization, QString application)
    : m_settings(std::make_unique<QSettings>(QSettings::IniFormat,
                                             QSettings::UserScope,
                                             std::move(organization),
                                             std::move(application))) {}

ConfigStore::~ConfigStore() {
    QMutexLocker locker(&m_mutex);
    m_settings.reset();
}

QVariant ConfigStore::get(const QString& key, const QVariant& defaultValue) const {
    QMutexLocker locker(&m_mutex);
    return m_settings->value(key, defaultValue);
}

void ConfigStore::set(const QString& key, const QVariant& value) {
    QMutexLocker locker(&m_mutex);
    m_settings->setValue(key, value);
}

void ConfigStore::remove(const QString& key) {
    QMutexLocker locker(&m_mutex);
    m_settings->remove(key);
}

void ConfigStore::sync() {
    QMutexLocker locker(&m_mutex);
    m_settings->sync();
}

}  // namespace janus::base
