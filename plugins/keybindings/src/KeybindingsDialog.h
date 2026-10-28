#pragma once

#include <QDialog>
#include <QSet>
#include <QStringList>

class KeybindingsStore;
class QButtonGroup;
class QComboBox;
class QFrame;
class QKeyEvent;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QToolButton;

namespace janus::plugin { class ICommandRegistry; }

// P08 / B10-08 快捷键管理器：列出 CommandRegistry 全部命令与生效快捷键(按键画成键帽)、
// 所在菜单;顶栏搜索命令或按键 + 全部 / 已修改 / 冲突筛选 + 预设 / 导入 / 导出。
// 有两条命令抢同一组键时顶部出冲突横幅(保留给其一 / 给另一个换键)。
// 双击一行(或 Enter / F2)就在快捷键单元格里录新键:按下即查冲突,不冲突立即生效;
// Esc 取消,Backspace 清除。非模态；store/registry 由插件持有（非拥有指针）。
class KeybindingsDialog final : public QDialog {
    Q_OBJECT
public:
    KeybindingsDialog(KeybindingsStore* store,
                      janus::plugin::ICommandRegistry* registry,
                      QWidget* parent = nullptr);

    void reload();   // 重新拉取命令列表与生效快捷键

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void startCapture(int row);
    void endCapture();
    void captureKey(QKeyEvent* event);   // 录制中的按键:修饰键只更新显示,其它键查冲突后应用
    void showHint(const QString& text = {}, bool problem = false);   // 空串 = 当前状态的默认说明
    void showContextMenu(const QPoint& pos);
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
    QString                          m_captureId;   // 正在录新键的命令(空 = 没在录)
    QLabel*                          m_hint     = nullptr;
    QComboBox*                       m_presets  = nullptr;
    QLabel*                          m_count    = nullptr;
};
