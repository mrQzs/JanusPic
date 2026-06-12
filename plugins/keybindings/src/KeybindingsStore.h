#pragma once

#include <QString>
#include <QStringList>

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

private:
    janus::base::IConfigStore*       m_config   = nullptr;
    janus::plugin::ICommandRegistry* m_registry = nullptr;
    janus::plugin::IEventBus*        m_bus      = nullptr;
};
