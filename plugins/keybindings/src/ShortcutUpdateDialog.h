#pragma once

#include "KeybindingsStore.h"

#include <QDialog>
#include <QVector>

class QButtonGroup;

namespace janus::plugin { class ICommandRegistry; }

// 设计稿 B11-T2「快捷键更新」:升级后新版默认键撞上了用户自定的键,逐条选
// 「保留我的设置」或「使用新默认」。默认都是保留;关窗也按保留处理,不悄悄改用户的键。
class ShortcutUpdateDialog final : public QDialog {
    Q_OBJECT
public:
    ShortcutUpdateDialog(const QVector<KeybindingsStore::DefaultsConflict>& conflicts,
                         KeybindingsStore* store, janus::plugin::ICommandRegistry* registry,
                         const QString& version, const QString& backupName, QWidget* parent = nullptr);

    bool useNewDefault(int index) const;
    void setUseNewDefault(int index, bool useNew);
    void applyChoices();   // 按当前选择写进快捷键配置

private:
    QVector<KeybindingsStore::DefaultsConflict> m_conflicts;
    KeybindingsStore* m_store = nullptr;
    QVector<QButtonGroup*> m_groups;
};
