#include "CorePlatformBackend.h"
#include "CodecFileAdapters.h"
#include "WicImageSource.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSize>
#include <QString>
#include <QStringView>

#include <cstring>
#include <memory>

#if defined(JANUS_HAS_LIBRAW) && JANUS_HAS_LIBRAW
namespace janus::core::detail {

struct RawStreamHolder::Impl {
    QString path;
    QByteArray buffer;
};

RawStreamHolder::RawStreamHolder(const QString& filePath)
    : m_impl(std::make_unique<Impl>(Impl{filePath, {}})) {}

RawStreamHolder::~RawStreamHolder() = default;

int RawStreamHolder::open(LibRaw& processor) {
    if (m_impl->path.isEmpty()) {
        m_impl->buffer.clear();
        return LIBRAW_IO_ERROR;
    }
    QString resolvedPath = m_impl->path;
    const qsizetype colonIdx = resolvedPath.indexOf(QLatin1Char(':'));
    if (colonIdx >= 2) {
        const QStringView prefixView = QStringView{resolvedPath}.left(colonIdx);
        if (!prefixView.contains(QLatin1Char('/')) && !prefixView.contains(QLatin1Char('\\'))) {
            const QStringList bases = QDir::searchPaths(prefixView.toString());
            if (!bases.isEmpty()) {
                QString rel = resolvedPath.mid(colonIdx + 1);
                while (rel.startsWith(QLatin1Char('/')) || rel.startsWith(QLatin1Char('\\'))) {
                    rel.remove(0, 1);
                }
                QString matched;
                for (const QString& base : bases) {
                    const QString candidate = QDir(base).filePath(rel);
                    if (QFileInfo::exists(candidate)) {
                        matched = candidate;
                        break;
                    }
                }
                if (matched.isEmpty()) {
                    m_impl->buffer.clear();
                    return LIBRAW_IO_ERROR;
                }
                resolvedPath = matched;
            }
        }
    }
    if (!resolvedPath.startsWith(QLatin1Char(':'))) {
        m_impl->buffer.clear();
        const QString nativePath = QDir::toNativeSeparators(resolvedPath);
        return processor.open_file(reinterpret_cast<const wchar_t*>(nativePath.utf16()));
    }
    if (m_impl->buffer.isEmpty()) {
        QFile f(resolvedPath);
        constexpr qint64 kMaxResourceRawBytes = 512LL * 1024 * 1024;
        if (!f.open(QIODevice::ReadOnly) || f.size() <= 0 || f.size() > kMaxResourceRawBytes) {
            return LIBRAW_IO_ERROR;
        }
        m_impl->buffer = f.read(kMaxResourceRawBytes + 1);
        if (m_impl->buffer.isEmpty() || m_impl->buffer.size() > kMaxResourceRawBytes) {
            m_impl->buffer.clear();
            return LIBRAW_IO_ERROR;
        }
    }
    return processor.open_buffer(m_impl->buffer.constData(),
                                 static_cast<size_t>(m_impl->buffer.size()));
}

}  // namespace janus::core::detail
#endif

namespace janus::core::platform {
namespace {

class WicPlatformImageDecoder final : public janus::spi::IPlatformImageDecoder {
public:
    std::string backendName() const override {
        return "WicImageSource";
    }

    std::vector<std::string> supportedExtensions() const override {
        std::vector<std::string> out;
        const QStringList exts = m_source.supportedExtensions();
        out.reserve(size_t(exts.size()));
        for (const QString& e : exts) {
            out.push_back(e.toUtf8().toStdString());
        }
        return out;
    }

    bool canHandle(std::span<const uint8_t> magic, std::string_view filePath) const override {
        const QByteArray magicBytes(reinterpret_cast<const char*>(magic.data()), qsizetype(magic.size()));
        const QString qpath = QString::fromUtf8(filePath.data(), qsizetype(filePath.size()));
        return m_source.canHandle(magicBytes, qpath);
    }

    bool probeSize(std::string_view filePath, uint32_t& outW, uint32_t& outH) const override {
        const QString qpath = QString::fromUtf8(filePath.data(), qsizetype(filePath.size()));
        WicImageSource mutableSource;
        const auto stream = mutableSource.open(qpath);
        if (!stream) return false;
        const QSize sz = stream->size();
        if (!sz.isValid() || sz.isEmpty()) return false;
        outW = uint32_t(sz.width());
        outH = uint32_t(sz.height());
        return true;
    }

    janus::spi::PixelBuffer decode(std::string_view filePath,
                                   uint32_t maxW, uint32_t maxH) const override {
        const QString qpath = QString::fromUtf8(filePath.data(), qsizetype(filePath.size()));
        WicImageSource mutableSource;
        const auto stream = mutableSource.open(qpath);
        if (!stream) return {};
        QImage img = (maxW > 0 && maxH > 0)
            ? stream->readFrameScaled(0, QSize(int(maxW), int(maxH)))
            : stream->readFrame(0);
        if (img.isNull()) return {};
        img = img.convertToFormat(QImage::Format_RGBA8888);
        janus::spi::PixelBuffer buf;
        buf.width = uint32_t(img.width());
        buf.height = uint32_t(img.height());
        buf.strideBytes = uint32_t(img.width() * 4);
        buf.format = janus::spi::PixelFormat::Rgba8888;
        buf.bytes.resize(size_t(buf.strideBytes) * buf.height);
        for (int y = 0; y < img.height(); ++y) {
            std::memcpy(buf.bytes.data() + size_t(y) * buf.strideBytes,
                        img.constScanLine(y), buf.strideBytes);
        }
        return buf;
    }

private:
    WicImageSource m_source;
};

}  // namespace

std::vector<std::shared_ptr<janus::spi::IPlatformImageDecoder>> createDefaultPlatformImageDecoders() {
    return {std::make_shared<WicPlatformImageDecoder>()};
}

void registerDefaultPlatformImageSources(IImageSourceRegistry& registry) {
    registry.registerSource(std::make_shared<WicImageSource>());
}

}  // namespace janus::core::platform
