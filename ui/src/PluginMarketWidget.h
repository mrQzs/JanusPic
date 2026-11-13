#pragma once

#include "janus/plugin/PluginMarketplace.h"

#include <QFutureWatcher>
#include <QThreadPool>
#include <QWidget>

#include <functional>
#include <memory>

class QFrame;
class QLabel;
class QProgressBar;
class QPushButton;
class QTreeWidget;

namespace janus::ui {

class PluginMarketWidget final : public QWidget {
    Q_OBJECT
public:
    enum class SourceFilter { All, Official, ThirdParty };

    // Test seam only. Production construction below always uses the signed Store
    // policy; neither settings nor imported catalogs can replace this backend.
    struct Backend {
        std::function<plugin::market::Snapshot(const std::atomic_bool*)> snapshot;
        std::function<plugin::market::Catalog(const std::atomic_bool*)> cachedCatalog;
        std::function<plugin::market::Catalog(const QString&, const std::atomic_bool*)> loadCatalog;
        std::function<plugin::market::Result(const plugin::market::Entry&, const QString&, const std::atomic_bool*)> install;
        std::function<plugin::market::Result(const QString&, const std::atomic_bool*)> remove;
        std::function<plugin::market::ActionPlan(const plugin::market::Entry&,
            const plugin::market::Snapshot&, const QList<plugin::PluginEntry>&)> plan;
    };
    explicit PluginMarketWidget(plugin::IPluginManager* plugins, QWidget* parent = nullptr);
    explicit PluginMarketWidget(Backend backend, QList<plugin::PluginEntry> runningEntries = {},
                                QWidget* parent = nullptr);
    ~PluginMarketWidget() override;
    void ensureInitialized();
    void setSearch(const QString& query);
    QString searchText() const { return m_query; }
    void setSourceFilter(SourceFilter filter);
    SourceFilter sourceFilter() const { return m_sourceFilter; }
    void selectEntry(const QString& id);
    void refreshCatalog();
    void importCatalog(const QString& path);
    void installSelected(const QString& localPackage = {});
    void removeSelected();
    void cancelOperation();
    void shutdown();
    bool busy() const { return m_running; }
    int visibleRowCount() const;
    QString detailText() const;
    QString statusText() const;

signals:
    void restartRequested();   // 装好 / 移除后待下次启动生效时的「立即重启」

protected:
    void showEvent(QShowEvent* event) override;

private:
    enum class Job { Initial, Catalog, Install, Remove };
    struct WorkResult {
        Job kind = Job::Initial;
        quint64 generation = 0;
        QString id;
        QString name;
        plugin::market::Catalog catalog;
        plugin::market::Snapshot snapshot;
        plugin::market::Result action;
        bool hasCatalog = false;
        bool hasSnapshot = false;
    };
    struct Row { plugin::market::Entry entry; bool inCatalog = false; };
    static Backend productionBackend();
    void buildUi();
    void startJob(Job kind, const QString& path = {});
    void finishJob();
    void rebuildRows();
    void updateDetail();
    void updateControls();
    void updateSourceLabel();
    const Row* selectedRow() const;
    plugin::market::ActionPlan selectedPlan() const;
    bool selectedIsUserInstalled() const;
    bool catalogUsable() const;
    QString rowStatus(const Row& row) const;

    Backend m_backend;
    plugin::IPluginManager* m_plugins = nullptr;
    QList<plugin::PluginEntry> m_runningEntries;
    plugin::market::Catalog m_catalog;
    plugin::market::Snapshot m_snapshot;
    QList<Row> m_rows;
    QString m_query;
    SourceFilter m_sourceFilter = SourceFilter::All;
    QString m_selectedId;
    QString m_catalogError;
    QPushButton* m_filterAll = nullptr;
    QPushButton* m_filterOfficial = nullptr;
    QPushButton* m_filterThirdParty = nullptr;
    QTreeWidget* m_list = nullptr;
    QFrame* m_sourceBanner = nullptr;   // B11-02:目录来源横幅(已验证 = 成功色)
    QLabel* m_sourceTitle = nullptr;
    QLabel* m_source = nullptr;
    QLabel* m_trust = nullptr;
    QLabel* m_empty = nullptr;
    QLabel* m_detail = nullptr;
    QFrame* m_actionBox = nullptr;      // B11-02:安装说明 / 不能安装的原因 + 按钮
    QLabel* m_actionReason = nullptr;
    QLabel* m_status = nullptr;
    QLabel* m_count = nullptr;
    QPushButton* m_refresh = nullptr;
    QPushButton* m_import = nullptr;
    QPushButton* m_install = nullptr;
    QPushButton* m_localInstall = nullptr;
    QPushButton* m_remove = nullptr;
    QPushButton* m_restart = nullptr;
    QPushButton* m_cancelButton = nullptr;
    QProgressBar* m_progress = nullptr;
    QFutureWatcher<WorkResult>* m_watcher = nullptr;
    QThreadPool m_pool;
    std::shared_ptr<std::atomic_bool> m_cancel;
    quint64 m_generation = 0;
    bool m_initialized = false;
    bool m_running = false;
    bool m_catalogValid = false;
    bool m_closing = false;
};

} // namespace janus::ui
