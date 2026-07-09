#pragma once

#include "janus/plugin/janus_plugin_export.h"

#include <QString>
#include <QStringList>

class QJsonObject;

namespace janus::plugin {

struct JANUS_PLUGIN_API PluginMetadata {
    int         manifest_version = 1;
    QString     id;
    QString     name;
    QString     version;
    QString     author;
    QString     license;
    QString     abi          = QStringLiteral("janus-plugin-2.0");
    QString     category;
    int         tier         = 0;
    QString     load_mode    = QStringLiteral("in-process");
    bool        lazy         = true;
    QStringList depends_on;
    QStringList third_party;
    QStringList ui_anchors;
    QStringList permissions;

    bool isValid() const noexcept { return !id.isEmpty() && manifest_version > 0; }

    static PluginMetadata fromJson(const QJsonObject& obj);
};

}  // namespace janus::plugin
