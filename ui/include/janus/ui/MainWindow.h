#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QHash>
#include <QMainWindow>
#include <QString>

class QLabel;
class QMenu;
class QScrollArea;

namespace janus::core   { class ICoreContext; }
namespace janus::plugin { struct Command; }

namespace janus::ui {

class JANUS_UI_API MainWindow final : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(janus::core::ICoreContext* ctx, QWidget* parent = nullptr);
    ~MainWindow() override;

private slots:
    void onActionOpen();
    void onActionFitToWindow();
    void onActionActualSize();
    void onActionAbout();

    void onPluginCommand(QString commandId);                 // queued from any thread
    void onDocumentEvent(QString topic, QVariantMap payload); // queued from any thread

private:
    void buildMenus();
    void renderCurrentImage(double zoom);
    void wireBusSubscriptions();
    void wireCommandRegistry();
    QMenu* ensureMenuForAnchor(const QString& anchor);

    janus::core::ICoreContext* m_ctx       = nullptr;
    QLabel*                    m_imageLbl  = nullptr;
    QScrollArea*               m_scroll    = nullptr;
    QMenu*                     m_fileMenu  = nullptr;
    QMenu*                     m_viewMenu  = nullptr;
    QMenu*                     m_pluginMenu= nullptr;
    QMenu*                     m_helpMenu  = nullptr;
    QHash<QString, QMenu*>     m_anchorMenus;
    double                     m_zoom      = 1.0;
};

}  // namespace janus::ui
