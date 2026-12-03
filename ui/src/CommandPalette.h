#pragma once

#include "CommandPaletteModel.h"

#include <QColor>
#include <QList>
#include <QStringList>
#include <QWidget>

class QFrame;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;

namespace janus::core { class ICoreContext; }

namespace janus::ui {

struct PaletteColors {
    QColor text       = QColor(0x20, 0x22, 0x26);
    QColor textFaint  = QColor(0x8a, 0x8f, 0x98);
    QColor accent     = QColor(0x00, 0x72, 0xa8);   // accent.ink:选中标题、命中字、选中标
    QColor accentFill = QColor(0x52, 0xe4, 0xfc);   // accent.fill:选中行图标块
    QColor accentSoft = QColor(0xdd, 0xf7, 0xfc);
    QColor onAccent   = QColor(0xff, 0xff, 0xff);
    QColor sunken     = QColor(0xf1, 0xf2, 0xf4);
    QColor hairline   = QColor(0xe2, 0xe4, 0xe8);
    QColor warning    = QColor(0x9a, 0x58, 0x00);
    QColor hover      = QColor(0xf1, 0xf2, 0xf4);
};

// 看图态命令面板浮层：MainWindow 的子控件，覆盖整窗 + scrim。内部类（非导出）。
class CommandPalette : public QWidget {
    Q_OBJECT
public:
    explicit CommandPalette(janus::core::ICoreContext* ctx, QWidget* parent = nullptr);

    void setCommands(const QList<PaletteCommand>& cmds);
    void setRecentIds(const QStringList& ids);
    void popup(const QString& query = {});   // 取主题色 → 覆盖整窗 → 填查询 → 重建 → 显示 → 聚焦搜索

    // ---- 测试钩子 ----
    int     rowCountForTest() const;          // 列表总行数（含分组头）
    int     commandRowCountForTest() const;   // 可选命令行数
    QString currentTitleForTest() const;      // 当前选中命令标题（无则 ""）
    void    setQueryForTest(const QString& q);
    bool    activateCurrentForTest();         // 执行当前；有命令触发返回 true
    void    activateRowForTest(int row);      // 模拟点击第 row 行（验证非命令行不误触发）
    const PaletteColors& colorsForTest() const { return m_colors; }

signals:
    void commandExecuted(const QString& id);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    bool eventFilter(QObject*, QEvent*) override;

private:
    void rebuild();
    void applyTheme();
    void positionPanel();
    void moveSelection(int dir);
    void selectFirstCommand();
    bool executeItem(QListWidgetItem* it);   // 执行指定行（按可选性守卫）
    void executeCurrent();                   // = executeItem(当前行)
    void dismiss();
    void jumpToCategory(const QString& category);   // 功能组卡片:滚到该组并选中首条
    QWidget* buildGroupGrid(const QList<QPair<QString, QString>>& groups);

    janus::core::ICoreContext* m_ctx = nullptr;
    QFrame*      m_panel  = nullptr;
    QFrame*      m_searchRow  = nullptr;   // 片1:搜索行容器(底 hairline)
    QLabel*      m_searchIcon = nullptr;   // 片1:20px 放大镜
    QLabel*      m_modePill   = nullptr;   // 片1:「命令」accent pill
    QLabel*      m_escChip    = nullptr;   // 片1:Esc kbd chip
    QLineEdit*   m_search = nullptr;
    QListWidget* m_list   = nullptr;
    QFrame*      m_foot   = nullptr;   // 片2:页脚容器(hint chips+计数)
    QList<QWidget*> m_hints;           // 片2:三组 hint(窄面板按序折叠)
    QLabel*      m_count  = nullptr;

    QList<PaletteCommand> m_commands;
    QList<QMetaObject::Connection> m_actionConnections;
    QList<QPointer<QMenu>> m_observedMenus;
    QStringList           m_recentIds;
    QColor                m_scrim;
    PaletteColors         m_colors;
};

}  // namespace janus::ui
