#include "janus/plugin/PluginMetadata.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>

namespace janus::plugin {

namespace {
QStringList toStringList(const QJsonValue& v) {
    QStringList out;
    if (v.isArray()) {
        for (const auto& item : v.toArray()) {
            out << item.toString();
        }
    }
    return out;
}
}  // namespace

PluginMetadata PluginMetadata::fromJson(const QJsonObject& obj) {
    PluginMetadata m;
    m.manifest_version = obj.value(QStringLiteral("manifest_version")).toInt(1);
    m.id               = obj.value(QStringLiteral("id")).toString();
    m.name             = obj.value(QStringLiteral("name")).toString();
    m.version          = obj.value(QStringLiteral("version")).toString();
    m.author           = obj.value(QStringLiteral("author")).toString();
    m.license          = obj.value(QStringLiteral("license")).toString();
    m.abi              = obj.value(QStringLiteral("abi")).toString(m.abi);
    m.category         = obj.value(QStringLiteral("category")).toString();
    m.tier             = obj.value(QStringLiteral("tier")).toInt(0);
    m.load_mode        = obj.value(QStringLiteral("load_mode")).toString(m.load_mode);
    m.lazy             = obj.value(QStringLiteral("lazy")).toBool(true);
    m.depends_on       = toStringList(obj.value(QStringLiteral("depends_on")));
    m.third_party      = toStringList(obj.value(QStringLiteral("third_party")));
    m.ui_anchors       = toStringList(obj.value(QStringLiteral("ui_anchors")));
    m.permissions      = toStringList(obj.value(QStringLiteral("permissions")));
    return m;
}

}  // namespace janus::plugin
