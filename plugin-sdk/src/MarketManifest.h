#pragma once

#include "janus/plugin/PluginMarketplace.h"

#include <QJsonValue>

// Private, side-effect-free wire-format validation. Signature verification and
// installation authorization belong to Store, never to the JSON parser.
namespace janus::plugin::market::detail {

inline constexpr qint64 MiB = 1024 * 1024;
inline bool stopped(const std::atomic_bool* flag) {
    return flag && flag->load(std::memory_order_relaxed);
}

QString hash(const QByteArray& bytes);
bool sha(const QString& value);
bool idValid(const QString& id);
bool versionValid(const QString& version);
bool newer(const QString& a, const QString& b);
bool integer(const QJsonValue& value, qint64 minimum, qint64 maximum);
bool validDownloadUrl(const QUrl& url);
bool sameHost(const Host& a, const Host& b);
bool sameMetadata(const PluginMetadata& a, const PluginMetadata& b);
#ifndef JANUS_HOST_PLATFORM
#define JANUS_HOST_PLATFORM "windows-x64"
#endif

QString hostFingerprint(const Host& host);
QString expectedLibrarySuffix(const QString& platform);
QString expectedLibraryName(const QString& pluginId, const QString& platform);
bool validLibraryBinary(const QByteArray& bytes, const QString& platform);

struct PayloadFile { QString path, sha256; qint64 size = 0; QByteArray bytes; };
struct Package { PluginMetadata metadata; Host host; QList<PayloadFile> files; QString error; };

Package parsePackage(const QByteArray& bytes, const Host& host, const std::atomic_bool* cancel);
Catalog parseCatalog(const QByteArray& bytes, const QDateTime& now, bool enforceExpiry = true);

} // namespace janus::plugin::market::detail
