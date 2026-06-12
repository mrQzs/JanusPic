#pragma once

#include <QDialog>

class KeybindingsStore;
class QComboBox;
class QKeySequenceEdit;
class QLabel;
class QTableWidget;

namespace janus::plugin { class ICommandRegistry; }

// P08 快捷键管理器：列出 CommandRegistry 全部命令与生效快捷键；
// QKeySequenceEdit 捕获新键，应用前做冲突检测；JSON 导入/导出；预设切换。
// 非模态；store/registry 由插件持有（非拥有指针）。
class KeybindingsDialog final : public QDialog {
    Q_OBJECT
public:
    KeybindingsDialog(KeybindingsStore* store,
                      janus::plugin::ICommandRegistry* registry,
                      QWidget* parent = nullptr);

    void reload();   // 重新拉取命令列表与生效快捷键

private:
    void applyCurrent();   // 冲突检测 + 写覆盖
    void clearCurrent();   // 清除选中命令的覆盖
    QString selectedCommandId() const;

    KeybindingsStore*                m_store    = nullptr;
    janus::plugin::ICommandRegistry* m_registry = nullptr;
    QTableWidget*                    m_table    = nullptr;
    QKeySequenceEdit*                m_edit     = nullptr;
    QLabel*                          m_conflict = nullptr;
    QComboBox*                       m_presets  = nullptr;
};
