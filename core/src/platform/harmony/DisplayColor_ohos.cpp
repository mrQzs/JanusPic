#include "CorePlatformBackend.h"

#include <QByteArray>
#include <QColorSpace>
#include <QString>

namespace janus::core::platform {
namespace {

class HarmonyMonitorColorProfileProvider final : public janus::spi::IMonitorColorProfileProvider {
public:
    janus::spi::MonitorIccResult queryProfile(std::string_view screenId) const override {
        janus::spi::MonitorQuery q;
        q.screenId = screenId;
        return queryProfileForScreen(q);
    }

    janus::spi::MonitorIccResult queryProfileForScreen(const janus::spi::MonitorQuery& q) const override {
        janus::spi::MonitorIccResult result;
        const QString screenName = QString::fromUtf8(q.screenId.data(), qsizetype(q.screenId.size())).trimmed();
        const QString token = QString::fromUtf8(q.platformToken.data(), qsizetype(q.platformToken.size())).trimmed();
        result.screenId = screenName.toUtf8().toStdString();

        const QString gamut = (!token.isEmpty() ? token : screenName).toUpper();
        QColorSpace cs;
        if (gamut.contains(QLatin1String("DISPLAY_P3")) || gamut.contains(QLatin1String("DISPLAYP3"))
            || gamut == QLatin1String("P3")) {
            cs = QColorSpace(QColorSpace::DisplayP3);
            result.description = "Display P3";
        } else if (gamut.contains(QLatin1String("BT2020")) || gamut.contains(QLatin1String("BT_2020"))) {
            cs = QColorSpace(QColorSpace::Bt2020);
            result.description = "BT.2020";
        } else if (gamut.contains(QLatin1String("ADOBE_RGB")) || gamut.contains(QLatin1String("ADOBERGB"))) {
            cs = QColorSpace(QColorSpace::AdobeRgb);
            result.description = "Adobe RGB (1998)";
        } else {
            return result;
        }

        const QByteArray icc = cs.iccProfile();
        if (!icc.isEmpty()) {
            result.iccBytes.assign(
                reinterpret_cast<const uint8_t*>(icc.constData()),
                reinterpret_cast<const uint8_t*>(icc.constData()) + icc.size());
            result.customIcc = true;
        }
        return result;
    }
};

}  // namespace

std::shared_ptr<janus::spi::IMonitorColorProfileProvider> createDefaultMonitorColorProfileProvider() {
    return std::make_shared<HarmonyMonitorColorProfileProvider>();
}

}  // namespace janus::core::platform
