#pragma once

#include "janus/base/janus_base_export.h"

#include <QMutex>
#include <QString>
#include <QVariant>
#include <memory>

class QSettings;

namespace janus::base {

class JANUS_BASE_API IConfigStore {
public:
    virtual ~IConfigStore() = default;

    virtual QVariant get(const QString& key, const QVariant& defaultValue = {}) const = 0;
    virtual void     set(const QString& key, const QVariant& value) = 0;
    virtual void     remove(const QString& key) = 0;
    virtual void     sync() = 0;
};

class JANUS_BASE_API ConfigStore final : public IConfigStore {
public:
    ConfigStore(QString organization, QString application);
    ~ConfigStore() override;

    QVariant get(const QString& key, const QVariant& defaultValue) const override;
    void     set(const QString& key, const QVariant& value) override;
    void     remove(const QString& key) override;
    void     sync() override;

private:
    mutable QMutex m_mutex;
    std::unique_ptr<QSettings> m_settings;
};

}  // namespace janus::base
