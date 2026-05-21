#include "janus/base/ConfigStore.h"

#include <QSettings>
#include <utility>

namespace janus::base {

ConfigStore::ConfigStore(QString organization, QString application)
    : m_settings(std::make_unique<QSettings>(QSettings::IniFormat,
                                             QSettings::UserScope,
                                             std::move(organization),
                                             std::move(application))) {}

ConfigStore::~ConfigStore() = default;

QVariant ConfigStore::get(const QString& key, const QVariant& defaultValue) const {
    return m_settings->value(key, defaultValue);
}

void ConfigStore::set(const QString& key, const QVariant& value) {
    m_settings->setValue(key, value);
}

void ConfigStore::remove(const QString& key) {
    m_settings->remove(key);
}

void ConfigStore::sync() {
    m_settings->sync();
}

}  // namespace janus::base
