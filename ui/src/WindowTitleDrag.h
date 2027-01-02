#pragma once

// Shared title-bar drag controller (macOS fused chrome + frameless dialogs).
//
// Contract:
//  - Left press on a non-interactive blank area starts a window move:
//      1) IWindowChromeBridge::beginSystemMove (macOS performWindowDragWithEvent:)
//      2) QWindow::startSystemMove (Win32 / X11 / Wayland native move)
//      3) manual globalPosition-delta fallback so synthetic Qt Test events and
//         platforms without a native move loop still drag deterministically.
//  - Left double-click on a blank area zooms (native performZoom: when available,
//    otherwise maximize/normal toggle).
//  - Interactive controls (buttons, line edits, combos, sliders, tab bars, menu
//    items) never start a drag and keep their own mouse handling.
//
// Header-only QObject without Q_OBJECT: eventFilter is a plain virtual, so test
// targets that compile DialogTitleBar.cpp / MainWindow sources directly need no
// extra moc or source-list entries.

#include "UiShellBackend.h"
#include "janus/spi/UiShellPlatformSpi.h"

#include <QAbstractButton>
#include <QAbstractSlider>
#include <QComboBox>
#include <QEvent>
#include <QLineEdit>
#include <QList>
#include <QMenuBar>
#include <QMouseEvent>
#include <QObject>
#include <QPointer>
#include <QPointF>
#include <QTabBar>
#include <QWidget>
#include <QWindow>

#include <functional>
#include <memory>

namespace janus::ui {

class WindowTitleDragController final : public QObject {
public:
    // Optional chrome-bridge provider: callers that already link UiShellRegistry
    // (MainWindow) inject it; standalone widgets (DialogTitleBar) rely on
    // QWindow::startSystemMove + the manual fallback, keeping test targets that
    // compile DialogTitleBar.cpp directly free of new link dependencies.
    using ChromeProvider = std::function<std::shared_ptr<janus::spi::IWindowChromeBridge>()>;

    explicit WindowTitleDragController(QWidget* window, ChromeProvider provider = {},
                                       QObject* parent = nullptr)
        : QObject(parent ? parent : window), m_window(window),
          m_chromeProvider(std::move(provider)) {}

    void addDragArea(QWidget* area) {
        if (!area) return;
        for (const auto& p : m_areas) {
            if (p.data() == area) return;
        }
        m_areas.append(QPointer<QWidget>(area));
        area->installEventFilter(this);
    }

    bool eventFilter(QObject* obj, QEvent* ev) override {
        if (!m_window) return QObject::eventFilter(obj, ev);
        switch (ev->type()) {
        case QEvent::MouseButtonPress: {
            auto* me = static_cast<QMouseEvent*>(ev);
            auto* area = qobject_cast<QWidget*>(obj);
            if (me->button() != Qt::LeftButton || !area
                || isInteractiveAt(area, me->position().toPoint())) {
                break;
            }
            m_pressGlobal = me->globalPosition();
            m_pressWindowPos = m_window->pos();
            m_moved = false;
            bool systemTook = false;
            const auto chrome = m_chromeProvider ? m_chromeProvider() : nullptr;
            const WId wid = m_window->internalWinId() ? m_window->internalWinId()
                                                      : m_window->winId();
            if (chrome && wid) {
                systemTook = chrome->beginSystemMove(
                    platform::makeNativeWindowHandle(wid));
            }
            if (!systemTook) {
                if (QWindow* wh = m_window->windowHandle()) {
                    systemTook = wh->startSystemMove();
                }
            }
            if (systemTook) {
                m_systemDrag = true;
                return true;
            }
            // Manual fallback: the press is consumed before Qt sets an implicit
            // grab, so grab explicitly to keep moves/release flowing to `area`.
            m_manualPending = true;
            m_grabber = area;
            area->grabMouse();
            return true;
        }
        case QEvent::MouseMove: {
            if (!m_manualPending) break;
            auto* me = static_cast<QMouseEvent*>(ev);
            const QPointF delta = me->globalPosition() - m_pressGlobal;
            if (!m_moved && delta.manhattanLength() < 3.0) break;
            m_moved = true;
            m_window->move(m_pressWindowPos + delta.toPoint());
            return true;
        }
        case QEvent::MouseButtonRelease: {
            if (m_grabber) {
                m_grabber->releaseMouse();
                m_grabber = nullptr;
            }
            m_manualPending = false;
            m_systemDrag = false;
            break;
        }
        case QEvent::MouseButtonDblClick: {
            auto* me = static_cast<QMouseEvent*>(ev);
            auto* area = qobject_cast<QWidget*>(obj);
            if (me->button() != Qt::LeftButton || !area
                || isInteractiveAt(area, me->position().toPoint())) {
                break;
            }
            bool zoomed = false;
            const auto chrome = m_chromeProvider ? m_chromeProvider() : nullptr;
            const WId wid = m_window->internalWinId() ? m_window->internalWinId()
                                                      : m_window->winId();
            if (chrome && wid) {
                zoomed = chrome->performWindowZoom(
                    platform::makeNativeWindowHandle(wid));
            }
            if (!zoomed) {
                // Fixed-size brand dialogs have no zoom affordance natively;
                // never force-maximize them from a double-click.
                if (m_window->minimumSize() == m_window->maximumSize()) {
                    return true;
                }
                if (m_window->isMaximized()) m_window->showNormal();
                else m_window->showMaximized();
            }
            return true;
        }
        default:
            break;
        }
        return QObject::eventFilter(obj, ev);
    }

private:
    static bool isInteractiveWidget(const QWidget* w) {
        return qobject_cast<const QAbstractButton*>(w) != nullptr
            || qobject_cast<const QLineEdit*>(w) != nullptr
            || qobject_cast<const QComboBox*>(w) != nullptr
            || qobject_cast<const QAbstractSlider*>(w) != nullptr
            || qobject_cast<const QTabBar*>(w) != nullptr;
    }

    static bool isInteractiveAt(QWidget* area, const QPoint& local) {
        if (isInteractiveWidget(area)) return true;
        if (auto* mb = qobject_cast<QMenuBar*>(area)) {
            if (mb->actionAt(local) != nullptr) return true;
        }
        for (QWidget* w = area->childAt(local); w && w != area; w = w->parentWidget()) {
            if (isInteractiveWidget(w)) return true;
            if (auto* mb = qobject_cast<QMenuBar*>(w)) {
                if (mb->actionAt(mb->mapFrom(area, local)) != nullptr) return true;
            }
        }
        return false;
    }

    QPointer<QWidget> m_window;
    ChromeProvider m_chromeProvider;
    QList<QPointer<QWidget>> m_areas;
    QPointer<QWidget> m_grabber;
    QPointF m_pressGlobal;
    QPoint m_pressWindowPos;
    bool m_manualPending = false;
    bool m_systemDrag = false;
    bool m_moved = false;
};

}  // namespace janus::ui
