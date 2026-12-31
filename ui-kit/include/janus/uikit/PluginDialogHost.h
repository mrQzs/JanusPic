#pragma once

#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IHostUiService.h"
#include "janus/uikit/IImageEditUiService.h"

#include <QApplication>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QWidget>
#include <Qt>

#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

namespace janus::uikit {

inline QWidget* hostWindowParent(janus::core::ICoreContext* ctx) {
    if (ctx && ctx->services()) {
        if (auto* host = ctx->services()->get<IHostUiService>()) {
            if (QWidget* window = host->hostWindow()) {
                return window;
            }
        }
    }
    return QApplication::activeWindow();
}

inline void publishSaveAsRequested(janus::core::ICoreContext* ctx,
                                   const IImageEditUiService* edit,
                                   bool requested = true) {
    if (!requested || !ctx || !edit || !ctx->eventBus()) return;
    ctx->eventBus()->publish(
        QString::fromUtf8(janus::core::topics::kSaveAsRequested),
        {{QStringLiteral("editorVersion"),
          QVariant::fromValue(edit->captureSnapshot().version)}});
}

struct PluginDialogHostOptions {
    bool deleteOnClose = true;
    bool adoptEditor = false;
    bool acquireArchiveLease = false;
    std::optional<Qt::WindowModality> modality;
};

template <typename Dialog>
class PluginDialogHost final {
    static_assert(std::is_base_of_v<QWidget, Dialog>,
                  "PluginDialogHost<Dialog>: Dialog must derive from QWidget.");

public:
    PluginDialogHost() = default;
    ~PluginDialogHost() { destroy(); }

    PluginDialogHost(const PluginDialogHost&) = delete;
    PluginDialogHost& operator=(const PluginDialogHost&) = delete;
    PluginDialogHost(PluginDialogHost&&) = delete;
    PluginDialogHost& operator=(PluginDialogHost&&) = delete;

    Dialog* dialog() const noexcept { return m_dialog.data(); }
    bool isVisible() const { return m_dialog && m_dialog->isVisible(); }

    bool raiseIfOpen(const PluginDialogHostOptions& options = {}) {
        if (options.deleteOnClose && m_dialog && !m_dialog->isVisible()) {
            destroy();
        }
        if (!m_dialog) {
            return false;
        }
        if (!options.deleteOnClose && !m_dialog->isVisible()) {
            m_dialog->show();
        }
        m_dialog->raise();
        m_dialog->activateWindow();
        return true;
    }

    template <typename CreateFn, typename UpdateExistingFn = std::nullptr_t>
    Dialog* open(janus::core::ICoreContext* ctx,
                 const PluginDialogHostOptions& options,
                 CreateFn&& createFn,
                 UpdateExistingFn&& updateExistingFn = nullptr) {
        if (options.deleteOnClose && m_dialog && !m_dialog->isVisible()) {
            destroy();
        }
        if (m_dialog) {
            if constexpr (!std::is_same_v<std::decay_t<UpdateExistingFn>, std::nullptr_t>) {
                if constexpr (std::is_convertible_v<UpdateExistingFn, bool>) {
                    if (updateExistingFn) {
                        updateExistingFn(*m_dialog);
                    }
                } else {
                    updateExistingFn(*m_dialog);
                }
            }
            if (!options.deleteOnClose && !m_dialog->isVisible()) {
                m_dialog->show();
            }
            m_dialog->raise();
            m_dialog->activateWindow();
            return m_dialog.data();
        }

        Dialog* created = std::forward<CreateFn>(createFn)(hostWindowParent(ctx));
        if (!created) {
            return nullptr;
        }

        m_dialog = created;
        m_dialog->setAttribute(Qt::WA_DeleteOnClose, options.deleteOnClose);
        if (options.modality.has_value()) {
            m_dialog->setWindowModality(*options.modality);
        }
        if (!m_dialog->windowFlags().testFlag(Qt::FramelessWindowHint)
            && m_dialog->minimumSize() != m_dialog->maximumSize()) {
            m_dialog->setWindowFlag(Qt::WindowMaximizeButtonHint, true);
        }

        if (options.acquireArchiveLease && ctx) {
            if (auto* nav = ctx->navigator(); nav && nav->isArchiveContext()) {
                m_archiveLease = nav->archiveSessionHandle();
                if (m_archiveLease) {
                    m_leaseConn = QObject::connect(
                        m_dialog, &QObject::destroyed, m_dialog,
                        [this]() { m_archiveLease.reset(); });
                }
            }
        }

        if (options.adoptEditor && ctx && ctx->services()) {
            if (auto* edit = ctx->services()->get<IImageEditUiService>()) {
                edit->adoptEditorDialog(m_dialog);
            }
        }

        m_dialog->show();
        if (!options.deleteOnClose) {
            m_dialog->raise();
            m_dialog->activateWindow();
        }
        return m_dialog.data();
    }

    void destroy() {
        QObject::disconnect(m_leaseConn);
        m_leaseConn = {};
        if (auto* dlg = m_dialog.data()) {
            m_dialog.clear();
            dlg->hide();
            delete dlg;
        }
        m_archiveLease.reset();
    }

private:
    QPointer<Dialog> m_dialog;
    std::shared_ptr<void> m_archiveLease;
    QMetaObject::Connection m_leaseConn;
};

}  // namespace janus::uikit
