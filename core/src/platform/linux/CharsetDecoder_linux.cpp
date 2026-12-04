#include "CorePlatformBackend.h"

#include <QByteArray>
#include <QString>
#include <QStringDecoder>

#include <algorithm>
#include <cerrno>
#include <iconv.h>
#include <string>

namespace janus::core::platform {
namespace {

class PosixCharsetDecoder final : public janus::spi::ICharsetDecoder {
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
        iconv_t cd = ::iconv_open("UTF-8", hint.c_str());
        if (cd == reinterpret_cast<iconv_t>(-1)) {
            return std::nullopt;
        }
        const char* inPtr = reinterpret_cast<const char*>(rawBytes.data());
        size_t inLeft = rawBytes.size();
        QByteArray out(std::max<qsizetype>(qsizetype(rawBytes.size()) * 2, 16), '\0');
        size_t outOffset = 0;
        bool ok = true;
        while (inLeft > 0) {
            if (outOffset == static_cast<size_t>(out.size())) {
                out.resize(out.size() * 2);
            }
            char* outPtr = out.data() + outOffset;
            size_t outLeft = static_cast<size_t>(out.size()) - outOffset;
            errno = 0;
            const size_t rc = ::iconv(cd, const_cast<char**>(&inPtr), &inLeft, &outPtr, &outLeft);
            outOffset = static_cast<size_t>(out.size()) - outLeft;
            if (rc == static_cast<size_t>(-1)) {
                if (errno == E2BIG) {
                    out.resize(out.size() * 2);
                    continue;
                }
                ok = false;
                break;
            }
        }
        ::iconv_close(cd);
        if (ok && inLeft == 0) {
            return std::string(out.constData(), outOffset);
        }
        return std::nullopt;
    }
};

}  // namespace

std::shared_ptr<janus::spi::ICharsetDecoder> createDefaultCharsetDecoder() {
    return std::make_shared<PosixCharsetDecoder>();
}

}  // namespace janus::core::platform
