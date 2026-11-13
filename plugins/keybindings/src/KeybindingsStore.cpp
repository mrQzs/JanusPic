#include "KeybindingsStore.h"
#include "ShortcutBinding.h"

#include "janus/base/ConfigStore.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVariantMap>

namespace {

constexpr auto kOverridePrefix = "keybindings/overrides/";
constexpr auto kDefaultsSnapshot = "keybindings/defaultsSnapshot";
constexpr auto kDefaultsVersion = "keybindings/defaultsVersion";
constexpr auto kChangedTopic   = "keybindings.changed";

// IConfigStore 没有 contains()：用极不可能出现的哨兵默认值区分"无覆盖"。
const QString kNoOverride = QStringLiteral("\x01\x01janus-no-override");

QString overrideKey(const QString& commandId) {
    return QString::fromLatin1(kOverridePrefix) + commandId;
}

QString canonicalShortcut(const QString& shortcut) {
    if (shortcut.trimmed().isEmpty()) return {};
    return janus::keybindings::canonicalPortableText(shortcut);
}

// 内置预设。default 表示清空全部覆盖；其余映射只对注册表中存在的命令生效，
// 随命令面扩大可持续补充。
struct PresetEntry { const char* commandId; const char* shortcut; };
struct Preset { const char* name; const PresetEntry* entries; int count; };

constexpr PresetEntry kPhotoshopEntries[] = {
    {"com.janus.favorites.toggle", "Ctrl+B"},          // PS 风：书签类用 Ctrl+B
    {"com.janus.favorites.panel",  "Alt+Shift+B"},
};
constexpr PresetEntry kIrfanViewEntries[] = {
    {"com.janus.favorites.toggle", "Shift+F"},         // IrfanView 风：单键系
    {"com.janus.favorites.panel",  "Ctrl+Shift+F"},
};
constexpr Preset kPresets[] = {
    {"default",   nullptr,            0},
    {"photoshop", kPhotoshopEntries,  int(sizeof(kPhotoshopEntries) / sizeof(PresetEntry))},
    {"irfanview", kIrfanViewEntries,  int(sizeof(kIrfanViewEntries) / sizeof(PresetEntry))},
};

}  // namespace

KeybindingsStore::KeybindingsStore(janus::base::IConfigStore* config,
                                   janus::plugin::ICommandRegistry* registry,
                                   janus::plugin::IEventBus* bus)
    : m_config(config), m_registry(registry), m_bus(bus) {}

QString KeybindingsStore::effectiveShortcut(const QString& commandId) const {
    if (m_config) {
        const QString stored =
            m_config->get(overrideKey(commandId), kNoOverride).toString();
        if (stored != kNoOverride) return canonicalShortcut(stored);
    }
    if (m_registry) {
        const auto commands = m_registry->all();
        for (const auto& cmd : commands) {
            if (cmd.id == commandId) return canonicalShortcut(cmd.shortcut);
        }
    }
    return {};
}

QString KeybindingsStore::conflictingCommand(const QString& commandId,
                                             const QString& shortcut) const {
    const QString canonical = canonicalShortcut(shortcut);
    if (canonical.isEmpty() || !m_registry) return {};
    const auto commands = m_registry->all();
    for (const auto& cmd : commands) {
        if (cmd.id == commandId) continue;
        if (effectiveShortcut(cmd.id) == canonical) return cmd.id;
    }
    return {};
}

void KeybindingsStore::setOverride(const QString& commandId, const QString& shortcut) {
    if (!m_config) return;
    const QString canonical = canonicalShortcut(shortcut);
    m_config->set(overrideKey(commandId), canonical);
    m_config->sync();
    if (m_bus) {
        QVariantMap payload;
        payload.insert(QStringLiteral("id"), commandId);
        payload.insert(QStringLiteral("shortcut"), canonical);
        m_bus->publish(QString::fromLatin1(kChangedTopic), payload);
    }
}

void KeybindingsStore::clearOverride(const QString& commandId) {
    if (!m_config) return;
    m_config->remove(overrideKey(commandId));
    m_config->sync();
    if (m_bus) {
        // 广播恢复后的声明键，UI 据此把动作绑回默认。
        QVariantMap payload;
        payload.insert(QStringLiteral("id"), commandId);
        payload.insert(QStringLiteral("shortcut"), effectiveShortcut(commandId));
        m_bus->publish(QString::fromLatin1(kChangedTopic), payload);
    }
}

bool KeybindingsStore::hasOverride(const QString& commandId) const {
    return m_config
           && m_config->get(overrideKey(commandId), kNoOverride).toString() != kNoOverride;
}

bool KeybindingsStore::exportJson(const QString& outPath) const {
    if (!m_registry) return false;
    QJsonObject overrides;
    const auto commands = m_registry->all();
    for (const auto& cmd : commands) {
        if (hasOverride(cmd.id))
            overrides.insert(cmd.id, effectiveShortcut(cmd.id));
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("overrides"), overrides);

    QFile f(outPath);
    if (!f.open(QIODevice::WriteOnly)) return false;
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return true;
}

bool KeybindingsStore::importJson(const QString& inPath) {
    QFile f(inPath);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) return false;
    const QJsonObject overrides =
        doc.object().value(QStringLiteral("overrides")).toObject();
    for (auto it = overrides.constBegin(); it != overrides.constEnd(); ++it)
        setOverride(it.key(), it.value().toString());
    return true;
}

bool KeybindingsStore::hasDefaultsSnapshot() const {
    return m_config && !m_config->get(QString::fromLatin1(kDefaultsSnapshot)).toMap().isEmpty();
}

QString KeybindingsStore::defaultsSnapshotVersion() const {
    return m_config ? m_config->get(QString::fromLatin1(kDefaultsVersion)).toString() : QString();
}

QVector<KeybindingsStore::DefaultsConflict> KeybindingsStore::defaultsConflicts() const {
    QVector<DefaultsConflict> conflicts;
    if (!m_config || !m_registry || !hasDefaultsSnapshot()) return conflicts;
    const QVariantMap previous = m_config->get(QString::fromLatin1(kDefaultsSnapshot)).toMap();
    const auto commands = m_registry->all();
    for (const auto& cmd : commands) {
        const QString key = canonicalShortcut(cmd.shortcut);
        if (key.isEmpty() || hasOverride(cmd.id)) continue;   // 用户已为它自己定过键:不动
        if (previous.contains(cmd.id) && canonicalShortcut(previous.value(cmd.id).toString()) == key) continue;
        for (const auto& other : commands) {
            if (other.id == cmd.id || !hasOverride(other.id)) continue;
            if (effectiveShortcut(other.id) == key) {
                conflicts.push_back({cmd.id, key, other.id});
                break;
            }
        }
    }
    return conflicts;
}

void KeybindingsStore::storeDefaultsSnapshot(const QString& version) {
    if (!m_config || !m_registry) return;
    QVariantMap snapshot = m_config->get(QString::fromLatin1(kDefaultsSnapshot)).toMap();
    const auto commands = m_registry->all();
    for (const auto& cmd : commands) snapshot.insert(cmd.id, canonicalShortcut(cmd.shortcut));
    m_config->set(QString::fromLatin1(kDefaultsSnapshot), snapshot);
    m_config->set(QString::fromLatin1(kDefaultsVersion), version);
    m_config->sync();
}

void KeybindingsStore::resolveConflict(const DefaultsConflict& conflict, bool useNewDefault) {
    if (useNewDefault) {
        setOverride(conflict.userCommandId, QString());
        if (hasOverride(conflict.commandId)) clearOverride(conflict.commandId);
    } else {
        setOverride(conflict.commandId, QString());
    }
}

QStringList KeybindingsStore::presetNames() {
    QStringList names;
    for (const auto& preset : kPresets) names << QString::fromLatin1(preset.name);
    return names;
}

void KeybindingsStore::applyPreset(const QString& name) {
    if (!m_registry) return;
    if (name == QLatin1String("default")) {
        const auto commands = m_registry->all();
        for (const auto& cmd : commands) {
            if (hasOverride(cmd.id)) clearOverride(cmd.id);
        }
        return;
    }
    for (const auto& preset : kPresets) {
        if (name != QLatin1String(preset.name)) continue;
        const auto commands = m_registry->all();
        for (int i = 0; i < preset.count; ++i) {
            const QString id = QString::fromLatin1(preset.entries[i].commandId);
            for (const auto& cmd : commands) {
                if (cmd.id == id) {
                    setOverride(id, QString::fromLatin1(preset.entries[i].shortcut));
                    break;
                }
            }
        }
        return;
    }
}
