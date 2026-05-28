#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QHash>
#include <QMainWindow>
#include <QString>

#include <memory>

class QMenu;
class QDockWidget;
class QHBoxLayout;
class QListView;
class QFileSystemWatcher;
class QTimer;
class QCloseEvent;

namespace janus::core   { class ICoreContext; class RecentFiles; }
namespace janus::plugin { class IPluginManager; struct Command; }

namespace janus::ui {

class ImageView;
class ThumbnailModel;
class ThumbnailStripUiService;

class JANUS_UI_API MainWindow final : public QMainWindow {
    Q_OBJECT
    friend class ThumbnailStripUiService;
public:
    explicit MainWindow(janus::core::ICoreContext* ctx,
                        janus::plugin::IPluginManager* pluginManager = nullptr,
                        QWidget* parent = nullptr);
    ~MainWindow() override;

protected:
    void closeEvent(QCloseEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private slots:
    void onActionOpen();
    void onActionOpenFolder();
    void onActionFullScreen();
    void onActionAbout();
    void onPluginManager();
    void onMemorySettings();
    void onOverlayToggled(bool on);
    void onDirectoryChanged();

    void onNavNext();
    void onNavPrev();
    void onNavFirst();
    void onNavLast();

    void onPluginCommand(QString commandId);                  // queued from any thread
    void onDocumentEvent(QString topic, QVariantMap payload); // queued from any thread
    void onZoomChanged(qreal factor);

private:
    void buildMenus();
    void wireBusSubscriptions();
    void wireCommandRegistry();
    void openPath(const QString& path);   // setCurrent + openCurrent
    void openCurrent();                   // open navigator()->currentPath()
    void updateStatus();
    void rebuildRecentMenu();
    void applyMemoryBudgetFromConfig();
    void applyOverlayFromConfig();
    void restoreWindowSession();
    void restoreLastDocument();
    void saveWindowSession();
    void clearThumbnails();
    void syncThumbnails();
    bool addThumbnailControl(const QString& id, QWidget* widget);
    bool removeThumbnailControl(const QString& id);
    void watchCurrentDir();   // 把当前 navigator 所在目录切到 QFileSystemWatcher 里
    QMenu* ensureMenuForAnchor(const QString& anchor);

    janus::core::ICoreContext*                m_ctx        = nullptr;
    janus::plugin::IPluginManager*            m_pluginManager = nullptr;
    ImageView*                                m_view       = nullptr;
    QDockWidget*                              m_thumbDock  = nullptr;
    QWidget*                                  m_thumbHost  = nullptr;
    QWidget*                                  m_thumbControls = nullptr;
    QHBoxLayout*                              m_thumbControlsLayout = nullptr;
    QListView*                                m_thumbView  = nullptr;
    ThumbnailModel*                           m_thumbModel = nullptr;
    ThumbnailStripUiService*                  m_thumbService = nullptr;
    QMenu*                                    m_fileMenu   = nullptr;
    QMenu*                                    m_recentMenu = nullptr;
    QMenu*                                    m_viewMenu   = nullptr;
    QMenu*                                    m_pluginMenu = nullptr;
    QMenu*                                    m_settingsMenu = nullptr;
    QMenu*                                    m_helpMenu   = nullptr;
    QAction*                                  m_overlayAct = nullptr;
    QFileSystemWatcher*                       m_dirWatcher = nullptr;
    QTimer*                                   m_dirRefreshTimer = nullptr;
    QString                                   m_watchedDir;
    QHash<QString, QWidget*>                  m_thumbControlWidgets;
    QHash<QString, QMenu*>                    m_anchorMenus;
    std::unique_ptr<janus::core::RecentFiles> m_recent;
    qreal                                     m_zoom       = 1.0;
};

}  // namespace janus::ui
