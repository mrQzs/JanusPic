#include "CorePlatformBackend.h"

#include <QByteArray>
#include <QString>
#include <QStringDecoder>

#include <string>

namespace janus::core::platform {
namespace {

class HarmonyCharsetDecoder final : public janus::spi::ICharsetDecoder {
public:
    std::optional<std::string> decodeToUtf8(std::span<const uint8_t> rawBytes,
                                            std::string_view encodingHint) const override {
        if (rawBytes.empty()) return std::string{};
        const std::string hint = encodingHint.empty() ? std::string("GB18030") : std::string(encodingHint);
        QStringDecoder dec(hint.c_str(),
                           QStringConverter::Flag::Stateless | QStringConverter::Flag::ConvertInvalidToNull);
        if (dec.isValid()) {
            const QString decoded = dec(QByteArrayView(
                reinterpret_cast<const char*>(rawBytes.data()), qsizetype(rawBytes.size())));
            if (!dec.hasError()) {
                return decoded.toUtf8().toStdString();
            }
        }
        return std::nullopt;
    }
};

}  // namespace

std::shared_ptr<janus::spi::ICharsetDecoder> createDefaultCharsetDecoder() {
    return std::make_shared<HarmonyCharsetDecoder>();
}

}  // namespace janus::core::platform
