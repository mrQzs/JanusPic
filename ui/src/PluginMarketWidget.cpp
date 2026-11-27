#include "PluginMarketWidget.h"

#include <QCoreApplication>
#include <QFileDialog>
#include <QFrame>
#include <QPainter>
#include <QStyledItemDelegate>
#include "janus/core/ThemeTokens.h"
#include <QApplication>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVariant>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace janus::ui {
namespace market = plugin::market;
namespace {
constexpr int kIdRole = Qt::UserRole + 1;
QLabel* plainLabel(QWidget* parent, const char* name = nullptr) {
    auto* label = new QLabel(parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (name) label->setObjectName(QString::fromLatin1(name));
    return label;
}
bool matches(const market::Entry& entry, const QString& query) {
    const QString needle = query.trimmed();
    return needle.isEmpty() || entry.metadata.name.contains(needle, Qt::CaseInsensitive)
        || entry.metadata.id.contains(needle, Qt::CaseInsensitive)
        || entry.metadata.author.contains(needle, Qt::CaseInsensitive)
        || entry.metadata.category.contains(needle, Qt::CaseInsensitive);
}
QString displayName(const market::Entry& entry) {
    return entry.metadata.name.isEmpty() ? entry.metadata.id : entry.metadata.name;
}

constexpr int kToneRole = Qt::UserRole + 2;

// B11-02 状态列画成胶囊:成功 / 待下次启动 / 不可用 / 未安装各一色;文字仍是单元格文本。
class MarketStatusDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);
        const QString text = opt.text;
        opt.text.clear();
        const QWidget* w = opt.widget;
        (w ? w->style() : QApplication::style())->drawControl(QStyle::CE_ItemViewItem, &opt, p, w);
        if (text.isEmpty() || !w) return;
        using janus::plugin::ThemeToken;
        const auto mode = w->palette().color(QPalette::Window).lightness() < 128
            ? janus::plugin::ThemeMode::Dark : janus::plugin::ThemeMode::Light;
        const QString tone = index.data(kToneRole).toString();
        const QColor c = tone == QLatin1String("on") ? janus::core::tokenColor(ThemeToken::Success, mode)
            : tone == QLatin1String("fail") ? janus::core::tokenColor(ThemeToken::Danger, mode)
            : tone == QLatin1String("pending") ? janus::core::tokenColor(ThemeToken::Warning, mode)
            : janus::core::chromeColor(janus::core::ChromeToken::AccentInk, mode);
        QColor bg = c;
        bg.setAlpha(mode == janus::plugin::ThemeMode::Dark ? 46 : 30);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        QFont f = opt.font;
        f.setBold(true);
        p->setFont(f);
        const QFontMetrics fm(f);
        const int h = fm.height() + 4;
        const int width = std::min(opt.rect.width() - 4, fm.horizontalAdvance(text) + 18);
        const QRectF pill(opt.rect.left() + 2, opt.rect.center().y() - h / 2.0, width, h);
        p->setPen(Qt::NoPen);
        p->setBrush(bg);
        p->drawRoundedRect(pill, h / 2.0, h / 2.0);
        p->setPen(c);
        p->drawText(pill.adjusted(9, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft,
                    fm.elidedText(text, Qt::ElideRight, int(pill.width()) - 15));
        p->restore();
    }
};
} // namespace

PluginMarketWidget::Backend PluginMarketWidget::productionBackend() {
    Backend backend;
    backend.snapshot = [](const std::atomic_bool* cancel) { return market::Store{}.snapshot(cancel); };
    backend.cachedCatalog = [](const std::atomic_bool* cancel) { return market::Store{}.cachedCatalog(cancel); };
    backend.loadCatalog = [](const QString& path, const std::atomic_bool* cancel) {
        return market::Store{}.loadCatalog(path, cancel);
    };
    backend.install = [](const market::Entry& entry, const QString& path, const std::atomic_bool* cancel) {
        return market::Store{}.install(entry, path, cancel);
    };
    backend.remove = [](const QString& id, const std::atomic_bool* cancel) {
        return market::Store{}.remove(id, cancel);
    };
    backend.plan = [](const market::Entry& entry, const market::Snapshot& snapshot,
                      const QList<plugin::PluginEntry>& running) { return market::plan(entry, snapshot, running); };
    return backend;
}

PluginMarketWidget::PluginMarketWidget(plugin::IPluginManager* plugins, QWidget* parent)
    : PluginMarketWidget(productionBackend(), plugins ? plugins->entries() : QList<plugin::PluginEntry>{}, parent) {
    m_plugins = plugins;
}

PluginMarketWidget::PluginMarketWidget(Backend backend, QList<plugin::PluginEntry> runningEntries, QWidget* parent)
    : QWidget(parent), m_backend(std::move(backend)), m_runningEntries(std::move(runningEntries)) {
    m_pool.setMaxThreadCount(1);
    m_pool.setExpiryTimeout(-1);
    buildUi();
    m_watcher = new QFutureWatcher<WorkResult>(this);
    connect(m_watcher, &QFutureWatcher<WorkResult>::finished, this, &PluginMarketWidget::finishJob);
    updateSourceLabel();
    rebuildRows();
    updateControls();
}

PluginMarketWidget::~PluginMarketWidget() {
    shutdown();
    disconnect(m_watcher, nullptr, this, nullptr);
    m_pool.clear();
    m_pool.waitForDone();
}

void PluginMarketWidget::buildUi() {
    setObjectName(QStringLiteral("pluginMarketWidget"));
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    auto* top = new QHBoxLayout;
    // B11-02:目录来源是一条横幅——已验证时成功色(签名有效 · 日期 · 来源),否则中性。
    m_sourceBanner = new QFrame(this);
    m_sourceBanner->setObjectName(QStringLiteral("marketSourceBanner"));
    m_sourceBanner->setProperty("janusMarketBanner", QStringLiteral("neutral"));
    auto* bannerLay = new QVBoxLayout(m_sourceBanner);
    bannerLay->setContentsMargins(12, 8, 12, 8);
    bannerLay->setSpacing(2);
    m_sourceTitle = plainLabel(m_sourceBanner, "marketSourceTitle");
    m_sourceTitle->setProperty("janusRole", QStringLiteral("marketBannerTitle"));
    m_source = plainLabel(m_sourceBanner, "marketSource");
    m_source->setProperty("janusRole", QStringLiteral("rowDesc"));
    bannerLay->addWidget(m_sourceTitle);
    bannerLay->addWidget(m_source);
    top->addWidget(m_sourceBanner, 1);
    auto button = [this](const QString& text, const char* name) {
        auto* value = new QPushButton(text, this);
        value->setObjectName(QString::fromLatin1(name));
        value->setAutoDefault(false);
        return value;
    };
    m_refresh = button(qtTrId("刷新官方目录"), "marketRefresh");
    m_import = button(qtTrId("导入已签名目录…"), "marketImport");
    top->addWidget(m_refresh);
    top->addWidget(m_import);
    root->addLayout(top);
    m_trust = plainLabel(this, "marketTrust");
    m_trust->setProperty("janusRole", QStringLiteral("marketWarn"));   // 警示横幅样式
    root->addWidget(m_trust);
    auto* body = new QHBoxLayout;
    auto* listColumn = new QVBoxLayout;
    auto* filterBar = new QHBoxLayout;
    filterBar->setContentsMargins(0, 0, 0, 2);
    filterBar->setSpacing(6);
    auto makeChip = [this](const QString& text, const QString& accessible, const char* name, SourceFilter filter) {
        auto* chip = new QPushButton(text, this);
        chip->setObjectName(QString::fromLatin1(name));
        chip->setCheckable(true);
        chip->setAutoDefault(false);
        chip->setProperty("janusChip", true);
        chip->setAccessibleName(accessible);
        connect(chip, &QPushButton::clicked, this, [this, filter] { setSourceFilter(filter); });
        return chip;
    };
    m_filterAll = makeChip(qtTrId("全部"), qtTrId("显示全部来源插件"), "marketFilterAll", SourceFilter::All);
    m_filterOfficial = makeChip(qtTrId("官方维护"), qtTrId("仅显示官方维护插件"), "marketFilterOfficial", SourceFilter::Official);
    m_filterThirdParty = makeChip(qtTrId("第三方来源"), qtTrId("仅显示第三方来源插件"), "marketFilterThirdParty", SourceFilter::ThirdParty);
    m_filterAll->setChecked(true);
    filterBar->addWidget(m_filterAll);
    filterBar->addWidget(m_filterOfficial);
    filterBar->addWidget(m_filterThirdParty);
    filterBar->addStretch(1);
    listColumn->addLayout(filterBar);
    m_list = new QTreeWidget(this);
    m_list->setObjectName(QStringLiteral("marketList"));
    m_list->setColumnCount(4);
    m_list->setHeaderLabels({qtTrId("插件"), qtTrId("来源"), qtTrId("可用版本"), qtTrId("状态")});
    m_list->setRootIsDecorated(false);
    m_list->setItemDelegateForColumn(3, new MarketStatusDelegate(m_list));
    m_list->setProperty("janusHubList", true);
    m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_list->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_list->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_list->setMinimumWidth(300);
    m_empty = plainLabel(this, "marketEmpty");
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setProperty("janusRole", QStringLiteral("marketEmpty"));
    listColumn->addWidget(m_list, 1);
    listColumn->addWidget(m_empty);
    m_count = plainLabel(this, "marketCount");
    listColumn->addWidget(m_count);
    body->addLayout(listColumn, 1);
    auto* drawer = new QWidget(this);
    drawer->setObjectName(QStringLiteral("marketDrawer"));
    drawer->setMinimumWidth(260);
    drawer->setMaximumWidth(340);
    auto* details = new QVBoxLayout(drawer);
    details->setContentsMargins(8, 0, 0, 0);
    auto* scroll = new QScrollArea(drawer);
    scroll->setObjectName(QStringLiteral("marketDetailScroll"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_detail = plainLabel(scroll, "marketDetail");
    m_detail->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    scroll->setWidget(m_detail);
    details->addWidget(scroll, 1);
    // B11-02:操作区是一张说明框——能装就写「下次启动生效」,不能装写原因;按钮跟在下面。
    m_actionBox = new QFrame(drawer);
    m_actionBox->setObjectName(QStringLiteral("marketActionBox"));
    m_actionBox->setProperty("janusHubMsg", QStringLiteral("off"));
    auto* actionLay = new QVBoxLayout(m_actionBox);
    actionLay->setContentsMargins(10, 8, 10, 10);
    actionLay->setSpacing(6);
    m_actionReason = plainLabel(m_actionBox, "marketActionReason");
    actionLay->addWidget(m_actionReason);
    m_install = button(qtTrId("安装"), "marketInstall");
    m_install->setProperty("janusPrimary", true);
    m_localInstall = button(qtTrId("从本地安装包安装…"), "marketLocalInstall");
    m_remove = button(qtTrId("移除用户版本"), "marketRemove");
    m_restart = button(qtTrId("立即重启"), "marketRestart");
    m_restart->setProperty("janusPrimary", true);
    m_restart->setToolTip(qtTrId("当前图片的未保存编辑会先提示你保存。"));
    m_restart->hide();
    actionLay->addWidget(m_restart);
    actionLay->addWidget(m_install);
    actionLay->addWidget(m_localInstall);
    actionLay->addWidget(m_remove);
    details->addWidget(m_actionBox);
    body->addWidget(drawer);
    root->addLayout(body, 1);
    auto* hint = plainLabel(this, "marketRestartHint");
    hint->setText(qtTrId("安装、升级和移除均在下次启动生效，当前运行的插件不会立即改变。"));
    root->addWidget(hint);
    m_progress = new QProgressBar(this);
    m_progress->setObjectName(QStringLiteral("marketProgress"));
    m_progress->setRange(0, 0);
    root->addWidget(m_progress);
    auto* footer = new QHBoxLayout;
    m_status = plainLabel(this, "marketStatus");
    footer->addWidget(m_status, 1);
    m_cancelButton = button(qtTrId("取消操作"), "marketCancel");
    footer->addWidget(m_cancelButton);
    root->addLayout(footer);
    connect(m_refresh, &QPushButton::clicked, this, &PluginMarketWidget::refreshCatalog);
    connect(m_import, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, qtTrId("导入已签名插件目录"), {},
            qtTrId("插件目录 (*.json)"));
        if (!path.isEmpty()) importCatalog(path);
    });
    m_import->setToolTip(qtTrId("选择目录 JSON 文件，旁边须有同名 .p7s 签名文件。"));
    connect(m_install, &QPushButton::clicked, this, [this] { installSelected(); });
    connect(m_localInstall, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, qtTrId("选择已签名插件安装包"), {},
            qtTrId("插件安装包 (*.jplug)"));
        if (!path.isEmpty()) installSelected(path);
    });
    m_localInstall->setToolTip(qtTrId("本地安装包与在线安装使用相同签名验证，旁边须有同名 .p7s 文件。"));
    connect(m_remove, &QPushButton::clicked, this, &PluginMarketWidget::removeSelected);
    connect(m_restart, &QPushButton::clicked, this, &PluginMarketWidget::restartRequested);
    connect(m_cancelButton, &QPushButton::clicked, this, &PluginMarketWidget::cancelOperation);
    connect(m_list, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        m_selectedId = item ? item->data(0, kIdRole).toString() : QString();
        updateDetail();
    });
}

void PluginMarketWidget::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    ensureInitialized();
}

void PluginMarketWidget::ensureInitialized() {
    if (m_initialized || m_closing) return;
    m_initialized = true;
    startJob(Job::Initial);
}

void PluginMarketWidget::setSearch(const QString& query) { m_query = query; rebuildRows(); }
void PluginMarketWidget::setSourceFilter(SourceFilter filter) {
    m_sourceFilter = filter;
    m_filterAll->setChecked(filter == SourceFilter::All);
    m_filterOfficial->setChecked(filter == SourceFilter::Official);
    m_filterThirdParty->setChecked(filter == SourceFilter::ThirdParty);
    rebuildRows();
}
void PluginMarketWidget::refreshCatalog() { startJob(Job::Catalog); }
void PluginMarketWidget::importCatalog(const QString& path) { if (!path.isEmpty()) startJob(Job::Catalog, path); }

void PluginMarketWidget::selectEntry(const QString& id) {
    for (int i = 0; i < m_list->topLevelItemCount(); ++i) {
        auto* item = m_list->topLevelItem(i);
        if (item->data(0, kIdRole).toString() == id) { m_list->setCurrentItem(item); return; }
    }
}

const PluginMarketWidget::Row* PluginMarketWidget::selectedRow() const {
    for (const auto& row : m_rows) if (row.entry.metadata.id == m_selectedId) return &row;
    return nullptr;
}

market::ActionPlan PluginMarketWidget::selectedPlan() const {
    const auto* row = selectedRow();
    return row && m_backend.plan ? m_backend.plan(row->entry, m_snapshot, m_runningEntries) : market::ActionPlan{};
}

bool PluginMarketWidget::selectedIsUserInstalled() const {
    for (const auto& installed : m_snapshot.installed) if (installed.id == m_selectedId) return true;
    return false;
}

bool PluginMarketWidget::catalogUsable() const {
    return m_catalogValid && (!m_catalog.expiresAt.isValid()
        || m_catalog.expiresAt > QDateTime::currentDateTimeUtc());
}

void PluginMarketWidget::installSelected(const QString& localPackage) {
    const auto* row = selectedRow();
    const auto action = selectedPlan();
    if (!row || !row->inCatalog || row->entry.revoked || !catalogUsable() || !m_snapshot.trustError.isEmpty()
        || !m_snapshot.error.isEmpty() || (!action.canInstall && !action.canUpgrade)) return;
    startJob(Job::Install, localPackage);
}

void PluginMarketWidget::removeSelected() {
    if (!selectedRow() || !selectedIsUserInstalled() || !m_snapshot.error.isEmpty()
        || !selectedPlan().canRemove) return;
    startJob(Job::Remove);
}

void PluginMarketWidget::startJob(Job kind, const QString& path) {
    if (m_running || m_closing) return;
    m_initialized = true;
    if (m_plugins) m_runningEntries = m_plugins->entries(); // GUI-thread snapshot only.
    const auto* row = selectedRow();
    if ((kind == Job::Install || kind == Job::Remove) && !row) return;
    const market::Entry entry = row ? row->entry : market::Entry{};
    const auto backend = m_backend;
    const auto generation = ++m_generation;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    const auto cancel = m_cancel;
    m_running = true;
    m_status->setText(kind == Job::Initial ? qtTrId("正在读取本地插件目录…")
        : kind == Job::Catalog ? qtTrId("正在加载并验证插件目录…")
        : kind == Job::Install ? qtTrId("正在下载或读取安装包并验证签名…")
        : qtTrId("正在移除用户插件版本…"));
    updateControls();
    m_watcher->setFuture(QtConcurrent::run(&m_pool, [backend, cancel, entry, path, generation, kind] {
        WorkResult result;
        result.kind = kind;
        result.generation = generation;
        result.id = entry.metadata.id;
        result.name = displayName(entry);
        try {
            if (kind == Job::Initial) {
                result.snapshot = backend.snapshot(cancel.get());
                result.hasSnapshot = true;
                if (!cancel->load(std::memory_order_acquire)) {
                    result.catalog = backend.cachedCatalog(cancel.get());
                    result.hasCatalog = true;
                    result.action = result.catalog;
                } else result.action.cancelled = true;
            } else if (kind == Job::Catalog) {
                result.catalog = backend.loadCatalog(path, cancel.get());
                result.hasCatalog = true;
                result.action = result.catalog;
                // Read snapshot after loadCatalog persists catalog-current so UI revocation
                // status and warnings immediately reflect the newly verified catalog.
                result.snapshot = backend.snapshot(result.catalog.succeeded() ? nullptr : cancel.get());
                result.hasSnapshot = true;
            } else {
                result.action = kind == Job::Install ? backend.install(entry, path, cancel.get())
                                                     : backend.remove(entry.metadata.id, cancel.get());
                // Once a transaction is committed, read its actual selection even
                // if the preceding operation reports a late cancellation.
                result.snapshot = backend.snapshot(result.action.changed ? nullptr : cancel.get());
                result.hasSnapshot = true;
            }
        } catch (...) {
            result.action.error = qtTrId("插件市场操作失败，请重试并检查可用磁盘空间。");
            result.action.cancelled = cancel->load(std::memory_order_acquire);
            if (result.action.changed) {
                result.snapshot.error = qtTrId("插件状态暂时无法读取，请刷新目录后重试。");
                result.hasSnapshot = true;
            }
        }
        return result;
    }));
}

void PluginMarketWidget::finishJob() {
    const WorkResult result = m_watcher->result();
    m_running = false;
    m_cancel.reset();
    if (m_closing || result.generation != m_generation) return;
    if (result.hasSnapshot && !result.snapshot.cancelled) m_snapshot = result.snapshot;
    if (result.hasCatalog) {
        if (result.catalog.succeeded()) {
            m_catalog = result.catalog;
            m_catalogValid = true;
            m_catalogError.clear();
        } else if (!result.catalog.cancelled) {
            m_catalogError = result.catalog.error;
        }
    }
    updateSourceLabel();
    rebuildRows();
    updateControls();
    if (result.action.changed && (result.kind == Job::Install || result.kind == Job::Remove)) {
        QString message = result.kind == Job::Remove
            ? qtTrId("%1 的用户版本已移除，下次启动生效；若有随应用提供的版本，将恢复使用。").arg(result.name)
            : qtTrId("%1 已安装，下次启动生效。").arg(result.name);
        if (!result.action.error.isEmpty()) message += QLatin1Char('\n') + result.action.error;
        if (!m_snapshot.error.isEmpty()) message += QLatin1Char('\n') + m_snapshot.error;
        m_status->setText(message);
    } else if (result.action.cancelled) {
        m_status->setText(qtTrId("操作已取消。"));
    } else if (!result.action.error.isEmpty()) {
        m_status->setText(result.action.error);
    } else if (!m_snapshot.error.isEmpty()) {
        m_status->setText(m_snapshot.error);
    } else if (result.kind == Job::Initial || result.kind == Job::Catalog) {
        m_status->setText(qtTrId("已读取 %1 个目录条目。安装前请查看权限与兼容性。").arg(m_catalog.entries.size()));
    } else {
        m_status->setText(qtTrId("操作已完成。"));
    }
}

QString PluginMarketWidget::rowStatus(const Row& row) const {
    for (const auto& installed : m_snapshot.installed) {
        if (installed.id != row.entry.metadata.id) continue;
        if (installed.revoked || (!row.inCatalog && row.entry.revoked))
            return qtTrId("已撤回 %1").arg(installed.version);
        if (!installed.usable) return qtTrId("用户版本 %1 不可用").arg(installed.version);
        for (const auto& running : m_runningEntries)
            if (running.metadata.id == installed.id && running.metadata.version == installed.version
                && running.state == plugin::PluginState::Active)
                return qtTrId("用户版本 %1").arg(installed.version);
        return qtTrId("下次启动：%1").arg(installed.version);
    }
    if (row.inCatalog && row.entry.revoked) return qtTrId("已撤回");
    for (const auto& running : m_runningEntries)
        if (running.metadata.id == row.entry.metadata.id)
            return qtTrId("当前版本 %1").arg(running.metadata.version);
    return qtTrId("未安装");
}

void PluginMarketWidget::rebuildRows() {
    m_rows.clear();
    if (m_catalogValid) {
        for (auto entry : m_catalog.entries) {
            if (!entry.revoked) {
                if (const QString why = market::revocationReason(m_catalog, entry.metadata.id, entry.metadata.version); !why.isEmpty()) {
                    entry.revoked = true;
                    entry.revocationReason = why;
                }
            }
            m_rows.push_back({std::move(entry), true});
        }
    }
    for (const auto& installed : m_snapshot.installed) {
        const bool found = std::any_of(m_rows.cbegin(), m_rows.cend(), [&](const Row& row) {
            return row.entry.metadata.id == installed.id;
        });
        if (found) continue;
        market::Entry entry;
        entry.metadata.id = installed.id;
        entry.metadata.version = installed.version;
        for (const auto& running : m_runningEntries) if (running.metadata.id == installed.id) {
            entry.metadata = running.metadata;
            entry.metadata.version = installed.version;
            break;
        }
        const QString revokeWhy = installed.revoked ? installed.revocationReason
            : (m_catalogValid ? market::revocationReason(m_catalog, installed.id, installed.version) : QString{});
        if (!revokeWhy.isEmpty()) {
            entry.revoked = true;
            entry.revocationReason = revokeWhy;
        }
        m_rows.push_back({std::move(entry), false});
    }
    QSignalBlocker blocker(m_list);
    m_list->clear();
    QTreeWidgetItem* selected = nullptr;
    for (const auto& row : m_rows) {
        if (!matches(row.entry, m_query)) continue;
        if (m_sourceFilter == SourceFilter::Official
            && (!row.inCatalog || row.entry.maintainer != market::Maintainer::Official)) continue;
        if (m_sourceFilter == SourceFilter::ThirdParty
            && (!row.inCatalog || row.entry.maintainer != market::Maintainer::ThirdParty)) continue;
        auto* item = new QTreeWidgetItem(m_list);
        item->setData(0, kIdRole, row.entry.metadata.id);
        item->setText(0, displayName(row.entry));
        item->setToolTip(0, row.entry.metadata.id);
        item->setText(1, !row.inCatalog ? QStringLiteral("—")
            : row.entry.maintainer == market::Maintainer::ThirdParty ? qtTrId("第三方来源") : qtTrId("官方维护"));
        item->setText(2, row.inCatalog ? row.entry.metadata.version : QStringLiteral("—"));
        item->setText(3, rowStatus(row));
        // 胶囊色调:用户版本可用 / 正在运行 = 成功;下次启动才生效 = 警示;已撤回 / 不可用 = 危险;未安装 = 强调。
        QString tone = row.entry.revoked ? QStringLiteral("fail") : QStringLiteral("avail");
        for (const auto& installed : m_snapshot.installed)
            if (installed.id == row.entry.metadata.id)
                tone = (installed.revoked || !installed.usable || (!row.inCatalog && row.entry.revoked)) ? QStringLiteral("fail")
                     : item->text(3).startsWith(qtTrId("下次启动：%1").arg(QString())) ? QStringLiteral("pending")
                     : QStringLiteral("on");
        if (tone == QLatin1String("avail"))
            for (const auto& running : m_runningEntries)
                if (running.metadata.id == row.entry.metadata.id) tone = QStringLiteral("on");
        item->setData(3, kToneRole, tone);
        if (row.entry.metadata.id == m_selectedId) selected = item;
    }
    m_list->setCurrentItem(selected);
    if (!selected) m_selectedId.clear();
    const int visible = m_list->topLevelItemCount();
    m_empty->setVisible(visible == 0);
    m_empty->setText(!m_rows.isEmpty() ? qtTrId("没有匹配的插件。")
        : m_catalogValid ? qtTrId("已验证的目录中暂无插件。")
        : m_catalogError.isEmpty() ? qtTrId("尚未加载插件目录。可刷新官方目录或导入已签名目录。") : m_catalogError);
    m_count->setText(qtTrId("显示 %1 / %2 个插件").arg(visible).arg(m_rows.size()));
    updateDetail();
}

void PluginMarketWidget::updateSourceLabel() {
    QString text = m_catalogValid ? qtTrId("已验证目录：%1").arg(m_catalog.source)
                                 : qtTrId("官方目录：%1").arg(market::officialCatalogUrl().toDisplayString());
    if (m_catalogValid && m_catalog.generatedAt.isValid())
        text += QLatin1Char('\n') + qtTrId("目录日期：%1").arg(m_catalog.generatedAt.toLocalTime().toString(Qt::ISODate));
    if (m_catalogValid && m_catalog.expiresAt.isValid())
        text += QLatin1Char('\n') + qtTrId("有效期至：%1").arg(m_catalog.expiresAt.toLocalTime().toString(Qt::ISODate));
    m_source->setText(text);
    const bool verified = m_catalogValid && catalogUsable();
    m_sourceTitle->setText(verified ? qtTrId("已验证目录 · 签名有效")
                         : m_catalogValid ? qtTrId("目录已过期")
                         : qtTrId("尚未加载插件目录"));
    m_sourceBanner->setProperty("janusMarketBanner",
        verified ? QStringLiteral("ok") : m_catalogValid ? QStringLiteral("warn") : QStringLiteral("neutral"));
    m_sourceBanner->style()->unpolish(m_sourceBanner);
    m_sourceBanner->style()->polish(m_sourceBanner);
    QStringList diagnostics;
    if (!m_snapshot.trustError.isEmpty()) diagnostics << m_snapshot.trustError;
    if (!m_snapshot.error.isEmpty()) diagnostics << m_snapshot.error;
    diagnostics << m_snapshot.warnings;
    if (m_catalogValid && !m_catalogError.isEmpty())
        diagnostics << qtTrId("本次目录刷新失败，仍显示上次验证的目录：%1").arg(m_catalogError);
    if (m_catalogValid && !catalogUsable())
        diagnostics << qtTrId("目录已过期，请刷新或导入有效的已签名目录后安装。");
    m_trust->setText(diagnostics.join(QLatin1Char('\n')));
    m_trust->setVisible(!diagnostics.isEmpty());
}

void PluginMarketWidget::updateDetail() {
    const auto* row = selectedRow();
    if (!row) {
        m_detail->setText(qtTrId("选择插件查看详情、权限和兼容性。"));
        m_actionReason->clear();
        updateControls();
        return;
    }
    const auto& entry = row->entry;
    const auto action = selectedPlan();
    const bool knownMetadata = row->inCatalog || std::any_of(m_runningEntries.cbegin(), m_runningEntries.cend(),
        [&](const plugin::PluginEntry& running) { return running.metadata.id == entry.metadata.id; });
    QStringList lines;
    lines << displayName(entry) << entry.metadata.id;
    if (row->inCatalog) {
        lines << (entry.maintainer == market::Maintainer::ThirdParty
            ? qtTrId("来源：第三方来源（经发布签名分发，由外部作者维护）")
            : qtTrId("来源：官方维护"));
        lines << qtTrId("可用版本：%1").arg(entry.metadata.version);
    } else {
        lines << qtTrId("此用户插件不在当前目录中，仍可移除用户版本。");
    }
    lines << rowStatus(*row);
    const QString revReason = !action.revocationReason.isEmpty() ? action.revocationReason : entry.revocationReason;
    if ((action.revoked || entry.revoked) && !revReason.isEmpty())
        lines << qtTrId("撤回原因：%1").arg(revReason);
    if (!row->inCatalog && knownMetadata)
        lines << qtTrId("以下说明与权限来自当前运行版本，可能与下次启动的用户版本不同。");
    if (!entry.description.isEmpty()) lines << QString() << entry.description;
    if (!entry.metadata.author.isEmpty()) lines << qtTrId("作者：%1").arg(entry.metadata.author);
    if (!entry.metadata.license.isEmpty()) lines << qtTrId("许可：%1").arg(entry.metadata.license);
    if (!entry.metadata.category.isEmpty()) lines << qtTrId("分类：%1").arg(entry.metadata.category);
    if (row->inCatalog) {
        lines << qtTrId("安装包大小：%1 MB").arg(entry.packageBytes / 1000000., 0, 'f', 2);
        lines << (action.compatible ? qtTrId("与当前应用兼容") : qtTrId("与当前应用不兼容"));
        if (!entry.compatibilityNote.isEmpty())
            lines << qtTrId("版本兼容说明：%1").arg(entry.compatibilityNote);
        lines << qtTrId("适用平台：%1").arg(entry.host.platform);
        lines << qtTrId("应用版本：%1").arg(entry.host.version);
        lines << qtTrId("插件接口：%1").arg(entry.host.abi);
    }
    if (!entry.metadata.depends_on.isEmpty()) {
        lines << qtTrId("依赖：%1").arg(entry.metadata.depends_on.join(QStringLiteral(", ")));
        if (action.compatible && action.dependencyDiagnostics.isEmpty()) lines << qtTrId("依赖已满足。");
    }
    lines << action.dependencyDiagnostics;
    lines << QString() << qtTrId("运行信任：进程内完全信任（与宿主同权）")
          << qtTrId("声明权限（仅说明，尚非沙箱强制）：");
    if (!knownMetadata) lines << qtTrId("当前目录没有此插件的权限信息。");
    else if (entry.metadata.permissions.isEmpty()) lines << qtTrId("  · 未声明");
    else for (const auto& permission : entry.metadata.permissions) lines << QStringLiteral("  · %1").arg(permission);
    m_detail->setText(lines.join(QLatin1Char('\n')));
    // 没有阻止原因时写清楚安装的去向与生效时机(与底部说明同一句的短版)。
    const QString effectiveReason = !action.reason.isEmpty() ? action.reason
        : entry.revoked ? qtTrId("此插件版本已被撤回：%1").arg(entry.revocationReason)
        : (action.canInstall || action.canUpgrade) ? qtTrId("安装到用户插件目录，下次启动生效。安装前会校验签名。")
        : QString();
    m_actionReason->setText(effectiveReason);
    const bool revokedState = action.revoked || entry.revoked;
    const bool blocked = !effectiveReason.isEmpty() && !action.canInstall && !action.canUpgrade;
    m_actionBox->setProperty("janusHubMsg",
        revokedState ? QStringLiteral("fail") : blocked ? QStringLiteral("restart") : QStringLiteral("off"));
    m_actionBox->style()->unpolish(m_actionBox);
    m_actionBox->style()->polish(m_actionBox);
    updateControls();
}

void PluginMarketWidget::updateControls() {
    const bool idle = !m_running && !m_closing;
    const auto* row = selectedRow();
    const auto action = selectedPlan();
    const bool installable = idle && row && row->inCatalog && !row->entry.revoked && catalogUsable()
        && m_snapshot.error.isEmpty() && m_snapshot.trustError.isEmpty()
        && (action.canInstall || action.canUpgrade);
    m_refresh->setEnabled(idle);
    m_import->setEnabled(idle);
    m_install->setText(action.canUpgrade ? qtTrId("升级") : qtTrId("安装"));
    m_install->setEnabled(installable);
    m_localInstall->setEnabled(installable);
    m_remove->setVisible(selectedIsUserInstalled());
    m_remove->setEnabled(idle && selectedIsUserInstalled() && m_snapshot.error.isEmpty() && action.canRemove);
    // B11-02:装好的用户版本要等下次启动才运行(与状态胶囊「下次启动」同一判定),下一步就是重启。
    const bool pending = row && rowStatus(*row).startsWith(qtTrId("下次启动：%1").arg(QString()));
    m_restart->setVisible(pending);
    m_restart->setEnabled(idle && pending);
    m_progress->setVisible(m_running);
    m_cancelButton->setVisible(m_running);
    m_cancelButton->setEnabled(m_running && !m_closing && m_cancel
        && !m_cancel->load(std::memory_order_acquire));
    setProperty("busy", m_running);
    setProperty("catalogAvailable", m_catalogValid);
}

void PluginMarketWidget::cancelOperation() {
    if (!m_cancel || !m_running) return;
    m_cancel->store(true, std::memory_order_release);
    m_status->setText(qtTrId("正在取消操作…"));
    updateControls();
}

void PluginMarketWidget::shutdown() {
    if (m_closing) return;
    m_closing = true;
    ++m_generation;
    if (m_cancel) m_cancel->store(true, std::memory_order_release);
}

int PluginMarketWidget::visibleRowCount() const { return m_list->topLevelItemCount(); }
QString PluginMarketWidget::detailText() const { return m_detail->text(); }
QString PluginMarketWidget::statusText() const { return m_status->text(); }

} // namespace janus::ui
