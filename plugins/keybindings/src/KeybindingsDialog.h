#pragma once

#include <QDialog>
#include <QSet>
#include <QStringList>

class KeybindingsStore;
class QButtonGroup;
class QComboBox;
class QFrame;
class QKeySequenceEdit;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QToolButton;

namespace janus::plugin { class ICommandRegistry; }

// P08 / B10-08 快捷键管理器：列出 CommandRegistry 全部命令与生效快捷键(按键画成键帽)、
// 所在菜单;顶栏搜索命令或按键 + 全部 / 已修改 / 冲突筛选 + 预设 / 导入 / 导出。
// 有两条命令抢同一组键时顶部出冲突横幅(保留给其一 / 给另一个换键)。
// QKeySequenceEdit 捕获新键，应用前做冲突检测。非模态；store/registry 由插件持有（非拥有指针）。
class KeybindingsDialog final : public QDialog {
    Q_OBJECT
public:
    KeybindingsDialog(KeybindingsStore* store,
                      janus::plugin::ICommandRegistry* registry,
                      QWidget* parent = nullptr);

    void reload();   // 重新拉取命令列表与生效快捷键

private:
    void applyCurrent();       // 冲突检测 + 写覆盖
    void clearCurrent();       // 清除选中命令的覆盖
    void refreshConflicts();   // 统计抢同一组键的命令 → 行标记、横幅、筛选计数
    void applyFilter();        // 搜索词 + 全部 / 已修改 / 冲突
    void selectCommand(const QString& id);
    QString selectedCommandId() const;
    QString titleOf(const QString& id) const;

    KeybindingsStore*                m_store    = nullptr;
    janus::plugin::ICommandRegistry* m_registry = nullptr;
    QLineEdit*                       m_search   = nullptr;
    QButtonGroup*                    m_filter   = nullptr;   // 0 全部 / 1 已修改 / 2 冲突
    QToolButton*                     m_conflictChip = nullptr;
    QFrame*                          m_banner   = nullptr;
    QLabel*                          m_bannerText = nullptr;
    QPushButton*                     m_keepFirst  = nullptr;
    QPushButton*                     m_rebindSecond = nullptr;
    QStringList                      m_bannerPair;   // 横幅里的两条命令 id
    QSet<QString>                    m_conflictIds;
    int                              m_conflictGroups = 0;
    QTableWidget*                    m_table    = nullptr;
    QKeySequenceEdit*                m_edit     = nullptr;
    QLabel*                          m_conflict = nullptr;
    QComboBox*                       m_presets  = nullptr;
    QLabel*                          m_count    = nullptr;
};
