#include "CorePlatformBackend.h"

#include <QString>
#include <QStringDecoder>

#include <windows.h>

#include <string>

namespace janus::core::platform {
namespace {

UINT resolveCodePage(std::string_view hint) {
    if (hint.empty() || hint == "GB18030" || hint == "gb18030"
        || hint == "CP936" || hint == "cp936" || hint == "GBK" || hint == "gbk") {
        return 936;
    }
    if (hint == "SHIFT-JIS" || hint == "CP932" || hint == "cp932") return 932;
    if (hint == "BIG5" || hint == "CP950" || hint == "cp950") return 950;
    return 936;
}

class Win32CharsetDecoder final : public janus::spi::ICharsetDecoder {
public:
    std::optional<std::string> decodeToUtf8(std::span<const uint8_t> rawBytes,
                                            std::string_view encodingHint) const override {
        if (rawBytes.empty()) return std::string{};
        const UINT cp = resolveCodePage(encodingHint);
        const int wlen = MultiByteToWideChar(
            cp, MB_ERR_INVALID_CHARS,
            reinterpret_cast<const char*>(rawBytes.data()), int(rawBytes.size()),
            nullptr, 0);
        if (wlen > 0) {
            std::wstring w(static_cast<size_t>(wlen), L'\0');
            MultiByteToWideChar(
                cp, MB_ERR_INVALID_CHARS,
                reinterpret_cast<const char*>(rawBytes.data()), int(rawBytes.size()),
                w.data(), wlen);
            return QString::fromWCharArray(w.data(), wlen).toUtf8().toStdString();
        }
        if (!encodingHint.empty()) {
            const QByteArray hintBa(encodingHint.data(), qsizetype(encodingHint.size()));
            QStringDecoder dec(hintBa.constData(),
                               QStringConverter::Flag::Stateless | QStringConverter::Flag::ConvertInvalidToNull);
            if (dec.isValid()) {
                const QString decoded = dec(QByteArrayView(
                    reinterpret_cast<const char*>(rawBytes.data()), qsizetype(rawBytes.size())));
                if (!dec.hasError()) {
                    return decoded.toUtf8().toStdString();
                }
            }
        }
        return std::nullopt;
    }
};

}  // namespace

std::shared_ptr<janus::spi::ICharsetDecoder> createDefaultCharsetDecoder() {
    return std::make_shared<Win32CharsetDecoder>();
}

}  // namespace janus::core::platform
