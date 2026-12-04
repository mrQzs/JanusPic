#include "CorePlatformBackend.h"

#include <QByteArray>
#include <QGuiApplication>
#include <QString>

#ifdef JANUS_HAS_QT_DBUS
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QVariantMap>
#endif

#include <cstdlib>
#include <dlfcn.h>

#if __has_include(<xcb/xcb.h>)
#include <xcb/xcb.h>
#define JANUS_HAS_XCB_HEADER 1
#endif

namespace janus::core::platform {
namespace {

constexpr qint64 kMaxIccBytes = 16LL * 1024 * 1024;

bool queryX11IccAtom(int screenIndex, std::vector<uint8_t>& outBytes) {
#ifdef JANUS_HAS_XCB_HEADER
    if (qEnvironmentVariableIsEmpty("DISPLAY"))
        return false;
    const QString plat = QGuiApplication::platformName();
    if (plat == QLatin1String("offscreen") || plat == QLatin1String("minimal"))
        return false;

    void* lib = dlopen("libxcb.so.1", RTLD_LAZY);
    if (!lib)
        return false;

    auto pConnect = reinterpret_cast<decltype(&xcb_connect)>(dlsym(lib, "xcb_connect"));
    auto pConnError = reinterpret_cast<decltype(&xcb_connection_has_error)>(dlsym(lib, "xcb_connection_has_error"));
    auto pDisconnect = reinterpret_cast<decltype(&xcb_disconnect)>(dlsym(lib, "xcb_disconnect"));
    auto pGetSetup = reinterpret_cast<decltype(&xcb_get_setup)>(dlsym(lib, "xcb_get_setup"));
    auto pRootsIter = reinterpret_cast<decltype(&xcb_setup_roots_iterator)>(dlsym(lib, "xcb_setup_roots_iterator"));
    auto pScreenNext = reinterpret_cast<decltype(&xcb_screen_next)>(dlsym(lib, "xcb_screen_next"));
    auto pInternAtom = reinterpret_cast<decltype(&xcb_intern_atom)>(dlsym(lib, "xcb_intern_atom"));
    auto pInternReply = reinterpret_cast<decltype(&xcb_intern_atom_reply)>(dlsym(lib, "xcb_intern_atom_reply"));
    auto pGetProp = reinterpret_cast<decltype(&xcb_get_property)>(dlsym(lib, "xcb_get_property"));
    auto pGetPropReply = reinterpret_cast<decltype(&xcb_get_property_reply)>(dlsym(lib, "xcb_get_property_reply"));
    auto pGetPropVal = reinterpret_cast<decltype(&xcb_get_property_value)>(dlsym(lib, "xcb_get_property_value"));
    auto pGetPropLen = reinterpret_cast<decltype(&xcb_get_property_value_length)>(dlsym(lib, "xcb_get_property_value_length"));

    if (!pConnect || !pConnError || !pDisconnect || !pGetSetup || !pRootsIter
        || !pScreenNext || !pInternAtom || !pInternReply || !pGetProp
        || !pGetPropReply || !pGetPropVal || !pGetPropLen) {
        dlclose(lib);
        return false;
    }

    int defaultScreen = 0;
    xcb_connection_t* conn = pConnect(nullptr, &defaultScreen);
    if (!conn || pConnError(conn)) {
        if (conn) pDisconnect(conn);
        dlclose(lib);
        return false;
    }

    bool ok = false;
    const xcb_setup_t* setup = pGetSetup(conn);
    if (setup) {
        xcb_screen_iterator_t it = pRootsIter(setup);
        const xcb_screen_t* firstScreen = (it.rem > 0) ? it.data : nullptr;
        const int targetIdx = screenIndex >= 0 ? screenIndex : defaultScreen;
        if (targetIdx < setup->roots_len) {
            for (int i = 0; it.rem > 0 && i < targetIdx; ++i)
                pScreenNext(&it);
        }
        const xcb_screen_t* screen = (targetIdx < setup->roots_len && it.rem > 0 && it.data)
            ? it.data
            : firstScreen;
        if (screen) {
            const xcb_window_t root = screen->root;
            const QByteArray atomName = (targetIdx <= 0)
                ? QByteArrayLiteral("_ICC_PROFILE")
                : (QByteArrayLiteral("_ICC_PROFILE_") + QByteArray::number(targetIdx));
            xcb_intern_atom_reply_t* atomReply = pInternReply(
                conn,
                pInternAtom(conn, 1, uint16_t(atomName.size()), atomName.constData()),
                nullptr);
            if (atomReply) {
                const xcb_atom_t atom = atomReply->atom;
                std::free(atomReply);
                if (atom != XCB_ATOM_NONE) {
                    xcb_get_property_reply_t* propReply = pGetPropReply(
                        conn,
                        pGetProp(conn, 0, root, atom, XCB_ATOM_CARDINAL, 0, uint32_t(kMaxIccBytes / 4)),
                        nullptr);
                    if (propReply) {
                        const int len = pGetPropLen(propReply);
                        const void* val = pGetPropVal(propReply);
                        if (val && len > 0 && len <= kMaxIccBytes && propReply->bytes_after == 0) {
                            const auto* bytes = static_cast<const uint8_t*>(val);
                            outBytes.assign(bytes, bytes + len);
                            ok = true;
                        }
                        std::free(propReply);
                    }
                }
            }
        }
    }

    pDisconnect(conn);
    dlclose(lib);
    return ok;
#else
    Q_UNUSED(screenIndex);
    Q_UNUSED(outBytes);
    return false;
#endif
}

bool queryColordProfile(const QString& screenName,
                        const QString& tokenName,
                        std::string& outProfilePath,
                        std::string& outDescription) {
#ifdef JANUS_HAS_QT_DBUS
    const QString plat = QGuiApplication::platformName();
    if (plat == QLatin1String("offscreen") || plat == QLatin1String("minimal"))
        return false;
    QDBusConnection bus = QDBusConnection::systemBus();
    if (!bus.isConnected())
        return false;

    QDBusInterface mgr(QStringLiteral("org.freedesktop.ColorManager"),
                       QStringLiteral("/org/freedesktop/ColorManager"),
                       QStringLiteral("org.freedesktop.ColorManager"),
                       bus);
    if (!mgr.isValid())
        return false;

    QDBusReply<QList<QDBusObjectPath>> devsReply = mgr.call(QStringLiteral("GetDevices"));
    if (!devsReply.isValid())
        return false;

    const QString needle = !tokenName.isEmpty() ? tokenName : screenName;
    QString fallbackProfileObj;
    for (const QDBusObjectPath& devPath : devsReply.value()) {
        QDBusInterface dev(QStringLiteral("org.freedesktop.ColorManager"),
                           devPath.path(),
                           QStringLiteral("org.freedesktop.ColorManager.Device"),
                           bus);
        if (!dev.isValid())
            continue;
        if (dev.property("Kind").toString() != QLatin1String("display"))
            continue;

        const QVariant profilesVar = dev.property("Profiles");
        const auto profiles = profilesVar.value<QList<QDBusObjectPath>>();
        if (profiles.isEmpty())
            continue;

        const QString devId = dev.property("DeviceId").toString();
        const QString model = dev.property("Model").toString();
        const QVariantMap meta = dev.property("Metadata").toMap();
        const QString xrandrName = meta.value(QStringLiteral("XRANDR_name")).toString();
        const bool matched = !needle.isEmpty()
            && (xrandrName == needle || devId.contains(needle) || model == needle);

        const QString profPath = profiles.first().path();
        if (matched) {
            fallbackProfileObj = profPath;
            break;
        }
        if (fallbackProfileObj.isEmpty())
            fallbackProfileObj = profPath;
    }

    if (fallbackProfileObj.isEmpty())
        return false;

    QDBusInterface prof(QStringLiteral("org.freedesktop.ColorManager"),
                        fallbackProfileObj,
                        QStringLiteral("org.freedesktop.ColorManager.Profile"),
                        bus);
    if (!prof.isValid())
        return false;

    const QString filename = prof.property("Filename").toString().trimmed();
    if (filename.isEmpty())
        return false;

    outProfilePath = filename.toUtf8().toStdString();
    const QString title = prof.property("Title").toString().trimmed();
    if (!title.isEmpty())
        outDescription = title.toUtf8().toStdString();
    return true;
#else
    Q_UNUSED(screenName);
    Q_UNUSED(tokenName);
    Q_UNUSED(outProfilePath);
    Q_UNUSED(outDescription);
    return false;
#endif
}

class LinuxMonitorColorProfileProvider final : public janus::spi::IMonitorColorProfileProvider {
public:
    janus::spi::MonitorIccResult queryProfile(std::string_view screenId) const override {
        janus::spi::MonitorQuery q;
        q.screenId = screenId;
        return queryProfileForScreen(q);
    }

    janus::spi::MonitorIccResult queryProfileForScreen(const janus::spi::MonitorQuery& q) const override {
        janus::spi::MonitorIccResult result;
        const QString screenName = QString::fromUtf8(q.screenId.data(), qsizetype(q.screenId.size())).trimmed();
        const QString tokenName = QString::fromUtf8(q.platformToken.data(), qsizetype(q.platformToken.size())).trimmed();
        result.screenId = screenName.toUtf8().toStdString();

        if (screenName.isEmpty() && tokenName.isEmpty() && q.nativeDisplayHandle == 0)
            return result;

        const int screenIdx = static_cast<int>(q.nativeDisplayHandle);
        if (queryX11IccAtom(screenIdx, result.iccBytes)) {
            result.customIcc = true;
            return result;
        }

        queryColordProfile(screenName, tokenName, result.profilePath, result.description);
        return result;
    }
};

}  // namespace

std::shared_ptr<janus::spi::IMonitorColorProfileProvider> createDefaultMonitorColorProfileProvider() {
    return std::make_shared<LinuxMonitorColorProfileProvider>();
}

}  // namespace janus::core::platform
