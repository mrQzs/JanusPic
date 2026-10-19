#pragma once

#include "PluginHubModel.h"

#include <QVector>
#include <QWidget>

class QLabel;
class QLineEdit;
class QListWidget;
class QStackedWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace janus::plugin { class IPluginManager; }

namespace janus::ui {

class PluginMarketWidget;

// 插件中心窗口:独立呈现已安装插件管理(导航分视图 + 搜索 + tier 分组 + 启停 + 详情 + 统计)。
// 已安装列表由 PluginHubModel 投影；市场使用独立的异步 Store 页面。
// 内部非导出类,仅 MainWindow 使用。
class PluginHubWindow : public QWidget {
    Q_OBJECT
public:
    explicit PluginHubWindow(janus::plugin::IPluginManager* plugins, QWidget* parent = nullptr);

    // ── 可测种子(不依赖鼠标/真实插件 DLL)──────────────────────────────
    void setView(HubView v);
    void setSearch(const QString& q);
    int  visibleRowCount() const;          // 主列表当前可见插件行数(不含 tier 分组头)
    QString statsText() const;             // 底栏统计文本
    void selectRow(const QString& id);     // 选中某插件 → 填充详情抽屉
    void focusPlugin(const QString& id);   // host recovery: refresh, reveal and select by stable ID
    bool marketShown() const;
    QString detailText() const;            // 详情抽屉正文

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void rebuild();                        // 按当前 view+query 重建主列表
    void refreshStats();                   // 重算底栏统计
    void showDetail(const HubItem& h);     // 渲染详情抽屉
    void onToggle(const QString& id, bool on);

    janus::plugin::IPluginManager* m_plugins = nullptr;
    QVector<HubItem> m_items;              // 全量(构造时投影一次,启停就地更新)
    HubView m_view = HubView::Installed;
    QString m_query;
    QString m_recoveryPluginId;

    QLineEdit*      m_search = nullptr;
    QListWidget*    m_nav = nullptr;
    QStackedWidget* m_stack = nullptr;
    QTreeWidget*    m_list = nullptr;
    PluginMarketWidget* m_market = nullptr;
    QWidget*        m_drawer = nullptr;
    QWidget*        m_localFooter = nullptr;
    QLabel*         m_drawerBody = nullptr;
    QLabel*         m_foot = nullptr;
};

}  // namespace janus::ui
