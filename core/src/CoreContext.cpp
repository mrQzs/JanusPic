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
#if JANUS_HAS_OPENCV
#include "OpenCvImageSource.h"
#endif
#include "QtImageSource.h"
#include "SvgImageSource.h"
#include "WicImageSource.h"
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
    DirectoryNavigator   navigator{&imageSources};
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
#if JANUS_HAS_OPENCV
    // R1/T4.2(设计门二轮门禁执行):OPENCV_IO_MAX_IMAGE_PIXELS 在本 4.12
    // 构建实测不生效——qputenv 与「进程启动前置 env=1000」双路下,6144px
    // 样张均照常解出(tOpenCvImageSource 有事实哨兵钉住)。imdecode 无
    // 分配前像素校验 = 兜底源对恶意/巨幅图无保护,按门禁**不注册**
    // (「解码后检查释放」不防 OOM,不允许过门)。损失仅「Qt 失败后的
    // 二次机会」(PNM 等 Qt 本就支持);根治在 T6 WIC 兜底替换。
    // OpenCvImageSource 类保留编译(输入字节上限护栏在,供哨兵变绿后
    // 重新启用/评估)。
#endif
#if JANUS_HAS_LIBHEIF
    // 片H1:HEIC/HEIF(iPhone 默认格式)。扩展名与 ftyp 魔数分流,与其他
    // 源无交集;>8bit 直通 RGBA64(A1 管线)。
    m_impl->imageSources.registerSource(std::make_shared<HeifImageSource>());
#endif
    // R1/T6.3:WIC 兜底(priority −10 恒垫底)——T4.2 门禁禁用 OpenCV
    // 兜底后的根治:系统组件零第三方 DLL、双配置可用、GetSize 读头后
    // 分配前拒超限(128MP 同口径,回退链不绕护栏);顺带 JXR/DDS 与系统
    // codec 盲区(装了 HEVC/AV1 扩展即可解,canHandle 认 ftyp 图像品牌)。
    m_impl->imageSources.registerSource(std::make_shared<WicImageSource>());
}

}  // namespace janus::core
