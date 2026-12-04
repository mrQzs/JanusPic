#pragma once

#include "janus/plugin/PluginManager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <functional>

namespace janus::plugin::detail {

inline void scanOhosRawfilePlugins(
    const QString& pluginsDir,
    QList<PluginEntry>& entries,
    bool trustPolicyEnabled,
    const QSet<QString>& trustedIds,
    const std::function<bool(const QString&)>& isEnabled) {
#ifdef Q_OS_OHOS
    // On HarmonyOS HAP bundles, native shared libraries live flat under
    // libs/<abi>/libjanus_plugin_<shortid>.so while manifests reside under
    // rawfile/plugins/<id>/plugin.json.
    QDir libDir(pluginsDir);
    if (!libDir.exists()) return;
    QDir rawfileRoot(QDir(pluginsDir).absoluteFilePath(QStringLiteral("../rawfile/plugins")));
    if (!rawfileRoot.exists())
        rawfileRoot = QDir(QDir(pluginsDir).absoluteFilePath(QStringLiteral("rawfile/plugins")));
    if (!rawfileRoot.exists()) return;

    const auto subdirs = rawfileRoot.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const auto& sub : subdirs) {
        const QString id = sub.fileName();
        if (std::any_of(entries.cbegin(), entries.cend(), [&](const PluginEntry& e) { return e.metadata.id == id; }))
            continue;
        const QString manifestPath = QDir(sub.canonicalFilePath()).absoluteFilePath(QStringLiteral("plugin.json"));
        QFile f(manifestPath);
        if (!f.open(QIODevice::ReadOnly) || f.size() <= 0 || f.size() > 1024 * 1024) continue;
        QJsonParseError err{};
        const auto doc = QJsonDocument::fromJson(f.read(1024 * 1024 + 1), &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) continue;

        PluginEntry entry;
        entry.metadata = PluginMetadata::fromJson(doc.object());
        if (!entry.metadata.isValid()) continue;
        entry.manifestPath = QFileInfo(manifestPath).canonicalFilePath();
        const QString shortId = entry.metadata.id.section(QLatin1Char('.'), -1);
        const QString flatSo = libDir.absoluteFilePath(QStringLiteral("libjanus_plugin_%1.so").arg(shortId));
        if (QFileInfo::exists(flatSo))
            entry.libraryPath = QFileInfo(flatSo).canonicalFilePath();
        entry.state = PluginState::Unloaded;
        if (trustPolicyEnabled && !trustedIds.contains(entry.metadata.id)) {
            entry.state = PluginState::Error;
            entry.error = QStringLiteral("plugin is not trusted by this host");
        }
        entry.enabled = isEnabled(entry.metadata.id);
        entries.append(std::move(entry));
    }
#else
    Q_UNUSED(pluginsDir);
    Q_UNUSED(entries);
    Q_UNUSED(trustPolicyEnabled);
    Q_UNUSED(trustedIds);
    Q_UNUSED(isEnabled);
#endif
}

}  // namespace janus::plugin::detail
