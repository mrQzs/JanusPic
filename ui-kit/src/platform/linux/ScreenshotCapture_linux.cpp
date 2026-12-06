#include "UiKitPlatformBackend.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QCursor>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QObject>
#include <QPixmap>
#include <QScreen>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QVariantMap>

#ifdef JANUS_HAS_QT_DBUS
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusObjectPath>
#include <QDBusReply>
#endif

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <unistd.h>
#include <vector>

#if __has_include(<xcb/xcb.h>)
#include <xcb/xcb.h>
#define JANUS_HAS_XCB_CAPTURE 1
#endif

namespace janus::uikit::platform {
namespace {

class PortalWaiter final : public QObject {
    Q_OBJECT
public:
    explicit PortalWaiter(QEventLoop* loop) : m_loop(loop) {}
    bool done = false;
    uint responseCode = 2;
    QString uri;

public slots:
    void onResponse(uint code, const QVariantMap& results) {
        responseCode = code;
        uri = results.value(QStringLiteral("uri")).toString();
        done = true;
        if (m_loop) m_loop->quit();
    }

private:
    QEventLoop* m_loop = nullptr;
};

bool isWaylandSession() {
    if (qEnvironmentVariableIntValue("JANUS_TEST_SCREENSHOT_PORTAL") == 1) {
        return true;
    }
    if (!QGuiApplication::instance()) return false;
    const QString plat = QGuiApplication::platformName().trimmed().toLower();
    return plat.startsWith(QLatin1String("wayland"));
}

bool isX11Session() {
    if (isWaylandSession()) return false;
    if (!QGuiApplication::instance()) return false;
    return QGuiApplication::platformName().compare(QLatin1String("xcb"), Qt::CaseInsensitive) == 0;
}

janus::spi::PixelBuffer pixelBufferFromImage(const QImage& img) {
    janus::spi::PixelBuffer out;
    if (img.isNull() || img.width() <= 0 || img.height() <= 0) return out;
    const QImage rgba = img.format() == QImage::Format_RGBA8888
        ? img
        : img.convertToFormat(QImage::Format_RGBA8888);
    if (rgba.isNull()) return out;
    out.width = uint32_t(rgba.width());
    out.height = uint32_t(rgba.height());
    out.strideBytes = uint32_t(rgba.width()) * 4u;
    out.format = janus::spi::PixelFormat::Rgba8888;
    out.bytes.resize(size_t(out.strideBytes) * size_t(out.height));
    for (uint32_t y = 0; y < out.height; ++y) {
        std::memcpy(out.bytes.data() + size_t(y) * out.strideBytes,
                    rgba.constScanLine(int(y)),
                    out.strideBytes);
    }
    return out;
}

bool isScreenshotPortalAvailable() {
#ifdef JANUS_HAS_QT_DBUS
    if (qEnvironmentVariableIsEmpty("DBUS_SESSION_BUS_ADDRESS")) return false;
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) return false;
    if (auto* iface = bus.interface()) {
        if (!iface->isServiceRegistered(QStringLiteral("org.freedesktop.portal.Desktop"))) {
            return false;
        }
    }
    QDBusInterface portal(QStringLiteral("org.freedesktop.portal.Desktop"),
                          QStringLiteral("/org/freedesktop/portal/desktop"),
                          QStringLiteral("org.freedesktop.portal.Screenshot"),
                          bus);
    return portal.isValid();
#else
    return false;
#endif
}

janus::spi::PixelBuffer captureViaWaylandPortal(bool interactivePreferred) {
#ifdef JANUS_HAS_QT_DBUS
    if (qEnvironmentVariableIntValue("JANUS_TEST_SCREEN_CAPTURE_DENIED") == 1) {
        return {};
    }
    if (qEnvironmentVariableIsEmpty("DBUS_SESSION_BUS_ADDRESS")) {
        return {};
    }
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        return {};
    }

    const QString portalService = QStringLiteral("org.freedesktop.portal.Desktop");
    if (auto* busIface = bus.interface();
        busIface && !busIface->isServiceRegistered(portalService)) {
        return {};
    }

    QDBusInterface portal(portalService,
                          QStringLiteral("/org/freedesktop/portal/desktop"),
                          QStringLiteral("org.freedesktop.portal.Screenshot"),
                          bus);
    if (!portal.isValid()) {
        return {};
    }

    const QString token = QStringLiteral("janus_")
        + QUuid::createUuid().toString(QUuid::Id128).left(12);
    QVariantMap options;
    options.insert(QStringLiteral("handle_token"), token);
    options.insert(QStringLiteral("interactive"), interactivePreferred);

    QString senderName = bus.baseService();
    if (senderName.startsWith(QLatin1Char(':'))) senderName.remove(0, 1);
    senderName.replace(QLatin1Char('.'), QLatin1Char('_'));
    const QString expectedRequestPath =
        QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(senderName, token);

    QEventLoop loop;
    PortalWaiter waiter(&loop);
    // Connect before calling Screenshot to eliminate signal race on fast portals.
    bus.connect(portalService, expectedRequestPath,
                QStringLiteral("org.freedesktop.portal.Request"),
                QStringLiteral("Response"),
                &waiter, SLOT(onResponse(uint,QVariantMap)));

    QDBusReply<QDBusObjectPath> reply = portal.call(
        QStringLiteral("Screenshot"), QString(), options);
    if (!reply.isValid()) {
        return {};
    }
    const QString actualPath = reply.value().path();
    if (!actualPath.isEmpty() && actualPath != expectedRequestPath) {
        bus.disconnect(portalService, expectedRequestPath,
                       QStringLiteral("org.freedesktop.portal.Request"),
                       QStringLiteral("Response"),
                       &waiter, SLOT(onResponse(uint,QVariantMap)));
        bus.connect(portalService, actualPath,
                    QStringLiteral("org.freedesktop.portal.Request"),
                    QStringLiteral("Response"),
                    &waiter, SLOT(onResponse(uint,QVariantMap)));
    }

    if (!waiter.done) {
        int timeoutMs = interactivePreferred ? 15000 : 3000;
        if (qEnvironmentVariableIsSet("JANUS_TEST_PORTAL_TIMEOUT_MS")) {
            bool ok = false;
            const int v = qEnvironmentVariableIntValue("JANUS_TEST_PORTAL_TIMEOUT_MS", &ok);
            if (ok && v > 0) timeoutMs = std::min(v, 5000);
        }
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        timer.start(timeoutMs);
        loop.exec();
    }

    if (!waiter.done || waiter.responseCode != 0 || waiter.uri.isEmpty()) {
        return {};
    }

    const QUrl url(waiter.uri);
    const QString localPath = url.isLocalFile() ? url.toLocalFile() : waiter.uri;
    if (localPath.isEmpty() || !QFileInfo::exists(localPath)) {
        return {};
    }
    QImage img(localPath);
    const QString cleanPath = QDir::cleanPath(localPath);
    const QString cleanTmp = QDir::cleanPath(QDir::tempPath());
    if (cleanPath.startsWith(cleanTmp + QLatin1Char('/'))
        || cleanPath.startsWith(QStringLiteral("/tmp/"))) {
        QFile::remove(localPath);
    }
    return pixelBufferFromImage(img);
#else
    Q_UNUSED(interactivePreferred);
    return {};
#endif
}

#ifdef JANUS_HAS_XCB_CAPTURE
struct XcbCaptureApi {
    void* lib = nullptr;
    decltype(&xcb_connect)                     connect = nullptr;
    decltype(&xcb_connection_has_error)        connError = nullptr;
    decltype(&xcb_disconnect)                  disconnect = nullptr;
    decltype(&xcb_get_setup)                   getSetup = nullptr;
    decltype(&xcb_setup_roots_iterator)        rootsIter = nullptr;
    decltype(&xcb_screen_next)                 screenNext = nullptr;
    decltype(&xcb_intern_atom)                 internAtom = nullptr;
    decltype(&xcb_intern_atom_reply)           internReply = nullptr;
    decltype(&xcb_get_property)                getProp = nullptr;
    decltype(&xcb_get_property_reply)          getPropReply = nullptr;
    decltype(&xcb_get_property_value)          getPropVal = nullptr;
    decltype(&xcb_get_property_value_length)   getPropLen = nullptr;
    decltype(&xcb_get_window_attributes)       getAttrs = nullptr;
    decltype(&xcb_get_window_attributes_reply) getAttrsReply = nullptr;
    decltype(&xcb_get_geometry)                getGeom = nullptr;
    decltype(&xcb_get_geometry_reply)          getGeomReply = nullptr;
    decltype(&xcb_translate_coordinates)       translateCoords = nullptr;
    decltype(&xcb_translate_coordinates_reply) translateCoordsReply = nullptr;
    decltype(&xcb_query_pointer)               queryPointer = nullptr;
    decltype(&xcb_query_pointer_reply)         queryPointerReply = nullptr;

    bool load() {
        lib = dlopen("libxcb.so.1", RTLD_LAZY);
        if (!lib) return false;
        connect = reinterpret_cast<decltype(&xcb_connect)>(dlsym(lib, "xcb_connect"));
        connError = reinterpret_cast<decltype(&xcb_connection_has_error)>(dlsym(lib, "xcb_connection_has_error"));
        disconnect = reinterpret_cast<decltype(&xcb_disconnect)>(dlsym(lib, "xcb_disconnect"));
        getSetup = reinterpret_cast<decltype(&xcb_get_setup)>(dlsym(lib, "xcb_get_setup"));
        rootsIter = reinterpret_cast<decltype(&xcb_setup_roots_iterator)>(dlsym(lib, "xcb_setup_roots_iterator"));
        screenNext = reinterpret_cast<decltype(&xcb_screen_next)>(dlsym(lib, "xcb_screen_next"));
        internAtom = reinterpret_cast<decltype(&xcb_intern_atom)>(dlsym(lib, "xcb_intern_atom"));
        internReply = reinterpret_cast<decltype(&xcb_intern_atom_reply)>(dlsym(lib, "xcb_intern_atom_reply"));
        getProp = reinterpret_cast<decltype(&xcb_get_property)>(dlsym(lib, "xcb_get_property"));
        getPropReply = reinterpret_cast<decltype(&xcb_get_property_reply)>(dlsym(lib, "xcb_get_property_reply"));
        getPropVal = reinterpret_cast<decltype(&xcb_get_property_value)>(dlsym(lib, "xcb_get_property_value"));
        getPropLen = reinterpret_cast<decltype(&xcb_get_property_value_length)>(dlsym(lib, "xcb_get_property_value_length"));
        getAttrs = reinterpret_cast<decltype(&xcb_get_window_attributes)>(dlsym(lib, "xcb_get_window_attributes"));
        getAttrsReply = reinterpret_cast<decltype(&xcb_get_window_attributes_reply)>(dlsym(lib, "xcb_get_window_attributes_reply"));
        getGeom = reinterpret_cast<decltype(&xcb_get_geometry)>(dlsym(lib, "xcb_get_geometry"));
        getGeomReply = reinterpret_cast<decltype(&xcb_get_geometry_reply)>(dlsym(lib, "xcb_get_geometry_reply"));
        translateCoords = reinterpret_cast<decltype(&xcb_translate_coordinates)>(dlsym(lib, "xcb_translate_coordinates"));
        translateCoordsReply = reinterpret_cast<decltype(&xcb_translate_coordinates_reply)>(dlsym(lib, "xcb_translate_coordinates_reply"));
        queryPointer = reinterpret_cast<decltype(&xcb_query_pointer)>(dlsym(lib, "xcb_query_pointer"));
        queryPointerReply = reinterpret_cast<decltype(&xcb_query_pointer_reply)>(dlsym(lib, "xcb_query_pointer_reply"));
        return connect && connError && disconnect && getSetup && rootsIter && screenNext
            && internAtom && internReply && getProp && getPropReply && getPropVal
            && getPropLen && getAttrs && getAttrsReply && getGeom && getGeomReply
            && translateCoords && translateCoordsReply && queryPointer && queryPointerReply;
    }

    ~XcbCaptureApi() {
        if (lib) dlclose(lib);
    }
};

xcb_atom_t internAtom(XcbCaptureApi& api, xcb_connection_t* conn, const char* name) {
    xcb_intern_atom_reply_t* r = api.internReply(
        conn, api.internAtom(conn, 0, uint16_t(std::strlen(name)), name), nullptr);
    if (!r) return XCB_ATOM_NONE;
    const xcb_atom_t atom = r->atom;
    std::free(r);
    return atom;
}

QString readProcComm(uint32_t pid) {
    if (pid == 0) return {};
    QFile f(QStringLiteral("/proc/%1/comm").arg(pid));
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(f.readAll()).trimmed();
}

QString readWindowTitle(XcbCaptureApi& api, xcb_connection_t* conn, xcb_window_t win,
                        xcb_atom_t netWmName, xcb_atom_t utf8Atom) {
    if (netWmName != XCB_ATOM_NONE && utf8Atom != XCB_ATOM_NONE) {
        xcb_get_property_reply_t* r = api.getPropReply(
            conn, api.getProp(conn, 0, win, netWmName, utf8Atom, 0, 1024), nullptr);
        if (r) {
            const int len = api.getPropLen(r);
            const char* val = static_cast<const char*>(api.getPropVal(r));
            QString title;
            if (val && len > 0) title = QString::fromUtf8(val, len);
            std::free(r);
            if (!title.isEmpty()) return title;
        }
    }
    xcb_get_property_reply_t* r = api.getPropReply(
        conn, api.getProp(conn, 0, win, XCB_ATOM_WM_NAME, XCB_ATOM_STRING, 0, 1024), nullptr);
    if (r) {
        const int len = api.getPropLen(r);
        const char* val = static_cast<const char*>(api.getPropVal(r));
        QString title;
        if (val && len > 0) title = QString::fromLatin1(val, len);
        std::free(r);
        return title;
    }
    return {};
}

std::vector<janus::spi::WindowHitRect> enumerateX11Windows(
    const janus::spi::NativeWindowHandle& excludeSelf,
    int* outCursorX = nullptr,
    int* outCursorY = nullptr) {
    std::vector<janus::spi::WindowHitRect> out;
    if (qEnvironmentVariableIsEmpty("DISPLAY")) return out;

    XcbCaptureApi api;
    if (!api.load()) return out;

    int screenNum = 0;
    xcb_connection_t* conn = api.connect(nullptr, &screenNum);
    if (!conn || api.connError(conn)) {
        if (conn) api.disconnect(conn);
        return out;
    }

    const xcb_setup_t* setup = api.getSetup(conn);
    xcb_window_t root = XCB_WINDOW_NONE;
    if (setup) {
        xcb_screen_iterator_t it = api.rootsIter(setup);
        for (int i = 0; it.rem > 0 && i < screenNum; ++i) {
            api.screenNext(&it);
        }
        if (it.rem > 0 && it.data) root = it.data->root;
    }
    if (root == XCB_WINDOW_NONE) {
        api.disconnect(conn);
        return out;
    }

    if (outCursorX && outCursorY) {
        xcb_query_pointer_reply_t* ptr = api.queryPointerReply(
            conn, api.queryPointer(conn, root), nullptr);
        if (ptr) {
            *outCursorX = ptr->root_x;
            *outCursorY = ptr->root_y;
            std::free(ptr);
        }
    }

    const xcb_atom_t aClientStack = internAtom(api, conn, "_NET_CLIENT_LIST_STACKING");
    const xcb_atom_t aNetWmName = internAtom(api, conn, "_NET_WM_NAME");
    const xcb_atom_t aUtf8 = internAtom(api, conn, "UTF8_STRING");
    const xcb_atom_t aWmPid = internAtom(api, conn, "_NET_WM_PID");
    const xcb_atom_t aFrameExtents = internAtom(api, conn, "_NET_FRAME_EXTENTS");
    const xcb_atom_t aGtkExtents = internAtom(api, conn, "_GTK_FRAME_EXTENTS");
    const xcb_atom_t aWmState = internAtom(api, conn, "_NET_WM_STATE");
    const xcb_atom_t aStateHidden = internAtom(api, conn, "_NET_WM_STATE_HIDDEN");

    if (aClientStack == XCB_ATOM_NONE) {
        api.disconnect(conn);
        return out;
    }

    xcb_get_property_reply_t* listReply = api.getPropReply(
        conn, api.getProp(conn, 0, root, aClientStack, XCB_ATOM_WINDOW, 0, 4096), nullptr);
    if (!listReply) {
        api.disconnect(conn);
        return out;
    }

    const int nWins = api.getPropLen(listReply) / int(sizeof(xcb_window_t));
    const auto* wins = static_cast<const xcb_window_t*>(api.getPropVal(listReply));
    std::vector<xcb_window_t> winIds;
    if (wins && nWins > 0) {
        winIds.assign(wins, wins + nWins);
    }
    std::free(listReply);

    const uint32_t selfPid = uint32_t(::getpid());
    const uint64_t excludeXid =
        (excludeSelf.kind == janus::spi::NativeWindowHandle::Kind::X11Window)
            ? excludeSelf.handle : 0;

    // _NET_CLIENT_LIST_STACKING is bottom-to-top; iterate top-to-bottom.
    for (auto it = winIds.rbegin(); it != winIds.rend(); ++it) {
        const xcb_window_t win = *it;
        if (excludeXid != 0 && uint64_t(win) == excludeXid) continue;

        uint32_t pid = 0;
        if (aWmPid != XCB_ATOM_NONE) {
            xcb_get_property_reply_t* pr = api.getPropReply(
                conn, api.getProp(conn, 0, win, aWmPid, XCB_ATOM_CARDINAL, 0, 1), nullptr);
            if (pr) {
                if (api.getPropLen(pr) >= int(sizeof(uint32_t))) {
                    pid = *static_cast<const uint32_t*>(api.getPropVal(pr));
                }
                std::free(pr);
            }
            if (pid == selfPid) continue;
        }

        xcb_get_window_attributes_reply_t* attr = api.getAttrsReply(
            conn, api.getAttrs(conn, win), nullptr);
        const bool viewable = attr && attr->map_state == XCB_MAP_STATE_VIEWABLE;
        if (attr) std::free(attr);
        if (!viewable) continue;

        if (aWmState != XCB_ATOM_NONE && aStateHidden != XCB_ATOM_NONE) {
            bool hidden = false;
            xcb_get_property_reply_t* sr = api.getPropReply(
                conn, api.getProp(conn, 0, win, aWmState, XCB_ATOM_ATOM, 0, 32), nullptr);
            if (sr) {
                const int cnt = api.getPropLen(sr) / int(sizeof(xcb_atom_t));
                const auto* atoms = static_cast<const xcb_atom_t*>(api.getPropVal(sr));
                for (int i = 0; atoms && i < cnt; ++i) {
                    if (atoms[i] == aStateHidden) {
                        hidden = true;
                        break;
                    }
                }
                std::free(sr);
            }
            if (hidden) continue;
        }

        xcb_get_geometry_reply_t* geom = api.getGeomReply(conn, api.getGeom(conn, win), nullptr);
        if (!geom) continue;
        int32_t w = int32_t(geom->width);
        int32_t h = int32_t(geom->height);
        std::free(geom);
        if (w <= 1 || h <= 1) continue;

        xcb_translate_coordinates_reply_t* tr = api.translateCoordsReply(
            conn, api.translateCoords(conn, win, root, 0, 0), nullptr);
        if (!tr) continue;
        int32_t x = int32_t(tr->dst_x);
        int32_t y = int32_t(tr->dst_y);
        std::free(tr);

        if (aGtkExtents != XCB_ATOM_NONE) {
            xcb_get_property_reply_t* gr = api.getPropReply(
                conn, api.getProp(conn, 0, win, aGtkExtents, XCB_ATOM_CARDINAL, 0, 4), nullptr);
            if (gr) {
                if (api.getPropLen(gr) >= int(4 * sizeof(uint32_t))) {
                    const auto* e = static_cast<const uint32_t*>(api.getPropVal(gr));
                    x += int32_t(e[0]);
                    y += int32_t(e[2]);
                    w = std::max(1, w - int32_t(e[0] + e[1]));
                    h = std::max(1, h - int32_t(e[2] + e[3]));
                }
                std::free(gr);
            }
        } else if (aFrameExtents != XCB_ATOM_NONE) {
            xcb_get_property_reply_t* fr = api.getPropReply(
                conn, api.getProp(conn, 0, win, aFrameExtents, XCB_ATOM_CARDINAL, 0, 4), nullptr);
            if (fr) {
                if (api.getPropLen(fr) >= int(4 * sizeof(uint32_t))) {
                    const auto* e = static_cast<const uint32_t*>(api.getPropVal(fr));
                    x -= int32_t(e[0]);
                    y -= int32_t(e[2]);
                    w += int32_t(e[0] + e[1]);
                    h += int32_t(e[2] + e[3]);
                }
                std::free(fr);
            }
        }

        double dpr = 1.0;
        if (QScreen* scr = QGuiApplication::screenAt(QPoint(x + w / 2, y + h / 2))) {
            dpr = scr->devicePixelRatio() > 0.0 ? scr->devicePixelRatio() : 1.0;
        }
        janus::spi::WindowHitRect hr;
        hr.x = qRound(double(x) / dpr);
        hr.y = qRound(double(y) / dpr);
        hr.w = std::max(1, qRound(double(w) / dpr));
        hr.h = std::max(1, qRound(double(h) / dpr));
        hr.scale = dpr;
        const QByteArray titleUtf8 = readWindowTitle(api, conn, win, aNetWmName, aUtf8).toUtf8();
        hr.title.assign(titleUtf8.constData(), size_t(titleUtf8.size()));
        const QByteArray ownerUtf8 = readProcComm(pid).toUtf8();
        hr.ownerApp.assign(ownerUtf8.constData(), size_t(ownerUtf8.size()));
        out.push_back(std::move(hr));
    }

    api.disconnect(conn);
    return out;
}
#endif

class LinuxScreenCaptureBackend final : public janus::spi::IScreenCaptureBackend {
public:
    bool requiresUserPermissionGrant() const noexcept override {
        return isWaylandSession();
    }

    bool hasCapturePermission() const override {
        if (qEnvironmentVariableIntValue("JANUS_TEST_SCREEN_CAPTURE_DENIED") == 1) {
            return false;
        }
        if (isWaylandSession()) {
            return isScreenshotPortalAvailable();
        }
        return true;
    }

    std::vector<janus::spi::WindowHitRect> enumerateVisibleWindows(
        const janus::spi::NativeWindowHandle& excludeSelf) const override {
        if (isX11Session()) {
#ifdef JANUS_HAS_XCB_CAPTURE
            return enumerateX11Windows(excludeSelf);
#else
            Q_UNUSED(excludeSelf);
#endif
        }
        Q_UNUSED(excludeSelf);
        return {};
    }

    bool windowAtCursor(const janus::spi::NativeWindowHandle& excludeSelf,
                        janus::spi::WindowHitRect& outRect) const override {
        if (isX11Session()) {
#ifdef JANUS_HAS_XCB_CAPTURE
            int cx = 0;
            int cy = 0;
            const auto wins = enumerateX11Windows(excludeSelf, &cx, &cy);
            const QPoint cursorLogical = QCursor::pos();
            for (const auto& hr : wins) {
                const int lx = qRound(double(cx) / (hr.scale > 0.0 ? hr.scale : 1.0));
                const int ly = qRound(double(cy) / (hr.scale > 0.0 ? hr.scale : 1.0));
                if ((lx >= hr.x && lx < hr.x + hr.w && ly >= hr.y && ly < hr.y + hr.h)
                    || (cursorLogical.x() >= hr.x && cursorLogical.x() < hr.x + hr.w
                        && cursorLogical.y() >= hr.y && cursorLogical.y() < hr.y + hr.h)) {
                    outRect = hr;
                    return true;
                }
            }
#else
            Q_UNUSED(excludeSelf);
#endif
        }
        Q_UNUSED(excludeSelf);
        if (QScreen* screen = QGuiApplication::screenAt(QCursor::pos())) {
            const QRect g = screen->geometry();
            outRect.x = g.x();
            outRect.y = g.y();
            outRect.w = g.width();
            outRect.h = g.height();
            outRect.scale = screen->devicePixelRatio();
            return true;
        }
        return false;
    }

    janus::spi::PixelBuffer captureDisplayOrPortal(bool interactivePortalPreferred) override {
        if (qEnvironmentVariableIntValue("JANUS_TEST_SCREEN_CAPTURE_DENIED") == 1) {
            return {};
        }
        if (isWaylandSession()) {
            return captureViaWaylandPortal(interactivePortalPreferred);
        }
        if (QScreen* primary = QGuiApplication::primaryScreen()) {
            const QPixmap pm = primary->grabWindow(0);
            if (!pm.isNull()) return pixelBufferFromImage(pm.toImage());
        }
        return {};
    }

    std::vector<janus::spi::CapturedDisplayFrame> captureAllDisplays() override {
        if (qEnvironmentVariableIntValue("JANUS_TEST_SCREEN_CAPTURE_DENIED") == 1) {
            return {};
        }
        if (isWaylandSession()) {
            const janus::spi::PixelBuffer buf = captureViaWaylandPortal(false);
            if (buf.empty()) return {};
            janus::spi::CapturedDisplayFrame f;
            if (QScreen* primary = QGuiApplication::primaryScreen()) {
                const QRect g = primary->geometry();
                f.x = g.x();
                f.y = g.y();
                f.w = g.width();
                f.h = g.height();
                f.dpr = f.w > 0 ? double(buf.width) / double(f.w) : primary->devicePixelRatio();
                const QByteArray nameUtf8 = primary->name().toUtf8();
                f.name.assign(nameUtf8.constData(), size_t(nameUtf8.size()));
            } else {
                f.w = int32_t(buf.width);
                f.h = int32_t(buf.height);
                f.dpr = 1.0;
            }
            f.pixels = buf;
            return {std::move(f)};
        }

        std::vector<janus::spi::CapturedDisplayFrame> out;
        for (QScreen* screen : QGuiApplication::screens()) {
            if (!screen || screen->geometry().isEmpty()) continue;
            const QPixmap pixmap = screen->grabWindow(0);
            if (pixmap.isNull()) continue;

            janus::spi::CapturedDisplayFrame f;
            const QRect g = screen->geometry();
            f.x = g.x();
            f.y = g.y();
            f.w = g.width();
            f.h = g.height();
            f.dpr = pixmap.devicePixelRatio() > 0.0
                ? pixmap.devicePixelRatio()
                : screen->devicePixelRatio();
            const QByteArray nameUtf8 = screen->name().toUtf8();
            f.name.assign(nameUtf8.constData(), size_t(nameUtf8.size()));
            f.pixels = pixelBufferFromImage(pixmap.toImage());
            out.push_back(std::move(f));
        }
        return out;
    }
};

}  // namespace

std::shared_ptr<janus::spi::IScreenCaptureBackend> createDefaultScreenCaptureBackend() {
    return std::make_shared<LinuxScreenCaptureBackend>();
}

}  // namespace janus::uikit::platform

#include "ScreenshotCapture_linux.moc"
