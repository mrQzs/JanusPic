#include "janus/core/CoreContext.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/ServiceLocator.h"

#include "janus/core/CorePlatformRegistry.h"
#include "CorePlatformBackend.h"
#include "DirectoryNavigator.h"
#include "DocumentSession.h"
#include "ImageSourceRegistry.h"
#include <QColorSpace>
#include <cstring>
#if JANUS_HAS_LIBHEIF
#include "HeifImageSource.h"
#endif
#if JANUS_HAS_LIBJXL
#include "JxlImageSource.h"
#endif
#include "QtImageSource.h"
#include "SvgImageSource.h"
#include "PsdImageSource.h"
#include "ExrImageSource.h"
#include "TgaImageSource.h"
#include "DdsImageSource.h"
#if JANUS_HAS_LIBRAW
#include "RawImageSource.h"
#endif
#if JANUS_HAS_TIFF
#include "TiffImageSource.h"
#endif

#include <memory>

namespace janus::core {
namespace {

QImage qimageFromPixelBuffer(const janus::spi::PixelBuffer& buf) {
    if (buf.empty()) return {};
    QImage::Format fmt = QImage::Format_Invalid;
    switch (buf.format) {
    case janus::spi::PixelFormat::Rgba8888:    fmt = QImage::Format_RGBA8888; break;
    case janus::spi::PixelFormat::Bgra8888:    fmt = QImage::Format_ARGB32; break;
    case janus::spi::PixelFormat::Rgba16Unorm: fmt = QImage::Format_RGBA64; break;
    case janus::spi::PixelFormat::Rgba16Float: fmt = QImage::Format_RGBA16FPx4; break;
    case janus::spi::PixelFormat::Rgba32Float: fmt = QImage::Format_RGBA32FPx4; break;
    default: return {};
    }
    QImage img(int(buf.width), int(buf.height), fmt);
    if (img.isNull()) return {};
    const size_t srcStride = buf.strideBytes > 0 ? size_t(buf.strideBytes) : size_t(img.bytesPerLine());
    const size_t copyBytes = std::min(srcStride, size_t(img.bytesPerLine()));
    if (srcStride * size_t(buf.height) > buf.bytes.size()) return {};
    for (uint32_t y = 0; y < buf.height; ++y) {
        std::memcpy(img.scanLine(int(y)), buf.bytes.data() + size_t(y) * srcStride, copyBytes);
    }
    if (!buf.iccProfile.empty()) {
        const QByteArray icc(reinterpret_cast<const char*>(buf.iccProfile.data()),
                             qsizetype(buf.iccProfile.size()));
        const QColorSpace cs = QColorSpace::fromIccProfile(icc);
        if (cs.isValid()) img.setColorSpace(cs);
    }
    return img;
}

class PlatformDecoderStream final : public IImageStream {
public:
    PlatformDecoderStream(std::shared_ptr<janus::spi::IPlatformImageDecoder> decoder,
                          QString filePath, QSize size)
        : m_decoder(std::move(decoder)), m_filePath(std::move(filePath)), m_size(size) {}

    QSize size() const noexcept override { return m_size; }

    QImage readFrame(int index) override {
        if (index != 0 || !m_decoder) return {};
        const QByteArray pathUtf8 = m_filePath.toUtf8();
        return qimageFromPixelBuffer(m_decoder->decode(
            std::string_view(pathUtf8.constData(), size_t(pathUtf8.size())), 0, 0));
    }

    QImage readFrameScaled(int index, const QSize& targetSize) override {
        if (index != 0 || !m_decoder) return {};
        if (targetSize.isEmpty()) return readFrame(index);
        const QByteArray pathUtf8 = m_filePath.toUtf8();
        return qimageFromPixelBuffer(m_decoder->decode(
            std::string_view(pathUtf8.constData(), size_t(pathUtf8.size())),
            uint32_t(std::max(0, targetSize.width())),
            uint32_t(std::max(0, targetSize.height()))));
    }

private:
    std::shared_ptr<janus::spi::IPlatformImageDecoder> m_decoder;
    QString m_filePath;
    QSize m_size;
};

class PlatformDecoderImageSource final : public IImageSource {
public:
    explicit PlatformDecoderImageSource(std::shared_ptr<janus::spi::IPlatformImageDecoder> decoder)
        : m_decoder(std::move(decoder)) {}

    bool canHandle(const QByteArray& magicHeader, const QString& filePath) const override {
        if (!m_decoder) return false;
        const QByteArray pathUtf8 = filePath.toUtf8();
        return m_decoder->canHandle(
            std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(magicHeader.constData()),
                                     size_t(magicHeader.size())),
            std::string_view(pathUtf8.constData(), size_t(pathUtf8.size())));
    }

    std::unique_ptr<IImageStream> open(const QString& filePath) override {
        if (!m_decoder) return nullptr;
        const QByteArray pathUtf8 = filePath.toUtf8();
        uint32_t w = 0;
        uint32_t h = 0;
        if (!m_decoder->probeSize(std::string_view(pathUtf8.constData(), size_t(pathUtf8.size())), w, h)) {
            return nullptr;
        }
        return std::make_unique<PlatformDecoderStream>(m_decoder, filePath, QSize(int(w), int(h)));
    }

    QStringList supportedExtensions() const override {
        QStringList out;
        if (!m_decoder) return out;
        for (const std::string& ext : m_decoder->supportedExtensions()) {
            out.append(QString::fromUtf8(ext.data(), qsizetype(ext.size())));
        }
        return out;
    }

    int priority() const override { return -10; }

    QString name() const override {
        if (!m_decoder) return QStringLiteral("PlatformImageDecoder");
        const std::string n = m_decoder->backendName();
        return QString::fromUtf8(n.data(), qsizetype(n.size()));
    }

private:
    std::shared_ptr<janus::spi::IPlatformImageDecoder> m_decoder;
};

}  // namespace

struct CoreContext::Impl {
    janus::base::ILogger*      logger = nullptr;
    janus::base::IConfigStore* config = nullptr;

    janus::plugin::ServiceLocator   services;
    janus::plugin::EventBus         eventBus;
    janus::plugin::CommandRegistry  commands;

    ImageSourceRegistry  imageSources;
    DirectoryNavigator   navigator{&imageSources, &eventBus};   // T9.2:扫描完成事件
    std::unique_ptr<DocumentSession> document;
};

CoreContext::CoreContext(janus::base::ILogger*      logger,
                         janus::base::IConfigStore* config)
    : m_impl(std::make_unique<Impl>()) {
    m_impl->logger = logger;
    m_impl->config = config;
    // 16d:高位深管线逃生舱(设计 D2,默认开)。构造一次读定,重启生效。
    m_impl->document = std::make_unique<DocumentSession>(
        &m_impl->imageSources, &m_impl->eventBus, m_impl->logger,
        !config || config->get(QStringLiteral("edit/precisionPipeline"), true).toBool());
}

CoreContext::~CoreContext() = default;

IDocumentSession*     CoreContext::document()     const noexcept { return m_impl->document.get(); }
IImageSourceRegistry* CoreContext::imageSources() const noexcept { return &m_impl->imageSources; }

janus::plugin::IServiceLocator*  CoreContext::services()  const noexcept { return &m_impl->services; }
janus::plugin::IEventBus*        CoreContext::eventBus()  const noexcept { return &m_impl->eventBus; }
janus::plugin::ICommandRegistry* CoreContext::commands()  const noexcept { return &m_impl->commands; }

janus::base::ILogger*      CoreContext::logger() const noexcept { return m_impl->logger; }
janus::base::IConfigStore* CoreContext::config() const noexcept { return m_impl->config; }

IDirectoryNavigator*  CoreContext::navigator()    const noexcept { return &m_impl->navigator; }

void CoreContext::registerBuiltinImageSources() {
    m_impl->imageSources.registerSource(std::make_shared<QtImageSource>());
    // F12/P37:SVG 矢量图预览(QtSvg;priority 20 抢在 qsvg imageformat 插件之前)。
    m_impl->imageSources.registerSource(std::make_shared<SvgImageSource>());
    // B3-T2/R30:专业格式预览(PSD/PSB 合成预览 + OpenEXR 浮点通道/曝光)。
    m_impl->imageSources.registerSource(std::make_shared<PsdImageSource>());
    m_impl->imageSources.registerSource(std::make_shared<ExrImageSource>());
    // F26:游戏贴图预览(完整 TGA 含 RLE/灰度/索引 + DX9/DX10 DDS 含 BC1-BC5/浮点)。
    m_impl->imageSources.registerSource(std::make_shared<TgaImageSource>());
    m_impl->imageSources.registerSource(std::make_shared<DdsImageSource>());
#if JANUS_HAS_TIFF
    m_impl->imageSources.registerSource(std::make_shared<TiffImageSource>());
#endif
#if JANUS_HAS_LIBRAW
    // A6:RAW 打开方式按 perf/rawFullDecode 读定(默认嵌入预览,秒开;
    // true 走全尺寸冲洗)。注册时一次读定,重启生效——IImageSource 在
    // 解码线程被调用,运行中改读 IConfigStore(QSettings)非线程安全。
    m_impl->imageSources.registerSource(std::make_shared<RawImageSource>(
        m_impl->config
            && m_impl->config->get(QStringLiteral("perf/rawFullDecode"), false)
                   .toBool()));
#endif
    // R1/T6.5:OpenCvImageSource 已删除(T4.2 门禁起未注册的死代码,
    // OPENCV_IO_MAX_IMAGE_PIXELS 实测不生效、imdecode 无分配前校验)。
    // 兜底职责由文末 WicImageSource 承担(分配前拒超限,双配置可用)。
#if JANUS_HAS_LIBHEIF
    // 片H1:HEIC/HEIF(iPhone 默认格式)。扩展名与 ftyp 魔数分流,与其他
    // 源无交集;>8bit 直通 RGBA64(A1 管线)。
    m_impl->imageSources.registerSource(std::make_shared<HeifImageSource>());
#endif
#if JANUS_HAS_LIBJXL
    // F20(规划P36):JPEG XL——libjxl 静态编入,编译期能力认领(编入
    // ⇔ 全 JXL 可解);jxl 扩展名/魔数与一切现有源零交集。
    m_impl->imageSources.registerSource(std::make_shared<JxlImageSource>());
#endif
    // R1/T6.3:平台原生图像解码兜底(priority −10)经平台后端或注入的 SPI 解码器注册。
    if (!CorePlatformRegistry::hasCustomPlatformImageDecoders()) {
        platform::registerDefaultPlatformImageSources(m_impl->imageSources);
    } else {
        for (const auto& dec : CorePlatformRegistry::platformImageDecoders()) {
            if (dec) {
                m_impl->imageSources.registerSource(
                    std::make_shared<PlatformDecoderImageSource>(dec));
            }
        }
    }
}

}  // namespace janus::core
