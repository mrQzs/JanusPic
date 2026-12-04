#include "janus/core/CoreContext.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/ServiceLocator.h"

#include "DirectoryNavigator.h"
#include "DocumentSession.h"
#include "ImageSourceRegistry.h"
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
#ifdef Q_OS_WIN
#include "WicImageSource.h"
#endif
#if JANUS_HAS_LIBRAW
#include "RawImageSource.h"
#endif
#if JANUS_HAS_TIFF
#include "TiffImageSource.h"
#endif

#include <memory>

namespace janus::core {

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
    // R1/T6.3:WIC 兜底(priority −10 恒垫底)——T4.2 门禁禁用 OpenCV
    // 兜底后的根治:系统组件零第三方 DLL、双配置可用、GetSize 读头后
    // 分配前拒超限(128MP 同口径,回退链不绕护栏);顺带 JXR/DDS 与系统
    // codec 盲区(装了 HEVC/AV1 扩展即可解,canHandle 认 ftyp 图像品牌)。
#ifdef Q_OS_WIN
    m_impl->imageSources.registerSource(std::make_shared<WicImageSource>());
#endif
}

}  // namespace janus::core
