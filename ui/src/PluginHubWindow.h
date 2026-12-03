#pragma once

#include "PluginHubModel.h"

#include <QVector>
#include <QWidget>

class QFrame;
class QGridLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QStackedWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace janus::base { class IConfigStore; }
namespace janus::plugin { class IPluginManager; }

namespace janus::ui {

class PluginMarketWidget;

// 插件中心窗口(B11-01):顶栏搜索 + 打开插件目录 / 重新扫描;左栏 全部已安装 / 已启用 /
// 已禁用 / 异常 / 插件市场(带数量);中间按功能分组(编辑 / 本地 AI / 工具 / 体验)的卡片
// 列表(图标 · 分类 · 版本 · 状态 · 启用开关);右侧详情(状态说明与下一步、作者 / 依赖 /
// 库路径、运行信任与声明权限);底栏「切换启停将在下次启动生效」+ 扫描统计。
// 已安装列表由 PluginHubModel 投影；市场使用独立的异步 Store 页面。
// 内部非导出类,仅 MainWindow 使用。
class PluginHubWindow : public QWidget {
    Q_OBJECT
public:
    // config:记下扫到过的插件,好在插件文件不见了时列出「未找到」(可为空:不记、不列)。
    explicit PluginHubWindow(janus::plugin::IPluginManager* plugins, QWidget* parent = nullptr,
                             janus::base::IConfigStore* config = nullptr);

    // ── 可测种子(不依赖鼠标/真实插件 DLL)──────────────────────────────
    void setView(HubView v);
    void setSearch(const QString& q);
    int  visibleRowCount() const;          // 主列表当前可见插件行数(不含分组头)
    QString statsText() const;             // 底栏统计文本
    void selectRow(const QString& id);     // 选中某插件 → 填充详情抽屉
    void focusPlugin(const QString& id);   // host recovery: refresh, reveal and select by stable ID
    bool marketShown() const;
    QString detailText() const;

signals:
    // 「启用后需重启」的插件抽屉 / 市场装完待生效时的「立即重启」(MainWindow 走退出 + 重启)。
    void restartRequested();            // 详情抽屉里看得见的全部文字

protected:
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void applyTheme();
    void rebuild();                        // 按当前 view+query 重建主列表
    void refreshStats();                   // 重算底栏统计与左栏数量
    void showDetail(const HubItem& h);     // 渲染详情抽屉
    void showMissing(const QString& id);   // 找不到插件时的抽屉
    void clearDetail();
    void onToggle(const QString& id, bool on);
    void rescan();
    void reloadItems();                    // 重新投影已扫描插件 + 补上「未找到」的

    janus::plugin::IPluginManager* m_plugins = nullptr;
    janus::base::IConfigStore*     m_config = nullptr;
    QVector<HubItem> m_items;              // 全量(构造时投影一次,启停就地更新)
    HubView m_view = HubView::Installed;
    QString m_query;
    QString m_recoveryPluginId;
    QString m_detailId;                    // 抽屉当前显示的插件

    QLineEdit*      m_search = nullptr;
    QPushButton*    m_openDir = nullptr;
    QPushButton*    m_rescan = nullptr;
    QListWidget*    m_nav = nullptr;
    QStackedWidget* m_stack = nullptr;
    QTreeWidget*    m_list = nullptr;
    PluginMarketWidget* m_market = nullptr;
    QWidget*        m_drawer = nullptr;
    QWidget*        m_localFooter = nullptr;
    // 详情抽屉
    QWidget*        m_dHead = nullptr;
    QLabel*         m_dIcon = nullptr;
    QLabel*         m_dName = nullptr;
    QLabel*         m_dVer = nullptr;
    QLabel*         m_dStatus = nullptr;
    QFrame*         m_dMsg = nullptr;
    QLabel*         m_drawerBody = nullptr;   // 状态说明(含错误原文)
    QPushButton*    m_dEnable = nullptr;
    QPushButton*    m_dCopy = nullptr;
    QPushButton*    m_dRescan = nullptr;
    QPushButton*    m_dRestart = nullptr;
    QPushButton*    m_dForget = nullptr;   // 「未找到」:从列表移除(删掉记录)
    QWidget*        m_dKv = nullptr;
    QGridLayout*    m_dKvGrid = nullptr;
    QLabel*         m_dTrust = nullptr;
    QLabel*         m_foot = nullptr;
    bool            m_applyingTheme = false;
};

}  // namespace janus::ui
