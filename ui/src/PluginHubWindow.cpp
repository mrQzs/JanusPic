#include <QCoreApplication>
#include "PluginHubWindow.h"
#include "PluginMarketWidget.h"
#include "janus/plugin/PluginManager.h"
#include <QCheckBox>
#include <QColor>
#include <QCloseEvent>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QDesktopServices>
#include <QUrl>
#include <QPushButton>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
constexpr const char* kCyan = "#1ca2c3";       // 体验类(tier 0)
constexpr const char* kMagenta = "#c64b8b";    // 编辑类(tier ≥1)
constexpr int kIdRole = Qt::UserRole + 1;

int rowForView(HubView v) {
    switch (v) {
        case HubView::Installed: return 0;
        case HubView::Enabled:   return 1;
        case HubView::Disabled:  return 2;
        case HubView::Market:    return 3;
    }
    return 0;
}
HubView viewForRow(int row) {
    switch (row) {
        case 1: return HubView::Enabled;
        case 2: return HubView::Disabled;
        case 3: return HubView::Market;
        default: return HubView::Installed;
    }
}
}  // namespace

PluginHubWindow::PluginHubWindow(janus::plugin::IPluginManager* plugins, QWidget* parent)
    : QWidget(parent, Qt::Window), m_plugins(plugins) {
    setObjectName(QStringLiteral("pluginHubWindow"));
    setWindowTitle(qtTrId("插件中心"));
    resize(960, 640);

    m_items = toHubItems(plugins ? plugins->entries() : QList<janus::plugin::PluginEntry>{});

    auto* root = new QVBoxLayout(this);

    // 顶部搜索
    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("hubSearch"));
    m_search->setPlaceholderText(qtTrId("搜索插件 · 名称 / ID / 作者 / 分类"));
    root->addWidget(m_search);

    // 中部三栏：导航 | 主区 | 详情抽屉。市场页管理自己的详情。
    auto* mid = new QHBoxLayout;
    m_nav = new QListWidget(this);
    m_nav->setObjectName(QStringLiteral("hubNav"));
    // 侧栏宽按字体度量+最长标签实测派生(非写死 180):QSS 字号缩放放大 CJK 后,
    // 列表默认省略号会截掉「已禁用 / 异常」的尾字。fontMetrics 取构造期字体,
    // 已够覆盖常用缩放档;极端档由横向滚动兜底。
    {
        const int navFh = fontMetrics().height();
        m_nav->setFixedWidth(qMax(qRound(navFh * 9.0),
            m_nav->fontMetrics().horizontalAdvance(qtTrId("已禁用 / 异常"))
                + qRound(navFh * 2.5)));
    }
    m_nav->addItem(qtTrId("全部已安装"));
    m_nav->addItem(qtTrId("已启用"));
    m_nav->addItem(qtTrId("已禁用 / 异常"));
    m_nav->addItem(qtTrId("插件市场"));
    mid->addWidget(m_nav);

    m_stack = new QStackedWidget(this);
    m_stack->setObjectName(QStringLiteral("hubStack"));
    m_list = new QTreeWidget(this);
    m_list->setObjectName(QStringLiteral("hubList"));
    m_list->setColumnCount(3);
    m_list->setHeaderLabels({qtTrId("插件"), qtTrId("状态"), qtTrId("启用")});
    m_list->setRootIsDecorated(true);
    m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_market = new PluginMarketWidget(plugins, this);
    m_stack->addWidget(m_list);
    m_stack->addWidget(m_market);
    mid->addWidget(m_stack, 1);

    auto* drawer = new QWidget(this);
    m_drawer = drawer;
    drawer->setObjectName(QStringLiteral("hubDrawer"));
    drawer->setFixedWidth(280);
    auto* dLay = new QVBoxLayout(drawer);
    m_drawerBody = new QLabel(qtTrId("选择左侧插件查看详情。"), drawer);
    m_drawerBody->setObjectName(QStringLiteral("hubDrawerBody"));
    m_drawerBody->setTextFormat(Qt::PlainText);
    m_drawerBody->setWordWrap(true);
    m_drawerBody->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_drawerBody->setTextInteractionFlags(Qt::TextSelectableByMouse);
    // 详情文本(错误/权限/依赖/库全路径,含长 CJK)长度不定:矮窗或大字号缩放下
    // 用滚动壳竖向滚动,避免底部权限/库路径被抽屉裁切。setWidget 会接管 m_drawerBody。
    auto* drawerScroll = new QScrollArea(drawer);
    drawerScroll->setObjectName(QStringLiteral("hubDrawerScroll"));
    drawerScroll->setWidgetResizable(true);
    drawerScroll->setFrameShape(QFrame::NoFrame);
    drawerScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    drawerScroll->viewport()->setAutoFillBackground(false);
    drawerScroll->setWidget(m_drawerBody);
    dLay->addWidget(drawerScroll, 1);
    mid->addWidget(drawer);

    root->addLayout(mid, 1);

    m_localFooter = new QWidget(this);
    m_localFooter->setObjectName(QStringLiteral("hubLocalFooter"));
    auto* localFooterLayout = new QVBoxLayout(m_localFooter);
    localFooterLayout->setContentsMargins(0, 0, 0, 0);
    auto* hint = new QLabel(qtTrId("切换启停将在下次启动生效。"), m_localFooter);
    hint->setObjectName(QStringLiteral("hubHint"));
    localFooterLayout->addWidget(hint);

    // 底栏统计 + 操作(打开插件目录/重新扫描,设计 P09 底栏)
    auto* footRow = new QHBoxLayout;
    m_foot = new QLabel(this);
    m_foot->setObjectName(QStringLiteral("hubFoot"));
    footRow->addWidget(m_foot, 1);
    auto* openDirBtn = new QPushButton(qtTrId("打开插件目录"), this);
    openDirBtn->setObjectName(QStringLiteral("hubOpenDir"));
    openDirBtn->setAutoDefault(false);
    connect(openDirBtn, &QPushButton::clicked, this, [] {
        const QString dir = QDir(QCoreApplication::applicationDirPath())
                                .absoluteFilePath(QStringLiteral("plugins"));
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });
    footRow->addWidget(openDirBtn);
    auto* rescanBtn = new QPushButton(qtTrId("重新扫描"), this);
    rescanBtn->setObjectName(QStringLiteral("hubRescan"));
    rescanBtn->setAutoDefault(false);
    connect(rescanBtn, &QPushButton::clicked, this, [this] {
        // 只登记新条目(DLL 不热装,激活待重启,提示语义同 hubHint);
        // 重扫后刷新数据源(Codex review 高级项:m_items 是快照)。
        if (m_plugins) {
            m_plugins->scan(QDir(QCoreApplication::applicationDirPath())
                                .absoluteFilePath(QStringLiteral("plugins")));
            m_items = toHubItems(m_plugins->entries());
        }
        if (!m_recoveryPluginId.isEmpty()) {
            focusPlugin(m_recoveryPluginId);
            return;
        }
        rebuild();
        refreshStats();
    });
    footRow->addWidget(rescanBtn);
    localFooterLayout->addLayout(footRow);
    root->addWidget(m_localFooter);

    connect(m_nav, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0) return;
        m_recoveryPluginId.clear();
        m_view = viewForRow(row);
        rebuild();
    });
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString& q) {
        m_recoveryPluginId.clear();
        m_query = q;
        rebuild();
    });
    connect(m_list, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* it, int) {
        const QString id = it ? it->data(0, kIdRole).toString() : QString();
        if (!id.isEmpty()) selectRow(id);
    });

    m_nav->setCurrentRow(0);    // 触发首次 rebuild
    refreshStats();
}

void PluginHubWindow::rebuild() {
    if (!m_list || !m_stack) return;
    m_drawer->setVisible(m_view != HubView::Market);
    m_localFooter->setVisible(m_view != HubView::Market);
    if (m_view == HubView::Market) {
        m_market->setSearch(m_query);
        m_stack->setCurrentWidget(m_market);
        m_market->ensureInitialized();
        return;
    }
    m_list->clear();
    m_stack->setCurrentWidget(m_list);

    const QVector<HubItem> filtered = filterHub(m_items, m_view, m_query);
    const QVector<HubTierGroup> groups = groupHubByTier(filtered);
    for (const HubTierGroup& g : groups) {
        auto* gi = new QTreeWidgetItem(m_list);
        gi->setText(0, g.title);
        gi->setFirstColumnSpanned(true);
        gi->setFlags(Qt::ItemIsEnabled);
        QFont f = gi->font(0); f.setBold(true); gi->setFont(0, f);
        gi->setExpanded(true);
        for (const HubItem& h : g.rows) {
            auto* it = new QTreeWidgetItem(gi);
            it->setText(0, h.version.isEmpty()
                ? QStringLiteral("%1  [%2]").arg(h.name, h.id)
                : QStringLiteral("%1  [%2]  v%3").arg(h.name, h.id, h.version));
            it->setForeground(0, QColor(h.kind == PluginKind::View ? kCyan : kMagenta));
            it->setText(1, hubStatusText(h));
            it->setData(0, kIdRole, h.id);
            if (!h.error.isEmpty()) it->setToolTip(1, h.error);

            auto* sw = new QCheckBox(m_list);
            sw->setProperty("pluginId", h.id);
            sw->setChecked(h.enabled);                  // 先设初态……
            const QString id = h.id;
            connect(sw, &QCheckBox::toggled, this,      // ……再连信号，避免构造期误触发
                    [this, id](bool on) { onToggle(id, on); });
            m_list->setItemWidget(it, 2, sw);
        }
    }
}

void PluginHubWindow::onToggle(const QString& id, bool on) {
    if (m_plugins) m_plugins->setPluginEnabled(id, on);   // 持久化期望:下次启动是否加载
    for (HubItem& h : m_items)
        if (h.id == id) { h.enabled = on; break; }        // 仅改期望;运行态 state 不变
    // 视图/状态/统计均按运行态(state)呈现：setPluginEnabled 不会卸载本会话已加载的插件，
    // 故此处不重排、不改状态文本——避免把仍在运行的插件误标为「已禁用」。下次启动方生效。
}

void PluginHubWindow::refreshStats() {
    if (!m_foot) return;
    const HubStats s = hubStats(m_items);
    m_foot->setText(qtTrId("已扫描 %1 个插件 · %2 已启用").arg(s.scanned).arg(s.enabled));
}

void PluginHubWindow::showDetail(const HubItem& h) {
    if (!m_drawerBody) return;
    QStringList lines;
    lines << (h.version.isEmpty() ? h.name : QStringLiteral("%1 · v%2").arg(h.name, h.version));
    if (!h.author.isEmpty())   lines << qtTrId("作者：%1").arg(h.author);
    if (!h.category.isEmpty()) lines << qtTrId("分类：%1").arg(h.category);
    lines << qtTrId("状态：%1").arg(hubStatusText(h));
    if (!h.error.isEmpty())    lines << qtTrId("错误：%1").arg(h.error);
    lines << QString();
    lines << qtTrId("运行信任：进程内完全信任（与宿主同权）");
    lines << qtTrId("声明权限（仅说明，尚非沙箱强制）：");
    if (h.permissions.isEmpty()) lines << qtTrId("  · 未声明");
    else for (const QString& p : h.permissions) lines << QStringLiteral("  · %1").arg(p);
    if (!h.dependsOn.isEmpty())
        lines << qtTrId("依赖：%1").arg(h.dependsOn.join(QStringLiteral(", ")));
    if (!h.libraryPath.isEmpty())
        lines << QString() << qtTrId("库路径：%1").arg(h.libraryPath);
    m_drawerBody->setText(lines.join(QChar('\n')));
}

// ── 可测种子 ──────────────────────────────────────────────────────────────
void PluginHubWindow::setView(HubView v) {
    m_view = v;
    if (m_nav) { QSignalBlocker b(m_nav); m_nav->setCurrentRow(rowForView(v)); }
    rebuild();
}

void PluginHubWindow::setSearch(const QString& q) {
    m_query = q;
    if (m_search && m_search->text() != q) { QSignalBlocker b(m_search); m_search->setText(q); }
    rebuild();
}

int PluginHubWindow::visibleRowCount() const {
    if (m_view == HubView::Market) return m_market ? m_market->visibleRowCount() : 0;
    if (!m_list) return 0;
    int n = 0;
    for (int i = 0; i < m_list->topLevelItemCount(); ++i)
        n += m_list->topLevelItem(i)->childCount();
    return n;
}

QString PluginHubWindow::statsText() const { return m_foot ? m_foot->text() : QString(); }

void PluginHubWindow::selectRow(const QString& id) {
    if (m_view == HubView::Market) { if (m_market) m_market->selectEntry(id); return; }
    for (const HubItem& h : m_items)
        if (h.id == id) { showDetail(h); return; }
}

void PluginHubWindow::focusPlugin(const QString& id) {
    m_recoveryPluginId = id;
    m_items = m_plugins ? toHubItems(m_plugins->entries()) : QVector<HubItem>{};
    setView(HubView::Installed);
    setSearch(id);
    refreshStats();
    for (const auto& item : m_items) {
        if (item.id != id) continue;
        showDetail(item);
        for (int group = 0; group < m_list->topLevelItemCount(); ++group) {
            auto* parent = m_list->topLevelItem(group);
            for (int row = 0; row < parent->childCount(); ++row) {
                auto* current = parent->child(row);
                if (current->data(0, kIdRole).toString() == id) {
                    m_list->setCurrentItem(current);
                    m_list->scrollToItem(current);
                    m_list->setFocus();
                    return;
                }
            }
        }
        return;
    }
    m_drawerBody->setText(qtTrId("未找到插件：%1").arg(id) + QLatin1Char('\n')
        + qtTrId("请检查本地插件是否已安装，或使用“重新扫描”更新列表。"));
    m_search->setFocus();
}

bool PluginHubWindow::marketShown() const {
    return m_stack && m_stack->currentWidget() == m_market;
}

QString PluginHubWindow::detailText() const {
    if (m_view == HubView::Market) return m_market ? m_market->detailText() : QString();
    return m_drawerBody ? m_drawerBody->text() : QString();
}

void PluginHubWindow::closeEvent(QCloseEvent* event) {
    if (m_market) m_market->shutdown();
    QWidget::closeEvent(event);
}

}  // namespace janus::ui
