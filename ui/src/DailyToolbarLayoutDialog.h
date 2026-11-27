#pragma once

#include "BrandDialog.h"

#include <janus/ui/DailyToolbarLayout.h>

class QLabel;
class QListWidget;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace janus::ui {

// 自定义工具栏(设计稿 B2-06)里的一行工具。
struct ToolbarEditorTool {
    QString id;
    QString label;
    QString iconId;   // IconRepository
    QString tag;      // 行尾小标签(下拉 / 固定位置),读屏同读;固定行留空 = 锁定
    QString note;     // 隐藏列里的提示(插件未加载),警示色
};

// 一份工具栏布局的编辑范围:日常看图整条工具栏,或某个使用模式的专属工具段。
struct ToolbarEditorSpec {
    QString title;                       // 标题栏
    QString modeId = QStringLiteral("daily");
    ToolbarCatalog catalog;
    QList<ToolbarEditorTool> tools;      // catalog 里每个工具的显示信息
    QList<ToolbarEditorTool> leading;    // 布局之前的固定行(模式切换器 …)
    QList<ToolbarEditorTool> trailing;   // 布局之后的固定行(编辑、更多 …)
    QStringList ungroupable;             // 不能并成工具组的(评分星)
    janus::plugin::ThemeMode theme = janus::plugin::ThemeMode::Light;

    static ToolbarEditorSpec daily(janus::plugin::ThemeMode theme = janus::plugin::ThemeMode::Light);
    static ToolbarEditorSpec customDaily(
        const QString& modeName, const QString& modeId,
        janus::plugin::ThemeMode theme = janus::plugin::ThemeMode::Light);
};

// A draft editor: only the caller's Accepted handler persists result().
class DailyToolbarLayoutDialog final : public BrandDialog {
public:
    explicit DailyToolbarLayoutDialog(const DailyToolbarLayout& layout, QWidget* parent = nullptr,
                                      bool unsupportedStoredSchema = false);
    DailyToolbarLayoutDialog(const ToolbarEditorSpec& spec, const DailyToolbarLayout& layout,
                             QWidget* parent = nullptr, bool unsupportedStoredSchema = false);
    [[nodiscard]] DailyToolbarLayout result() const { return m_layout; }

    bool importJsonBytes(const QByteArray& bytes, QString* errorOut = nullptr);
    bool importFromFile(const QString& path, QString* errorOut = nullptr);
    bool exportToFile(const QString& path, QString* errorOut = nullptr);

private:
    void setIoNotice(const QString& text);
    void populate(const QString& selectedId = {});
    void refreshActions();
    void moveSelected(int delta);
    void hideSelected();
    void showSelected();
    void groupSelected();
    void ungroupSelected();
    void dropVisible(const QStringList& ids, QTreeWidgetItem* target, int edge);
    void dropHidden(const QStringList& ids, int targetRow);
    [[nodiscard]] bool canMerge(const QStringList& ids, int targetPosition) const;
    [[nodiscard]] QStringList selectedIds() const;
    [[nodiscard]] int positionOf(const QString& id) const;
    [[nodiscard]] ToolbarEditorTool tool(const QString& id) const;

    ToolbarEditorSpec m_spec;
    DailyToolbarLayout m_layout;
    QTreeWidget* m_visible = nullptr;
    QListWidget* m_hidden = nullptr;
    QPushButton* m_up = nullptr;
    QPushButton* m_down = nullptr;
    QPushButton* m_group = nullptr;
    QPushButton* m_ungroup = nullptr;
    QPushButton* m_hide = nullptr;
    QPushButton* m_show = nullptr;
    QLabel* m_ioNotice = nullptr;
};

} // namespace janus::ui
