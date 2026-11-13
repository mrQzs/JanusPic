#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace janus::base   { class IConfigStore; }
namespace janus::plugin { class ICommandRegistry; class IEventBus; }

// P08 快捷键覆盖存储：以 keybindings/overrides/<command-id> 配置为持久层，
// 写入时通过 keybindings.changed 总线事件通知 UI 重绑（MainWindow 已接线）。
// 冲突检测基于"生效快捷键"（覆盖优先于命令声明）。所有指针非拥有。
class KeybindingsStore {
public:
    KeybindingsStore(janus::base::IConfigStore* config,
                     janus::plugin::ICommandRegistry* registry,
                     janus::plugin::IEventBus* bus);

    // 命令当前生效的快捷键：配置覆盖优先，否则用注册时声明的。
    QString effectiveShortcut(const QString& commandId) const;

    // 与给定快捷键冲突的其它命令 id（按生效快捷键比对；自身除外）；无冲突返回空串。
    QString conflictingCommand(const QString& commandId, const QString& shortcut) const;

    // 写覆盖并广播 keybindings.changed。空 shortcut 表示解除绑定（仍是覆盖）。
    void setOverride(const QString& commandId, const QString& shortcut);

    // 移除覆盖并广播恢复为声明快捷键。
    void clearOverride(const QString& commandId);

    bool hasOverride(const QString& commandId) const;

    // {"version":1,"overrides":{id:shortcut}}；导入对每条执行 setOverride。
    bool exportJson(const QString& outPath) const;
    bool importJson(const QString& inPath);

    // 预设：名称见 presetNames()。"default" 清空全部覆盖；其余按内置映射覆盖
    // 注册表中存在的命令。
    static QStringList presetNames();
    void applyPreset(const QString& name);

    // ---- B11-T2 升级后的快捷键冲突 ----
    // 上次运行时各命令的默认键存成快照;这次某命令的默认键变了(或是新命令),而这个键已被用户
    // 自定给了另一条命令,就是一处冲突。第一次运行(没有快照)不算冲突。
    struct DefaultsConflict {
        QString commandId;       // 新版把键给了它
        QString shortcut;
        QString userCommandId;   // 用户之前自己把这个键给了它
    };
    QVector<DefaultsConflict> defaultsConflicts() const;
    bool hasDefaultsSnapshot() const;
    QString defaultsSnapshotVersion() const;
    // 把当前注册表里的默认键并进快照(插件这次没装载的命令保留旧值,免得下次误判成新命令)。
    void storeDefaultsSnapshot(const QString& version);
    // 选「使用新默认」:用户那条解绑,新命令用默认键;「保留我的设置」:新命令解绑。
    void resolveConflict(const DefaultsConflict& conflict, bool useNewDefault);

private:
    janus::base::IConfigStore*       m_config   = nullptr;
    janus::plugin::ICommandRegistry* m_registry = nullptr;
    janus::plugin::IEventBus*        m_bus      = nullptr;
};
